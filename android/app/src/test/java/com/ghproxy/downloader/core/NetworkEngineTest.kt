package com.ghproxy.downloader.core

import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch
import kotlinx.coroutines.runBlocking
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Assume.assumeTrue
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder
import java.io.File
import java.security.MessageDigest

/**
 * Optional real-network tests for the shared engine (also compiled on Android).
 * Run with:  gradle testDebugUnitTest -Dnet.tests=true
 */
class NetworkEngineTest {
    @get:Rule
    val tmp = TemporaryFolder()

    private val url = "https://github.com/jqlang/jq/releases/download/jq-1.7.1/jq-linux-amd64"
    private val expectedSize = 2_319_424L
    private val expectedSha = "5942c9b0934e510ee61eb3e30273f1b3fe2590df93933a93d7c58b81d19c8ff5"

    private fun sha256(file: File): String {
        val md = MessageDigest.getInstance("SHA-256")
        file.inputStream().use { ins ->
            val buf = ByteArray(1 shl 16)
            while (true) {
                val n = ins.read(buf)
                if (n < 0) break
                md.update(buf, 0, n)
            }
        }
        return md.digest().joinToString("") { "%02x".format(it) }
    }

    @Test
    fun speedTestIncludesDirectAnd34Mirrors() = runBlocking {
        assumeTrue("network tests disabled", java.lang.Boolean.getBoolean("net.tests"))
        val parsed = LinkParser.parse(url)
        assertTrue(parsed.ok)
        val order = listOf(Mirrors.ROUTE_DIRECT) + (0 until Mirrors.MIRROR_COUNT).toList()
        assertEquals(35, order.size)
        val results = SpeedTester().run(parsed.canonical, order) { _, _, _ -> }
        assertEquals(35, results.size)
        val ok = results.filter { it.state == SpeedState.OK }.sortedByDescending { it.speedMbps }
        val detail = results.joinToString("\n") {
            "%2d %-28s %-8s %7.2f MB/s %5d ms %s".format(
                it.routeIndex + 1, Mirrors.routeName(it.routeIndex), it.state, it.speedMbps, it.latencyMs, it.note
            )
        }
        println("working routes: ${ok.size} / 35\n$detail")
        assertTrue("expected at least one working route", ok.isNotEmpty())
        val best = ok.first()
        assertTrue(best.speedMbps > 0.0)
        assertTrue(best.totalBytes == expectedSize)
    }

    @Test
    fun downloadCancelsAndResumesThroughFastestRoute() = runBlocking {
        assumeTrue("network tests disabled", java.lang.Boolean.getBoolean("net.tests"))
        val parsed = LinkParser.parse(url)
        assertTrue(parsed.ok)
        val order = listOf(Mirrors.ROUTE_DIRECT) + (0 until Mirrors.MIRROR_COUNT).toList()
        val results = SpeedTester().run(parsed.canonical, order) { _, _, _ -> }
        val ok = results.filter { it.state == SpeedState.OK }.sortedByDescending { it.speedMbps }
        assertTrue(ok.isNotEmpty())
        val route = ok.first().routeIndex
        println("using route ${Mirrors.routeName(route)} (${ok.first().speedMbps} MB/s)")

        val dir = tmp.newFolder("download")
        val finalFile = File(dir, "jq-linux-amd64")

        // First attempt: cancel mid-transfer if it is not already finished.
        val task1 = DownloadTask(1, parsed.canonical, route, finalFile.path, 8)
        var outcome1: DownloadOutcome? = null
        val job = launch(Dispatchers.IO) { outcome1 = task1.execute() }
        // Wait until bytes are actually being written (cancel during probing has nothing to keep yet).
        val deadline = System.currentTimeMillis() + 30_000
        while (job.isActive && task1.done == 0L && System.currentTimeMillis() < deadline) delay(10)
        task1.cancel()
        job.join()
        val o1 = outcome1!!
        println("first attempt: status=${o1.status} done=${o1.done}/${o1.total}")
        if (o1.status == DownloadStatus.CANCELED) {
            val part = File(task1.partPath)
            val meta = File(task1.metaPath)
            assertTrue("part file kept", part.exists())
            assertTrue("meta file kept", meta.exists())
            assertTrue("cancel kept progress or produced resumable segment state", part.length() == expectedSize)
            val loaded = DownloadTask.parseMeta(meta.readText(), parsed.canonical, expectedSize)
            assertTrue("meta must be resumable after cancel", loaded != null && loaded.isNotEmpty())
            println("resumable segments: ${loaded!!.joinToString { "${it.start}-${it.end}:${it.done}" }}")
        } else {
            assertEquals(DownloadStatus.OK, o1.status)
        }

        // Second attempt: must resume from the partial data and finish with a verified file.
        val task2 = DownloadTask(2, parsed.canonical, route, finalFile.path, 8)
        val o2 = task2.execute()
        println("second attempt: status=${o2.status} done=${o2.done}/${o2.total} error=${o2.error}")
        assertEquals(DownloadStatus.OK, o2.status)
        assertTrue(finalFile.exists())
        assertEquals(expectedSize, finalFile.length())
        assertEquals(expectedSha, sha256(finalFile))
        assertTrue(!File(task2.partPath).exists())
        assertTrue(!File(task2.metaPath).exists())
    }
}
