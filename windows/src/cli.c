/*
 * cli.c - command-line mode for GHProxyDownloader (Windows C edition).
 *
 * Single-line usage:
 *   GHProxyDownloader.exe <github-url> [-o file|dir] [-d dir] [-t threads]
 *                          [-m auto|direct|<mirror>] [--no-history] [-q]
 *
 * When no option chooses a route, all 35 routes (GitHub direct + 34 mirrors)
 * are speed-tested concurrently and the fastest working route is used.
 */
#include "common.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include <wctype.h>

#define EXIT_OK        0
#define EXIT_RUNTIME   1
#define EXIT_USAGE     2
#define EXIT_DL_FAIL   3
#define EXIT_NO_ROUTE  4
#define EXIT_CANCELED  130

typedef struct {
    const wchar_t *url;
    const wchar_t *out;
    const wchar_t *dir;
    const wchar_t *mirror;
    int threads;
    int no_history;
    int quiet;
    int gui;
    int list_routes;
    int show_help;
    int show_version;
} CliArgs;

/* ------------------------------------------------------------------ */
/* Console / redirected output                                         */
/* ------------------------------------------------------------------ */
static HANDLE g_out = INVALID_HANDLE_VALUE;
static HANDLE g_err = INVALID_HANDLE_VALUE;
static int g_out_con = 0;
static int g_err_con = 0;
static int g_quiet = 0;
static int g_progress_width = 0;
static int g_progress_open = 0;
static volatile LONG g_cancel = 0;
static volatile LONG g_cancel_hits = 0;
static SpeedJob *g_active_speed = NULL;
static DownloadJob *g_active_dl = NULL;

static DWORD handle_type(HANDLE h)
{
    if (!h || h == INVALID_HANDLE_VALUE) return FILE_TYPE_UNKNOWN;
    return GetFileType(h);
}

static void init_std_handles(void)
{
    g_out = GetStdHandle(STD_OUTPUT_HANDLE);
    g_err = GetStdHandle(STD_ERROR_HANDLE);
    if (handle_type(g_out) == FILE_TYPE_UNKNOWN || handle_type(g_err) == FILE_TYPE_UNKNOWN) {
        if (AttachConsole(ATTACH_PARENT_PROCESS)) {
            if (handle_type(g_out) == FILE_TYPE_UNKNOWN) {
                HANDLE h = CreateFileW(L"CONOUT$", GENERIC_WRITE,
                                       FILE_SHARE_WRITE | FILE_SHARE_READ, NULL,
                                       OPEN_EXISTING, 0, NULL);
                if (h != INVALID_HANDLE_VALUE) g_out = h;
            }
            if (handle_type(g_err) == FILE_TYPE_UNKNOWN) {
                HANDLE h = CreateFileW(L"CONOUT$", GENERIC_WRITE,
                                       FILE_SHARE_WRITE | FILE_SHARE_READ, NULL,
                                       OPEN_EXISTING, 0, NULL);
                if (h != INVALID_HANDLE_VALUE) g_err = h;
            }
        }
    }
    DWORD mode = 0;
    g_out_con = handle_type(g_out) != FILE_TYPE_UNKNOWN && GetConsoleMode(g_out, &mode);
    g_err_con = handle_type(g_err) != FILE_TYPE_UNKNOWN && GetConsoleMode(g_err, &mode);
    if (handle_type(g_err) == FILE_TYPE_UNKNOWN) {
        g_err = g_out;
        g_err_con = g_out_con;
    }
}

static void write_wide(HANDLE h, int is_con, const wchar_t *s)
{
    if (handle_type(h) == FILE_TYPE_UNKNOWN || !s || !*s) return;
    if (is_con) {
        size_t len = wcslen(s);
        size_t off = 0;
        while (off < len) {
            DWORD chunk = (DWORD)((len - off) > 4000 ? 4000 : (len - off));
            DWORD written = 0;
            if (!WriteConsoleW(h, s + off, chunk, &written, NULL) || written == 0) break;
            off += written;
        }
    } else {
        int need = WideCharToMultiByte(CP_UTF8, 0, s, -1, NULL, 0, NULL, NULL);
        if (need <= 1) return;
        char *buf = (char *)malloc((size_t)need);
        if (!buf) return;
        WideCharToMultiByte(CP_UTF8, 0, s, -1, buf, need, NULL, NULL);
        int len = need - 1, off = 0;
        while (off < len) {
            DWORD written = 0;
            if (!WriteFile(h, buf + off, (DWORD)(len - off), &written, NULL) || written == 0) break;
            off += (int)written;
        }
        free(buf);
    }
}

static void out_va(HANDLE h, int is_con, const wchar_t *fmt, va_list ap)
{
    wchar_t buf[4096];
    int n = vswprintf(buf, 4096, fmt, ap);
    if (n < 0) buf[4095] = 0;
    write_wide(h, is_con, buf);
}

static void cli_out(const wchar_t *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    out_va(g_out, g_out_con, fmt, ap);
    va_end(ap);
}

static void cli_err(const wchar_t *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    out_va(g_err, g_err_con, fmt, ap);
    va_end(ap);
}

/* In-place progress line; only used when stdout is a real console. */
static void progress_line(const wchar_t *text)
{
    if (!g_out_con || g_quiet) return;
    wchar_t buf[512];
    size_t len = wcslen(text);
    if (len > 300) len = 300;
    buf[0] = L'\r';
    wmemcpy(buf + 1, text, len);
    size_t pos = 1 + len;
    int pad = g_progress_width - (int)len;
    while (pad-- > 0 && pos < 500) buf[pos++] = L' ';
    buf[pos] = 0;
    g_progress_width = (int)len;
    write_wide(g_out, g_out_con, buf);
    g_progress_open = 1;
}

static void progress_end(void)
{
    if (g_out_con && g_progress_open) {
        write_wide(g_out, g_out_con, L"\n");
        g_progress_open = 0;
        g_progress_width = 0;
    }
}

static BOOL WINAPI cli_ctrl_handler(DWORD type)
{
    if (type == CTRL_C_EVENT || type == CTRL_BREAK_EVENT || type == CTRL_CLOSE_EVENT) {
        if (InterlockedIncrement(&g_cancel_hits) == 1) {
            InterlockedExchange(&g_cancel, 1);
            return TRUE;
        }
        return FALSE;
    }
    return FALSE;
}

/* ------------------------------------------------------------------ */
/* Small path helpers                                                  */
/* ------------------------------------------------------------------ */
static int to_abs_path(const wchar_t *in, wchar_t *out, size_t cap)
{
    DWORD n = GetFullPathNameW(in, (DWORD)cap, out, NULL);
    return n > 0 && n < (DWORD)cap;
}

static void strip_trailing_seps(wchar_t *p)
{
    size_t n = wcslen(p);
    while (n > 3 && (p[n - 1] == L'\\' || p[n - 1] == L'/')) p[--n] = 0;
    if (n == 3 && p[1] == L':' && (p[2] == L'\\' || p[2] == L'/')) return;
}

static const wchar_t *path_basename_w(const wchar_t *p)
{
    const wchar_t *b = p;
    for (const wchar_t *q = p; *q; q++) {
        if (*q == L'\\' || *q == L'/') b = q + 1;
    }
    return b;
}

/* Resolve -o / -d / default into a full final file path. */
static int cli_resolve_output(const wchar_t *opt_out, const wchar_t *opt_dir,
                              const wchar_t *default_dir, const wchar_t *filename,
                              wchar_t *final_path, size_t cap,
                              wchar_t *err, size_t errcap)
{
    wchar_t full[GH_MAX_PATH];
    if (opt_out && opt_dir) {
        swprintf(err, errcap, L"-o 与 -d 不能同时指定");
        return 0;
    }
    if (opt_out) {
        if (!to_abs_path(opt_out, full, GH_MAX_PATH)) {
            swprintf(err, errcap, L"输出路径无效：%ls", opt_out);
            return 0;
        }
        DWORD attr = GetFileAttributesW(full);
        size_t len = wcslen(full);
        int is_dir = (attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY));
        if (attr == INVALID_FILE_ATTRIBUTES && len > 0 &&
            (full[len - 1] == L'\\' || full[len - 1] == L'/')) {
            is_dir = 1;
        }
        if (is_dir) {
            strip_trailing_seps(full);
            if (!gh_ensure_dir_tree(full)) {
                swprintf(err, errcap, L"无法创建输出目录：%ls", full);
                return 0;
            }
            int n = swprintf(final_path, cap, L"%ls\\%ls", full, filename);
            if (n < 0 || (size_t)n >= cap) {
                swprintf(err, errcap, L"输出路径过长");
                return 0;
            }
            return 1;
        }
        /* File path: make sure the parent directory exists. */
        wchar_t parent[GH_MAX_PATH];
        wcsncpy(parent, full, GH_MAX_PATH - 1);
        parent[GH_MAX_PATH - 1] = 0;
        wchar_t *slash = wcsrchr(parent, L'\\');
        wchar_t *slash2 = wcsrchr(parent, L'/');
        if (slash2 && (!slash || slash2 > slash)) slash = slash2;
        if (slash && slash != parent) {
            *slash = 0;
            if (parent[0] && !(wcslen(parent) == 2 && parent[1] == L':')) {
                if (!gh_ensure_dir_tree(parent)) {
                    swprintf(err, errcap, L"无法创建输出目录：%ls", parent);
                    return 0;
                }
            }
        }
        if (wcslen(full) + 1 > cap) {
            swprintf(err, errcap, L"输出路径过长");
            return 0;
        }
        wcscpy(final_path, full);
        return 1;
    }
    if (opt_dir) {
        if (!to_abs_path(opt_dir, full, GH_MAX_PATH)) {
            swprintf(err, errcap, L"输出目录无效：%ls", opt_dir);
            return 0;
        }
        strip_trailing_seps(full);
        if (!gh_ensure_dir_tree(full)) {
            swprintf(err, errcap, L"无法创建输出目录：%ls", full);
            return 0;
        }
        int n = swprintf(final_path, cap, L"%ls\\%ls", full, filename);
        if (n < 0 || (size_t)n >= cap) {
            swprintf(err, errcap, L"输出路径过长");
            return 0;
        }
        return 1;
    }
    int n = swprintf(final_path, cap, L"%ls\\%ls", default_dir, filename);
    if (n < 0 || (size_t)n >= cap) {
        swprintf(err, errcap, L"输出路径过长");
        return 0;
    }
    return 1;
}

/* ------------------------------------------------------------------ */
/* Option parsing                                                      */
/* ------------------------------------------------------------------ */
static int opt_is(const wchar_t *arg, const wchar_t *name, const wchar_t *long_name)
{
    return _wcsicmp(arg, name) == 0 || (long_name && _wcsicmp(arg, long_name) == 0);
}

static int parse_int_range(const wchar_t *s, int lo, int hi, int *out)
{
    if (!s || !*s) return 0;
    wchar_t *end = NULL;
    long v = wcstol(s, &end, 10);
    if (!end || *end != 0 || v < lo || v > hi) return 0;
    *out = (int)v;
    return 1;
}

static int parse_cli_args(int argc, wchar_t **argv, CliArgs *a)
{
    int positional_only = 0;
    for (int i = 1; i < argc; i++) {
        wchar_t *raw = argv[i];
        wchar_t namebuf[64];
        const wchar_t *arg = raw;
        const wchar_t *inline_val = NULL;

        if (!positional_only && raw[0] == L'-' && raw[1] == L'-') {
            const wchar_t *eq = wcschr(raw, L'=');
            if (eq) {
                size_t len = (size_t)(eq - raw);
                if (len >= 64) {
                    cli_err(L"无效参数：%ls\n", raw);
                    return -1;
                }
                wmemcpy(namebuf, raw, len);
                namebuf[len] = 0;
                arg = namebuf;
                inline_val = eq + 1;
            }
        }

        if (!positional_only && arg[0] == L'-' && arg[1] != 0) {
            if (wcscmp(arg, L"--") == 0) {
                positional_only = 1;
                continue;
            }
            const wchar_t *val = NULL;
            if (opt_is(arg, L"-h", L"--help") || _wcsicmp(arg, L"/?") == 0) {
                a->show_help = 1;
            } else if (opt_is(arg, L"-V", L"--version")) {
                a->show_version = 1;
            } else if (_wcsicmp(arg, L"--list-routes") == 0) {
                a->list_routes = 1;
            } else if (_wcsicmp(arg, L"--gui") == 0) {
                a->gui = 1;
            } else if (_wcsicmp(arg, L"--no-history") == 0) {
                a->no_history = 1;
            } else if (opt_is(arg, L"-q", L"--quiet")) {
                a->quiet = 1;
            } else if (opt_is(arg, L"-o", L"--output") || _wcsicmp(arg, L"--out") == 0) {
                val = inline_val ? inline_val : (i + 1 < argc ? argv[++i] : NULL);
                if (!val || !*val) {
                    cli_err(L"参数 %ls 需要一个值（输出文件或目录）\n", raw);
                    return -1;
                }
                a->out = val;
            } else if (opt_is(arg, L"-d", L"--dir")) {
                val = inline_val ? inline_val : (i + 1 < argc ? argv[++i] : NULL);
                if (!val || !*val) {
                    cli_err(L"参数 %ls 需要一个值（输出目录）\n", raw);
                    return -1;
                }
                a->dir = val;
            } else if (opt_is(arg, L"-t", L"--threads")) {
                val = inline_val ? inline_val : (i + 1 < argc ? argv[++i] : NULL);
                if (!parse_int_range(val, 1, 16, &a->threads)) {
                    cli_err(L"参数 %ls 需要 1-16 之间的整数（收到：%ls）\n", raw, val ? val : L"空");
                    return -1;
                }
            } else if (opt_is(arg, L"-m", L"--mirror")) {
                val = inline_val ? inline_val : (i + 1 < argc ? argv[++i] : NULL);
                if (!val || !*val) {
                    cli_err(L"参数 %ls 需要一个值（auto / direct / 站点域名或编号）\n", raw);
                    return -1;
                }
                a->mirror = val;
            } else if (opt_is(arg, L"-u", L"--url")) {
                val = inline_val ? inline_val : (i + 1 < argc ? argv[++i] : NULL);
                if (!val || !*val) {
                    cli_err(L"参数 %ls 需要一个值（GitHub 链接）\n", raw);
                    return -1;
                }
                if (a->url) {
                    cli_err(L"只能指定一个 GitHub 链接\n");
                    return -1;
                }
                a->url = val;
            } else {
                cli_err(L"未知参数：%ls\n请使用 --help 查看用法。\n", raw);
                return -1;
            }
        } else {
            if (a->url) {
                cli_err(L"只能指定一个 GitHub 链接（多余参数：%ls）\n", raw);
                return -1;
            }
            a->url = raw;
        }
    }
    return 0;
}

/* Normalize mirror token: trim, lowercase, strip scheme and trailing '/'. */
static void norm_token(const wchar_t *in, wchar_t *out, size_t cap)
{
    while (*in == L' ' || *in == L'\t') in++;
    size_t n = wcslen(in);
    while (n > 0 && (in[n - 1] == L' ' || in[n - 1] == L'\t')) n--;
    if (n >= cap) n = cap - 1;
    wmemcpy(out, in, n);
    out[n] = 0;
    for (size_t i = 0; i < n; i++) out[i] = (wchar_t)towlower(out[i]);
    if (wcsncmp(out, L"https://", 8) == 0) {
        wmemmove(out, out + 8, wcslen(out + 8) + 1);
    } else if (wcsncmp(out, L"http://", 7) == 0) {
        wmemmove(out, out + 7, wcslen(out + 7) + 1);
    }
    size_t m = wcslen(out);
    while (m > 0 && out[m - 1] == L'/') out[--m] = 0;
}

/* Returns 1 on success; *route = -2 means "auto". */
static int parse_mirror_arg(const wchar_t *arg, int *route)
{
    wchar_t tok[256];
    norm_token(arg, tok, 256);
    if (!tok[0]) return 0;
    if (wcscmp(tok, L"auto") == 0) {
        *route = -2;
        return 1;
    }
    if (wcscmp(tok, L"direct") == 0 || wcscmp(tok, L"直连") == 0 ||
        wcscmp(tok, L"github") == 0 || wcscmp(tok, L"github.com") == 0 ||
        wcscmp(tok, L"直连github") == 0) {
        *route = GH_ROUTE_DIRECT;
        return 1;
    }
    int is_num = 1;
    for (const wchar_t *p = tok; *p; p++) {
        if (*p < L'0' || *p > L'9') {
            is_num = 0;
            break;
        }
    }
    if (is_num) {
        long v = wcstol(tok, NULL, 10);
        if (v >= 0 && v < GH_ROUTE_COUNT) {
            *route = (int)v;
            return 1;
        }
        return 0;
    }
    for (int i = 0; i < GH_MIRROR_COUNT; i++) {
        wchar_t name[256], prefix[256];
        norm_token(g_mirrors[i].name, name, 256);
        norm_token(g_mirrors[i].prefix, prefix, 256);
        if (wcscmp(tok, name) == 0 || wcscmp(tok, prefix) == 0) {
            *route = i;
            return 1;
        }
    }
    return 0;
}

/* ------------------------------------------------------------------ */
/* Help / version / routes                                             */
/* ------------------------------------------------------------------ */
static void print_usage(void)
{
    cli_out(L"GitHub 加速下载器 v%ls（Windows 命令行模式）\n\n", GH_APP_VERSION);
    cli_out(L"用法：\n");
    cli_out(L"  GHProxyDownloader.exe                        打开图形界面\n");
    cli_out(L"  GHProxyDownloader.exe <GitHub链接> [选项]    自动测速、自动选最快线路并下载\n");
    cli_out(L"  GHProxyDownloader.exe --gui [GitHub链接]     打开图形界面并预填链接\n\n");
    cli_out(L"选项：\n");
    cli_out(L"  -o, --output <文件或目录>  输出位置：已存在的目录或以 \\ 结尾视为目录（保存为\n");
    cli_out(L"                             目录\\文件名），否则视为文件路径；父目录会自动创建\n");
    cli_out(L"  -d, --dir <目录>           输出目录（不存在会自动创建，文件名由链接解析得到）\n");
    cli_out(L"  -t, --threads <1-16>       下载线程数（默认 8）\n");
    cli_out(L"  -m, --mirror <线路>        指定线路：auto（默认，自动测速选最快）、direct（GitHub\n");
    cli_out(L"                             直连，不使用加速站点）、或站点域名/编号（见 --list-routes）\n");
    cli_out(L"      --no-history           不写入下载历史\n");
    cli_out(L"  -q, --quiet                精简输出\n");
    cli_out(L"      --list-routes          列出 GitHub 直连与 %d 个加速站点\n", GH_MIRROR_COUNT);
    cli_out(L"  -h, --help                 显示本帮助\n");
    cli_out(L"  -V, --version              显示版本\n\n");
    cli_out(L"说明：\n");
    cli_out(L"  省略 -m（或 -m auto）时，会对 GitHub 直连 + %d 个加速站点共 %d 条线路并发测速，\n",
            GH_MIRROR_COUNT, GH_ROUTE_COUNT);
    cli_out(L"  自动选择最快且可用的线路下载；-m direct 表示不使用任何加速站点。\n");
    cli_out(L"  默认保存到程序所在目录的 download 子目录；取消或中断后重新运行同一命令可断点续传。\n\n");
    cli_out(L"示例：\n");
    cli_out(L"  GHProxyDownloader.exe https://github.com/jqlang/jq/releases/download/jq-1.7.1/jq-windows-amd64.exe -o D:\\downloads\\jq.exe\n");
    cli_out(L"  GHProxyDownloader.exe https://github.com/jqlang/jq/releases/download/jq-1.7.1/jq-linux-amd64 -d D:\\downloads -t 16\n");
    cli_out(L"  GHProxyDownloader.exe https://github.com/jqlang/jq/releases/download/jq-1.7.1/jq-linux-amd64\n");
    cli_out(L"  GHProxyDownloader.exe https://github.com/jqlang/jq/releases/download/jq-1.7.1/jq-linux-amd64 -m direct\n");
    cli_out(L"  GHProxyDownloader.exe https://github.com/jqlang/jq/releases/download/jq-1.7.1/jq-linux-amd64 -m gh.monlor.com -o jq\n\n");
    cli_out(L"退出码：0 成功 · 1 运行错误 · 2 参数/链接错误 · 3 下载失败 · 4 无可用线路 · 130 已取消\n");
}

static void print_routes(void)
{
    cli_out(L"内置线路（共 %d 条：%d 个加速站点 + GitHub 直连）：\n",
            GH_ROUTE_COUNT, GH_MIRROR_COUNT);
    for (int i = 0; i < GH_ROUTE_COUNT; i++) {
        cli_out(L"  %2d  %ls\n", i, gh_route_name(i));
    }
    cli_out(L"\n配合 -m 使用编号（0-%d）或站点域名；-m direct 等同于 %d（GitHub 直连，不使用加速站点）。\n",
            GH_ROUTE_COUNT - 1, GH_ROUTE_DIRECT);
}

/* ------------------------------------------------------------------ */
/* Speed test: test all 35 routes, sort, pick fastest                  */
/* ------------------------------------------------------------------ */
static int cli_run_speed_test(const wchar_t *canonical, int *best_route, double *best_speed)
{
    SpeedJob sj;
    speed_init(&sj);
    g_active_speed = &sj;
    if (!speed_start(&sj, NULL, canonical)) {
        g_active_speed = NULL;
        speed_destroy(&sj);
        cli_err(L"错误：测速启动失败\n");
        return 0;
    }
    if (!g_quiet) {
        cli_out(L"正在自动测速：GitHub 直连 + %d 个加速站点（共 %d 条线路，最多 10 条并发，每条采样前 512 KB）…\n",
                GH_MIRROR_COUNT, GH_ROUTE_COUNT);
    }
    int last_done = -1, last_printed = -1;
    for (;;) {
        if (g_cancel) speed_cancel(&sj);
        int done;
        EnterCriticalSection(&sj.cs);
        done = GH_ROUTE_COUNT - sj.done_count;
        LeaveCriticalSection(&sj.cs);
        if (done < 0) done = 0;
        if (done >= GH_ROUTE_COUNT) break;
        if (!g_quiet && done != last_done) {
            last_done = done;
            wchar_t line[128];
            swprintf(line, 128, L"测速进度：%d / %d 条线路已完成", done, GH_ROUTE_COUNT);
            if (g_out_con) {
                progress_line(line);
            } else if (done >= last_printed + 5) {
                cli_out(L"%ls\n", line);
                last_printed = done;
            }
        }
        Sleep(80);
    }
    if (!g_quiet && g_out_con) {
        wchar_t line[128];
        swprintf(line, 128, L"测速进度：%d / %d 条线路已完成", GH_ROUTE_COUNT, GH_ROUTE_COUNT);
        progress_line(line);
        progress_end();
    }
    speed_join(&sj);
    g_active_speed = NULL;

    if (g_cancel) {
        speed_destroy(&sj);
        cli_err(L"已取消测速。\n");
        return -1;
    }

    int ok[GH_ROUTE_COUNT], bad[GH_ROUTE_COUNT];
    int nok = 0, nbad = 0;
    for (int i = 0; i < GH_ROUTE_COUNT; i++) {
        if (sj.res[i].state == 2) ok[nok++] = i;
        else bad[nbad++] = i;
    }
    /* Working routes: speed descending; tie -> smaller route index first. */
    for (int i = 1; i < nok; i++) {
        int v = ok[i], j = i - 1;
        double sv = sj.res[v].speed_mbps;
        while (j >= 0) {
            double su = sj.res[ok[j]].speed_mbps;
            if (su > sv || (su == sv && ok[j] < v)) break;
            ok[j + 1] = ok[j];
            j--;
        }
        ok[j + 1] = v;
    }
    /* Failed routes already in ascending route index order (bad by index). */

    if (!g_quiet) {
        cli_out(L"测速结果（按速度降序）：\n");
        int rank = 1;
        for (int i = 0; i < nok; i++) {
            const SpeedResult *r = &sj.res[ok[i]];
            if (r->speed_mbps < 0) {
                cli_out(L"  %2d. %-28ls 可用（空文件，0 字节）\n", rank++, gh_route_name(ok[i]));
            } else {
                cli_out(L"  %2d. %-28ls %6.2f MB/s   延迟 %5d ms\n",
                        rank++, gh_route_name(ok[i]), r->speed_mbps, r->latency_ms);
            }
        }
        for (int i = 0; i < nbad; i++) {
            const SpeedResult *r = &sj.res[bad[i]];
            cli_out(L"   --. %-28ls 失败：%ls\n", gh_route_name(bad[i]),
                    r->error[0] ? r->error : L"不可用");
        }
    }

    int found = 0;
    if (nok > 0) {
        int best = ok[0];
        *best_route = best;
        *best_speed = sj.res[best].speed_mbps;
        found = 1;
        if (!g_quiet) {
            cli_out(L"测速完成：%d / %d 条线路可用，已自动选择最快线路 %ls（%.2f MB/s）\n",
                    nok, GH_ROUTE_COUNT, gh_route_name(best), sj.res[best].speed_mbps);
        } else {
            cli_out(L"最快线路：%ls（%.2f MB/s，%d / %d 可用）\n",
                    gh_route_name(best), sj.res[best].speed_mbps, nok, GH_ROUTE_COUNT);
        }
    } else {
        cli_err(L"错误：GitHub 直连与 %d 个加速站点均不可用，无法下载（请检查网络后重试）\n",
                GH_MIRROR_COUNT);
    }
    speed_destroy(&sj);
    return found;
}

/* ------------------------------------------------------------------ */
/* Download with history + progress                                    */
/* ------------------------------------------------------------------ */
static int cli_run_download(const wchar_t *canonical, const wchar_t *final_path,
                            int route, int threads, int auto_route,
                            int use_history, const wchar_t *hist_path)
{
    const wchar_t *filename = path_basename_w(final_path);

    History hist;
    history_init(&hist);
    int hist_id = 0;
    if (use_history) {
        history_load(&hist, hist_path);
        HistoryItem it;
        memset(&it, 0, sizeof(it));
        wcsncpy(it.url, canonical, GH_MAX_URL - 1);
        wcsncpy(it.filename, filename, GH_MAX_NAME - 1);
        wcsncpy(it.path, final_path, GH_MAX_PATH - 1);
        wcsncpy(it.mirror, gh_route_name(route), 127);
        it.size = 0;
        it.downloaded = 0;
        it.status = HS_DOWNLOADING;
        it.time_ms = (long long)gh_now_ms();
        it.threads = threads;
        HistoryItem *added = history_add(&hist, &it);
        if (added) {
            hist_id = added->id;
            history_save(&hist, hist_path);
        }
    }

    wchar_t part_path[GH_MAX_PATH], meta_path[GH_MAX_PATH];
    swprintf(part_path, GH_MAX_PATH, L"%ls.ghdl.part", final_path);
    swprintf(meta_path, GH_MAX_PATH, L"%ls.ghdl.meta", final_path);
    int resumable = (GetFileAttributesW(part_path) != INVALID_FILE_ATTRIBUTES) &&
                    gh_meta_matches(meta_path, canonical);

    if (!g_quiet) {
        cli_out(L"下载文件：%ls\n", filename);
        cli_out(L"使用线路：%ls（%ls）\n", gh_route_name(route),
                auto_route ? L"自动测速选最快" : L"指定线路，跳过测速");
        cli_out(L"下载线程：%d\n", threads);
        cli_out(L"保存到：%ls\n", final_path);
        if (resumable) cli_out(L"检测到未完成的下载进度，将从断点继续（断点续传）…\n");
    } else if (resumable) {
        cli_out(L"断点续传：%ls\n", final_path);
    }

    DownloadJob job;
    download_init(&job);
    g_active_dl = &job;

    DownloadRequest req;
    memset(&req, 0, sizeof(req));
    req.history_id = hist_id;
    req.route_index = route;
    wcsncpy(req.canonical, canonical, GH_MAX_URL - 1);
    wcsncpy(req.route_name, gh_route_name(route), 127);
    wcsncpy(req.final_path, final_path, GH_MAX_PATH - 1);
    req.threads = threads;
    req.notify_hwnd = NULL;

    if (!download_start(&job, &req)) {
        g_active_dl = NULL;
        download_destroy(&job);
        if (use_history && hist_id) {
            HistoryItem *it = history_find(&hist, hist_id);
            if (it) {
                it->status = HS_FAILED;
                wcsncpy(it->error, L"无法创建下载线程", 255);
            }
            history_save(&hist, hist_path);
        }
        history_free(&hist);
        cli_err(L"错误：下载启动失败（无法创建下载线程）\n");
        return EXIT_DL_FAIL;
    }

    int last_line_pct = -1;
    int last_pipe_pct = -1;
    DWORD last_print_tick = 0;
    DWORD last_sample_tick = GetTickCount();
    unsigned long long last_sample_done = 0;
    double smooth = 0.0;
    int printed_connect = 0;

    for (;;) {
        if (g_cancel) download_cancel(&job);
        EnterCriticalSection(&job.cs);
        int active = job.active;
        unsigned long long total = job.total, done = job.done;
        wchar_t status[160];
        wcsncpy(status, job.status, 159);
        status[159] = 0;
        LeaveCriticalSection(&job.cs);
        if (!active) break;

        DWORD now = GetTickCount();
        if (total > 0) {
            if (done > total) done = total;
            int pct = (int)(done * 100ULL / total);
            if (now - last_sample_tick >= 250) {
                unsigned long long delta = done >= last_sample_done ? done - last_sample_done : 0;
                double inst = (double)delta * 1000.0 / (double)(now - last_sample_tick);
                smooth = (smooth <= 0.0) ? inst : (smooth * 0.65 + inst * 0.35);
                last_sample_tick = now;
                last_sample_done = done;
            }
            if (!g_quiet) {
                wchar_t dTxt[32], tTxt[32];
                gh_fmt_size(done, dTxt, 32);
                gh_fmt_size(total, tTxt, 32);
                if (g_out_con) {
                    if (pct != last_line_pct || now - last_print_tick >= 250) {
                        wchar_t line[220];
                        swprintf(line, 220, L"下载中：%d%% · %ls / %ls · %.2f MB/s",
                                 pct, dTxt, tTxt, smooth / 1000000.0);
                        progress_line(line);
                        last_line_pct = pct;
                        last_print_tick = now;
                    }
                } else if (pct >= last_pipe_pct + 5 || pct == 100 || now - last_print_tick >= 3000) {
                    cli_out(L"下载中：%d%% · %ls / %ls · %.2f MB/s\n",
                            pct, dTxt, tTxt, smooth / 1000000.0);
                    last_pipe_pct = pct;
                    last_print_tick = now;
                }
            }
        } else if (!g_quiet) {
            if (g_out_con) {
                progress_line(status[0] ? status : L"正在连接并解析文件信息…");
            } else if (!printed_connect || now - last_print_tick >= 2000) {
                cli_out(L"%ls\n", status[0] ? status : L"正在连接并解析文件信息…");
                last_print_tick = now;
                printed_connect = 1;
            }
        }
        Sleep(100);
    }
    progress_end();
    download_join(&job);
    g_active_dl = NULL;

    EnterCriticalSection(&job.cs);
    int result = job.result;
    unsigned long long total = job.total, done = job.done;
    DWORD start_tick = job.start_tick, end_tick = job.end_tick;
    wchar_t err[512];
    wcsncpy(err, job.error, 511);
    err[511] = 0;
    LeaveCriticalSection(&job.cs);
    if (done > total && total > 0) done = total;

    if (use_history && hist_id) {
        HistoryItem *it = history_find(&hist, hist_id);
        if (it) {
            it->size = total;
            it->downloaded = (result == 1) ? total : done;
            it->time_ms = (long long)gh_now_ms();
            if (result == 1) {
                it->status = HS_COMPLETED;
                it->error[0] = 0;
            } else if (result == 3) {
                it->status = HS_CANCELED;
                wcsncpy(it->error, L"已取消，重新运行同一命令可继续下载（断点续传）", 255);
            } else {
                it->status = HS_FAILED;
                wcsncpy(it->error, err[0] ? err : L"下载失败，请重试", 255);
            }
        }
        history_save(&hist, hist_path);
    }

    int rc = EXIT_DL_FAIL;
    double secs = (end_tick > start_tick) ? (double)(end_tick - start_tick) / 1000.0 : 0.0;
    if (result == 1) {
        wchar_t sizeTxt[32];
        gh_fmt_size(total, sizeTxt, 32);
        double avg = secs > 0.0 ? (double)total / secs / 1000000.0 : 0.0;
        cli_out(L"下载完成：%ls（%ls，用时 %.1f 秒，平均 %.2f MB/s）\n",
                final_path, sizeTxt, secs, avg);
        if (use_history && !g_quiet) cli_out(L"已记录到下载历史：%ls\n", hist_path);
        rc = EXIT_OK;
    } else if (result == 3) {
        int pct = (total > 0) ? (int)(done * 100ULL / total) : 0;
        cli_out(L"已取消：已保留下载进度（%d%%）。重新运行同一命令可断点续传。\n", pct);
        rc = EXIT_CANCELED;
    } else {
        cli_err(L"下载失败：%ls\n", err[0] ? err : L"未知错误");
        if (total > 0 && done > 0) {
            cli_err(L"已保留进度（%d%%），重新运行同一命令可断点续传。\n",
                    (int)(done * 100ULL / total));
        }
        rc = EXIT_DL_FAIL;
    }

    download_destroy(&job);
    history_free(&hist);
    return rc;
}

/* ------------------------------------------------------------------ */
/* Entry point (called from wWinMain when arguments are present)       */
/* Returns exit code, or -1 when the GUI should be launched instead.   */
/* ------------------------------------------------------------------ */
int gh_cli_main(int argc, wchar_t **argv, wchar_t *startup_url, size_t startup_cap)
{
    CliArgs a;
    memset(&a, 0, sizeof(a));
    a.threads = 8;

    init_std_handles();
    SetConsoleCtrlHandler(cli_ctrl_handler, TRUE);

    if (parse_cli_args(argc, argv, &a) < 0) return EXIT_USAGE;
    if (a.show_help) {
        print_usage();
        return EXIT_OK;
    }
    if (a.show_version) {
        cli_out(L"GitHub 加速下载器 v%ls\n", GH_APP_VERSION);
        return EXIT_OK;
    }
    if (a.list_routes) {
        print_routes();
        return EXIT_OK;
    }
    if (a.gui) {
        if (startup_url && startup_cap) {
            startup_url[0] = 0;
            if (a.url) {
                wcsncpy(startup_url, a.url, startup_cap - 1);
                startup_url[startup_cap - 1] = 0;
            }
        }
        return -1;
    }

    g_quiet = a.quiet;
    if (!a.url || !a.url[0]) {
        cli_err(L"错误：缺少 GitHub 链接\n\n用法：GHProxyDownloader.exe <GitHub链接> [选项]（详见 --help）\n");
        return EXIT_USAGE;
    }

    int route = -2;
    if (a.mirror && !parse_mirror_arg(a.mirror, &route)) {
        cli_err(L"未知线路：%ls\n可使用 auto、direct、--list-routes 中的编号或站点域名。\n", a.mirror);
        return EXIT_USAGE;
    }
    int auto_route = (route == -2);

    ParsedLink pl;
    parse_github_input(a.url, &pl);
    if (pl.status != PARSE_OK) {
        cli_err(L"解析失败：%ls\n", pl.message[0] ? pl.message : L"无法识别的 GitHub 链接");
        return EXIT_USAGE;
    }
    if (!g_quiet) cli_out(L"已解析：%ls\n", pl.message);

    wchar_t base_dir[GH_MAX_PATH], download_dir[GH_MAX_PATH], hist_path[GH_MAX_PATH];
    if (!gh_init_app_paths(base_dir, GH_MAX_PATH, download_dir, GH_MAX_PATH,
                           hist_path, GH_MAX_PATH)) {
        wcscpy(download_dir, L"download");
        wcscpy(hist_path, L"history.tsv");
    }

    wchar_t final_path[GH_MAX_PATH], rerr[300];
    if (!cli_resolve_output(a.out, a.dir, download_dir, pl.filename,
                            final_path, GH_MAX_PATH, rerr, 300)) {
        cli_err(L"错误：%ls\n", rerr);
        return EXIT_USAGE;
    }

    double best_speed = -1.0;
    if (auto_route) {
        int best = -1;
        int sr = cli_run_speed_test(pl.canonical, &best, &best_speed);
        if (sr < 0) return EXIT_CANCELED;
        if (sr == 0) return EXIT_NO_ROUTE;
        route = best;
    } else if (!g_quiet) {
        cli_out(L"已指定线路：%ls（跳过测速）\n", gh_route_name(route));
    }

    return cli_run_download(pl.canonical, final_path, route, a.threads, auto_route,
                            a.no_history ? 0 : 1, hist_path);
}
