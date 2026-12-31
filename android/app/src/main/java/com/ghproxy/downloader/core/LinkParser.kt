package com.ghproxy.downloader.core

import java.io.ByteArrayOutputStream

enum class ParseStatus { EMPTY, OK, INVALID }

enum class GhFileType(val label: String) {
    RELEASE("Release 文件"),
    ARCHIVE("源码压缩包"),
    RAW("原始文件"),
    GIST("Gist")
}

data class ParsedLink(
    val status: ParseStatus = ParseStatus.EMPTY,
    val input: String = "",
    val canonical: String = "",
    val filename: String = "",
    val repo: String = "",
    val type: GhFileType = GhFileType.RELEASE,
    val message: String = ""
) {
    val ok: Boolean get() = status == ParseStatus.OK
}

/**
 * Turns any GitHub-flavoured link (possibly wrapped in a mirror prefix or written
 * as owner/repo shorthand) into a canonical GitHub download URL + local filename.
 * Port of windows/src/core.c so both editions accept the exact same inputs.
 */
object LinkParser {
    private const val HEX = "0123456789ABCDEF"

    private val RESERVED_OWNERS = setOf(
        "settings", "marketplace", "notifications", "login", "join", "orgs",
        "sponsors", "features", "topics", "collections", "trending", "explore",
        "about", "pricing", "security", "enterprise", "customers", "solutions",
        "resources", "team", "readme", "search", "new", "organizations", "apps",
        "codespaces", "issues", "pulls", "discussions", "stars", "watching",
        "account", "site", "contact", "git-guides"
    )

    private val RESERVED_DEVICE_NAMES = setOf(
        "CON", "PRN", "AUX", "NUL",
        "COM1", "COM2", "COM3", "COM4", "COM5", "COM6", "COM7", "COM8", "COM9",
        "LPT1", "LPT2", "LPT3", "LPT4", "LPT5", "LPT6", "LPT7", "LPT8", "LPT9"
    )

    private val SCHEME_LESS_HOSTS = listOf(
        "github.com/", "www.github.com/", "raw.githubusercontent.com/",
        "gist.github.com/", "codeload.github.com/"
    )

    private fun isHex(c: Char): Boolean = c in '0'..'9' || c in 'a'..'f' || c in 'A'..'F'

    private fun hexVal(c: Char): Int = when (c) {
        in '0'..'9' -> c - '0'
        in 'a'..'f' -> c - 'a' + 10
        else -> c - 'A' + 10
    }

    /** Percent-encode a path fragment; existing %XX escapes and URL punctuation are kept. */
    internal fun encodePath(src: String): String {
        val sb = StringBuilder()
        var i = 0
        while (i < src.length) {
            val c = src[i]
            if (c == '%' && i + 2 < src.length && isHex(src[i + 1]) && isHex(src[i + 2])) {
                sb.append(src, i, i + 3)
                i += 3
                continue
            }
            if (c.code < 128 && (c.isLetterOrDigit() || c in "/-._~!\$&'()*+,;=:@?")) {
                sb.append(c)
                i++
                continue
            }
            val cp = src.codePointAt(i)
            val chunk = String(Character.toChars(cp))
            for (b in chunk.toByteArray(Charsets.UTF_8)) {
                val v = b.toInt() and 0xFF
                sb.append('%').append(HEX[v ushr 4]).append(HEX[v and 0xF])
            }
            i += Character.charCount(cp)
        }
        return sb.toString()
    }

    /** Decode UTF-8 percent escapes of a single path segment into a filename. */
    internal fun percentDecode(src: String): String {
        val out = ByteArrayOutputStream()
        var i = 0
        while (i < src.length) {
            val c = src[i]
            if (c == '%' && i + 2 < src.length && isHex(src[i + 1]) && isHex(src[i + 2])) {
                out.write((hexVal(src[i + 1]) shl 4) or hexVal(src[i + 2]))
                i += 3
            } else if (c.code < 128) {
                out.write(c.code)
                i++
            } else {
                val cp = src.codePointAt(i)
                out.write(String(Character.toChars(cp)).toByteArray(Charsets.UTF_8))
                i += Character.charCount(cp)
            }
        }
        return String(out.toByteArray(), Charsets.UTF_8)
    }

    private fun isOwnerChar(c: Char): Boolean = c.isLetterOrDigit() || c == '-' || c == '_' || c == '.'

    private fun validOwnerRepo(s: String): Boolean {
        if (s.isEmpty()) return false
        if (s.any { !isOwnerChar(it) }) return false
        if (s.first() == '.' || s.first() == '-') return false
        if (s.last() == '.') return false
        return true
    }

    private fun validRepoName(s: String): Boolean {
        if (s.isEmpty()) return false
        if (s.any { !isOwnerChar(it) }) return false
        if (s.startsWith("..")) return false
        return true
    }

    private fun isReservedOwner(s: String): Boolean = RESERVED_OWNERS.any { it.equals(s, ignoreCase = true) }

    private fun isValidHost(host: String): Boolean {
        val h = host.lowercase()
        return h == "github.com" || h == "www.github.com" ||
            h == "raw.githubusercontent.com" || h == "gist.github.com" ||
            h == "codeload.github.com"
    }

    private fun splitHostPath(afterScheme: String): Pair<String, String>? {
        val slash = afterScheme.indexOf('/')
        val hash = afterScheme.indexOf('#')
        var hostEnd = if (slash >= 0) slash else afterScheme.length
        if (hash in 0 until hostEnd) hostEnd = hash
        var host = afterScheme.substring(0, hostEnd).lowercase()
        if (host.isEmpty()) return null
        val colon = host.indexOf(':')
        if (colon >= 0) host = host.substring(0, colon)
        if (host.isEmpty()) return null
        if (slash < 0) return host to "/"
        val pathEnd = if (hash >= 0) hash else afterScheme.length
        return host to afterScheme.substring(slash, pathEnd)
    }

    private fun splitSegments(path: String): List<String> {
        val segs = ArrayList<String>()
        var i = 0
        val n = path.length
        while (i < n && segs.size < 64) {
            while (i < n && path[i] == '/') i++
            if (i >= n) break
            val start = i
            while (i < n && path[i] != '/') i++
            segs.add(path.substring(start, i))
        }
        return segs
    }

    private fun buildGithubUrl(segs: List<String>): String {
        val sb = StringBuilder("https://github.com")
        for (s in segs) sb.append('/').append(encodePath(s))
        return sb.toString()
    }

    private fun fail(msg: String): ParsedLink =
        ParsedLink(status = ParseStatus.INVALID, message = msg)

    private fun ok(canonical: String, filename: String, repo: String, type: GhFileType): ParsedLink {
        val safe = sanitizeFilename(filename)
        val msg = if (repo.isNotEmpty()) "$safe  ·  ${type.label}  ·  $repo" else "$safe  ·  ${type.label}"
        return ParsedLink(
            status = ParseStatus.OK,
            canonical = canonical,
            filename = safe,
            repo = repo,
            type = type,
            message = msg
        )
    }

    private fun archiveHead(owner: String, repo: String, repoFull: String): ParsedLink {
        val url = buildGithubUrl(listOf(owner, repo, "archive", "HEAD.zip"))
        return ok(url, "$repo-HEAD.zip", repoFull, GhFileType.ARCHIVE)
    }

    private fun canonicalNameFromArchive(repo: String, ref: String): String {
        val decoded = percentDecode(ref)
        return if (decoded.startsWith("$repo-")) decoded else "$repo-$decoded"
    }

    private fun parseGithubDotCom(rawPath: String): ParsedLink {
        val segs = splitSegments(rawPath).toMutableList()
        val n = segs.size
        if (n < 2) return fail("链接不完整：需要 owner/repo，例如 github.com/cli/cli")
        val owner = segs[0]
        var repo = segs[1]
        if (isReservedOwner(owner) || !validOwnerRepo(owner) || !validRepoName(repo)) {
            return fail("无法识别仓库名，请输入 github.com/owner/repo 形式的链接")
        }
        if (repo.length > 4 && repo.endsWith(".git", ignoreCase = true) && n == 2) {
            repo = repo.dropLast(4)
        }
        val repoFull = "$owner/$repo"

        // Plain repo or repo.git -> default-branch source archive.
        if (n == 2) return archiveHead(owner, repo, repoFull)

        when {
            segs[2].equals("releases", ignoreCase = true) -> {
                if (n >= 6 && segs[3].equals("download", ignoreCase = true)) {
                    val url = buildGithubUrl(segs)
                    val fname = percentDecode(segs[n - 1])
                    return ok(url, fname, repoFull, GhFileType.RELEASE)
                }
                if (n >= 4 && segs[3].equals("tag", ignoreCase = true)) {
                    val sb = StringBuilder("https://github.com")
                    sb.append('/').append(encodePath(owner))
                    sb.append('/').append(encodePath(repo))
                    sb.append("/archive/refs/tags/")
                    for (i in 4 until n) {
                        if (i > 4) sb.append('/')
                        sb.append(encodePath(segs[i]))
                    }
                    sb.append(".zip")
                    val refLabel = percentDecode(segs[n - 1])
                    return ok(sb.toString(), "$repo-$refLabel.zip", repoFull, GhFileType.ARCHIVE)
                }
                if (n == 4 && segs[3].equals("latest", ignoreCase = true)) {
                    return archiveHead(owner, repo, repoFull)
                }
                if ((n == 4 || n == 5) && segs[3].equals("download", ignoreCase = true)) {
                    return fail("Release 链接缺少文件名，请复制具体资源（.exe/.zip 等）的下载地址")
                }
                // Other release sub-pages: fall back to the source archive.
                return archiveHead(owner, repo, repoFull)
            }

            segs[2].equals("archive", ignoreCase = true) -> {
                if (n == 3) return archiveHead(owner, repo, repoFull)
                val url = buildGithubUrl(segs)
                val fname = canonicalNameFromArchive(repo, segs[n - 1])
                return ok(url, fname, repoFull, GhFileType.ARCHIVE)
            }

            segs[2].equals("blob", ignoreCase = true) || segs[2].equals("raw", ignoreCase = true) -> {
                if (n < 5) return fail("文件链接不完整：需要 owner/repo/blob/分支/文件路径")
                // /blob/ pages are HTML; download the raw file instead.
                segs[2] = "raw"
                val url = buildGithubUrl(segs)
                val fname = percentDecode(segs[n - 1])
                return ok(url, fname, repoFull, GhFileType.RAW)
            }

            segs[2].equals("tree", ignoreCase = true) -> {
                if (n < 4) return archiveHead(owner, repo, repoFull)
                val url = buildGithubUrl(listOf(owner, repo, "archive", "refs", "heads", segs[3])) + ".zip"
                val refLabel = percentDecode(segs[3])
                return ok(url, "$repo-$refLabel.zip", repoFull, GhFileType.ARCHIVE)
            }

            else -> return archiveHead(owner, repo, repoFull)
        }
    }

    private fun parseRawHost(host: String, rawPath: String): ParsedLink {
        val segs = splitSegments(rawPath)
        val n = segs.size
        if (n < 4 || !validOwnerRepo(segs[0]) || !validRepoName(segs[1])) {
            return fail("raw 链接不完整：需要 owner/repo/分支/文件路径")
        }
        val sb = StringBuilder("https://").append(host)
        for (s in segs) sb.append('/').append(encodePath(s))
        val fname = percentDecode(segs[n - 1])
        return ok(sb.toString(), fname, "${segs[0]}/${segs[1]}", GhFileType.RAW)
    }

    private fun parseGist(rawPath: String): ParsedLink {
        val segs = splitSegments(rawPath)
        val n = segs.size
        if (n < 2) return fail("Gist 链接不完整")
        val sb = StringBuilder("https://gist.github.com")
        for (s in segs) sb.append('/').append(encodePath(s))
        val hasRaw = n >= 4 && segs[2].equals("raw", ignoreCase = true)
        return if (hasRaw) {
            val fname = percentDecode(segs[n - 1])
            ok(sb.toString(), fname, "", GhFileType.GIST)
        } else {
            // Plain gist page: download its archive instead of the HTML page.
            val base = percentDecode(segs[n - 1])
            ok("$sb/archive/HEAD.zip", "gist-$base-HEAD.zip", "", GhFileType.GIST)
        }
    }

    private fun parseCodeload(rawPath: String): ParsedLink {
        val segs = splitSegments(rawPath)
        val n = segs.size
        if (n < 2) return fail("codeload 链接不完整")
        val sb = StringBuilder("https://codeload.github.com")
        for (s in segs) sb.append('/').append(encodePath(s))
        val fname = percentDecode(segs[n - 1])
        return ok(sb.toString(), fname, "${segs[0]}/${segs[1]}", GhFileType.ARCHIVE)
    }

    fun parse(input: String?): ParsedLink {
        if (input == null) return ParsedLink()
        // Trim whitespace and enclosing quotes/brackets.
        var s = input.trim()
        if (s.length >= 2) {
            val a = s.first()
            val b = s.last()
            if ((a == '"' && b == '"') || (a == '\'' && b == '\'') || (a == '<' && b == '>')) {
                s = s.substring(1, s.length - 1).trim()
            }
        }
        // Trailing sentence punctuation is common when copying links from chat.
        // Never strip '.' here: it would corrupt URLs ending in ".git".
        s = s.trimEnd(',', ')', '，', '。', '；')
        if (s.isEmpty()) return ParsedLink(status = ParseStatus.EMPTY)

        var url = s

        // 1) Strip a known mirror prefix (including nested ones).
        for (depth in 0 until 4) {
            var stripped = false
            for (m in Mirrors.list) {
                if (url.startsWith(m.prefix, ignoreCase = true)) {
                    val rest = url.substring(m.prefix.length).trimStart('/')
                    if (rest.startsWith("https://", ignoreCase = true) ||
                        rest.startsWith("http://", ignoreCase = true)
                    ) {
                        url = rest
                        stripped = true
                        break
                    }
                }
            }
            if (!stripped) break
        }

        // 2) Scheme-less input.
        if (!url.startsWith("https://", ignoreCase = true) && !url.startsWith("http://", ignoreCase = true)) {
            if (url.contains(':') && !url.contains('/')) {
                return fail("仅支持 http/https 的 GitHub 链接").copy(input = s)
            }
            var prefixed = false
            for (h in SCHEME_LESS_HOSTS) {
                if (url.startsWith(h, ignoreCase = true)) {
                    url = "https://$url"
                    prefixed = true
                    break
                }
            }
            if (!prefixed) {
                // Shorthand: owner/repo[/...]
                if (url.contains(' ') || url.contains('\\') || url.startsWith("/")) {
                    return fail("无法识别链接：请输入 GitHub 链接或 owner/repo").copy(input = s)
                }
                val slash = url.indexOf('/')
                if (slash <= 0) {
                    return fail("无法识别链接：请输入完整 GitHub 链接或 owner/repo").copy(input = s)
                }
                val owner = url.substring(0, slash)
                if (owner.length >= 128) return fail("仓库所有者名称过长").copy(input = s)
                val rp = url.substring(slash + 1)
                val slash2 = rp.indexOf('/')
                val repo = if (slash2 >= 0) rp.substring(0, slash2) else rp
                if (!validOwnerRepo(owner) || repo.isEmpty() || repo.length >= 160) {
                    return fail("无法识别链接：请输入完整 GitHub 链接或 owner/repo").copy(input = s)
                }
                url = "https://github.com/$url"
            }
        }

        // 3) Scheme + host + path.
        val after: String = when {
            url.startsWith("https://", ignoreCase = true) -> url.substring(8)
            url.startsWith("http://", ignoreCase = true) -> url.substring(7)
            else -> return fail("仅支持 http/https 的 GitHub 链接").copy(input = s)
        }
        val hp = splitHostPath(after) ?: return fail("链接格式无效").copy(input = s)
        val host = hp.first
        val rawPath = hp.second
        if (!isValidHost(host)) {
            return fail("仅支持 GitHub 链接（github.com、raw.githubusercontent.com 等）").copy(input = s)
        }
        val res = when (host) {
            "github.com", "www.github.com" -> parseGithubDotCom(rawPath)
            "raw.githubusercontent.com" -> parseRawHost(host, rawPath)
            "gist.github.com" -> parseGist(rawPath)
            else -> parseCodeload(rawPath)
        }
        return res.copy(input = s)
    }

    /** Cleans a suggested filename for local storage (Windows/Linux safe). */
    fun sanitizeFilename(name: String?): String {
        if (name == null) return "download.bin"
        val sb = StringBuilder()
        for (c in name) {
            if (sb.length >= 255) break
            sb.append(
                if (c.code < 32 || c in "<>:\"/\\|?*") '_' else c
            )
        }
        var tmp = sb.toString().trimEnd('.', ' ')
        tmp = tmp.trimStart(' ', '.')
        if (tmp.isEmpty()) tmp = "download.bin"
        val base = tmp.substringBefore('.')
        if (base.uppercase() in RESERVED_DEVICE_NAMES) tmp = "_$tmp"
        if (tmp.length > 180) {
            val tailStart = tmp.lastIndexOf('.', tmp.length - 1)
            var tail = ""
            if (tailStart > 140 && tmp.length - tailStart <= 20) tail = tmp.substring(tailStart)
            tmp = tmp.substring(0, 180 - tail.length) + tail
        }
        return tmp
    }
}
