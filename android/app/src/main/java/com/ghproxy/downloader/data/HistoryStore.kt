package com.ghproxy.downloader.data

import java.io.File

enum class HistStatus(val label: String) {
    DOWNLOADING("下载中"),
    COMPLETED("已完成"),
    FAILED("失败"),
    CANCELED("已取消"),
    INTERRUPTED("已中断")
}

data class HistoryItem(
    val id: Int,
    val url: String,
    val filename: String,
    val path: String,
    val routeName: String = "",
    val size: Long = 0,
    val downloaded: Long = 0,
    val status: HistStatus = HistStatus.DOWNLOADING,
    val timeMs: Long = 0,
    val threads: Int = 8,
    val error: String = ""
) {
    val percent: Int
        get() = when {
            status == HistStatus.COMPLETED -> 100
            size > 0 -> ((downloaded * 100.0) / size).toInt().coerceIn(0, 100)
            else -> 0
        }
}

/**
 * Tab-separated history file (UTF-8), same layout as the Windows edition:
 *   GHASPART-HISTORY-1
 *   id \t url \t filename \t path \t route \t size \t downloaded \t status \t timeMs \t threads \t error
 */
class HistoryStore(private val file: File) {

    fun load(): List<HistoryItem> {
        if (!file.exists()) return emptyList()
        val text = try {
            file.readText(Charsets.UTF_8)
        } catch (e: Exception) {
            return emptyList()
        }
        val lines = text.split('\n').map { it.trimEnd('\r') }
        if (lines.isEmpty() || lines[0] != HEADER) return emptyList()
        val out = ArrayList<HistoryItem>()
        for (i in 1 until lines.size) {
            val line = lines[i]
            if (line.isBlank()) continue
            val f = line.split('\t')
            if (f.size < 11) continue
            val id = f[0].toIntOrNull() ?: continue
            val size = f[5].toLongOrNull() ?: 0L
            val downloaded = f[6].toLongOrNull() ?: 0L
            val st = f[7].toIntOrNull() ?: HistStatus.FAILED.ordinal
            var status = HistStatus.entries.getOrElse(st) { HistStatus.FAILED }
            if (status == HistStatus.DOWNLOADING) status = HistStatus.INTERRUPTED
            out.add(
                HistoryItem(
                    id = id,
                    url = unescape(f[1]),
                    filename = unescape(f[2]),
                    path = unescape(f[3]),
                    routeName = unescape(f[4]),
                    size = size,
                    downloaded = downloaded.coerceIn(0L, if (size > 0) size else downloaded),
                    status = status,
                    timeMs = f[8].toLongOrNull() ?: 0L,
                    threads = f[9].toIntOrNull() ?: 8,
                    error = unescape(f[10])
                )
            )
        }
        return out
    }

    @Synchronized
    fun save(items: List<HistoryItem>) {
        val sb = StringBuilder()
        sb.append(HEADER).append('\n')
        for (it in items) {
            sb.append(it.id).append('\t')
                .append(escape(it.url)).append('\t')
                .append(escape(it.filename)).append('\t')
                .append(escape(it.path)).append('\t')
                .append(escape(it.routeName)).append('\t')
                .append(it.size).append('\t')
                .append(it.downloaded).append('\t')
                .append(it.status.ordinal).append('\t')
                .append(it.timeMs).append('\t')
                .append(it.threads).append('\t')
                .append(escape(it.error)).append('\n')
        }
        try {
            file.parentFile?.mkdirs()
            val tmp = File(file.path + ".tmp")
            tmp.writeText(sb.toString(), Charsets.UTF_8)
            if (!tmp.renameTo(file)) {
                file.writeText(sb.toString(), Charsets.UTF_8)
                tmp.delete()
            }
        } catch (_: Exception) {
            // History persistence is best-effort.
        }
    }

    companion object {
        const val HEADER = "GHASPART-HISTORY-1"

        internal fun escape(s: String): String {
            val sb = StringBuilder(s.length + 8)
            for (c in s) {
                when (c) {
                    '\\' -> sb.append("\\\\")
                    '\t' -> sb.append("\\t")
                    '\n' -> sb.append("\\n")
                    '\r' -> sb.append("\\r")
                    else -> sb.append(c)
                }
            }
            return sb.toString()
        }

        internal fun unescape(s: String): String {
            if (!s.contains('\\')) return s
            val sb = StringBuilder(s.length)
            var i = 0
            while (i < s.length) {
                val c = s[i]
                if (c == '\\' && i + 1 < s.length) {
                    when (s[i + 1]) {
                        't' -> sb.append('\t')
                        'n' -> sb.append('\n')
                        'r' -> sb.append('\r')
                        '\\' -> sb.append('\\')
                        else -> sb.append(s[i + 1])
                    }
                    i += 2
                } else {
                    sb.append(c)
                    i++
                }
            }
            return sb.toString()
        }
    }
}
