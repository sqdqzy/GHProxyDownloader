package com.ghproxy.downloader.core

import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.async
import kotlinx.coroutines.awaitAll
import kotlinx.coroutines.coroutineScope
import kotlinx.coroutines.ensureActive
import kotlinx.coroutines.sync.Semaphore
import kotlinx.coroutines.sync.withPermit
import kotlinx.coroutines.withContext
import java.io.IOException
import java.net.ConnectException
import java.net.HttpURLConnection
import java.net.SocketTimeoutException
import java.net.URL
import java.net.UnknownHostException
import java.util.concurrent.ConcurrentHashMap
import kotlin.coroutines.coroutineContext

enum class SpeedState { IDLE, TESTING, OK, FAILED, CANCELED }

data class SpeedResult(
    val routeIndex: Int,
    val state: SpeedState = SpeedState.IDLE,
    val speedMbps: Double = -1.0,
    val latencyMs: Int = -1,
    val sampleBytes: Long = 0,
    val totalBytes: Long = 0,
    val httpStatus: Int = 0,
    val note: String = ""
)

data class ProbeOutcome(
    val ok: Boolean = false,
    val total: Long = 0,
    val rangeSupported: Boolean = false,
    val status: Int = 0,
    val error: String = ""
)

data class ContentRange(val start: Long, val end: Long, val total: Long, val hasTotal: Boolean)

/** Raised when a transfer request was canceled by the user (not a network error). */
class CanceledException : Exception("已取消")

object HttpSupport {
    const val CONNECT_TIMEOUT_MS = 8000
    const val READ_TIMEOUT_MS = 12000
    const val USER_AGENT = "GHProxyDownloader/1.0 (Android)"

    fun parseContentRange(header: String?): ContentRange? {
        if (header.isNullOrBlank()) return null
        var s = header.trim()
        val idx = s.indexOf("bytes", ignoreCase = true)
        if (idx >= 0) s = s.substring(idx + 5).trimStart()
        if (s.startsWith("*")) return null
        val dash = s.indexOf('-')
        if (dash <= 0) return null
        val a = s.substring(0, dash).trim().toLongOrNull() ?: return null
        var rest = s.substring(dash + 1).trim()
        val slash = rest.indexOf('/')
        if (slash < 0) return ContentRange(a, rest.toLongOrNull() ?: return null, 0, false)
        val b = rest.substring(0, slash).trim().toLongOrNull() ?: return null
        val after = rest.substring(slash + 1).trim()
        if (after.startsWith("*")) return ContentRange(a, b, 0, false)
        val t = after.toLongOrNull() ?: 0L
        return ContentRange(a, b, t, after.toLongOrNull() != null)
    }

    fun statusError(code: Int): String = when (code) {
        400 -> "HTTP 400（请求无效）"
        401 -> "HTTP 401（需要登录）"
        403 -> "HTTP 403（镜像拒绝访问）"
        404 -> "HTTP 404（资源不存在）"
        408 -> "HTTP 408（请求超时）"
        410 -> "HTTP 410（资源已失效）"
        416 -> "HTTP 416（分段超出范围）"
        429 -> "HTTP 429（请求过于频繁）"
        451 -> "HTTP 451（地区限制）"
        500, 502, 504 -> "HTTP $code（镜像服务暂时异常）"
        503 -> "HTTP 503（镜像服务不可用）"
        in 500..599 -> "HTTP $code（镜像服务暂时异常）"
        else -> "HTTP $code"
    }

    fun networkError(e: Throwable): String = when (e) {
        is SocketTimeoutException -> {
            val m = e.message.orEmpty()
            if (m.contains("connect", ignoreCase = true)) "连接超时" else "读取超时"
        }
        is UnknownHostException -> "域名解析失败"
        is ConnectException -> "连接失败"
        is javax.net.ssl.SSLException -> "HTTPS 证书校验失败"
        is IOException -> e.message?.takeIf { it.isNotBlank() }?.let { "网络错误：$it" } ?: "网络错误"
        else -> e.message?.takeIf { it.isNotBlank() } ?: "网络错误"
    }

    fun open(url: String, range: String?): HttpURLConnection {
        val conn = URL(url).openConnection() as HttpURLConnection
        conn.connectTimeout = CONNECT_TIMEOUT_MS
        conn.readTimeout = READ_TIMEOUT_MS
        conn.instanceFollowRedirects = true
        conn.useCaches = false
        conn.requestMethod = "GET"
        conn.setRequestProperty("User-Agent", USER_AGENT)
        conn.setRequestProperty("Accept", "*/*")
        conn.setRequestProperty("Accept-Encoding", "identity")
        if (!range.isNullOrEmpty()) conn.setRequestProperty("Range", range)
        return conn
    }

    /**
     * Probes Range bytes=0-1 to discover the total size and whether the route
     * supports resumable segmented downloads. Port of http_probe() in http.c.
     */
    fun probe(url: String): ProbeOutcome {
        var conn: HttpURLConnection? = null
        return try {
            conn = open(url, "bytes=0-1")
            val status = conn.responseCode
            val cr = parseContentRange(conn.getHeaderField("Content-Range"))
            val cl = conn.contentLengthLong
            val out = when (status) {
                206 -> {
                    if (cr != null && cr.hasTotal) {
                        ProbeOutcome(ok = true, total = cr.total, rangeSupported = true, status = status)
                    } else if (cl >= 0) {
                        ProbeOutcome(ok = true, total = cl, rangeSupported = false, status = status)
                    } else {
                        ProbeOutcome(error = "镜像响应缺少文件大小信息", status = status)
                    }
                }
                200 -> {
                    if (cl >= 0) ProbeOutcome(ok = true, total = cl, rangeSupported = false, status = status)
                    else ProbeOutcome(error = "镜像未返回 Content-Length，无法下载", status = status)
                }
                416 -> {
                    if (cr != null && cr.hasTotal && cr.total == 0L) {
                        ProbeOutcome(ok = true, total = 0, rangeSupported = true, status = status)
                    } else {
                        ProbeOutcome(error = statusError(status), status = status)
                    }
                }
                else -> ProbeOutcome(error = statusError(status), status = status)
            }
            out
        } catch (e: Exception) {
            ProbeOutcome(error = networkError(e))
        } finally {
            runCatching { conn?.disconnect() }
        }
    }
}

/**
 * Tests all 35 routes (GitHub direct + 34 mirrors) concurrently (max 10 at a
 * time), sampling the first 512 KB of the file through Range requests.
 */
class SpeedTester {
    private val active: MutableSet<HttpURLConnection> = ConcurrentHashMap.newKeySet()
    @Volatile private var canceled = false

    fun cancel() {
        canceled = true
        for (c in active) runCatching { c.disconnect() }
        active.clear()
    }

    suspend fun run(
        canonical: String,
        initialOrder: List<Int>,
        onProgress: (order: List<Int>, results: Array<SpeedResult>, finished: Int) -> Unit
    ): Array<SpeedResult> = withContext(Dispatchers.IO) {
        canceled = false
        val results = Array(Mirrors.ROUTE_COUNT) { SpeedResult(it) }
        val lock = Any()
        val semaphore = Semaphore(10)
        val finished = java.util.concurrent.atomic.AtomicInteger(0)

        fun snapshot(): Array<SpeedResult> = synchronized(lock) { Array(results.size) { results[it] } }

        coroutineScope {
            val jobs = initialOrder.map { idx ->
                async {
                    semaphore.withPermit {
                        if (canceled) {
                            synchronized(lock) {
                                results[idx] = SpeedResult(idx, SpeedState.CANCELED, note = "已取消")
                            }
                        } else {
                            synchronized(lock) {
                                results[idx] = SpeedResult(idx, SpeedState.TESTING, note = "测速中…")
                            }
                            onProgress(initialOrder, snapshot(), finished.get())
                            val r = testOne(idx, canonical)
                            synchronized(lock) { results[idx] = r }
                        }
                        finished.incrementAndGet()
                        onProgress(initialOrder, snapshot(), finished.get())
                    }
                }
            }
            jobs.awaitAll()
        }
        snapshot()
    }

    private suspend fun testOne(routeIndex: Int, canonical: String): SpeedResult {
        val url = Mirrors.buildRouteUrl(routeIndex, canonical)
            ?: return SpeedResult(routeIndex, SpeedState.FAILED, note = "链接无效")
        val range = "bytes=0-${SPEED_SAMPLE - 1}"
        val t0 = System.nanoTime()
        var conn: HttpURLConnection? = null
        try {
            conn = HttpSupport.open(url, range)
            active.add(conn)
            if (canceled) throw CanceledException()
            val status = conn.responseCode
            val tHeaders = System.nanoTime()
            if (status != 200 && status != 206) {
                return SpeedResult(
                    routeIndex, SpeedState.FAILED, httpStatus = status,
                    latencyMs = Format.elapsedMs(t0, tHeaders).toInt(),
                    note = HttpSupport.statusError(status)
                )
            }
            var total = 0L
            val cr = HttpSupport.parseContentRange(conn.getHeaderField("Content-Range"))
            if (cr != null && cr.hasTotal) total = cr.total
            if (total == 0L && status == 200) {
                val cl = conn.contentLengthLong
                if (cl > 0) total = cl
            }

            var got = 0L
            val buf = ByteArray(64 * 1024)
            val input = conn.inputStream
            while (got < SPEED_SAMPLE) {
                coroutineContext.ensureActive()
                if (canceled) throw CanceledException()
                val want = minOf(buf.size.toLong(), SPEED_SAMPLE - got).toInt()
                val n = input.read(buf, 0, want)
                if (n < 0) break
                got += n
            }
            val tEnd = System.nanoTime()
            val latency = Format.elapsedMs(t0, tHeaders).toInt()
            val xferMs = maxOf(Format.elapsedMs(tHeaders, tEnd), 1L)
            if (got == 0L) {
                return if (total > 0) {
                    SpeedResult(routeIndex, SpeedState.FAILED, httpStatus = status, latencyMs = latency, totalBytes = total, note = "未收到文件数据")
                } else {
                    SpeedResult(routeIndex, SpeedState.OK, speedMbps = 0.0, latencyMs = latency, sampleBytes = 0, totalBytes = 0, httpStatus = status, note = "HTTP $status · 空文件")
                }
            }
            val speedMbps = (got.toDouble() * 1000.0 / xferMs.toDouble()) / 1_000_000.0
            return SpeedResult(
                routeIndex = routeIndex,
                state = SpeedState.OK,
                speedMbps = speedMbps,
                latencyMs = latency,
                sampleBytes = got,
                totalBytes = total,
                httpStatus = status,
                note = "HTTP $status · 连接正常"
            )
        } catch (e: CanceledException) {
            return SpeedResult(routeIndex, SpeedState.CANCELED, note = "已取消")
        } catch (e: CancellationException) {
            throw e
        } catch (e: Exception) {
            if (canceled) return SpeedResult(routeIndex, SpeedState.CANCELED, note = "已取消")
            return SpeedResult(
                routeIndex, SpeedState.FAILED,
                latencyMs = Format.elapsedMs(t0, System.nanoTime()).toInt(),
                note = HttpSupport.networkError(e)
            )
        } finally {
            conn?.let {
                active.remove(it)
                runCatching { it.disconnect() }
            }
        }
    }

    companion object {
        const val SPEED_SAMPLE = 512L * 1024L
    }
}
