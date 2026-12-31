package com.ghproxy.downloader.core

import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale
import java.util.concurrent.TimeUnit

/** Formatting helpers shared by UI, history and tests (pure JVM, no Android APIs). */
object Format {
    fun size(bytes: Long): String = when {
        bytes < 0 -> "—"
        bytes < 1024L -> "$bytes B"
        bytes < 1024L * 1024L -> String.format(Locale.US, "%.1f KB", bytes / 1024.0)
        bytes < 1024L * 1024L * 1024L -> String.format(Locale.US, "%.1f MB", bytes / (1024.0 * 1024.0))
        else -> String.format(Locale.US, "%.2f GB", bytes / (1024.0 * 1024.0 * 1024.0))
    }

    /** Decimal units, used for transfer speed values. */
    fun sizeDec(bytes: Double): String = when {
        bytes < 0 -> "—"
        bytes < 1000.0 -> String.format(Locale.US, "%.0f B", bytes)
        bytes < 1_000_000.0 -> String.format(Locale.US, "%.1f KB", bytes / 1000.0)
        bytes < 1_000_000_000.0 -> String.format(Locale.US, "%.1f MB", bytes / 1_000_000.0)
        else -> String.format(Locale.US, "%.2f GB", bytes / 1_000_000_000.0)
    }

    fun speed(mbps: Double): String = when {
        mbps < 0 -> "—"
        mbps >= 100 -> String.format(Locale.US, "%.0f MB/s", mbps)
        else -> String.format(Locale.US, "%.2f MB/s", mbps)
    }

    fun speedShort(mbps: Double): String = String.format(Locale.US, "%.2f", mbps)

    fun duration(totalSeconds: Long): String {
        if (totalSeconds >= 360000L) return "--:--"
        val h = totalSeconds / 3600
        val m = (totalSeconds / 60) % 60
        val s = totalSeconds % 60
        return if (h > 0) String.format(Locale.US, "%d:%02d:%02d", h, m, s)
        else String.format(Locale.US, "%02d:%02d", m, s)
    }

    fun time(unixMs: Long): String {
        if (unixMs <= 0) return "--"
        return SimpleDateFormat("yyyy-MM-dd HH:mm", Locale.US).format(Date(unixMs))
    }

    fun percent(done: Long, total: Long): Int {
        if (total <= 0) return 0
        val p = (done * 100.0 / total).toInt()
        return p.coerceIn(0, 100)
    }

    fun elapsedMs(startNanos: Long, endNanos: Long): Long = TimeUnit.NANOSECONDS.toMillis(endNanos - startNanos)
}
