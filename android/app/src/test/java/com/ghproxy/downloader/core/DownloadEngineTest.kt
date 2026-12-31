package com.ghproxy.downloader.core

import org.junit.Assert.assertEquals
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder
import java.io.File

class DownloadEngineTest {
    @get:Rule
    val tmp = TemporaryFolder()

    @Test
    fun planSegmentsCoversWholeFile() {
        val total = 2_319_424L
        val segs = DownloadTask.planSegments(total, true, 8)
        assertEquals(8, segs.size)
        assertEquals(0L, segs.first().start)
        assertEquals(total - 1, segs.last().end)
        for (i in segs.indices) {
            assertTrue(segs[i].length >= DownloadTask.MIN_SEG_BYTES)
            assertTrue(segs[i].length > 0)
            if (i > 0) assertEquals(segs[i - 1].end + 1, segs[i].start)
        }
        assertEquals(total, segs.sumOf { it.length })
    }

    @Test
    fun planSegmentsRespectsMinimumSizeAndKeepsRemainder() {
        val small = DownloadTask.planSegments(1000, true, 8)
        assertEquals(1, small.size)
        assertEquals(0L, small[0].start)
        assertEquals(999L, small[0].end)

        val odd = DownloadTask.planSegments(1_000_003, true, 3)
        assertEquals(3, odd.size)
        assertEquals(1_000_003L, odd.sumOf { it.length })
        // Remainder 1 goes to the first segment.
        assertEquals(odd[0].length - 1, odd[1].length)
    }

    @Test
    fun planSegmentsWithoutRangeIsSingleStream() {
        val segs = DownloadTask.planSegments(5000, false, 8)
        assertEquals(1, segs.size)
        assertEquals(0L, segs[0].start)
        assertEquals(4999L, segs[0].end)
    }

    @Test
    fun planSegmentsCapsAt32() {
        val segs = DownloadTask.planSegments(100L * 1024 * 1024, true, 64)
        assertEquals(32, segs.size)
    }

    private fun metaText(url: String, total: Long, range: Boolean, segs: List<Segment>): String = buildString {
        append("GHASPART1\n")
        append("url=").append(url).append('\n')
        append("size=").append(total).append('\n')
        append("range=").append(if (range) 1 else 0).append('\n')
        append("segments=").append(segs.size).append('\n')
        for (s in segs) append(s.start).append(' ').append(s.end).append(' ').append(s.done).append('\n')
    }

    @Test
    fun parseMetaRoundTrip() {
        val url = "https://github.com/a/b/releases/download/v1/x.zip"
        val total = 1000L
        val segs = listOf(Segment(0, 499, 200), Segment(500, 999, 500))
        val parsed = DownloadTask.parseMeta(metaText(url, total, true, segs), url, total)
        assertNotNull(parsed)
        assertEquals(2, parsed!!.size)
        assertEquals(200L, parsed[0].done)
        assertEquals(500L, parsed[1].done)
        assertEquals(500L, parsed[1].start)
        assertEquals(999L, parsed[1].end)
    }

    @Test
    fun parseMetaRejectsStaleOrCorruptData() {
        val url = "https://github.com/a/b/releases/download/v1/x.zip"
        val segs = listOf(Segment(0, 499, 10), Segment(500, 999, 0))
        val text = metaText(url, 1000, true, segs)
        assertNull(DownloadTask.parseMeta(text, "https://github.com/other/x.zip", 1000))
        assertNull(DownloadTask.parseMeta(text, url, 2000))
        assertNull(DownloadTask.parseMeta(text.replace("GHASPART1", "GHASPART2"), url, 1000))
        assertNull(DownloadTask.parseMeta(text.replace("500 999 0", "501 999 0"), url, 1000))
        assertNull(DownloadTask.parseMeta(text.replace("segments=2", "segments=3"), url, 1000))
        // done values larger than the segment are clamped.
        val clamped = DownloadTask.parseMeta(text.replace("0 499 10", "0 499 999"), url, 1000)
        assertNotNull(clamped)
        assertEquals(500L, clamped!![0].done)
    }

    @Test
    fun chooseFinalPathAvoidsNameCollisions() {
        val dir = tmp.newFolder("download")
        val url = "https://github.com/a/b/releases/download/v1/x.zip"
        val first = DownloadTask.chooseFinalPath(dir, "x.zip", url)
        assertEquals("x.zip", first.name)

        File(dir, "x.zip").writeText("existing")
        val second = DownloadTask.chooseFinalPath(dir, "x.zip", url)
        assertEquals("x (1).zip", second.name)

        File(dir, "x (1).zip").writeText("existing")
        val third = DownloadTask.chooseFinalPath(dir, "x.zip", url)
        assertEquals("x (2).zip", third.name)
    }

    @Test
    fun chooseFinalPathReusesMatchingOrphanPartial() {
        val dir = tmp.newFolder("download2")
        val url = "https://github.com/a/b/releases/download/v1/x.zip"
        File(dir, "x.zip.ghdl.part").writeText("partial")
        File(dir, "x.zip.ghdl.meta").writeText("GHASPART1\nurl=$url\nsize=10\nrange=1\nsegments=1\n0 9 5\n")
        val reused = DownloadTask.chooseFinalPath(dir, "x.zip", url)
        assertEquals("x.zip", reused.name)

        // Same partial but for a different URL must not be reused.
        val other = DownloadTask.chooseFinalPath(dir, "x.zip", "https://github.com/a/b/releases/download/v1/y.zip")
        assertEquals("x (1).zip", other.name)
    }
}
