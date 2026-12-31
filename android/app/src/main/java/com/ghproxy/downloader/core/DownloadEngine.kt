package com.ghproxy.downloader.core

import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.async
import kotlinx.coroutines.awaitAll
import kotlinx.coroutines.coroutineScope
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import java.io.File
import java.io.IOException
import java.io.RandomAccessFile
import java.net.HttpURLConnection
import java.nio.file.Files
import java.nio.file.StandardCopyOption
import java.util.concurrent.ConcurrentHashMap
import java.util.concurrent.atomic.AtomicLong
import java.util.concurrent.atomic.AtomicReference

enum class DownloadStatus { OK, FAILED, CANCELED }

data class DownloadOutcome(
    val status: DownloadStatus,
    val total: Long = 0,
    val done: Long = 0,
    val error: String = "",
    val finalPath: String = ""
)

class Segment(var start: Long, var end: Long, var done: Long) {
    val length: Long get() = end - start + 1
}

data class DownloadSnapshot(
    val status: String,
    val total: Long,
    val done: Long,
    val finalPath: String
)

/**
 * Multi-threaded, resumable download engine (port of windows/src/http.c).
 *
 * Layout on disk while a download is running:
 *   <final>.ghdl.part  - pre-allocated file, bytes are written at their final offsets
 *   <final>.ghdl.meta  - URL, total size, and per-segment progress for resuming
 * Once every segment is complete the .part is renamed to the final name and the
 * .meta file is removed. Canceling/failing keeps both so a retry can resume.
 */
class DownloadTask(
    val id: Int,
    val canonicalUrl: String,
    val routeIndex: Int,
    val finalPath: String,
    val threads: Int
) {
    val partPath: String = "$finalPath.ghdl.part"
    val metaPath: String = "$finalPath.ghdl.meta"

    @Volatile
    var canceled: Boolean = false
        private set

    @Volatile
    private var stopAll: Boolean = false

    @Volatile
    private var statusText: String = ""

    @Volatile
    var total: Long = 0
        private set

    @Volatile
    var rangeSupported: Boolean = false
        private set

    private val doneTotal = AtomicLong(0)
    val done: Long get() = doneTotal.get()

    private val active: MutableSet<HttpURLConnection> = ConcurrentHashMap.newKeySet()
    private val segLock = Any()

    fun snapshot(): DownloadSnapshot = DownloadSnapshot(statusText, total, done, finalPath)

    private fun setStatus(s: String) {
        statusText = s
    }

    /** Requests cancellation; keeps partial files so a retry can resume. */
    fun cancel() {
        canceled = true
        for (c in active) runCatching { c.disconnect() }
        active.clear()
    }

    private fun failWorker(errorRef: AtomicReference<String?>, msg: String) {
        errorRef.compareAndSet(null, msg)
        stopAll = true
        for (c in active) runCatching { c.disconnect() }
    }

    private fun shouldStop(): Boolean = canceled || stopAll

    suspend fun execute(): DownloadOutcome = withContext(Dispatchers.IO) {
        val url = Mirrors.buildRouteUrl(routeIndex, canonicalUrl)
            ?: return@withContext DownloadOutcome(DownloadStatus.FAILED, error = "下载链接过长，无法下载")

        setStatus("正在连接镜像并解析文件信息…")
        val probe = HttpSupport.probe(url)
        if (canceled) {
            setStatus("已取消，已保存进度，可重试续传")
            return@withContext DownloadOutcome(DownloadStatus.CANCELED, done = done, finalPath = finalPath)
        }
        if (!probe.ok) {
            val e = probe.error.ifEmpty { "镜像探测失败" }
            setStatus("下载失败")
            return@withContext DownloadOutcome(DownloadStatus.FAILED, error = e, finalPath = finalPath)
        }
        total = probe.total
        rangeSupported = probe.rangeSupported

        val finalFile = File(finalPath)
        val partFile = File(partPath)
        val metaFile = File(metaPath)

        // Empty file: create it and finish immediately.
        if (total == 0L) {
            return@withContext try {
                partFile.parentFile?.mkdirs()
                partFile.writeBytes(ByteArray(0))
                moveReplacing(partFile, finalFile)
                metaFile.delete()
                setStatus("下载完成")
                DownloadOutcome(DownloadStatus.OK, 0, 0, finalPath = finalPath)
            } catch (e: Exception) {
                setStatus("下载失败")
                DownloadOutcome(DownloadStatus.FAILED, error = "无法保存文件：${e.message}", finalPath = finalPath)
            }
        }

        // Resume from .meta when possible, otherwise plan fresh segments.
        var segs: List<Segment>? = null
        if (rangeSupported && partFile.exists()) {
            val loaded = readMeta(url, total)
            if (loaded != null && loaded.isNotEmpty()) segs = loaded
        }
        val segList: List<Segment>
        try {
            partFile.parentFile?.mkdirs()
            if (segs == null) {
                segList = planSegments(total, rangeSupported, threads)
                RandomAccessFile(partFile, "rw").use { it.setLength(total) }
            } else {
                segList = segs
                RandomAccessFile(partFile, "rw").use { it.setLength(total) }
            }
        } catch (e: Exception) {
            setStatus("下载失败")
            return@withContext DownloadOutcome(DownloadStatus.FAILED, error = "无法创建临时文件：${e.message}", finalPath = finalPath)
        }
        doneTotal.set(segList.sumOf { it.done })
        saveMeta(segList)

        val pending = segList.indices.filter { segList[it].done < segList[it].length }
        if (pending.isNotEmpty()) {
            setStatus("正在下载（${pending.size} 个线程）…")
            val errorRef = AtomicReference<String?>(null)
            coroutineScope {
                val ticker = launch {
                    while (true) {
                        delay(900)
                        saveMeta(segList)
                    }
                }
                try {
                    pending.map { idx ->
                        async(Dispatchers.IO) { worker(idx, url, segList, errorRef) }
                    }.awaitAll()
                } finally {
                    ticker.cancel()
                }
            }
            saveMeta(segList)
            val allDone = segList.all { it.done >= it.length }
            if (canceled) {
                setStatus("已取消，已保存进度，可重试续传")
                return@withContext DownloadOutcome(DownloadStatus.CANCELED, total, done, finalPath = finalPath)
            }
            if (allDone) {
                return@withContext try {
                    moveReplacing(partFile, finalFile)
                    metaFile.delete()
                    setStatus("下载完成")
                    DownloadOutcome(DownloadStatus.OK, total, total, finalPath = finalPath)
                } catch (e: Exception) {
                    setStatus("下载失败，可重试")
                    DownloadOutcome(
                        DownloadStatus.FAILED, total, done,
                        error = "无法保存文件（可能同名文件被占用）：${e.message}", finalPath = finalPath
                    )
                }
            }
            val err = errorRef.get() ?: "下载失败，请重试"
            setStatus("下载失败，已保留进度，可重试续传")
            return@withContext DownloadOutcome(DownloadStatus.FAILED, total, done, error = err, finalPath = finalPath)
        }
        // Everything was already downloaded (e.g. resume after last byte).
        return@withContext try {
            moveReplacing(partFile, finalFile)
            metaFile.delete()
            setStatus("下载完成")
            DownloadOutcome(DownloadStatus.OK, total, total, finalPath = finalPath)
        } catch (e: Exception) {
            setStatus("下载失败，可重试")
            DownloadOutcome(DownloadStatus.FAILED, total, done, error = "无法保存文件：${e.message}", finalPath = finalPath)
        }
    }

    private suspend fun worker(
        idx: Int,
        url: String,
        segs: List<Segment>,
        errorRef: AtomicReference<String?>
    ) {
        val seg = segs[idx]
        var stalls = 0
        var attempts = 0

        while (true) {
            if (shouldStop()) return
            val segStart = synchronized(segLock) { seg.start }
            val segEnd = synchronized(segLock) { seg.end }
            var segDone = synchronized(segLock) { seg.done }
            val segLen = segEnd - segStart + 1
            if (segDone >= segLen) return

            val canRange = rangeSupported
            if (!canRange && segDone != 0L) {
                // Server cannot resume: restart the single stream from byte 0.
                synchronized(segLock) { seg.done = 0 }
                doneTotal.addAndGet(-segDone)
                segDone = 0
            }

            val offsetStart = segStart + segDone
            val remaining = segEnd - offsetStart + 1
            val rangeHdr = if (canRange) "bytes=$offsetStart-$segEnd" else null

            attempts++
            var conn: HttpURLConnection? = null
            var err: String? = null
            var nonRetry = false
            try {
                conn = HttpSupport.open(url, rangeHdr)
                active.add(conn)
                if (canceled) throw CanceledException()
                val status = conn.responseCode
                if (status == 206) {
                    val cr = HttpSupport.parseContentRange(conn.getHeaderField("Content-Range"))
                    if (cr != null && cr.start != offsetStart) {
                        err = "镜像返回了错误的分段位置（请求 $offsetStart，返回 ${cr.start}）"
                        nonRetry = true
                    }
                } else if (status == 200) {
                    if (canRange) {
                        // Accept a full-body 200 only for a single, full-file request.
                        if (!(segs.size == 1 && offsetStart == 0L && remaining == total)) {
                            err = "镜像不支持分段/断点续传，请更换镜像后重试"
                            nonRetry = true
                        }
                    }
                } else {
                    err = HttpSupport.statusError(status)
                    if (status == 400 || status == 401 || status == 403 || status == 404 || status == 410) {
                        nonRetry = true
                    }
                }

                if (err == null) {
                    var offset = offsetStart
                    var progressed = 0L
                    var readError: String? = null
                    RandomAccessFile(partPath, "rw").use { raf ->
                        val input = conn.inputStream
                        val buf = ByteArray(64 * 1024)
                        while (offset <= segEnd) {
                            if (shouldStop()) break
                            val want = minOf(buf.size.toLong(), segEnd - offset + 1).toInt()
                            var n = -1
                            try {
                                n = input.read(buf, 0, want)
                            } catch (e: IOException) {
                                if (shouldStop()) break
                                readError = HttpSupport.networkError(e)
                                break
                            }
                            if (n < 0) break
                            if (n == 0) continue
                            raf.seek(offset)
                            raf.write(buf, 0, n)
                            offset += n
                            progressed += n
                            synchronized(segLock) { seg.done += n }
                            doneTotal.addAndGet(n.toLong())
                        }
                    }
                    if (offset > segEnd) return // this segment is complete
                    if (shouldStop()) return
                    if (progressed > 0) stalls = 0 else stalls++
                    if (attempts >= 30 || stalls >= 3) {
                        failWorker(errorRef, readError ?: "连接多次中断，已保存进度，可重试续传")
                        return
                    }
                    delay(450)
                    continue
                }
            } catch (e: CanceledException) {
                return
            } catch (e: Exception) {
                if (shouldStop()) return
                err = if (e is IOException) HttpSupport.networkError(e) else (e.message ?: "连接失败")
            } finally {
                conn?.let {
                    active.remove(it)
                    runCatching { it.disconnect() }
                }
            }

            if (shouldStop()) return
            if (nonRetry) {
                failWorker(errorRef, err ?: "下载失败")
                return
            }
            if (attempts >= 30 || ++stalls >= 3) {
                failWorker(errorRef, err ?: "连接失败")
                return
            }
            delay(450)
        }
    }

    private fun readMeta(url: String, total: Long): List<Segment>? {
        val f = File(metaPath)
        if (!f.exists()) return null
        val text = try {
            f.readText(Charsets.UTF_8)
        } catch (e: Exception) {
            return null
        }
        return parseMeta(text, url, total)
    }

    private fun saveMeta(segs: List<Segment>) {
        val snapshot = synchronized(segLock) {
            segs.map { Segment(it.start, it.end, it.done) }
        }
        val text = buildString {
            append("GHASPART1\n")
            append("url=").append(canonicalUrl).append('\n')
            append("size=").append(total).append('\n')
            append("range=").append(if (rangeSupported) 1 else 0).append('\n')
            append("segments=").append(snapshot.size).append('\n')
            for (s in snapshot) {
                append(s.start).append(' ').append(s.end).append(' ').append(s.done).append('\n')
            }
        }
        try {
            val meta = File(metaPath)
            meta.parentFile?.mkdirs()
            val tmp = File("$metaPath.tmp")
            tmp.writeText(text, Charsets.UTF_8)
            try {
                Files.move(tmp.toPath(), meta.toPath(), StandardCopyOption.REPLACE_EXISTING)
            } catch (e: Exception) {
                meta.delete()
                if (!tmp.renameTo(meta)) {
                    meta.writeText(text, Charsets.UTF_8)
                    tmp.delete()
                }
            }
        } catch (_: Exception) {
            // Progress persistence is best-effort; transfer continues regardless.
        }
    }

    private fun moveReplacing(src: File, dst: File): Unit {
        dst.parentFile?.mkdirs()
        try {
            Files.move(src.toPath(), dst.toPath(), StandardCopyOption.REPLACE_EXISTING)
        } catch (e: Exception) {
            if (dst.exists()) dst.delete()
            if (!src.renameTo(dst)) throw IOException(e.message ?: "rename failed")
        }
    }

    companion object {
        const val MIN_SEG_BYTES = 256L * 1024L
        const val MAX_SEGMENTS = 32

        fun planSegments(total: Long, rangeSupported: Boolean, threads: Int): List<Segment> {
            if (!rangeSupported) {
                return listOf(Segment(0, if (total > 0) total - 1 else 0, 0))
            }
            val maxBySize = (total + MIN_SEG_BYTES - 1) / MIN_SEG_BYTES
            var n = threads.coerceIn(1, MAX_SEGMENTS).toLong()
            if (n > maxBySize) n = maxBySize
            if (n < 1) n = 1
            val base = total / n
            val rem = total % n
            val out = ArrayList<Segment>(n.toInt())
            var cur = 0L
            for (i in 0 until n.toInt()) {
                val len = base + if (i < rem) 1L else 0L
                out.add(Segment(cur, cur + len - 1, 0))
                cur += len
            }
            return out
        }

        /** Parses a .ghdl.meta file; returns null when missing, stale or corrupt. */
        fun parseMeta(text: String, url: String, total: Long): List<Segment>? {
            val lines = text.split('\n')
            if (lines.isEmpty() || lines[0].trimEnd('\r') != "GHASPART1") return null
            var urlOk = false
            var sizeOk = false
            var segCount = 0
            var segDeclaredOk = false
            var sizeVal = 0L
            val segs = ArrayList<Segment>()
            for (i in 1 until lines.size) {
                val line = lines[i].trimEnd('\r')
                if (line.isEmpty()) continue
                when {
                    line.startsWith("url=") -> if (line.substring(4) == url) urlOk = true
                    line.startsWith("size=") -> {
                        sizeVal = line.substring(5).toLongOrNull() ?: -1L
                        if (sizeVal == total) sizeOk = true
                    }
                    line.startsWith("segments=") -> {
                        segCount = line.substring(9).toIntOrNull() ?: 0
                        if (segCount in 1..MAX_SEGMENTS) segDeclaredOk = true
                    }
                    line.startsWith("range=") -> {}
                    else -> {
                        val parts = line.trim().split(Regex("\\s+"))
                        if (parts.size == 3 && segs.size < MAX_SEGMENTS) {
                            val a = parts[0].toLongOrNull() ?: continue
                            val b = parts[1].toLongOrNull() ?: continue
                            val d = parts[2].toLongOrNull() ?: continue
                            segs.add(Segment(a, b, d))
                        }
                    }
                }
            }
            if (!(urlOk && sizeOk && segDeclaredOk) || segs.isEmpty()) return null
            if (segs.size != segCount) return null
            // Validate coverage and bounds.
            var expect = 0L
            for (s in segs) {
                if (s.start != expect || s.end < s.start || s.end >= total) return null
                if (s.done > s.length) s.done = s.length
                if (s.done < 0) s.done = 0
                expect = s.end + 1
            }
            if (expect != total) return null
            return segs
        }

        fun partialExistsForPath(finalPath: String, canonicalUrl: String): Boolean {
            val part = File("$finalPath.ghdl.part")
            val meta = File("$finalPath.ghdl.meta")
            if (!part.exists() || !meta.exists()) return false
            return try {
                val lines = meta.readText(Charsets.UTF_8).lineSequence().take(3).toList()
                lines.isNotEmpty() && lines[0].trimEnd('\r') == "GHASPART1" &&
                    lines.any { it.trimEnd('\r') == "url=$canonicalUrl" }
            } catch (e: Exception) {
                false
            }
        }

        /** Picks the final file path, adding " (n)" when the name is taken by another download. */
        fun chooseFinalPath(dir: File, filename: String, canonicalUrl: String): File {
            val cand = File(dir, filename)
            if (!cand.exists()) {
                val hasPart = File(cand.path + ".ghdl.part").exists()
                val hasMeta = File(cand.path + ".ghdl.meta").exists()
                if (hasPart && hasMeta && partialExistsForPath(cand.path, canonicalUrl)) return cand
                if (!hasPart && !hasMeta) return cand
            }
            var stem = filename
            var ext = ""
            val dot = filename.lastIndexOf('.')
            if (dot > 0) {
                stem = filename.substring(0, dot)
                ext = filename.substring(dot)
            }
            for (n in 1 until 10000) {
                val c = File(dir, "$stem ($n)$ext")
                if (!c.exists() &&
                    !File(c.path + ".ghdl.part").exists() &&
                    !File(c.path + ".ghdl.meta").exists()
                ) {
                    return c
                }
            }
            return cand
        }
    }
}
