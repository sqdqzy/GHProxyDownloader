/*
 * http.c - WinHTTP transport, mirror speed tests, multi-thread Range downloader
 * with persistent resume metadata.
 */
#include "common.h"

#include <winhttp.h>
#include <process.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

/* ------------------------------------------------------------------ */
/* WinHTTP helpers                                                     */
/* ------------------------------------------------------------------ */
typedef struct {
    HINTERNET hSession;
    HINTERNET hConnect;
    HINTERNET hRequest;
    DWORD status;
    unsigned long long content_length;
    int has_length;
    wchar_t content_range[160];
    int has_range;
    wchar_t error[256];
} HttpResp;

static void set_err(wchar_t *buf, size_t cap, const wchar_t *msg)
{
    if (!buf || !cap) return;
    wcsncpy(buf, msg, cap - 1);
    buf[cap - 1] = 0;
}

static const wchar_t *winhttp_err_text(DWORD e)
{
    switch (e) {
    case ERROR_WINHTTP_TIMEOUT:               return L"连接超时";
    case ERROR_WINHTTP_NAME_NOT_RESOLVED:     return L"域名解析失败";
    case ERROR_WINHTTP_CANNOT_CONNECT:        return L"无法连接服务器";
    case ERROR_WINHTTP_CONNECTION_ERROR:      return L"连接被中断";
    case ERROR_WINHTTP_SECURE_FAILURE:        return L"TLS/SSL 握手失败";
    case ERROR_WINHTTP_INVALID_SERVER_RESPONSE: return L"服务器响应无效";
    case ERROR_WINHTTP_REDIRECT_FAILED:       return L"重定向失败";
    case ERROR_WINHTTP_INVALID_URL:           return L"链接格式无效";
    case ERROR_WINHTTP_UNRECOGNIZED_SCHEME:   return L"不支持的协议";
    case ERROR_WINHTTP_OPERATION_CANCELLED:   return L"请求已取消";
    case ERROR_WINHTTP_INCORRECT_HANDLE_STATE: return L"连接状态错误";
    case ERROR_WINHTTP_LOGIN_FAILURE:         return L"代理认证失败";
    case ERROR_WINHTTP_RESEND_REQUEST:        return L"请求需要重发";
    case ERROR_WINHTTP_CLIENT_AUTH_CERT_NEEDED: return L"服务器要求客户端证书";
    default: return NULL;
    }
}

static void set_winhttp_error(HttpResp *r, const wchar_t *stage, DWORD e)
{
    const wchar_t *base = winhttp_err_text(e);
    if (base) swprintf(r->error, 256, L"%ls：%ls", stage, base);
    else swprintf(r->error, 256, L"%ls失败（错误 %lu）", stage, (unsigned long)e);
}

static void http_status_error(DWORD status, wchar_t *buf, size_t cap)
{
    if (status == 401) swprintf(buf, cap, L"HTTP 401（需要认证）");
    else if (status == 403) swprintf(buf, cap, L"HTTP 403（镜像拒绝访问）");
    else if (status == 404) swprintf(buf, cap, L"HTTP 404（文件不存在或镜像不支持）");
    else if (status == 408) swprintf(buf, cap, L"HTTP 408（请求超时）");
    else if (status == 416) swprintf(buf, cap, L"HTTP 416（范围请求无效）");
    else if (status == 429) swprintf(buf, cap, L"HTTP 429（请求过于频繁）");
    else if (status >= 500) swprintf(buf, cap, L"HTTP %lu（镜像服务暂时异常）", (unsigned long)status);
    else swprintf(buf, cap, L"HTTP %lu", (unsigned long)status);
}

static void http_close(HttpResp *r)
{
    if (r->hRequest) { WinHttpCloseHandle(r->hRequest); r->hRequest = NULL; }
    if (r->hConnect) { WinHttpCloseHandle(r->hConnect); r->hConnect = NULL; }
    if (r->hSession) { WinHttpCloseHandle(r->hSession); r->hSession = NULL; }
}

static HINTERNET open_session(void)
{
    HINTERNET hs = NULL;
    wchar_t proxy[512];
    DWORD n = GetEnvironmentVariableW(L"HTTPS_PROXY", proxy, 512);
    if (n == 0 || n >= 512) n = GetEnvironmentVariableW(L"https_proxy", proxy, 512);
    if (n == 0 || n >= 512) n = GetEnvironmentVariableW(L"HTTP_PROXY", proxy, 512);
    if (n == 0 || n >= 512) n = GetEnvironmentVariableW(L"http_proxy", proxy, 512);

    /* Honour the conventional *_PROXY variables first (handy on developer
     * machines and portable setups); otherwise use the Windows proxy. */
    if (n > 0 && n < 512) {
        wchar_t *p = proxy;
        while (*p == L' ') p++;
        if (_wcsnicmp(p, L"http://", 7) == 0) p += 7;
        else if (_wcsnicmp(p, L"https://", 8) == 0) p += 8;
        wchar_t *at = wcsrchr(p, L'@');
        if (at) p = at + 1;
        size_t len = wcslen(p);
        while (len > 0 && (p[len - 1] == L'/' || p[len - 1] == L' ')) p[--len] = 0;
        if (*p) hs = WinHttpOpen(L"GHProxyDownloader/1.0", WINHTTP_ACCESS_TYPE_NAMED_PROXY,
                                 p, WINHTTP_NO_PROXY_BYPASS, 0);
    }
    if (!hs) {
        hs = WinHttpOpen(L"GHProxyDownloader/1.0", (DWORD)4 /* AUTOMATIC_PROXY */,
                         WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    }
    if (!hs) {
        hs = WinHttpOpen(L"GHProxyDownloader/1.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                         WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    }
    if (hs) {
        WinHttpSetTimeouts(hs, 4500, 5500, 6000, 8000);
    }
    return hs;
}

static void trim_w(wchar_t *s)
{
    wchar_t *p = s;
    while (*p && (*p == L' ' || *p == L'\t' || *p == L'\r' || *p == L'\n')) p++;
    if (p != s) memmove(s, p, (wcslen(p) + 1) * sizeof(wchar_t));
    size_t n = wcslen(s);
    while (n > 0 && (s[n - 1] == L' ' || s[n - 1] == L'\t' || s[n - 1] == L'\r' || s[n - 1] == L'\n')) s[--n] = 0;
}

/* Opens a GET request and receives response headers. Returns 1 when an HTTP
 * response was received (any status), 0 on transport failure. */
static int http_open_conn(const wchar_t *url, const wchar_t *range, HttpResp *r)
{
    memset(r, 0, sizeof(*r));
    r->hSession = open_session();
    if (!r->hSession) { set_winhttp_error(r, L"初始化网络", GetLastError()); return 0; }

    URL_COMPONENTS uc;
    memset(&uc, 0, sizeof(uc));
    uc.dwStructSize = sizeof(uc);
    wchar_t host[256], path[4096], extra[1024];
    host[0] = path[0] = extra[0] = 0;
    uc.lpszHostName = host;
    uc.dwHostNameLength = 256;
    uc.lpszUrlPath = path;
    uc.dwUrlPathLength = 4096;
    uc.lpszExtraInfo = extra;
    uc.dwExtraInfoLength = 1024;
    if (!WinHttpCrackUrl(url, 0, 0, &uc)) {
        set_winhttp_error(r, L"解析链接", GetLastError());
        http_close(r);
        return 0;
    }
    if (uc.nScheme != INTERNET_SCHEME_HTTPS && uc.nScheme != INTERNET_SCHEME_HTTP) {
        set_err(r->error, 256, L"仅支持 http/https 链接");
        http_close(r);
        return 0;
    }
    wchar_t target[5200];
    swprintf(target, 5200, L"%ls%ls", path, extra);

    r->hConnect = WinHttpConnect(r->hSession, host, uc.nPort, 0);
    if (!r->hConnect) {
        set_winhttp_error(r, L"连接服务器", GetLastError());
        http_close(r);
        return 0;
    }
    DWORD flags = (uc.nScheme == INTERNET_SCHEME_HTTPS) ? WINHTTP_FLAG_SECURE : 0;
    r->hRequest = WinHttpOpenRequest(r->hConnect, L"GET", target, NULL, WINHTTP_NO_REFERER,
                                     WINHTTP_DEFAULT_ACCEPT_TYPES, flags);
    if (!r->hRequest) {
        set_winhttp_error(r, L"创建请求", GetLastError());
        http_close(r);
        return 0;
    }

    wchar_t headers[512];
    if (range && *range) swprintf(headers, 512, L"Range: %ls\r\nAccept: */*\r\n", range);
    else wcscpy(headers, L"Accept: */*\r\n");
    WinHttpAddRequestHeaders(r->hRequest, headers, (DWORD)-1L,
                             WINHTTP_ADDREQ_FLAG_ADD | WINHTTP_ADDREQ_FLAG_REPLACE);
    if (!WinHttpSendRequest(r->hRequest, WINHTTP_NO_ADDITIONAL_HEADERS, 0,
                            WINHTTP_NO_REQUEST_DATA, 0, 0, 0)) {
        set_winhttp_error(r, L"发送请求", GetLastError());
        http_close(r);
        return 0;
    }
    if (!WinHttpReceiveResponse(r->hRequest, NULL)) {
        set_winhttp_error(r, L"接收响应", GetLastError());
        http_close(r);
        return 0;
    }

    DWORD status = 0, slen = sizeof(status);
    if (!WinHttpQueryHeaders(r->hRequest, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                             WINHTTP_HEADER_NAME_BY_INDEX, &status, &slen, WINHTTP_NO_HEADER_INDEX)) {
        set_winhttp_error(r, L"读取状态码", GetLastError());
        http_close(r);
        return 0;
    }
    r->status = status;

    wchar_t val[160];
    DWORD vlen = sizeof(val);
    if (WinHttpQueryHeaders(r->hRequest, WINHTTP_QUERY_CONTENT_LENGTH, WINHTTP_HEADER_NAME_BY_INDEX,
                            val, &vlen, WINHTTP_NO_HEADER_INDEX)) {
        val[159] = 0;
        trim_w(val);
        wchar_t *endp = NULL;
        unsigned long long cl = wcstoull(val, &endp, 10);
        if (endp != val) { r->content_length = cl; r->has_length = 1; }
    }
    vlen = sizeof(val);
    if (WinHttpQueryHeaders(r->hRequest, WINHTTP_QUERY_CONTENT_RANGE, WINHTTP_HEADER_NAME_BY_INDEX,
                            val, &vlen, WINHTTP_NO_HEADER_INDEX)) {
        val[159] = 0;
        trim_w(val);
        wcsncpy(r->content_range, val, 159);
        r->content_range[159] = 0;
        r->has_range = 1;
    }
    return 1;
}

/* Parse "bytes 123-456/789" (also tolerant of uppercase/missing spaces). */
static int parse_content_range(const wchar_t *s, unsigned long long *start,
                               unsigned long long *end, unsigned long long *total, int *has_total)
{
    if (!s) return 0;
    const wchar_t *p = wcsstr(s, L"bytes");
    if (!p) p = wcsstr(s, L"BYTES");
    if (p) p += 5; else p = s;
    while (*p == L' ') p++;
    if (*p == L'*') return 0;
    wchar_t *e1 = NULL, *e2 = NULL;
    unsigned long long a = wcstoull(p, &e1, 10);
    if (e1 == p || *e1 != L'-') return 0;
    p = e1 + 1;
    unsigned long long b = wcstoull(p, &e2, 10);
    if (e2 == p) return 0;
    if (start) *start = a;
    if (end) *end = b;
    if (has_total) *has_total = 0;
    if (total) *total = 0;
    if (*e2 == L'/') {
        p = e2 + 1;
        if (*p == L'*') {
            if (has_total) *has_total = 0;
        } else {
            wchar_t *e3 = NULL;
            unsigned long long t = wcstoull(p, &e3, 10);
            if (e3 != p) {
                if (total) *total = t;
                if (has_total) *has_total = 1;
            }
        }
    }
    return 1;
}

/* ------------------------------------------------------------------ */
/* Speed test                                                          */
/* ------------------------------------------------------------------ */
static void speed_test_one(const wchar_t *url, HANDLE cancel, SpeedResult *out)
{
    memset(out, 0, sizeof(*out));
    if (WaitForSingleObject(cancel, 0) == WAIT_OBJECT_0) {
        out->state = 4;
        set_err(out->error, 160, L"已取消");
        return;
    }
    wchar_t range[64];
    swprintf(range, 64, L"bytes=0-%llu", (unsigned long long)(GH_SPEED_SAMPLE - 1));
    unsigned long long t0 = GetTickCount64();
    HttpResp r;
    if (!http_open_conn(url, range, &r)) {
        out->state = 3;
        set_err(out->error, 160, r.error[0] ? r.error : L"连接失败");
        return;
    }
    unsigned long long t_headers = GetTickCount64();
    out->http_status = r.status;
    if (r.status != 200 && r.status != 206) {
        http_status_error(r.status, out->error, 160);
        out->state = 3;
        http_close(&r);
        return;
    }
    if (r.has_range) {
        unsigned long long s = 0, e = 0, t = 0;
        int ht = 0;
        if (parse_content_range(r.content_range, &s, &e, &t, &ht) && ht) out->total = t;
    }
    if (out->total == 0 && r.has_length && r.status == 200) out->total = r.content_length;

    unsigned char buf[65536];
    unsigned long long got_total = 0;
    int failed = 0;
    while (got_total < GH_SPEED_SAMPLE) {
        if (WaitForSingleObject(cancel, 0) == WAIT_OBJECT_0) { failed = 2; break; }
        DWORD avail = 0;
        if (!WinHttpQueryDataAvailable(r.hRequest, &avail)) { failed = 1; set_winhttp_error(&r, L"读取数据", GetLastError()); break; }
        if (avail == 0) break;
        DWORD want = avail > sizeof(buf) ? (DWORD)sizeof(buf) : avail;
        if ((unsigned long long)want > GH_SPEED_SAMPLE - got_total) want = (DWORD)(GH_SPEED_SAMPLE - got_total);
        DWORD got = 0;
        if (!WinHttpReadData(r.hRequest, buf, want, &got)) { failed = 1; set_winhttp_error(&r, L"读取数据", GetLastError()); break; }
        if (got == 0) break;
        got_total += got;
    }
    unsigned long long t_end = GetTickCount64();
    http_close(&r);

    if (failed == 2) {
        out->state = 4;
        set_err(out->error, 160, L"已取消");
        return;
    }
    if (failed == 1 && got_total == 0) {
        out->state = 3;
        set_err(out->error, 160, r.error[0] ? r.error : L"读取数据失败");
        return;
    }
    out->state = 2;
    out->latency_ms = (t_headers >= t0) ? (int)(t_headers - t0) : 0;
    out->sample_bytes = got_total;
    unsigned long long xfer_ms = (t_end > t_headers) ? (t_end - t_headers) : 1;
    if (got_total == 0) {
        out->speed_bps = 0.0;
        out->speed_mbps = (out->total == 0) ? -1.0 : 0.0; /* -1 marks an empty file */
        if (out->total > 0) {
            /* The server returned headers but no body within the sample. */
            out->state = 3;
            set_err(out->error, 160, L"未收到文件数据");
        }
    } else {
        out->speed_bps = (double)got_total * 1000.0 / (double)xfer_ms;
        out->speed_mbps = out->speed_bps / 1000000.0;
    }
}

static unsigned __stdcall speed_worker(void *arg)
{
    SpeedTask *task = (SpeedTask *)arg;
    SpeedJob *sj = (SpeedJob *)task->owner;
    int idx = task->index;
    BOOL got_slot = FALSE;
    if (sj->semaphore) {
        WaitForSingleObject(sj->semaphore, INFINITE);
        got_slot = TRUE;
    }
    if (WaitForSingleObject(task->cancel_event, 0) == WAIT_OBJECT_0) {
        EnterCriticalSection(&sj->cs);
        sj->res[idx].state = 4;
        set_err(sj->res[idx].error, 160, L"已取消");
        LeaveCriticalSection(&sj->cs);
        goto done;
    }
    EnterCriticalSection(&sj->cs);
    sj->res[idx].state = 1;
    set_err(sj->res[idx].error, 160, L"测速中…");
    LeaveCriticalSection(&sj->cs);

    SpeedResult tmp;
    speed_test_one(task->url, task->cancel_event, &tmp);

    EnterCriticalSection(&sj->cs);
    sj->res[idx] = tmp;
    if (sj->cancel && tmp.state == 2) {
        /* Late result after cancel: keep it, it is still valid data. */
    }
    if (sj->cancel && tmp.state != 2) {
        sj->res[idx].state = 4;
        set_err(sj->res[idx].error, 160, L"已取消");
    }
    LeaveCriticalSection(&sj->cs);

done:
    if (got_slot && sj->semaphore) ReleaseSemaphore(sj->semaphore, 1, NULL);
    int last = 0;
    EnterCriticalSection(&sj->cs);
    sj->done_count--; /* done_count is the number of mirrors still running */
    if (sj->done_count <= 0) { sj->done_count = 0; last = 1; }
    LeaveCriticalSection(&sj->cs);
    if (last) PostMessageW(sj->notify_hwnd, WM_APP_SPEED_DONE, 0, 0);
    return 0;
}

void speed_init(SpeedJob *sj)
{
    memset(sj, 0, sizeof(*sj));
    InitializeCriticalSection(&sj->cs);
    sj->cancel_event = CreateEventW(NULL, TRUE, FALSE, NULL);
    sj->order[0] = GH_ROUTE_DIRECT; /* direct GitHub first, then mirrors */
    for (int i = 0; i < GH_MIRROR_COUNT; i++) sj->order[i + 1] = i;
}

void speed_join(SpeedJob *sj)
{
    if (!sj) return;
    for (int i = 0; i < sj->thread_count; i++) {
        if (sj->threads[i]) {
            WaitForSingleObject(sj->threads[i], INFINITE);
            CloseHandle(sj->threads[i]);
            sj->threads[i] = NULL;
        }
    }
    sj->thread_count = 0;
    if (sj->semaphore) { CloseHandle(sj->semaphore); sj->semaphore = NULL; }
    EnterCriticalSection(&sj->cs);
    sj->testing = 0;
    LeaveCriticalSection(&sj->cs);
}

void speed_destroy(SpeedJob *sj)
{
    if (!sj) return;
    if (sj->testing) {
        speed_cancel(sj);
        speed_join(sj);
    }
    if (sj->cancel_event) { CloseHandle(sj->cancel_event); sj->cancel_event = NULL; }
    DeleteCriticalSection(&sj->cs);
}

int speed_start(SpeedJob *sj, HWND hwnd, const wchar_t *canonical)
{
    if (sj->testing) return 0;
    speed_join(sj); /* join anything left from the previous run */

    EnterCriticalSection(&sj->cs);
    sj->order[0] = GH_ROUTE_DIRECT; /* direct route first, then mirrors 0..33 */
    for (int i = 0; i < GH_ROUTE_COUNT; i++) {
        if (i > 0) sj->order[i] = i - 1;
        sj->res[i].state = 0;
        set_err(sj->res[i].error, 160, L"等待测速");
    }
    sj->done_count = GH_ROUTE_COUNT; /* remaining routes; each worker decrements */
    sj->cancel = 0;
    sj->generation++;
    sj->notify_hwnd = hwnd;
    wcsncpy(sj->tested_url, canonical, GH_MAX_URL - 1);
    sj->tested_url[GH_MAX_URL - 1] = 0;
    sj->testing = 1;
    LeaveCriticalSection(&sj->cs);

    ResetEvent(sj->cancel_event);
    sj->semaphore = CreateSemaphoreW(NULL, 10, 10, NULL);

    int created = 0;
    for (int i = 0; i < GH_ROUTE_COUNT; i++) {
        SpeedTask *t = &sj->tasks[i];
        memset(t, 0, sizeof(*t));
        t->index = i;
        t->owner = sj;
        t->cancel_event = sj->cancel_event;
        if (!gh_build_route_url(i, canonical, t->url, GH_MAX_URL + 128)) {
            EnterCriticalSection(&sj->cs);
            sj->res[i].state = 3;
            set_err(sj->res[i].error, 160, L"链接过长");
            sj->done_count--;
            LeaveCriticalSection(&sj->cs);
            continue;
        }
        HANDLE h = (HANDLE)_beginthreadex(NULL, 0, speed_worker, t, 0, NULL);
        if (h) {
            sj->threads[sj->thread_count++] = h;
            created++;
        } else {
            EnterCriticalSection(&sj->cs);
            sj->res[i].state = 3;
            set_err(sj->res[i].error, 160, L"无法创建测速线程");
            sj->done_count--;
            LeaveCriticalSection(&sj->cs);
        }
    }
    if (created == 0) {
        EnterCriticalSection(&sj->cs);
        sj->done_count = 0;
        sj->testing = 0;
        LeaveCriticalSection(&sj->cs);
        PostMessageW(hwnd, WM_APP_SPEED_DONE, 0, 0);
    }
    return 1;
}

void speed_cancel(SpeedJob *sj)
{
    if (!sj || !sj->testing) return;
    EnterCriticalSection(&sj->cs);
    sj->cancel = 1;
    LeaveCriticalSection(&sj->cs);
    if (sj->cancel_event) SetEvent(sj->cancel_event);
}

/* ------------------------------------------------------------------ */
/* Download engine                                                     */
/* ------------------------------------------------------------------ */
typedef struct {
    DownloadJob *job;
    int idx;
} DlWorkerArg;

typedef struct {
    int ok;
    unsigned long long total;
    int range_supported;
    DWORD status;
    wchar_t error[256];
} ProbeResult;

static void http_probe(const wchar_t *url, HANDLE cancel, ProbeResult *out)
{
    memset(out, 0, sizeof(*out));
    if (WaitForSingleObject(cancel, 0) == WAIT_OBJECT_0) { set_err(out->error, 256, L"已取消"); return; }
    HttpResp r;
    if (!http_open_conn(url, L"bytes=0-1", &r)) {
        set_err(out->error, 256, r.error[0] ? r.error : L"连接失败");
        return;
    }
    out->status = r.status;
    if (r.status == 206) {
        unsigned long long s = 0, e = 0, t = 0;
        int ht = 0;
        if (r.has_range && parse_content_range(r.content_range, &s, &e, &t, &ht) && ht) {
            out->ok = 1;
            out->total = t;
            out->range_supported = 1;
        } else {
            /* No usable Content-Range: fall back to Content-Length as full size. */
            if (r.has_length) {
                out->ok = 1;
                out->total = r.content_length;
                out->range_supported = 0;
            } else {
                set_err(out->error, 256, L"镜像响应缺少文件大小信息");
            }
        }
    } else if (r.status == 200) {
        if (r.has_length) {
            out->ok = 1;
            out->total = r.content_length;
            out->range_supported = 0;
        } else {
            set_err(out->error, 256, L"镜像未返回 Content-Length，无法下载");
        }
    } else if (r.status == 416) {
        unsigned long long s = 0, e = 0, t = 0;
        int ht = 0;
        if (r.has_range && parse_content_range(r.content_range, &s, &e, &t, &ht) && ht && t == 0) {
            out->ok = 1;
            out->total = 0;
            out->range_supported = 1;
        } else {
            http_status_error(r.status, out->error, 256);
        }
    } else {
        http_status_error(r.status, out->error, 256);
    }
    http_close(&r);
}

static void meta_build(const DownloadJob *job, wchar_t *buf, size_t cap)
{
    buf[0] = 0;
    swprintf(buf, cap, L"GHASPART1\nurl=%ls\nsize=%llu\nrange=%d\nsegments=%d\n",
             job->canonical, job->total, job->range_supported, job->segment_count);
    for (int i = 0; i < job->segment_count; i++) {
        wchar_t line[96];
        swprintf(line, 96, L"%llu %llu %llu\n", job->segs[i].start, job->segs[i].end, job->segs[i].done);
        size_t l = wcslen(buf);
        if (l + wcslen(line) + 1 < cap) wcscat(buf, line);
    }
}

static void meta_save(DownloadJob *job)
{
    wchar_t *wbuf = (wchar_t *)malloc(32768 * sizeof(wchar_t));
    char *u8 = (char *)malloc(32768 * 4);
    if (!wbuf || !u8) { free(wbuf); free(u8); return; }
    EnterCriticalSection(&job->cs);
    meta_build(job, wbuf, 32768);
    LeaveCriticalSection(&job->cs);
    int n = gh_wide_to_utf8(wbuf, u8, 32768 * 4 - 1);
    wchar_t tmp[GH_MAX_PATH];
    swprintf(tmp, GH_MAX_PATH, L"%ls.tmp", job->meta_path);
    HANDLE h = CreateFileW(tmp, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h != INVALID_HANDLE_VALUE) {
        DWORD written = 0;
        WriteFile(h, u8, (DWORD)n, &written, NULL);
        CloseHandle(h);
        MoveFileExW(tmp, job->meta_path, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
    }
    free(wbuf);
    free(u8);
}

/* Returns number of segments loaded, or 0 when missing/stale/corrupt. */
static int meta_load(DownloadJob *job, Segment *out, int max_segs)
{
    FILE *f = _wfopen(job->meta_path, L"rb");
    if (!f) return 0;
    char *buf = (char *)malloc(65536);
    if (!buf) { fclose(f); return 0; }
    size_t got = fread(buf, 1, 65535, f);
    fclose(f);
    buf[got] = 0;
    if (strncmp(buf, "GHASPART1\n", 10) != 0) { free(buf); return 0; }

    char *line = buf;
    int nseg = 0, header_ok = 0;
    unsigned long long total = 0;
    int first = 1;
    while (line && *line) {
        char *nl = strchr(line, '\n');
        if (nl) *nl = 0;
        if (first) { first = 0; line = nl ? nl + 1 : NULL; continue; }
        if (strncmp(line, "url=", 4) == 0) {
            wchar_t wurl[GH_MAX_URL];
            gh_utf8_to_wide(line + 4, wurl, GH_MAX_URL);
            if (wcscmp(wurl, job->canonical) == 0) header_ok |= 1;
        } else if (strncmp(line, "size=", 5) == 0) {
            unsigned long long t = 0;
            for (char *p = line + 5; *p >= '0' && *p <= '9'; p++) t = t * 10 + (unsigned)(*p - '0');
            total = t;
            if (t == job->total) header_ok |= 2;
        } else if (strncmp(line, "segments=", 9) == 0) {
            if (atoi(line + 9) <= max_segs) header_ok |= 4;
        } else if (strncmp(line, "range=", 6) == 0) {
            /* informational */
        } else {
            unsigned long long a = 0, b = 0, d = 0;
            if (sscanf(line, "%llu %llu %llu", &a, &b, &d) == 3 && nseg < max_segs) {
                out[nseg].start = a; out[nseg].end = b; out[nseg].done = d;
                nseg++;
            }
        }
        line = nl ? nl + 1 : NULL;
    }
    free(buf);
    if (header_ok != 7 || nseg <= 0) return 0;
    /* Validate coverage and bounds. */
    unsigned long long expect = 0;
    for (int i = 0; i < nseg; i++) {
        unsigned long long len = out[i].end - out[i].start + 1;
        if (out[i].start != expect || out[i].end < out[i].start || out[i].end >= total) return 0;
        if (out[i].done > len) out[i].done = len;
        expect = out[i].end + 1;
    }
    if (expect != total) return 0;
    return nseg;
}

static void set_status(DownloadJob *job, const wchar_t *s)
{
    EnterCriticalSection(&job->cs);
    set_err(job->status, 160, s);
    LeaveCriticalSection(&job->cs);
}

static void job_fail(DownloadJob *job, const wchar_t *err)
{
    EnterCriticalSection(&job->cs);
    if (!job->error[0]) set_err(job->error, 512, err && *err ? err : L"下载失败，请重试");
    job->internal_stop = 1;
    LeaveCriticalSection(&job->cs);
    if (job->cancel_event) SetEvent(job->cancel_event);
}

static void worker_error(DownloadJob *job, const wchar_t *err)
{
    int was_empty = 0;
    EnterCriticalSection(&job->cs);
    if (!job->error[0]) { set_err(job->error, 512, err); was_empty = 1; }
    job->internal_stop = 1;
    LeaveCriticalSection(&job->cs);
    (void)was_empty;
    if (job->cancel_event) SetEvent(job->cancel_event);
}

static void plan_segments(DownloadJob *job, int threads, int range_supported)
{
    job->segment_count = 0;
    job->done = 0;
    if (!range_supported) {
        job->segs[0].start = 0;
        job->segs[0].end = job->total > 0 ? job->total - 1 : 0;
        job->segs[0].done = 0;
        job->segment_count = 1;
        return;
    }
    unsigned long long max_by_size = (job->total + GH_MIN_SEG_BYTES - 1) / GH_MIN_SEG_BYTES;
    int n = threads;
    if (n < 1) n = 1;
    if (n > GH_MAX_SEGMENTS) n = GH_MAX_SEGMENTS;
    if ((unsigned long long)n > max_by_size) n = (int)max_by_size;
    if (n < 1) n = 1;
    unsigned long long base = job->total / (unsigned long long)n;
    unsigned long long rem = job->total % (unsigned long long)n;
    unsigned long long cur = 0;
    for (int i = 0; i < n; i++) {
        unsigned long long len = base + ((unsigned long long)i < rem ? 1ULL : 0ULL);
        job->segs[i].start = cur;
        job->segs[i].end = cur + len - 1;
        job->segs[i].done = 0;
        cur += len;
    }
    job->segment_count = n;
}

static unsigned __stdcall download_worker(void *arg)
{
    DlWorkerArg *wa = (DlWorkerArg *)arg;
    DownloadJob *job = wa->job;
    int idx = wa->idx;
    free(wa);

    unsigned char *buf = (unsigned char *)malloc(65536);
    if (!buf) {
        worker_error(job, L"内存不足，无法创建下载缓冲区");
        return 0;
    }

    wchar_t url[GH_MAX_URL + 128];
    if (!gh_build_route_url(job->route_index, job->canonical, url, GH_MAX_URL + 128)) {
        worker_error(job, L"下载链接过长");
        free(buf);
        return 0;
    }

    int stalls = 0;
    int attempts = 0;

    for (;;) {
        if (WaitForSingleObject(job->cancel_event, 0) == WAIT_OBJECT_0) break;

        unsigned long long seg_start, seg_end, seg_done;
        int can_range, seg_count;
        EnterCriticalSection(&job->cs);
        seg_start = job->segs[idx].start;
        seg_end = job->segs[idx].end;
        seg_done = job->segs[idx].done;
        can_range = job->range_supported;
        seg_count = job->segment_count;
        LeaveCriticalSection(&job->cs);

        unsigned long long seg_len = seg_end - seg_start + 1;
        if (seg_done >= seg_len) break;

        if (!can_range && seg_done != 0) {
            /* Server cannot resume: restart the single stream from byte 0. */
            EnterCriticalSection(&job->cs);
            job->done -= job->segs[idx].done;
            job->segs[idx].done = 0;
            LeaveCriticalSection(&job->cs);
            seg_done = 0;
        }

        unsigned long long offset = seg_start + seg_done;
        unsigned long long remaining = seg_end - offset + 1;
        wchar_t range[96];
        const wchar_t *range_hdr = NULL;
        if (can_range) {
            swprintf(range, 96, L"bytes=%llu-%llu", offset, seg_end);
            range_hdr = range;
        }

        attempts++;
        HttpResp r;
        if (!http_open_conn(url, range_hdr, &r)) {
            wchar_t e[256];
            set_err(e, 256, r.error[0] ? r.error : L"连接失败");
            if (attempts >= 30 || ++stalls >= 3) { worker_error(job, e); break; }
            if (WaitForSingleObject(job->cancel_event, 400) == WAIT_OBJECT_0) break;
            continue;
        }

        int non_retry = 0;
        wchar_t err[256];
        err[0] = 0;
        if (r.status == 206) {
            if (r.has_range) {
                unsigned long long cs = 0, ce = 0, ct = 0;
                int ht = 0;
                if (parse_content_range(r.content_range, &cs, &ce, &ct, &ht) && cs != offset) {
                    swprintf(err, 256, L"镜像返回了错误的分段位置（请求 %llu，返回 %llu）", offset, cs);
                    non_retry = 1;
                }
            }
        } else if (r.status == 200) {
            if (can_range) {
                /* Accept a full-body 200 only for a single, full-file request. */
                if (!(seg_count == 1 && offset == 0 && remaining == job->total)) {
                    set_err(err, 256, L"镜像不支持分段/断点续传，请更换镜像后重试");
                    non_retry = 1;
                }
            }
        } else {
            http_status_error(r.status, err, 256);
            if (r.status == 403 || r.status == 404 || r.status == 401 || r.status == 410) non_retry = 1;
        }
        if (err[0]) {
            http_close(&r);
            if (non_retry) { worker_error(job, err); break; }
            if (attempts >= 30 || ++stalls >= 3) { worker_error(job, err); break; }
            if (WaitForSingleObject(job->cancel_event, 450) == WAIT_OBJECT_0) break;
            continue;
        }

        HANDLE hf = CreateFileW(job->part_path, GENERIC_WRITE | GENERIC_READ,
                                FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING,
                                FILE_ATTRIBUTE_NORMAL, NULL);
        if (hf == INVALID_HANDLE_VALUE) {
            wchar_t e2[256], we[256];
            gh_format_win32_error(GetLastError(), we, 256);
            swprintf(e2, 256, L"无法写入临时文件：%ls", we);
            http_close(&r);
            worker_error(job, e2);
            break;
        }

        DWORD progressed = 0;
        int read_error = 0;
        wchar_t read_err[256];
        read_err[0] = 0;
        while (offset <= seg_end) {
            if (WaitForSingleObject(job->cancel_event, 0) == WAIT_OBJECT_0) break;
            unsigned long long rem = seg_end - offset + 1;
            DWORD avail = 0;
            if (!WinHttpQueryDataAvailable(r.hRequest, &avail)) {
                read_error = 1;
                set_winhttp_error(&r, L"读取数据", GetLastError());
                wcsncpy(read_err, r.error, 255); read_err[255] = 0;
                break;
            }
            if (avail == 0) break;
            DWORD want = avail > 65536 ? 65536 : avail;
            if ((unsigned long long)want > rem) want = (DWORD)rem;
            DWORD got = 0;
            if (!WinHttpReadData(r.hRequest, buf, want, &got)) {
                read_error = 1;
                set_winhttp_error(&r, L"读取数据", GetLastError());
                wcsncpy(read_err, r.error, 255); read_err[255] = 0;
                break;
            }
            if (got == 0) break;

            LARGE_INTEGER li;
            li.QuadPart = (LONGLONG)offset;
            DWORD written = 0;
            if (!SetFilePointerEx(hf, li, NULL, FILE_BEGIN) ||
                !WriteFile(hf, buf, got, &written, NULL) || written != got) {
                wchar_t we[256], e2[320];
                gh_format_win32_error(GetLastError(), we, 256);
                swprintf(e2, 320, L"写入文件失败：%ls", we);
                worker_error(job, e2);
                CloseHandle(hf);
                http_close(&r);
                free(buf);
                return 0;
            }
            offset += written;
            progressed += written;
            EnterCriticalSection(&job->cs);
            job->segs[idx].done += written;
            job->done += written;
            LeaveCriticalSection(&job->cs);
            if (offset > seg_end) break;
        }
        CloseHandle(hf);
        http_close(&r);
        if (offset > seg_end) break; /* this segment is complete */

        if (WaitForSingleObject(job->cancel_event, 0) == WAIT_OBJECT_0) break;

        if (progressed > 0) stalls = 0;
        else stalls++;
        if (attempts >= 30 || stalls >= 3) {
            if (read_error && read_err[0]) worker_error(job, read_err);
            else worker_error(job, L"连接多次中断，已保存进度，可重试续传");
            break;
        }
        if (WaitForSingleObject(job->cancel_event, 450) == WAIT_OBJECT_0) break;
    }

    free(buf);
    return 0;
}

static unsigned __stdcall download_coordinator(void *arg)
{
    DownloadJob *job = (DownloadJob *)arg;
    wchar_t url[GH_MAX_URL + 128];
    if (!gh_build_route_url(job->route_index, job->canonical, url, GH_MAX_URL + 128)) {
        job_fail(job, L"下载链接过长，无法下载");
        goto finish;
    }

    set_status(job, L"正在连接镜像并解析文件信息…");
    ProbeResult probe;
    http_probe(url, job->cancel_event, &probe);

    if (job->cancel_requested) goto finish;
    if (!probe.ok) {
        job_fail(job, probe.error[0] ? probe.error : L"镜像探测失败");
        goto finish;
    }

    EnterCriticalSection(&job->cs);
    job->total = probe.total;
    job->range_supported = probe.range_supported;
    job->done = 0;
    job->segment_count = 0;
    LeaveCriticalSection(&job->cs);

    /* Empty file: create it and finish immediately. */
    if (probe.total == 0) {
        HANDLE hf = CreateFileW(job->part_path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS,
                                FILE_ATTRIBUTE_NORMAL, NULL);
        if (hf == INVALID_HANDLE_VALUE) {
            wchar_t we[256], e2[320];
            gh_format_win32_error(GetLastError(), we, 256);
            swprintf(e2, 320, L"无法创建文件：%ls", we);
            job_fail(job, e2);
            goto finish;
        }
        CloseHandle(hf);
        if (!MoveFileExW(job->part_path, job->final_path, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
            wchar_t we[256], e2[320];
            gh_format_win32_error(GetLastError(), we, 256);
            swprintf(e2, 320, L"无法保存文件：%ls", we);
            job_fail(job, e2);
            goto finish;
        }
        DeleteFileW(job->meta_path);
        job->result = 1;
        set_status(job, L"下载完成");
        goto finish;
    }

    int resumed = 0;
    if (probe.range_supported) {
        Segment loaded[GH_MAX_SEGMENTS];
        int n = meta_load(job, loaded, GH_MAX_SEGMENTS);
        if (n > 0) {
            unsigned long long sum = 0;
            EnterCriticalSection(&job->cs);
            job->segment_count = n;
            for (int i = 0; i < n; i++) { job->segs[i] = loaded[i]; sum += loaded[i].done; }
            job->done = sum;
            LeaveCriticalSection(&job->cs);
            resumed = 1;
        }
    }
    if (!resumed) {
        EnterCriticalSection(&job->cs);
        /* On a fresh or non-resumable start, discard any stale partial content. */
        plan_segments(job, job->threads_requested, job->range_supported);
        LeaveCriticalSection(&job->cs);
        HANDLE hf = CreateFileW(job->part_path, GENERIC_READ | GENERIC_WRITE, 0, NULL, CREATE_ALWAYS,
                                FILE_ATTRIBUTE_NORMAL, NULL);
        if (hf == INVALID_HANDLE_VALUE) {
            wchar_t we[256], e2[320];
            gh_format_win32_error(GetLastError(), we, 256);
            swprintf(e2, 320, L"无法创建临时文件：%ls", we);
            job_fail(job, e2);
            goto finish;
        }
        LARGE_INTEGER li;
        li.QuadPart = (LONGLONG)job->total;
        SetFilePointerEx(hf, li, NULL, FILE_BEGIN);
        SetEndOfFile(hf);
        CloseHandle(hf);
    } else {
        /* Make sure the existing partial file is exactly total bytes long. */
        HANDLE hf = CreateFileW(job->part_path, GENERIC_READ | GENERIC_WRITE,
                                FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_ALWAYS,
                                FILE_ATTRIBUTE_NORMAL, NULL);
        if (hf == INVALID_HANDLE_VALUE) {
            /* Partial content vanished: restart cleanly. */
            EnterCriticalSection(&job->cs);
            plan_segments(job, job->threads_requested, job->range_supported);
            LeaveCriticalSection(&job->cs);
            hf = CreateFileW(job->part_path, GENERIC_READ | GENERIC_WRITE, 0, NULL, CREATE_ALWAYS,
                             FILE_ATTRIBUTE_NORMAL, NULL);
            if (hf == INVALID_HANDLE_VALUE) {
                wchar_t we[256], e2[320];
                gh_format_win32_error(GetLastError(), we, 256);
                swprintf(e2, 320, L"无法创建临时文件：%ls", we);
                job_fail(job, e2);
                goto finish;
            }
        }
        LARGE_INTEGER li;
        li.QuadPart = (LONGLONG)job->total;
        SetFilePointerEx(hf, li, NULL, FILE_BEGIN);
        SetEndOfFile(hf);
        CloseHandle(hf);
    }

    meta_save(job);

    /* Count completed segments; spawn workers only for unfinished ones. */
    HANDLE workers[GH_MAX_SEGMENTS];
    int nworkers = 0;
    int spawn_error = 0;
    EnterCriticalSection(&job->cs);
    int seg_count = job->segment_count;
    for (int i = 0; i < seg_count; i++) {
        unsigned long long len = job->segs[i].end - job->segs[i].start + 1;
        if (job->segs[i].done < len) {
            DlWorkerArg *wa = (DlWorkerArg *)malloc(sizeof(DlWorkerArg));
            if (!wa) { spawn_error = 1; break; }
            wa->job = job; wa->idx = i;
            HANDLE h = (HANDLE)_beginthreadex(NULL, 0, download_worker, wa, 0, NULL);
            if (!h) { free(wa); spawn_error = 1; break; }
            workers[nworkers++] = h;
        }
    }
    unsigned long long pending_workers = (unsigned long long)nworkers;
    LeaveCriticalSection(&job->cs);
    (void)pending_workers;

    if (spawn_error) {
        job_fail(job, L"无法创建下载线程");
        if (job->cancel_event) SetEvent(job->cancel_event);
    }

    if (nworkers > 0) {
        swprintf(job->status, 160, L"正在下载（%d 个线程）…", nworkers);
        for (;;) {
            DWORD w = WaitForMultipleObjects((DWORD)nworkers, workers, TRUE, 500);
            meta_save(job);
            if (w == WAIT_OBJECT_0) break;
            if (w == WAIT_FAILED) {
                job_fail(job, L"等待下载线程失败");
                if (job->cancel_event) SetEvent(job->cancel_event);
                break;
            }
        }
        for (int i = 0; i < nworkers; i++) {
            WaitForSingleObject(workers[i], INFINITE);
            CloseHandle(workers[i]);
        }
        for (int i = 0; i < nworkers; i++) { /* already closed; loop kept for clarity */ }
    }

    int all_done = 1;
    EnterCriticalSection(&job->cs);
    for (int i = 0; i < job->segment_count; i++) {
        unsigned long long len = job->segs[i].end - job->segs[i].start + 1;
        if (job->segs[i].done < len) { all_done = 0; break; }
    }
    int canceled = job->cancel_requested;
    wchar_t saved_error[512];
    wcsncpy(saved_error, job->error, 511);
    saved_error[511] = 0;
    LeaveCriticalSection(&job->cs);

    meta_save(job);

    if (canceled) {
        job->result = 3;
        set_status(job, L"已取消，已保存进度，可重试续传");
    } else if (all_done) {
        if (MoveFileExW(job->part_path, job->final_path, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
            DeleteFileW(job->meta_path);
            job->result = 1;
            set_status(job, L"下载完成");
        } else {
            wchar_t we[256], e2[360];
            gh_format_win32_error(GetLastError(), we, 256);
            swprintf(e2, 360, L"无法保存文件（可能同名文件被占用）：%ls", we);
            if (!job->error[0]) set_err(job->error, 512, e2);
            job->result = 2;
            set_status(job, L"下载失败，可重试");
        }
    } else {
        if (!job->error[0]) set_err(job->error, 512, saved_error[0] ? saved_error : L"下载失败，请重试");
        job->result = 2;
        set_status(job, L"下载失败，已保留进度，可重试续传");
    }

finish:
    EnterCriticalSection(&job->cs);
    if (job->result == 0) {
        /* Reached here without a successful/canceled prediction: classify. */
        if (job->cancel_requested) {
            job->result = 3;
            set_err(job->status, 160, L"已取消，已保存进度，可重试续传");
        } else {
            job->result = 2;
            if (!job->error[0]) set_err(job->error, 512, L"下载失败，请重试");
            set_err(job->status, 160, L"下载失败，已保留进度，可重试续传");
        }
    }
    job->active = 0;
    job->end_tick = GetTickCount();
    int result = job->result;
    LeaveCriticalSection(&job->cs);
    if (job->notify_hwnd) PostMessageW(job->notify_hwnd, WM_APP_DL_DONE, (WPARAM)job->id, (LPARAM)result);
    return 0;
}

void download_init(DownloadJob *job)
{
    memset(job, 0, sizeof(*job));
    InitializeCriticalSection(&job->cs);
    job->cancel_event = CreateEventW(NULL, TRUE, FALSE, NULL);
}

void download_destroy(DownloadJob *job)
{
    if (!job) return;
    if (job->cancel_event) SetEvent(job->cancel_event);
    download_join(job);
    if (job->cancel_event) { CloseHandle(job->cancel_event); job->cancel_event = NULL; }
    DeleteCriticalSection(&job->cs);
}

void download_cancel(DownloadJob *job)
{
    if (!job) return;
    EnterCriticalSection(&job->cs);
    int active = job->active;
    if (active) {
        job->cancel_requested = 1;
        set_err(job->status, 160, L"正在取消并保存进度…");
    }
    LeaveCriticalSection(&job->cs);
    if (active && job->cancel_event) SetEvent(job->cancel_event);
}

void download_join(DownloadJob *job)
{
    if (!job) return;
    HANDLE h = NULL;
    EnterCriticalSection(&job->cs);
    h = job->coord_thread;
    job->coord_thread = NULL;
    LeaveCriticalSection(&job->cs);
    if (h) {
        WaitForSingleObject(h, INFINITE);
        CloseHandle(h);
    }
}

int download_start(DownloadJob *job, const DownloadRequest *req)
{
    if (!job || !req) return 0;
    if (!job->cancel_event) download_init(job);
    EnterCriticalSection(&job->cs);
    int busy = job->active;
    LeaveCriticalSection(&job->cs);
    if (busy) return 0;
    download_join(job);

    wchar_t part[GH_MAX_PATH], meta[GH_MAX_PATH];
    swprintf(part, GH_MAX_PATH, L"%ls.ghdl.part", req->final_path);
    swprintf(meta, GH_MAX_PATH, L"%ls.ghdl.meta", req->final_path);

    EnterCriticalSection(&job->cs);
    memset(job->segs, 0, sizeof(job->segs));
    job->active = 1;
    job->id = req->history_id;
    job->route_index = req->route_index;
    job->threads_requested = req->threads;
    job->generation++;
    wcsncpy(job->canonical, req->canonical, GH_MAX_URL - 1); job->canonical[GH_MAX_URL - 1] = 0;
    wcsncpy(job->route_name, req->route_name, 127); job->route_name[127] = 0;
    wcsncpy(job->final_path, req->final_path, GH_MAX_PATH - 1); job->final_path[GH_MAX_PATH - 1] = 0;
    wcsncpy(job->part_path, part, GH_MAX_PATH - 1); job->part_path[GH_MAX_PATH - 1] = 0;
    wcsncpy(job->meta_path, meta, GH_MAX_PATH - 1); job->meta_path[GH_MAX_PATH - 1] = 0;
    job->filename[0] = 0;
    job->total = 0;
    job->done = 0;
    job->segment_count = 0;
    job->range_supported = 0;
    job->result = 0;
    job->cancel_requested = 0;
    job->internal_stop = 0;
    job->error[0] = 0;
    set_err(job->status, 160, L"准备下载…");
    job->start_tick = GetTickCount();
    job->end_tick = 0;
    job->notify_hwnd = req->notify_hwnd;
    LeaveCriticalSection(&job->cs);

    ResetEvent(job->cancel_event);
    HANDLE h = (HANDLE)_beginthreadex(NULL, 0, download_coordinator, job, 0, NULL);
    if (!h) {
        EnterCriticalSection(&job->cs);
        job->active = 0;
        job->result = 2;
        set_err(job->error, 512, L"无法创建下载线程");
        LeaveCriticalSection(&job->cs);
        return 0;
    }
    EnterCriticalSection(&job->cs);
    job->coord_thread = h;
    LeaveCriticalSection(&job->cs);
    return 1;
}
