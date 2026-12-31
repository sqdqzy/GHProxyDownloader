/*
 * cli_test.c - console harness for the shared core and WinHTTP engine.
 * Usage:
 *   core_tests.exe parses
 *   core_tests.exe speed <github-url>
 *   core_tests.exe download <mirror-index> <github-url> <threads> <out-dir> [cancel-ms]
 */
#include "../src/common.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

static void print_w(const wchar_t *s)
{
    char buf[8192];
    gh_wide_to_utf8(s, buf, sizeof(buf));
    printf("%s", buf);
}

static int g_fail = 0;

static void expect_w(const wchar_t *label, const wchar_t *got, const wchar_t *want)
{
    int ok = wcscmp(got, want) == 0;
    if (!ok) g_fail++;
    printf("[%s] %-34ls got=", ok ? "PASS" : "FAIL", label);
    print_w(got[0] ? got : L"(empty)");
    if (!ok) { printf("  want="); print_w(want); }
    printf("\n");
}

static void parse_case(const wchar_t *name, const wchar_t *input, ParseStatus st,
                       const wchar_t *canonical, const wchar_t *filename)
{
    ParsedLink p;
    parse_github_input(input, &p);
    if (p.status != st) {
        g_fail++;
        printf("[FAIL] %-34ls status=%d want=%d msg=", name, p.status, st);
        print_w(p.message); printf("\n");
        return;
    }
    if (st == PARSE_OK) {
        expect_w(name, p.canonical, canonical);
        wchar_t label[256];
        swprintf(label, 256, L"%ls (filename)", name);
        expect_w(label, p.filename, filename);
        printf("       -> "); print_w(p.message); printf("\n");
    } else {
        printf("[PASS] %-34ls (rejected) ", name);
        print_w(p.message); printf("\n");
    }
}

static int run_parse_tests(void)
{
    parse_case(L"release asset",
               L"https://github.com/cli/cli/releases/download/v2.63.2/gh_2.63.2_windows_amd64.zip",
               PARSE_OK,
               L"https://github.com/cli/cli/releases/download/v2.63.2/gh_2.63.2_windows_amd64.zip",
               L"gh_2.63.2_windows_amd64.zip");
    parse_case(L"repo root",
               L"https://github.com/cli/cli",
               PARSE_OK,
               L"https://github.com/cli/cli/archive/HEAD.zip",
               L"cli-HEAD.zip");
    parse_case(L"repo .git",
               L"https://github.com/cli/cli.git",
               PARSE_OK,
               L"https://github.com/cli/cli/archive/HEAD.zip",
               L"cli-HEAD.zip");
    parse_case(L"shorthand owner/repo",
               L"cli/cli",
               PARSE_OK,
               L"https://github.com/cli/cli/archive/HEAD.zip",
               L"cli-HEAD.zip");
    parse_case(L"blob -> raw",
               L"https://github.com/cli/cli/blob/trunk/README.md",
               PARSE_OK,
               L"https://github.com/cli/cli/raw/trunk/README.md",
               L"README.md");
    parse_case(L"raw.githubusercontent",
               L"https://raw.githubusercontent.com/cli/cli/trunk/README.md",
               PARSE_OK,
               L"https://raw.githubusercontent.com/cli/cli/trunk/README.md",
               L"README.md");
    parse_case(L"release tag -> archive",
               L"https://github.com/cli/cli/releases/tag/v2.63.2",
               PARSE_OK,
               L"https://github.com/cli/cli/archive/refs/tags/v2.63.2.zip",
               L"cli-v2.63.2.zip");
    parse_case(L"archive refs",
               L"https://github.com/cli/cli/archive/refs/heads/trunk.zip",
               PARSE_OK,
               L"https://github.com/cli/cli/archive/refs/heads/trunk.zip",
               L"cli-trunk.zip");
    parse_case(L"tree branch",
               L"https://github.com/cli/cli/tree/trunk",
               PARSE_OK,
               L"https://github.com/cli/cli/archive/refs/heads/trunk.zip",
               L"cli-trunk.zip");
    parse_case(L"mirror prefix stripped",
               L"https://gh-proxy.com/https://github.com/cli/cli/releases/download/v2.63.2/gh_2.63.2_windows_amd64.zip",
               PARSE_OK,
               L"https://github.com/cli/cli/releases/download/v2.63.2/gh_2.63.2_windows_amd64.zip",
               L"gh_2.63.2_windows_amd64.zip");
    parse_case(L"shturl sub-path prefix stripped",
               L"https://shturl.cc/6/https://github.com/cli/cli/releases/download/v2.63.2/gh_2.63.2_windows_amd64.zip",
               PARSE_OK,
               L"https://github.com/cli/cli/releases/download/v2.63.2/gh_2.63.2_windows_amd64.zip",
               L"gh_2.63.2_windows_amd64.zip");
    parse_case(L"scheme-less host",
               L"github.com/cli/cli/releases/download/v2.63.2/gh_2.63.2_windows_amd64.zip",
               PARSE_OK,
               L"https://github.com/cli/cli/releases/download/v2.63.2/gh_2.63.2_windows_amd64.zip",
               L"gh_2.63.2_windows_amd64.zip");
    parse_case(L"encoded filename",
               L"https://github.com/owner/repo/releases/download/v1/My%20Tool%20%E4%B8%AD%E6%96%87.zip",
               PARSE_OK,
               L"https://github.com/owner/repo/releases/download/v1/My%20Tool%20%E4%B8%AD%E6%96%87.zip",
               L"My Tool 中文.zip");
    parse_case(L"trailing comma trimmed",
               L"https://github.com/cli/cli/releases/download/v2.63.2/gh_2.63.2_windows_amd64.zip,",
               PARSE_OK,
               L"https://github.com/cli/cli/releases/download/v2.63.2/gh_2.63.2_windows_amd64.zip",
               L"gh_2.63.2_windows_amd64.zip");
    parse_case(L"reject non-github host",
               L"https://example.com/a/b.zip", PARSE_INVALID, L"", L"");
    parse_case(L"reject incomplete release",
               L"https://github.com/cli/cli/releases/download/v2.63.2", PARSE_INVALID, L"", L"");
    parse_case(L"empty", L"   ", PARSE_EMPTY, L"", L"");
    parse_case(L"gist raw",
               L"https://gist.github.com/user/abc123/raw/hello.txt",
               PARSE_OK,
               L"https://gist.github.com/user/abc123/raw/hello.txt",
               L"hello.txt");
    return g_fail ? 1 : 0;
}

static HWND make_message_window(void)
{
    return CreateWindowExW(0, L"STATIC", L"core-test", 0, 0, 0, 0, 0,
                           HWND_MESSAGE, NULL, GetModuleHandleW(NULL), NULL);
}

static int run_speed(const wchar_t *input)
{
    ParsedLink p;
    parse_github_input(input, &p);
    if (p.status != PARSE_OK) { printf("parse failed: "); print_w(p.message); printf("\n"); return 2; }
    printf("canonical: "); print_w(p.canonical); printf("\n");
    printf("filename : "); print_w(p.filename); printf("\n");

    HWND hwnd = make_message_window();
    SpeedJob sj;
    speed_init(&sj);
    if (!speed_start(&sj, hwnd, p.canonical)) { printf("speed_start failed\n"); return 2; }
    int done = 0;
    while (!done) {
        MSG msg;
        while (PeekMessageW(&msg, NULL, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_APP_SPEED_DONE) done = 1;
            TranslateMessage(&msg); DispatchMessageW(&msg);
        }
        Sleep(30);
    }
    speed_join(&sj);
    int ok_count = 0;
    for (int i = 0; i < GH_ROUTE_COUNT; i++) {
        SpeedResult *r = &sj.res[i];
        printf("%2d %-30ls state=%d http=%lu speed=%7.3f MB/s lat=%5d ms sample=%llu total=%llu err=",
               i + 1, gh_route_name(i), r->state, (unsigned long)r->http_status, r->speed_mbps,
               r->latency_ms, r->sample_bytes, r->total);
        print_w(r->error);
        printf("\n");
        if (r->state == 2) ok_count++;
    }
    printf("working routes: %d / %d (including direct)\n", ok_count, GH_ROUTE_COUNT);
    speed_destroy(&sj);
    if (hwnd) DestroyWindow(hwnd);
    return ok_count > 0 ? 0 : 1;
}

static int run_download(int mirror_idx, const wchar_t *input, int threads, const wchar_t *outdir, int cancel_ms)
{
    ParsedLink p;
    parse_github_input(input, &p);
    if (p.status != PARSE_OK) { printf("parse failed: "); print_w(p.message); printf("\n"); return 2; }
    gh_ensure_dir_tree(outdir);
    wchar_t final_path[GH_MAX_PATH];
    swprintf(final_path, GH_MAX_PATH, L"%ls\\%ls", outdir, p.filename);

    HWND hwnd = make_message_window();
    DownloadJob job;
    download_init(&job);
    DownloadRequest req;
    memset(&req, 0, sizeof(req));
    req.history_id = 1;
    if (mirror_idx < 0 || mirror_idx >= GH_ROUTE_COUNT) { printf("bad route index\n"); return 2; }
    req.route_index = mirror_idx;
    wcsncpy(req.canonical, p.canonical, GH_MAX_URL - 1);
    wcsncpy(req.route_name, gh_route_name(mirror_idx), 127);
    wcsncpy(req.final_path, final_path, GH_MAX_PATH - 1);
    req.threads = threads;
    req.notify_hwnd = hwnd;
    if (!download_start(&job, &req)) { printf("download_start failed\n"); return 2; }

    printf("route=%ls\nfinal_path_len=%d\nthreads=%d cancel_ms=%d\n",
           gh_route_name(mirror_idx), (int)wcslen(final_path), threads, cancel_ms);
    ULONGLONG t0 = GetTickCount64();
    int done = 0;
    int cancel_sent = 0;
    while (!done) {
        MSG msg;
        while (PeekMessageW(&msg, NULL, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_APP_DL_DONE) done = 1;
            TranslateMessage(&msg); DispatchMessageW(&msg);
        }
        if (cancel_ms > 0 && !cancel_sent && (int)(GetTickCount64() - t0) >= cancel_ms) {
            printf("-- requesting cancel --\n");
            download_cancel(&job);
            cancel_sent = 1;
        }
        Sleep(40);
    }
    download_join(&job);
    unsigned long long ms = GetTickCount64() - t0;
    printf("result=%d status=", job.result); print_w(job.status);
    printf("\ntotal=%llu done=%llu segments=%d range=%d elapsed_ms=%llu\n",
           job.total, job.done, job.segment_count, job.range_supported, ms);
    printf("error="); print_w(job.error); printf("\n");
    download_destroy(&job);
    if (hwnd) DestroyWindow(hwnd);
    return job.result;
}

int wmain(int argc, wchar_t **argv)
{
    SetConsoleOutputCP(CP_UTF8);
    if (argc >= 2 && wcscmp(argv[1], L"parses") == 0) {
        int rc = run_parse_tests();
        printf("\n%s\n", rc == 0 ? "ALL PARSE TESTS PASSED" : "SOME PARSE TESTS FAILED");
        return rc;
    }
    if (argc >= 3 && wcscmp(argv[1], L"speed") == 0) {
        return run_speed(argv[2]);
    }
    if (argc >= 6 && wcscmp(argv[1], L"download") == 0) {
        int idx = _wtoi(argv[2]);
        int threads = _wtoi(argv[4]);
        int cancel_ms = argc >= 7 ? _wtoi(argv[6]) : 0;
        return run_download(idx, argv[3], threads, argv[5], cancel_ms);
    }
    printf("usage: core_tests parses\n"
           "       core_tests speed <url>\n"
           "       core_tests download <route-index 0-33 mirror, 34 direct> <url> <threads> <out-dir> [cancel-ms]\n");
    return 0;
}
