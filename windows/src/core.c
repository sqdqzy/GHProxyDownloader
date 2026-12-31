/*
 * core.c - mirrors, GitHub URL parsing, history persistence, small utilities.
 * No GUI code lives here so it can be shared with the CLI self-test.
 */
#include "common.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include <wctype.h>

/* ------------------------------------------------------------------ */
/* Built-in mirrors (order matches the product brief)                  */
/* ------------------------------------------------------------------ */
const MirrorDef g_mirrors[GH_MIRROR_COUNT] = {
    { L"shturl.cc/",                    L"https://shturl.cc/" },
    { L"ghproxy.com",                   L"https://ghproxy.com/" },
    { L"shturl.cc/6",                   L"https://shturl.cc/6/" },
    { L"mirror.ghproxy.com",            L"https://mirror.ghproxy.com/" },
    { L"gh-proxy.com",                  L"https://gh-proxy.com/" },
    { L"hub.gitmirror.com",             L"https://hub.gitmirror.com/" },
    { L"github.moeyy.xyz",              L"https://github.moeyy.xyz/" },
    { L"github.abskoop.workers.dev",    L"https://github.abskoop.workers.dev/" },
    { L"gh.h233.eu.org",                L"https://gh.h233.eu.org/" },
    { L"ghproxy.1888866.xyz",           L"https://ghproxy.1888866.xyz/" },
    { L"shturl.cc/i",                   L"https://shturl.cc/i/" },
    { L"github.boki.moe",               L"https://github.boki.moe/" },
    { L"shturl.cc/Jf",                  L"https://shturl.cc/Jf/" },
    { L"gh.jasonzeng.dev",              L"https://gh.jasonzeng.dev/" },
    { L"gh.monlor.com",                 L"https://gh.monlor.com/" },
    { L"fastgit.cc",                    L"https://fastgit.cc/" },
    { L"shturl.cc/I6E96o",              L"https://shturl.cc/I6E96o/" },
    { L"firewall.lxstd.org",            L"https://firewall.lxstd.org/" },
    { L"github.ednovas.xyz",            L"https://github.ednovas.xyz/" },
    { L"ghfile.geekertao.top",          L"https://ghfile.geekertao.top/" },
    { L"gh.chjina.com",                 L"https://gh.chjina.com/" },
    { L"ghpxy.hwinzniej.top",           L"https://ghpxy.hwinzniej.top/" },
    { L"cdn.crashmc.com",               L"https://cdn.crashmc.com/" },
    { L"shturl.cc/w6",                  L"https://shturl.cc/w6/" },
    { L"gitproxy.mrhjx.cn",             L"https://gitproxy.mrhjx.cn/" },
    { L"ghproxy.cxkpro.top",            L"https://ghproxy.cxkpro.top/" },
    { L"shturl.cc/2",                   L"https://shturl.cc/2/" },
    { L"github.limoruirui.com",         L"https://github.limoruirui.com/" },
    { L"gh.llkk.cc",                    L"https://gh.llkk.cc/" },
    { L"down.npee.cn",                  L"https://down.npee.cn/" },
    { L"gh.nxnow.top",                  L"https://gh.nxnow.top/" },
    { L"gh.zwy.one",                    L"https://gh.zwy.one/" },
    { L"ghproxy.monkeyray.net",         L"https://ghproxy.monkeyray.net/" },
    { L"gh.xx9527.cn",                  L"https://gh.xx9527.cn/" }
};

/* ------------------------------------------------------------------ */
/* Small string helpers                                                */
/* ------------------------------------------------------------------ */
static void wstr_copy(wchar_t *dst, size_t cap, const wchar_t *src)
{
    if (!cap) return;
    if (!src) src = L"";
    wcsncpy(dst, src, cap - 1);
    dst[cap - 1] = 0;
}

static void wstr_append(wchar_t *dst, size_t cap, const wchar_t *src)
{
    size_t len = wcslen(dst);
    if (len + 1 >= cap) return;
    wcsncpy(dst + len, src, cap - len - 1);
    dst[cap - 1] = 0;
}

static void wstr_append_ch(wchar_t *dst, size_t cap, wchar_t ch)
{
    size_t len = wcslen(dst);
    if (len + 1 >= cap) return;
    dst[len] = ch;
    dst[len + 1] = 0;
}

static int is_hex(wchar_t c)
{
    return (c >= L'0' && c <= L'9') || (c >= L'a' && c <= L'f') || (c >= L'A' && c <= L'F');
}

static int hex_val(wchar_t c)
{
    if (c >= L'0' && c <= L'9') return (int)(c - L'0');
    if (c >= L'a' && c <= L'f') return (int)(c - L'a') + 10;
    if (c >= L'A' && c <= L'F') return (int)(c - L'A') + 10;
    return 0;
}

/* Percent-encode a path fragment for use inside a canonical URL.
 * Existing valid %XX escapes are preserved, '/' is kept. */
static void encode_path_into(wchar_t *dst, size_t cap, const wchar_t *src)
{
    static const wchar_t *hex = L"0123456789ABCDEF";
    for (const wchar_t *p = src; *p && wcslen(dst) + 8 < cap; p++) {
        wchar_t c = *p;
        if (c == L'%' && is_hex(p[1]) && is_hex(p[2])) {
            wstr_append_ch(dst, cap, p[0]);
            wstr_append_ch(dst, cap, p[1]);
            wstr_append_ch(dst, cap, p[2]);
            p += 2;
        } else if ((c >= L'a' && c <= L'z') || (c >= L'A' && c <= L'Z') ||
                   (c >= L'0' && c <= L'9') ||
                   wcschr(L"/-._~!$&'()*+,;=:@", c) != NULL) {
            wstr_append_ch(dst, cap, c);
        } else if (c == L'?') {
            /* query string starts here: encode only characters that are not legal in a query */
            wstr_append_ch(dst, cap, c);
        } else {
            BYTE utf8[8];
            int n = WideCharToMultiByte(CP_UTF8, 0, &c, 1, (char *)utf8, sizeof(utf8), NULL, NULL);
            for (int i = 0; i < n; i++) {
                wchar_t esc[4] = { L'%', hex[utf8[i] >> 4], hex[utf8[i] & 0xF], 0 };
                wstr_append(dst, cap, esc);
            }
        }
    }
}

/* Decode a single URL path segment (UTF-8 percent escapes) into a filename. */
static void percent_decode(const wchar_t *src, wchar_t *dst, size_t cap)
{
    char bytes[GH_MAX_NAME * 4 + 16];
    int bn = 0;
    for (const wchar_t *p = src; *p && bn < (int)sizeof(bytes) - 8; p++) {
        if (*p == L'%' && is_hex(p[1]) && is_hex(p[2])) {
            bytes[bn++] = (char)((hex_val(p[1]) << 4) | hex_val(p[2]));
            p += 2;
        } else if (*p < 128) {
            bytes[bn++] = (char)*p;
        } else {
            char tmp[8];
            int n = WideCharToMultiByte(CP_UTF8, 0, p, 1, tmp, sizeof(tmp), NULL, NULL);
            for (int i = 0; i < n && bn < (int)sizeof(bytes) - 8; i++) bytes[bn++] = tmp[i];
        }
    }
    bytes[bn] = 0;
    if (!gh_utf8_to_wide(bytes, dst, (int)cap)) {
        wstr_copy(dst, cap, src);
    }
}

static int is_owner_char(wchar_t c)
{
    return iswalnum(c) || c == L'-' || c == L'_' || c == L'.';
}

static int is_repo_char(wchar_t c)
{
    return iswalnum(c) || c == L'-' || c == L'_' || c == L'.';
}

static int valid_owner_repo(const wchar_t *s)
{
    if (!s || !*s) return 0;
    for (const wchar_t *p = s; *p; p++) if (!is_owner_char(*p)) return 0;
    if (s[0] == L'.' || s[0] == L'-' || s[wcslen(s) - 1] == L'.') return 0;
    return 1;
}

static int valid_repo_name(const wchar_t *s)
{
    if (!s || !*s) return 0;
    for (const wchar_t *p = s; *p; p++) if (!is_repo_char(*p)) return 0;
    if (wcsncmp(s, L"..", 2) == 0) return 0;
    return 1;
}

static int is_reserved_owner(const wchar_t *s)
{
    static const wchar_t *reserved[] = {
        L"settings", L"marketplace", L"notifications", L"login", L"join", L"orgs",
        L"sponsors", L"features", L"topics", L"collections", L"trending", L"explore",
        L"about", L"pricing", L"security", L"enterprise", L"customers", L"solutions",
        L"resources", L"team", L"readme", L"search", L"new", L"organizations", L"apps",
        L"codespaces", L"issues", L"pulls", L"discussions", L"stars", L"watching",
        L"account", L"site", L"contact", L"git-guides", NULL
    };
    for (int i = 0; reserved[i]; i++) if (_wcsicmp(s, reserved[i]) == 0) return 1;
    return 0;
}

static int starts_with_ci(const wchar_t *s, const wchar_t *prefix)
{
    return _wcsnicmp(s, prefix, wcslen(prefix)) == 0;
}

static int is_valid_host(const wchar_t *host)
{
    return _wcsicmp(host, L"github.com") == 0 || _wcsicmp(host, L"www.github.com") == 0 ||
           _wcsicmp(host, L"raw.githubusercontent.com") == 0 ||
           _wcsicmp(host, L"gist.github.com") == 0 ||
           _wcsicmp(host, L"codeload.github.com") == 0;
}

/* Split "host[:port]/path" into lowercase host and raw path (without query/fragment). */
static int split_host_path(const wchar_t *after_scheme, wchar_t *host, size_t host_cap,
                           wchar_t *path, size_t path_cap)
{
    const wchar_t *slash = wcschr(after_scheme, L'/');
    const wchar_t *hash = wcschr(after_scheme, L'#');
    const wchar_t *end = after_scheme + wcslen(after_scheme);
    const wchar_t *host_end = slash ? slash : end;
    if (hash && hash < host_end) host_end = hash;

    size_t hl = (size_t)(host_end - after_scheme);
    if (hl == 0 || hl >= host_cap) return 0;
    for (size_t i = 0; i < hl; i++) host[i] = (wchar_t)towlower(after_scheme[i]);
    host[hl] = 0;

    /* Strip a port from the host (keep it out of the comparison). */
    wchar_t *colon = wcschr(host, L':');
    if (colon) *colon = 0;
    if (!*host) return 0;

    if (!slash) {
        wstr_copy(path, path_cap, L"/");
        return 1;
    }
    const wchar_t *path_end = hash ? hash : end;
    size_t pl = (size_t)(path_end - slash);
    if (pl >= path_cap) return 0;
    wcsncpy(path, slash, pl);
    path[pl] = 0;
    return 1;
}

/* ------------------------------------------------------------------ */
/* GitHub URL parser                                                   */
/* ------------------------------------------------------------------ */
static void parse_fail(ParsedLink *out, const wchar_t *msg)
{
    out->status = PARSE_INVALID;
    wstr_copy(out->message, 512, msg);
}

static void set_parsed(ParsedLink *out, const wchar_t *canonical, const wchar_t *filename,
                       const wchar_t *repo, GhFileType type)
{
    out->status = PARSE_OK;
    wstr_copy(out->canonical, GH_MAX_URL, canonical);
    gh_sanitize_filename(filename, out->filename, GH_MAX_NAME);
    wstr_copy(out->repo, 260, repo ? repo : L"");
    out->type = type;
    const wchar_t *type_label = L"文件";
    switch (type) {
    case GH_TYPE_RELEASE: type_label = L"Release 文件"; break;
    case GH_TYPE_ARCHIVE: type_label = L"源码压缩包"; break;
    case GH_TYPE_RAW:     type_label = L"原始文件"; break;
    case GH_TYPE_GIST:    type_label = L"Gist"; break;
    }
    if (out->repo[0]) {
        swprintf(out->message, 512, L"%ls  ·  %ls  ·  %ls", out->filename, type_label, out->repo);
    } else {
        swprintf(out->message, 512, L"%ls  ·  %ls", out->filename, type_label);
    }
}

/* Rebuild canonical github URL from path segments with percent-encoding. */
static void build_github_url(wchar_t *out, size_t cap, wchar_t **segs, int n)
{
    wstr_copy(out, cap, L"https://github.com");
    for (int i = 0; i < n; i++) {
        wstr_append_ch(out, cap, L'/');
        encode_path_into(out, cap, segs[i]);
    }
}

static void canonical_name_from_archive(const wchar_t *repo, const wchar_t *ref,
                                        wchar_t *out, size_t cap)
{
    wchar_t decoded[GH_MAX_NAME];
    percent_decode(ref, decoded, GH_MAX_NAME);
    if (wcsncmp(decoded, repo, wcslen(repo)) == 0 && decoded[wcslen(repo)] == L'-') {
        wstr_copy(out, cap, decoded);
    } else {
        swprintf(out, cap, L"%ls-%ls", repo, decoded);
    }
}

static void parse_github_dot_com(ParsedLink *out, const wchar_t *raw_path)
{
    wchar_t work[GH_MAX_URL];
    wstr_copy(work, GH_MAX_URL, raw_path);
    wchar_t *segs[64];
    int n = 0;
    wchar_t *p = work;
    while (*p && n < 64) {
        while (*p == L'/') p++;
        if (!*p) break;
        segs[n++] = p;
        wchar_t *slash = wcschr(p, L'/');
        if (slash) { *slash = 0; p = slash + 1; }
        else break;
    }
    if (n < 2) { parse_fail(out, L"链接不完整：需要 owner/repo，例如 github.com/cli/cli"); return; }
    if (is_reserved_owner(segs[0]) || !valid_owner_repo(segs[0]) || !valid_repo_name(segs[1])) {
        parse_fail(out, L"无法识别仓库名，请输入 github.com/owner/repo 形式的链接");
        return;
    }

    wchar_t owner[128], repo[160], repo_full[260];
    wstr_copy(owner, 128, segs[0]);
    wstr_copy(repo, 160, segs[1]);
    size_t rl = wcslen(repo);
    if (rl > 4 && _wcsicmp(repo + rl - 4, L".git") == 0) {
        if (n == 2) repo[rl - 4] = 0;
    }
    swprintf(repo_full, 260, L"%ls/%ls", owner, repo);

    /* Plain repo or repo.git -> default-branch source archive. */
    if (n == 2) {
        wchar_t *parts[5] = { owner, repo, L"archive", L"HEAD.zip" };
        wchar_t url[GH_MAX_URL], fname[GH_MAX_NAME];
        build_github_url(url, GH_MAX_URL, parts, 4);
        swprintf(fname, GH_MAX_NAME, L"%ls-HEAD.zip", repo);
        set_parsed(out, url, fname, repo_full, GH_TYPE_ARCHIVE);
        return;
    }

    const wchar_t *action = segs[2];
    if (_wcsicmp(action, L"releases") == 0) {
        if (n >= 6 && _wcsicmp(segs[3], L"download") == 0) {
            wchar_t url[GH_MAX_URL], fname[GH_MAX_NAME];
            build_github_url(url, GH_MAX_URL, segs, n);
            percent_decode(segs[n - 1], fname, GH_MAX_NAME);
            set_parsed(out, url, fname, repo_full, GH_TYPE_RELEASE);
            return;
        }
        if (n >= 4 && _wcsicmp(segs[3], L"tag") == 0) {
            /* /releases/tag/v1.2.3 -> refs/tags/v1.2.3.zip (tags may contain '/') */
            wchar_t url[GH_MAX_URL], fname[GH_MAX_NAME], ref_label[GH_MAX_NAME];
            wstr_copy(url, GH_MAX_URL, L"https://github.com");
            wstr_append_ch(url, GH_MAX_URL, L'/');
            encode_path_into(url, GH_MAX_URL, owner);
            wstr_append_ch(url, GH_MAX_URL, L'/');
            encode_path_into(url, GH_MAX_URL, repo);
            wstr_append(url, GH_MAX_URL, L"/archive/refs/tags/");
            for (int i = 4; i < n; i++) {
                if (i > 4) wstr_append_ch(url, GH_MAX_URL, L'/');
                encode_path_into(url, GH_MAX_URL, segs[i]);
            }
            wstr_append(url, GH_MAX_URL, L".zip");
            percent_decode(segs[n - 1], ref_label, GH_MAX_NAME);
            swprintf(fname, GH_MAX_NAME, L"%ls-%ls.zip", repo, ref_label);
            set_parsed(out, url, fname, repo_full, GH_TYPE_ARCHIVE);
            return;
        }
        if (n == 4 && _wcsicmp(segs[3], L"latest") == 0) {
            wchar_t *parts[4] = { owner, repo, L"archive", L"HEAD.zip" };
            wchar_t url[GH_MAX_URL], fname[GH_MAX_NAME];
            build_github_url(url, GH_MAX_URL, parts, 4);
            swprintf(fname, GH_MAX_NAME, L"%ls-HEAD.zip", repo);
            set_parsed(out, url, fname, repo_full, GH_TYPE_ARCHIVE);
            return;
        }
        if ((n == 4 || n == 5) && _wcsicmp(segs[3], L"download") == 0) {
            parse_fail(out, L"Release 链接缺少文件名，请复制具体资源（.exe/.zip 等）的下载地址");
            return;
        }
        /* Other release sub-pages: fall back to the source archive. */
        wchar_t *parts[4] = { owner, repo, L"archive", L"HEAD.zip" };
        wchar_t url[GH_MAX_URL], fname[GH_MAX_NAME];
        build_github_url(url, GH_MAX_URL, parts, 4);
        swprintf(fname, GH_MAX_NAME, L"%ls-HEAD.zip", repo);
        set_parsed(out, url, fname, repo_full, GH_TYPE_ARCHIVE);
        return;
    }

    if (_wcsicmp(action, L"archive") == 0) {
        wchar_t url[GH_MAX_URL], fname[GH_MAX_NAME];
        if (n == 3) {
            wchar_t *parts[4] = { owner, repo, L"archive", L"HEAD.zip" };
            build_github_url(url, GH_MAX_URL, parts, 4);
            swprintf(fname, GH_MAX_NAME, L"%ls-HEAD.zip", repo);
        } else {
            build_github_url(url, GH_MAX_URL, segs, n);
            canonical_name_from_archive(repo, segs[n - 1], fname, GH_MAX_NAME);
        }
        set_parsed(out, url, fname, repo_full, GH_TYPE_ARCHIVE);
        return;
    }

    if (_wcsicmp(action, L"blob") == 0 || _wcsicmp(action, L"raw") == 0) {
        if (n < 5) {
            parse_fail(out, L"文件链接不完整：需要 owner/repo/blob/分支/文件路径");
            return;
        }
        /* /blob/ pages are HTML; download the raw file instead. */
        segs[2] = (wchar_t *)L"raw";
        wchar_t url[GH_MAX_URL], fname[GH_MAX_NAME];
        build_github_url(url, GH_MAX_URL, segs, n);
        percent_decode(segs[n - 1], fname, GH_MAX_NAME);
        set_parsed(out, url, fname, repo_full, GH_TYPE_RAW);
        return;
    }

    if (_wcsicmp(action, L"tree") == 0) {
        if (n < 4) {
            wchar_t *parts[4] = { owner, repo, L"archive", L"HEAD.zip" };
            wchar_t url[GH_MAX_URL], fname[GH_MAX_NAME];
            build_github_url(url, GH_MAX_URL, parts, 4);
            swprintf(fname, GH_MAX_NAME, L"%ls-HEAD.zip", repo);
            set_parsed(out, url, fname, repo_full, GH_TYPE_ARCHIVE);
            return;
        }
        wchar_t url[GH_MAX_URL], fname[GH_MAX_NAME];
        wchar_t *parts[7] = { owner, repo, L"archive", L"refs", L"heads", segs[3], L"x" };
        build_github_url(url, GH_MAX_URL, parts, 6);
        wstr_append(url, GH_MAX_URL, L".zip");
        wchar_t ref_label[GH_MAX_NAME];
        percent_decode(segs[3], ref_label, GH_MAX_NAME);
        swprintf(fname, GH_MAX_NAME, L"%ls-%ls.zip", repo, ref_label);
        set_parsed(out, url, fname, repo_full, GH_TYPE_ARCHIVE);
        return;
    }

    /* Any other repository page: download the default branch archive. */
    {
        wchar_t *parts[4] = { owner, repo, L"archive", L"HEAD.zip" };
        wchar_t url[GH_MAX_URL], fname[GH_MAX_NAME];
        build_github_url(url, GH_MAX_URL, parts, 4);
        swprintf(fname, GH_MAX_NAME, L"%ls-HEAD.zip", repo);
        set_parsed(out, url, fname, repo_full, GH_TYPE_ARCHIVE);
    }
}

static void parse_raw_host(ParsedLink *out, const wchar_t *host, const wchar_t *raw_path)
{
    wchar_t work[GH_MAX_URL];
    wstr_copy(work, GH_MAX_URL, raw_path);
    wchar_t *segs[64];
    int n = 0;
    wchar_t *p = work;
    while (*p && n < 64) {
        while (*p == L'/') p++;
        if (!*p) break;
        segs[n++] = p;
        wchar_t *slash = wcschr(p, L'/');
        if (slash) { *slash = 0; p = slash + 1; }
        else break;
    }
    if (n < 4 || !valid_owner_repo(segs[0]) || !valid_repo_name(segs[1])) {
        parse_fail(out, L"raw 链接不完整：需要 owner/repo/分支/文件路径");
        return;
    }
    wchar_t url[GH_MAX_URL], fname[GH_MAX_NAME], repo_full[260];
    wstr_copy(url, GH_MAX_URL, L"https://");
    wstr_append(url, GH_MAX_URL, host);
    for (int i = 0; i < n; i++) {
        wstr_append_ch(url, GH_MAX_URL, L'/');
        encode_path_into(url, GH_MAX_URL, segs[i]);
    }
    percent_decode(segs[n - 1], fname, GH_MAX_NAME);
    swprintf(repo_full, 260, L"%ls/%ls", segs[0], segs[1]);
    set_parsed(out, url, fname, repo_full, GH_TYPE_RAW);
}

static void parse_gist(ParsedLink *out, const wchar_t *raw_path)
{
    wchar_t work[GH_MAX_URL];
    wstr_copy(work, GH_MAX_URL, raw_path);
    wchar_t *segs[64];
    int n = 0;
    wchar_t *p = work;
    while (*p && n < 64) {
        while (*p == L'/') p++;
        if (!*p) break;
        segs[n++] = p;
        wchar_t *slash = wcschr(p, L'/');
        if (slash) { *slash = 0; p = slash + 1; }
        else break;
    }
    if (n < 2) { parse_fail(out, L"Gist 链接不完整"); return; }
    wchar_t url[GH_MAX_URL], fname[GH_MAX_NAME];
    wstr_copy(url, GH_MAX_URL, L"https://gist.github.com");
    for (int i = 0; i < n; i++) {
        wstr_append_ch(url, GH_MAX_URL, L'/');
        encode_path_into(url, GH_MAX_URL, segs[i]);
    }
    int has_raw = (n >= 4 && _wcsicmp(segs[2], L"raw") == 0);
    if (has_raw) {
        percent_decode(segs[n - 1], fname, GH_MAX_NAME);
        set_parsed(out, url, fname, L"", GH_TYPE_GIST);
    } else {
        /* Plain gist page: download its archive instead of the HTML page. */
        wstr_append(url, GH_MAX_URL, L"/archive/HEAD.zip");
        percent_decode(segs[n - 1], fname, GH_MAX_NAME);
        wchar_t fname2[GH_MAX_NAME];
        swprintf(fname2, GH_MAX_NAME, L"gist-%ls-HEAD.zip", fname);
        set_parsed(out, url, fname2, L"", GH_TYPE_GIST);
    }
}

static void parse_codeload(ParsedLink *out, const wchar_t *raw_path)
{
    wchar_t work[GH_MAX_URL];
    wstr_copy(work, GH_MAX_URL, raw_path);
    wchar_t *segs[64];
    int n = 0;
    wchar_t *p = work;
    while (*p && n < 64) {
        while (*p == L'/') p++;
        if (!*p) break;
        segs[n++] = p;
        wchar_t *slash = wcschr(p, L'/');
        if (slash) { *slash = 0; p = slash + 1; }
        else break;
    }
    if (n < 2) { parse_fail(out, L"codeload 链接不完整"); return; }
    wchar_t url[GH_MAX_URL], fname[GH_MAX_NAME], repo_full[260];
    wstr_copy(url, GH_MAX_URL, L"https://codeload.github.com");
    for (int i = 0; i < n; i++) {
        wstr_append_ch(url, GH_MAX_URL, L'/');
        encode_path_into(url, GH_MAX_URL, segs[i]);
    }
    percent_decode(segs[n - 1], fname, GH_MAX_NAME);
    swprintf(repo_full, 260, L"%ls/%ls", segs[0], segs[1]);
    set_parsed(out, url, fname, repo_full, GH_TYPE_ARCHIVE);
}

void parse_github_input(const wchar_t *input, ParsedLink *out)
{
    memset(out, 0, sizeof(*out));
    out->status = PARSE_EMPTY;

    wchar_t work[GH_MAX_URL];
    wstr_copy(work, GH_MAX_URL, input ? input : L"");

    /* Trim whitespace and enclosing quotes. */
    wchar_t *s = work;
    while (*s && iswspace(*s)) s++;
    size_t len = wcslen(s);
    while (len > 0 && iswspace(s[len - 1])) s[--len] = 0;
    if (len >= 2 && ((s[0] == L'"' && s[len - 1] == L'"') || (s[0] == L'\'' && s[len - 1] == L'\'') ||
                     (s[0] == L'<' && s[len - 1] == L'>'))) {
        s[len - 1] = 0;
        s++;
    }
    while (*s && iswspace(*s)) s++;
    len = wcslen(s);
    /* Trailing sentence punctuation is common when copying links from chat.
     * Never strip '.' here: it would corrupt URLs ending in ".git". */
    while (len > 0 && (s[len - 1] == L',' || s[len - 1] == L')' ||
                       s[len - 1] == L'，' || s[len - 1] == L'。' || s[len - 1] == L'；')) {
        s[--len] = 0;
    }
    if (!*s) { out->status = PARSE_EMPTY; return; }
    wstr_copy(out->input, GH_MAX_URL, s);

    /* Move "s" into a mutable buffer we can edit. */
    wchar_t url[GH_MAX_URL];
    wstr_copy(url, GH_MAX_URL, s);

    /* 1) Strip a known mirror prefix (including nested ones). */
    for (int depth = 0; depth < 4; depth++) {
        int stripped = 0;
        for (int i = 0; i < GH_MIRROR_COUNT; i++) {
            const wchar_t *prefix = g_mirrors[i].prefix;
            size_t pl = wcslen(prefix);
            if (_wcsnicmp(url, prefix, pl) == 0) {
                const wchar_t *rest = url + pl;
                while (*rest == L'/') rest++;
                if (starts_with_ci(rest, L"https://") || starts_with_ci(rest, L"http://")) {
                    wstr_copy(url, GH_MAX_URL, rest);
                    stripped = 1;
                    break;
                }
            }
        }
        if (!stripped) break;
    }

    /* 2) Scheme-less input. */
    if (!starts_with_ci(url, L"https://") && !starts_with_ci(url, L"http://")) {
        if (wcschr(url, L':') && !wcschr(url, L'/')) {
            parse_fail(out, L"仅支持 http/https 的 GitHub 链接");
            return;
        }
        const wchar_t *hosts[] = { L"github.com/", L"www.github.com/", L"raw.githubusercontent.com/",
                                   L"gist.github.com/", L"codeload.github.com/", NULL };
        int prefixed = 0;
        for (int i = 0; hosts[i]; i++) {
            if (starts_with_ci(url, hosts[i])) {
                wchar_t tmp[GH_MAX_URL];
                wstr_copy(tmp, GH_MAX_URL, L"https://");
                wstr_append(tmp, GH_MAX_URL, url);
                wstr_copy(url, GH_MAX_URL, tmp);
                prefixed = 1;
                break;
            }
        }
        if (!prefixed) {
            /* Shorthand: owner/repo[/...] */
            if (wcschr(url, L' ') || wcschr(url, L'\\') || url[0] == L'/') {
                parse_fail(out, L"无法识别链接：请输入 GitHub 链接或 owner/repo");
                return;
            }
            wchar_t owner[128], repo[160];
            const wchar_t *slash = wcschr(url, L'/');
            if (!slash || slash == url) {
                parse_fail(out, L"无法识别链接：请输入完整 GitHub 链接或 owner/repo");
                return;
            }
            size_t ol = (size_t)(slash - url);
            if (ol >= 128) { parse_fail(out, L"仓库所有者名称过长"); return; }
            wcsncpy(owner, url, ol); owner[ol] = 0;
            const wchar_t *rp = slash + 1;
            const wchar_t *slash2 = wcschr(rp, L'/');
            size_t rlen = slash2 ? (size_t)(slash2 - rp) : wcslen(rp);
            if (!valid_owner_repo(owner) || rlen == 0 || rlen >= 160) {
                parse_fail(out, L"无法识别链接：请输入完整 GitHub 链接或 owner/repo");
                return;
            }
            wcsncpy(repo, rp, rlen); repo[rlen] = 0;
            wchar_t tmp[GH_MAX_URL];
            wstr_copy(tmp, GH_MAX_URL, L"https://github.com/");
            wstr_append(tmp, GH_MAX_URL, url);
            wstr_copy(url, GH_MAX_URL, tmp);
        }
    }

    /* 3) Scheme + host + path. */
    int https = 0;
    const wchar_t *after = NULL;
    if (starts_with_ci(url, L"https://")) { https = 1; after = url + 8; }
    else if (starts_with_ci(url, L"http://")) { https = 0; after = url + 7; }
    else { parse_fail(out, L"仅支持 http/https 的 GitHub 链接"); return; }
    (void)https;

    wchar_t host[256], raw_path[GH_MAX_URL];
    if (!split_host_path(after, host, 256, raw_path, GH_MAX_URL)) {
        parse_fail(out, L"链接格式无效");
        return;
    }
    if (!is_valid_host(host)) {
        parse_fail(out, L"仅支持 GitHub 链接（github.com、raw.githubusercontent.com 等）");
        return;
    }

    if (_wcsicmp(host, L"github.com") == 0 || _wcsicmp(host, L"www.github.com") == 0) {
        parse_github_dot_com(out, raw_path);
    } else if (_wcsicmp(host, L"raw.githubusercontent.com") == 0) {
        parse_raw_host(out, host, raw_path);
    } else if (_wcsicmp(host, L"gist.github.com") == 0) {
        parse_gist(out, raw_path);
    } else {
        parse_codeload(out, raw_path);
    }

    if (out->status == PARSE_OK) {
        /* Record which canonical form was produced; input kept for reference. */
        wstr_copy(out->input, GH_MAX_URL, s);
    }
}

int build_mirror_url(int mirror_index, const wchar_t *canonical, wchar_t *out, size_t out_cap)
{
    if (mirror_index < 0 || mirror_index >= GH_MIRROR_COUNT || !canonical || !*canonical) return 0;
    if (wcslen(g_mirrors[mirror_index].prefix) + wcslen(canonical) + 1 > out_cap) return 0;
    wstr_copy(out, out_cap, g_mirrors[mirror_index].prefix);
    wstr_append(out, out_cap, canonical);
    return 1;
}

/* A "route" is either one of the 34 mirrors (0..33) or the direct GitHub
 * connection (GH_ROUTE_DIRECT). Speed tests and downloads treat both alike. */
const wchar_t *gh_route_name(int route_index)
{
    if (route_index == GH_ROUTE_DIRECT) return L"GitHub 直连";
    if (route_index >= 0 && route_index < GH_MIRROR_COUNT) return g_mirrors[route_index].name;
    return L"";
}

int gh_build_route_url(int route_index, const wchar_t *canonical, wchar_t *out, size_t out_cap)
{
    if (!canonical || !*canonical) return 0;
    if (route_index == GH_ROUTE_DIRECT) {
        if (wcslen(canonical) + 1 > out_cap) return 0;
        wstr_copy(out, out_cap, canonical);
        return 1;
    }
    return build_mirror_url(route_index, canonical, out, out_cap);
}

/* ------------------------------------------------------------------ */
/* Formatting and general utilities                                    */
/* ------------------------------------------------------------------ */
unsigned long long gh_now_ms(void)
{
    FILETIME ft;
    GetSystemTimeAsFileTime(&ft);
    ULARGE_INTEGER uli;
    uli.LowPart = ft.dwLowDateTime;
    uli.HighPart = ft.dwHighDateTime;
    return (uli.QuadPart - 116444736000000000ULL) / 10000ULL;
}

void gh_fmt_size(unsigned long long bytes, wchar_t *buf, size_t cap)
{
    if (bytes < 1024ULL) swprintf(buf, cap, L"%llu B", bytes);
    else if (bytes < 1024ULL * 1024ULL) swprintf(buf, cap, L"%.1f KB", bytes / 1024.0);
    else if (bytes < 1024ULL * 1024ULL * 1024ULL) swprintf(buf, cap, L"%.1f MB", bytes / (1024.0 * 1024.0));
    else swprintf(buf, cap, L"%.2f GB", bytes / (1024.0 * 1024.0 * 1024.0));
}

void gh_fmt_size_dec(unsigned long long bytes, wchar_t *buf, size_t cap)
{
    if (bytes < 1000ULL) swprintf(buf, cap, L"%llu B", bytes);
    else if (bytes < 1000000ULL) swprintf(buf, cap, L"%.1f KB", bytes / 1000.0);
    else if (bytes < 1000000000ULL) swprintf(buf, cap, L"%.1f MB", bytes / 1000000.0);
    else swprintf(buf, cap, L"%.2f GB", bytes / 1000000000.0);
}

void gh_fmt_duration(unsigned long long seconds, wchar_t *buf, size_t cap)
{
    if (seconds >= 360000ULL) { wstr_copy(buf, cap, L"--:--"); return; }
    if (seconds >= 3600) swprintf(buf, cap, L"%llu:%02llu:%02llu", seconds / 3600, (seconds / 60) % 60, seconds % 60);
    else swprintf(buf, cap, L"%02llu:%02llu", seconds / 60, seconds % 60);
}

void gh_fmt_time(long long unix_ms, wchar_t *buf, size_t cap)
{
    if (unix_ms <= 0) { wstr_copy(buf, cap, L"--"); return; }
    ULONGLONG ticks = (ULONGLONG)unix_ms * 10000ULL + 116444736000000000ULL;
    FILETIME ft, lft;
    ft.dwLowDateTime = (DWORD)(ticks & 0xFFFFFFFFULL);
    ft.dwHighDateTime = (DWORD)(ticks >> 32);
    SYSTEMTIME st;
    if (FileTimeToLocalFileTime(&ft, &lft) && FileTimeToSystemTime(&lft, &st)) {
        swprintf(buf, cap, L"%04u-%02u-%02u %02u:%02u", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute);
    } else {
        wstr_copy(buf, cap, L"--");
    }
}

int gh_wide_to_utf8(const wchar_t *src, char *dst, int dst_cap)
{
    if (!dst || dst_cap <= 0) return 0;
    if (!src) { dst[0] = 0; return 0; }
    int n = WideCharToMultiByte(CP_UTF8, 0, src, -1, dst, dst_cap, NULL, NULL);
    if (n <= 0) { dst[0] = 0; return 0; }
    return n - 1;
}

int gh_utf8_to_wide(const char *src, wchar_t *dst, int dst_cap)
{
    if (!dst || dst_cap <= 0) return 0;
    if (!src) { dst[0] = 0; return 0; }
    int n = MultiByteToWideChar(CP_UTF8, 0, src, -1, dst, dst_cap);
    if (n <= 0) { dst[0] = 0; return 0; }
    return n - 1;
}

void gh_sanitize_filename(const wchar_t *name, wchar_t *out, size_t out_cap)
{
    if (!out || out_cap == 0) return;
    wchar_t tmp[GH_MAX_NAME];
    size_t o = 0;
    if (name) {
        for (const wchar_t *p = name; *p && o + 1 < GH_MAX_NAME; p++) {
            wchar_t c = *p;
            if (c < 32 || c == L'<' || c == L'>' || c == L':' || c == L'"' || c == L'/' ||
                c == L'\\' || c == L'|' || c == L'?' || c == L'*') c = L'_';
            tmp[o++] = c;
        }
    }
    tmp[o] = 0;
    while (o > 0 && (tmp[o - 1] == L'.' || tmp[o - 1] == L' ')) tmp[--o] = 0;
    while (*tmp == L' ' || *tmp == L'.') memmove(tmp, tmp + 1, (wcslen(tmp)) * sizeof(wchar_t));

    /* Collapse leading dots/blank to a safe name. */
    if (o == 0) { wstr_copy(tmp, GH_MAX_NAME, L"download.bin"); o = wcslen(tmp); }

    /* Windows reserved device names. */
    wchar_t base[GH_MAX_NAME];
    wstr_copy(base, GH_MAX_NAME, tmp);
    wchar_t *dot = wcschr(base, L'.');
    if (dot) *dot = 0;
    static const wchar_t *reserved[] = { L"CON", L"PRN", L"AUX", L"NUL", L"COM1", L"COM2", L"COM3",
        L"COM4", L"COM5", L"COM6", L"COM7", L"COM8", L"COM9", L"LPT1", L"LPT2", L"LPT3",
        L"LPT4", L"LPT5", L"LPT6", L"LPT7", L"LPT8", L"LPT9", NULL };
    for (int i = 0; reserved[i]; i++) {
        if (_wcsicmp(base, reserved[i]) == 0) {
            wchar_t tmp2[GH_MAX_NAME];
            swprintf(tmp2, GH_MAX_NAME, L"_%ls", tmp);
            wstr_copy(tmp, GH_MAX_NAME, tmp2);
            o = wcslen(tmp);
            break;
        }
    }

    /* Limit to 180 characters, keeping a reasonable extension when possible. */
    if (o > 180) {
        const wchar_t *ext = NULL;
        for (const wchar_t *p = tmp + o - 1; p > tmp && (size_t)(p - tmp) > 140; p--) {
            if (*p == L'.') { ext = p; break; }
        }
        wchar_t tail[64];
        tail[0] = 0;
        if (ext && wcslen(ext) <= 20) wstr_copy(tail, 64, ext);
        tmp[180 - wcslen(tail)] = 0;
        wstr_append(tmp, GH_MAX_NAME, tail);
    }
    wstr_copy(out, out_cap, tmp);
}

int gh_ensure_dir_tree(const wchar_t *dir)
{
    if (!dir || !*dir) return 0;
    wchar_t tmp[GH_MAX_PATH];
    wstr_copy(tmp, GH_MAX_PATH, dir);
    for (wchar_t *p = tmp + 1; *p; p++) {
        if (*p == L'\\' || *p == L'/') {
            wchar_t hold = *p;
            *p = 0;
            if (tmp[0] && !(wcslen(tmp) == 2 && tmp[1] == L':')) CreateDirectoryW(tmp, NULL);
            *p = hold;
        }
    }
    if (!CreateDirectoryW(tmp, NULL)) {
        DWORD e = GetLastError();
        if (e != ERROR_ALREADY_EXISTS) return 0;
    }
    DWORD attr = GetFileAttributesW(tmp);
    return attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY);
}

void gh_format_win32_error(DWORD err, wchar_t *buf, size_t cap)
{
    wchar_t *msg = NULL;
    DWORD n = FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM |
                             FORMAT_MESSAGE_IGNORE_INSERTS, NULL, err, 0, (LPWSTR)&msg, 0, NULL);
    if (n && msg) {
        while (n > 0 && (msg[n - 1] == L'\r' || msg[n - 1] == L'\n' || msg[n - 1] == L' ')) msg[--n] = 0;
        swprintf(buf, cap, L"%ls (错误 %lu)", msg, (unsigned long)err);
        LocalFree(msg);
    } else {
        swprintf(buf, cap, L"系统错误 %lu", (unsigned long)err);
    }
}

/* ------------------------------------------------------------------ */
/* App paths                                                           */
/* ------------------------------------------------------------------ */
static int dir_is_writable(const wchar_t *dir)
{
    wchar_t probe[GH_MAX_PATH];
    swprintf(probe, GH_MAX_PATH, L"%ls\\.gh_write_test", dir);
    HANDLE h = CreateFileW(probe, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS,
                           FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, NULL);
    if (h == INVALID_HANDLE_VALUE) return 0;
    CloseHandle(h);
    return 1;
}

int gh_init_app_paths(wchar_t *base_dir, size_t base_cap,
                      wchar_t *download_dir, size_t dl_cap,
                      wchar_t *history_path, size_t hist_cap)
{
    wchar_t exe[GH_MAX_PATH];
    DWORD n = GetModuleFileNameW(NULL, exe, GH_MAX_PATH);
    if (n == 0 || n >= GH_MAX_PATH) return 0;
    wchar_t *slash = wcsrchr(exe, L'\\');
    if (!slash) slash = wcsrchr(exe, L'/');
    if (slash) *slash = 0;

    wchar_t dl[GH_MAX_PATH], hist[GH_MAX_PATH];
    swprintf(dl, GH_MAX_PATH, L"%ls\\download", exe);
    swprintf(hist, GH_MAX_PATH, L"%ls\\history.tsv", exe);

    if (gh_ensure_dir_tree(dl) && dir_is_writable(dl)) {
        wstr_copy(base_dir, base_cap, exe);
        wstr_copy(download_dir, dl_cap, dl);
        wstr_copy(history_path, hist_cap, hist);
        return 1;
    }

    /* Read-only install location (e.g. Program Files): use LocalAppData. */
    wchar_t local[GH_MAX_PATH];
    if (!GetEnvironmentVariableW(L"LOCALAPPDATA", local, GH_MAX_PATH) || !local[0]) {
        if (!GetEnvironmentVariableW(L"USERPROFILE", local, GH_MAX_PATH) || !local[0]) return 0;
    }
    swprintf(dl, GH_MAX_PATH, L"%ls\\GHProxyDownloader\\download", local);
    swprintf(hist, GH_MAX_PATH, L"%ls\\GHProxyDownloader\\history.tsv", local);
    if (!gh_ensure_dir_tree(dl)) return 0;
    wchar_t root[GH_MAX_PATH];
    swprintf(root, GH_MAX_PATH, L"%ls\\GHProxyDownloader", local);
    wstr_copy(base_dir, base_cap, root);
    wstr_copy(download_dir, dl_cap, dl);
    wstr_copy(history_path, hist_cap, hist);
    return 1;
}

/* ------------------------------------------------------------------ */
/* History persistence                                                 */
/* ------------------------------------------------------------------ */
#define HIST_MAGIC L"GHASPART-HISTORY-1"

static void tsv_escape(const wchar_t *src, wchar_t *dst, size_t cap)
{
    size_t o = 0;
    if (!src) src = L"";
    for (const wchar_t *p = src; *p && o + 2 < cap; p++) {
        switch (*p) {
        case L'\\': if (o + 2 < cap) { dst[o++] = L'\\'; dst[o++] = L'\\'; } break;
        case L'\t': dst[o++] = L'\\'; dst[o++] = L't'; break;
        case L'\n': dst[o++] = L'\\'; dst[o++] = L'n'; break;
        case L'\r': dst[o++] = L'\\'; dst[o++] = L'r'; break;
        default: dst[o++] = *p; break;
        }
    }
    dst[o] = 0;
}

static void tsv_unescape(const wchar_t *src, wchar_t *dst, size_t cap)
{
    size_t o = 0;
    for (const wchar_t *p = src; *p && o + 1 < cap; p++) {
        if (*p == L'\\' && p[1]) {
            p++;
            if (*p == L't') dst[o++] = L'\t';
            else if (*p == L'n') dst[o++] = L'\n';
            else if (*p == L'r') dst[o++] = L'\r';
            else dst[o++] = *p;
        } else {
            dst[o++] = *p;
        }
    }
    dst[o] = 0;
}

void history_init(History *h)
{
    memset(h, 0, sizeof(*h));
    h->next_id = 1;
}

void history_free(History *h)
{
    free(h->items);
    memset(h, 0, sizeof(*h));
    h->next_id = 1;
}

static int history_reserve(History *h, int need)
{
    if (need <= h->cap) return 1;
    int ncap = h->cap ? h->cap * 2 : 32;
    while (ncap < need) ncap *= 2;
    HistoryItem *ni = (HistoryItem *)realloc(h->items, (size_t)ncap * sizeof(HistoryItem));
    if (!ni) return 0;
    h->items = ni;
    h->cap = ncap;
    return 1;
}

HistoryItem *history_add(History *h, const HistoryItem *item)
{
    if (h->count >= GH_MAX_HISTORY) {
        memmove(h->items, h->items + 1, (size_t)(h->count - 1) * sizeof(HistoryItem));
        h->count--;
    }
    if (!history_reserve(h, h->count + 1)) return NULL;
    HistoryItem *dst = &h->items[h->count++];
    *dst = *item;
    if (dst->id <= 0) dst->id = h->next_id++;
    else if (dst->id >= h->next_id) h->next_id = dst->id + 1;
    return dst;
}

int history_index_of(const History *h, int id)
{
    for (int i = 0; i < h->count; i++) if (h->items[i].id == id) return i;
    return -1;
}

HistoryItem *history_find(History *h, int id)
{
    int i = history_index_of(h, id);
    return i >= 0 ? &h->items[i] : NULL;
}

void history_remove_at(History *h, int index)
{
    if (index < 0 || index >= h->count) return;
    memmove(h->items + index, h->items + index + 1, (size_t)(h->count - index - 1) * sizeof(HistoryItem));
    h->count--;
}

void history_load(History *h, const wchar_t *path)
{
    FILE *f = _wfopen(path, L"rb");
    if (!f) return;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz <= 0 || sz > 16 * 1024 * 1024) { fclose(f); return; }
    char *buf = (char *)malloc((size_t)sz + 1);
    if (!buf) { fclose(f); return; }
    size_t got = fread(buf, 1, (size_t)sz, f);
    buf[got] = 0;
    fclose(f);

    int first = 1;
    char *line = buf;
    while (line && *line) {
        char *nl = strchr(line, '\n');
        if (nl) *nl = 0;
        size_t ll = strlen(line);
        if (ll > 0 && line[ll - 1] == '\r') line[ll - 1] = 0;
        if (first) {
            first = 0;
            if (strncmp(line, "GHASPART-HISTORY-1", 18) == 0) { line = nl ? nl + 1 : NULL; continue; }
        }
        if (*line) {
            wchar_t wline[12288];
            gh_utf8_to_wide(line, wline, 12288);
            wchar_t *fields[11];
            int nf = 0;
            wchar_t *p = wline;
            while (nf < 11) {
                fields[nf++] = p;
                wchar_t *tab = wcschr(p, L'\t');
                if (!tab) break;
                *tab = 0;
                p = tab + 1;
            }
            if (nf >= 10) {
                HistoryItem it;
                memset(&it, 0, sizeof(it));
                it.id = _wtoi(fields[0]);
                wchar_t tmp[GH_MAX_URL + 512];
                tsv_unescape(fields[1], tmp, GH_MAX_URL); wstr_copy(it.url, GH_MAX_URL, tmp);
                tsv_unescape(fields[2], tmp, GH_MAX_NAME); wstr_copy(it.filename, GH_MAX_NAME, tmp);
                tsv_unescape(fields[3], tmp, GH_MAX_PATH); wstr_copy(it.path, GH_MAX_PATH, tmp);
                tsv_unescape(fields[4], tmp, 128); wstr_copy(it.mirror, 128, tmp);
                it.size = _wcstoui64(fields[5], NULL, 10);
                it.downloaded = _wcstoui64(fields[6], NULL, 10);
                it.status = _wtoi(fields[7]);
                it.time_ms = _wcstoi64(fields[8], NULL, 10);
                it.threads = _wtoi(fields[9]);
                if (nf >= 11) {
                    tsv_unescape(fields[10], tmp, 256);
                    wstr_copy(it.error, 256, tmp);
                }
                if (it.id <= 0 || !it.url[0] || !it.filename[0]) { line = nl ? nl + 1 : NULL; continue; }
                if (it.threads < 1) it.threads = 1;
                if (it.threads > 16) it.threads = 16;
                /* Anything that was running when the app closed can be resumed. */
                if (it.status == HS_DOWNLOADING) {
                    it.status = HS_INTERRUPTED;
                    if (!it.error[0]) wstr_copy(it.error, 256, L"上次下载被中断，可点击“重试下载”继续");
                }
                if (history_add(h, &it)) { /* id preserved */ }
            }
        }
        line = nl ? nl + 1 : NULL;
    }
    free(buf);
}

int history_save(const History *h, const wchar_t *path)
{
    wchar_t tmp[GH_MAX_PATH];
    swprintf(tmp, GH_MAX_PATH, L"%ls.tmp", path);
    FILE *f = _wfopen(tmp, L"wb");
    if (!f) return 0;
    fputs("GHASPART-HISTORY-1\n", f);
    wchar_t *line = (wchar_t *)malloc(32768 * sizeof(wchar_t));
    char *u8 = (char *)malloc(32768 * 3);
    if (!line || !u8) { free(line); free(u8); fclose(f); _wremove(tmp); return 0; }

    for (int i = 0; i < h->count; i++) {
        const HistoryItem *it = &h->items[i];
        wchar_t f1[GH_MAX_URL * 2], f2[GH_MAX_NAME * 2], f3[GH_MAX_PATH * 2], f4[300], f5[600];
        tsv_escape(it->url, f1, GH_MAX_URL * 2);
        tsv_escape(it->filename, f2, GH_MAX_NAME * 2);
        tsv_escape(it->path, f3, GH_MAX_PATH * 2);
        tsv_escape(it->mirror, f4, 300);
        tsv_escape(it->error, f5, 600);
        swprintf(line, 32768, L"%d\t%ls\t%ls\t%ls\t%ls\t%llu\t%llu\t%d\t%lld\t%d\t%ls\n",
                 it->id, f1, f2, f3, f4, it->size, it->downloaded, it->status,
                 (long long)it->time_ms, it->threads, f5);
        line[32767] = 0;
        gh_wide_to_utf8(line, u8, 32768 * 3 - 1);
        fputs(u8, f);
    }
    free(line);
    free(u8);
    fclose(f);
    return MoveFileExW(tmp, path, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
}

/* ------------------------------------------------------------------ */
/* Partial download metadata helpers                                   */
/* ------------------------------------------------------------------ */
int gh_meta_matches(const wchar_t *meta_path, const wchar_t *canonical)
{
    FILE *f = _wfopen(meta_path, L"rb");
    if (!f) return 0;
    char buf[GH_MAX_URL * 3 + 128];
    size_t got = fread(buf, 1, sizeof(buf) - 1, f);
    fclose(f);
    buf[got] = 0;
    if (strncmp(buf, "GHASPART1\n", 10) != 0) return 0;
    char *u = strstr(buf, "\nurl=");
    if (!u) return 0;
    u += 5;
    char *e = strchr(u, '\n');
    if (!e) return 0;
    *e = 0;
    wchar_t wurl[GH_MAX_URL];
    gh_utf8_to_wide(u, wurl, GH_MAX_URL);
    return wcscmp(wurl, canonical) == 0;
}
