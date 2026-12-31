package com.ghproxy.downloader.data

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder

class HistoryStoreTest {
    @get:Rule
    val tmp = TemporaryFolder()

    @Test
    fun roundTripWithSpecialCharacters() {
        val file = tmp.newFile("history.tsv")
        val store = HistoryStore(file)
        val items = listOf(
            HistoryItem(
                id = 1,
                url = "https://github.com/a/b/releases/download/v1/%E4%B8%AD%E6%96%87.zip",
                filename = "中文 工具.zip",
                path = "C:\\tmp\\dir with space\\中文 工具.zip",
                routeName = "gh.monlor.com",
                size = 12345,
                downloaded = 12345,
                status = HistStatus.COMPLETED,
                timeMs = 1_700_000_000_000,
                threads = 8,
                error = ""
            ),
            HistoryItem(
                id = 2,
                url = "https://github.com/a/b/releases/download/v1/tool\twith\ttab.bin",
                filename = "tool.bin",
                path = "/data/user/0/x/files/download/tool.bin",
                routeName = "GitHub 直连",
                size = 500,
                downloaded = 100,
                status = HistStatus.CANCELED,
                timeMs = 1_700_000_100_000,
                threads = 4,
                error = "已取消，点击“重试下载”继续\n第二行"
            )
        )
        store.save(items)
        val loaded = store.load()
        assertEquals(2, loaded.size)
        assertEquals(items[0], loaded[0])
        assertEquals(items[1], loaded[1])
        assertEquals(20, loaded[1].percent)
        assertTrue(file.readText().startsWith(HistoryStore.HEADER))
    }

    @Test
    fun downloadingBecomesInterruptedOnLoadAndCanBeSaved() {
        val file = tmp.newFile("h.tsv")
        val store = HistoryStore(file)
        val item = HistoryItem(
            id = 7, url = "https://github.com/a/b/releases/download/v1/x.bin", filename = "x.bin",
            path = "/tmp/x.bin", status = HistStatus.DOWNLOADING, size = 1000, downloaded = 400
        )
        store.save(listOf(item))
        val loaded = store.load()
        assertEquals(1, loaded.size)
        assertEquals(HistStatus.INTERRUPTED, loaded[0].status)
        store.save(loaded)
        assertTrue(file.readText().contains("\t4\t"))
    }

    @Test
    fun missingOrCorruptFileYieldsEmptyList() {
        val missing = HistoryStore(tmp.newFile("none.tsv").also { it.delete() })
        assertTrue(missing.load().isEmpty())
        val corrupt = tmp.newFile("bad.tsv")
        corrupt.writeText("not a header\n1\t2\t3")
        assertTrue(HistoryStore(corrupt).load().isEmpty())
    }

    @Test
    fun escapeUnescape() {
        val s = "a\tb\nc\\d\r中文"
        val e = HistoryStore.escape(s)
        assertFalse(e.contains('\t'))
        assertFalse(e.contains('\n'))
        assertEquals(s, HistoryStore.unescape(e))
    }
}
