package com.ghproxy.downloader.core

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class LinkParserTest {

    private fun ok(input: String, canonical: String, filename: String) {
        val p = LinkParser.parse(input)
        assertEquals("status for $input", ParseStatus.OK, p.status)
        assertEquals("canonical for $input", canonical, p.canonical)
        assertEquals("filename for $input", filename, p.filename)
    }

    @Test
    fun releaseAsset() {
        ok(
            "https://github.com/cli/cli/releases/download/v2.63.2/gh_2.63.2_windows_amd64.zip",
            "https://github.com/cli/cli/releases/download/v2.63.2/gh_2.63.2_windows_amd64.zip",
            "gh_2.63.2_windows_amd64.zip"
        )
    }

    @Test
    fun repoRoot() {
        ok("https://github.com/cli/cli", "https://github.com/cli/cli/archive/HEAD.zip", "cli-HEAD.zip")
    }

    @Test
    fun repoGitSuffix() {
        ok("https://github.com/cli/cli.git", "https://github.com/cli/cli/archive/HEAD.zip", "cli-HEAD.zip")
    }

    @Test
    fun shorthandOwnerRepo() {
        ok("cli/cli", "https://github.com/cli/cli/archive/HEAD.zip", "cli-HEAD.zip")
    }

    @Test
    fun blobBecomesRaw() {
        ok(
            "https://github.com/cli/cli/blob/trunk/README.md",
            "https://github.com/cli/cli/raw/trunk/README.md",
            "README.md"
        )
    }

    @Test
    fun rawGithubusercontent() {
        ok(
            "https://raw.githubusercontent.com/cli/cli/trunk/README.md",
            "https://raw.githubusercontent.com/cli/cli/trunk/README.md",
            "README.md"
        )
    }

    @Test
    fun releaseTagBecomesArchive() {
        ok(
            "https://github.com/cli/cli/releases/tag/v2.63.2",
            "https://github.com/cli/cli/archive/refs/tags/v2.63.2.zip",
            "cli-v2.63.2.zip"
        )
    }

    @Test
    fun archiveRefs() {
        ok(
            "https://github.com/cli/cli/archive/refs/heads/trunk.zip",
            "https://github.com/cli/cli/archive/refs/heads/trunk.zip",
            "cli-trunk.zip"
        )
    }

    @Test
    fun treeBranch() {
        ok(
            "https://github.com/cli/cli/tree/trunk",
            "https://github.com/cli/cli/archive/refs/heads/trunk.zip",
            "cli-trunk.zip"
        )
    }

    @Test
    fun mirrorPrefixStripped() {
        ok(
            "https://gh-proxy.com/https://github.com/cli/cli/releases/download/v2.63.2/gh_2.63.2_windows_amd64.zip",
            "https://github.com/cli/cli/releases/download/v2.63.2/gh_2.63.2_windows_amd64.zip",
            "gh_2.63.2_windows_amd64.zip"
        )
    }

    @Test
    fun shturlSubPathPrefixStripped() {
        ok(
            "https://shturl.cc/6/https://github.com/cli/cli/releases/download/v2.63.2/gh_2.63.2_windows_amd64.zip",
            "https://github.com/cli/cli/releases/download/v2.63.2/gh_2.63.2_windows_amd64.zip",
            "gh_2.63.2_windows_amd64.zip"
        )
    }

    @Test
    fun nestedMirrorPrefixesStripped() {
        ok(
            "https://gh.monlor.com/https://gh-proxy.com/https://github.com/cli/cli/releases/download/v2.63.2/gh_2.63.2_windows_amd64.zip",
            "https://github.com/cli/cli/releases/download/v2.63.2/gh_2.63.2_windows_amd64.zip",
            "gh_2.63.2_windows_amd64.zip"
        )
    }

    @Test
    fun schemeLessHost() {
        ok(
            "github.com/cli/cli/releases/download/v2.63.2/gh_2.63.2_windows_amd64.zip",
            "https://github.com/cli/cli/releases/download/v2.63.2/gh_2.63.2_windows_amd64.zip",
            "gh_2.63.2_windows_amd64.zip"
        )
    }

    @Test
    fun encodedFilename() {
        ok(
            "https://github.com/owner/repo/releases/download/v1/My%20Tool%20%E4%B8%AD%E6%96%87.zip",
            "https://github.com/owner/repo/releases/download/v1/My%20Tool%20%E4%B8%AD%E6%96%87.zip",
            "My Tool 中文.zip"
        )
    }

    @Test
    fun trailingCommaTrimmed() {
        ok(
            "https://github.com/cli/cli/releases/download/v2.63.2/gh_2.63.2_windows_amd64.zip,",
            "https://github.com/cli/cli/releases/download/v2.63.2/gh_2.63.2_windows_amd64.zip",
            "gh_2.63.2_windows_amd64.zip"
        )
    }

    @Test
    fun rejectsNonGithubHost() {
        val p = LinkParser.parse("https://example.com/a/b.zip")
        assertEquals(ParseStatus.INVALID, p.status)
        assertFalse(p.ok)
    }

    @Test
    fun rejectsIncompleteRelease() {
        val p = LinkParser.parse("https://github.com/cli/cli/releases/download/v2.63.2")
        assertEquals(ParseStatus.INVALID, p.status)
        assertTrue(p.message.contains("缺少文件名"))
    }

    @Test
    fun emptyInput() {
        val p = LinkParser.parse("   ")
        assertEquals(ParseStatus.EMPTY, p.status)
    }

    @Test
    fun gistRaw() {
        ok(
            "https://gist.github.com/user/abc123/raw/hello.txt",
            "https://gist.github.com/user/abc123/raw/hello.txt",
            "hello.txt"
        )
    }

    @Test
    fun gistPageBecomesArchive() {
        ok(
            "https://gist.github.com/user/abc123",
            "https://gist.github.com/user/abc123/archive/HEAD.zip",
            "gist-abc123-HEAD.zip"
        )
    }

    @Test
    fun codeloadPassthrough() {
        ok(
            "https://codeload.github.com/cli/cli/zip/refs/heads/trunk",
            "https://codeload.github.com/cli/cli/zip/refs/heads/trunk",
            "trunk"
        )
    }

    @Test
    fun quotedInputAndAngleBrackets() {
        ok(
            "\"https://github.com/cli/cli\"",
            "https://github.com/cli/cli/archive/HEAD.zip",
            "cli-HEAD.zip"
        )
        ok(
            "<cli/cli>",
            "https://github.com/cli/cli/archive/HEAD.zip",
            "cli-HEAD.zip"
        )
    }

    @Test
    fun sanitizeFilename() {
        assertEquals("a_b_c.bin", LinkParser.sanitizeFilename("a:b|c.bin"))
        assertEquals("download.bin", LinkParser.sanitizeFilename("..."))
        assertEquals("_CON.txt", LinkParser.sanitizeFilename("CON.txt"))
        assertEquals("trailing", LinkParser.sanitizeFilename("trailing... "))
    }

    @Test
    fun routesIncludeDirectAnd34Mirrors() {
        assertEquals(34, Mirrors.MIRROR_COUNT)
        assertEquals(35, Mirrors.ROUTE_COUNT)
        assertEquals(34, Mirrors.list.size)
        assertEquals("shturl.cc/", Mirrors.routeName(0))
        assertEquals("gh.xx9527.cn", Mirrors.routeName(33))
        assertEquals("GitHub 直连", Mirrors.routeName(Mirrors.ROUTE_DIRECT))
        val canonical = "https://github.com/a/b/releases/download/v1/x.zip"
        assertEquals(canonical, Mirrors.buildRouteUrl(Mirrors.ROUTE_DIRECT, canonical))
        assertEquals("https://hub.gitmirror.com/$canonical", Mirrors.buildRouteUrl(5, canonical))
        val expectedNames = listOf(
            "shturl.cc/", "ghproxy.com", "shturl.cc/6", "mirror.ghproxy.com", "gh-proxy.com",
            "hub.gitmirror.com", "github.moeyy.xyz", "github.abskoop.workers.dev", "gh.h233.eu.org",
            "ghproxy.1888866.xyz", "shturl.cc/i", "github.boki.moe", "shturl.cc/Jf", "gh.jasonzeng.dev",
            "gh.monlor.com", "fastgit.cc", "shturl.cc/I6E96o", "firewall.lxstd.org", "github.ednovas.xyz",
            "ghfile.geekertao.top", "gh.chjina.com", "ghpxy.hwinzniej.top", "cdn.crashmc.com",
            "shturl.cc/w6", "gitproxy.mrhjx.cn", "ghproxy.cxkpro.top", "shturl.cc/2",
            "github.limoruirui.com", "gh.llkk.cc", "down.npee.cn", "gh.nxnow.top", "gh.zwy.one",
            "ghproxy.monkeyray.net", "gh.xx9527.cn"
        )
        assertEquals(expectedNames, Mirrors.list.map { it.name })
        assertEquals(34, Mirrors.list.map { it.prefix }.toSet().size)
    }
}
