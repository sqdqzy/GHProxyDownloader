/*
 * GHProxyDownloader - Windows C edition
 * Shared declarations for UI, parsing/history core and WinHTTP engine.
 */
#ifndef GH_COMMON_H
#define GH_COMMON_H

#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif

#include <windows.h>
#include <stddef.h>
#include <stdint.h>

#define GH_APP_VERSION    L"1.1.0"
#define GH_MIRROR_COUNT   34
#define GH_ROUTE_DIRECT   GH_MIRROR_COUNT          /* direct GitHub, no proxy */
#define GH_ROUTE_COUNT    (GH_MIRROR_COUNT + 1)     /* direct + 34 mirrors */
#define GH_MAX_SEGMENTS   32
#define GH_MAX_HISTORY    120
#define GH_MAX_URL        2048
#define GH_MAX_PATH       1024
#define GH_MAX_NAME       260
#define GH_MIN_SEG_BYTES  (256ULL * 1024ULL)
#define GH_SPEED_SAMPLE   (512ULL * 1024ULL)

/* Custom window messages posted to the UI thread by worker threads. */
#define WM_APP_SPEED_DONE (WM_APP + 1)
#define WM_APP_DL_DONE    (WM_APP + 2)

/* ------------------------------------------------------------------ */
/* Mirrors                                                             */
/* ------------------------------------------------------------------ */
typedef struct {
    const wchar_t *name;    /* shown in UI, exactly as requested */
    const wchar_t *prefix;  /* scheme + host + optional path prefix, ending with '/' */
} MirrorDef;

extern const MirrorDef g_mirrors[GH_MIRROR_COUNT];
const wchar_t *gh_route_name(int route_index);
int  gh_build_route_url(int route_index, const wchar_t *canonical, wchar_t *out, size_t out_cap);

/* ------------------------------------------------------------------ */
/* URL parsing                                                         */
/* ------------------------------------------------------------------ */
typedef enum {
    PARSE_EMPTY = 0,
    PARSE_OK,
    PARSE_INVALID
} ParseStatus;

typedef enum {
    GH_TYPE_RELEASE = 0,
    GH_TYPE_ARCHIVE,
    GH_TYPE_RAW,
    GH_TYPE_GIST
} GhFileType;

typedef struct {
    ParseStatus status;
    wchar_t input[GH_MAX_URL];
    wchar_t canonical[GH_MAX_URL];  /* real GitHub file URL, no mirror prefix */
    wchar_t filename[GH_MAX_NAME];  /* suggested local filename */
    wchar_t repo[260];              /* owner/repo, may be empty */
    GhFileType type;
    wchar_t message[512];           /* human readable parse summary / error */
} ParsedLink;

void parse_github_input(const wchar_t *input, ParsedLink *out);
int  build_mirror_url(int mirror_index, const wchar_t *canonical,
                      wchar_t *out, size_t out_cap);

/* ------------------------------------------------------------------ */
/* Utilities                                                           */
/* ------------------------------------------------------------------ */
unsigned long long gh_now_ms(void);
void gh_fmt_size(unsigned long long bytes, wchar_t *buf, size_t cap);
void gh_fmt_size_dec(unsigned long long bytes, wchar_t *buf, size_t cap);
void gh_fmt_duration(unsigned long long seconds, wchar_t *buf, size_t cap);
void gh_fmt_time(long long unix_ms, wchar_t *buf, size_t cap);
int  gh_wide_to_utf8(const wchar_t *src, char *dst, int dst_cap);
int  gh_utf8_to_wide(const char *src, wchar_t *dst, int dst_cap);
void gh_sanitize_filename(const wchar_t *name, wchar_t *out, size_t out_cap);
int  gh_ensure_dir_tree(const wchar_t *dir);
void gh_format_win32_error(DWORD err, wchar_t *buf, size_t cap);

/* ------------------------------------------------------------------ */
/* History (UTF-8 TSV, stored next to the executable)                  */
/* ------------------------------------------------------------------ */
typedef enum {
    HS_DOWNLOADING = 0,
    HS_COMPLETED   = 1,
    HS_FAILED      = 2,
    HS_CANCELED    = 3,
    HS_INTERRUPTED = 4
} HistStatus;

typedef struct {
    int id;
    wchar_t url[GH_MAX_URL];
    wchar_t filename[GH_MAX_NAME];
    wchar_t path[GH_MAX_PATH];
    wchar_t mirror[128];
    unsigned long long size;
    unsigned long long downloaded;
    int status;
    long long time_ms;
    int threads;
    wchar_t error[256];
} HistoryItem;

typedef struct {
    HistoryItem *items;
    int count;
    int cap;
    int next_id;
} History;

void history_init(History *h);
void history_free(History *h);
void history_load(History *h, const wchar_t *path);
int  history_save(const History *h, const wchar_t *path);
HistoryItem *history_add(History *h, const HistoryItem *item);
HistoryItem *history_find(History *h, int id);
int  history_index_of(const History *h, int id);
void history_remove_at(History *h, int index);

/* Returns 1 if the partial meta belongs to the given canonical URL. */
int  gh_meta_matches(const wchar_t *meta_path, const wchar_t *canonical);

/* ------------------------------------------------------------------ */
/* Download engine                                                     */
/* ------------------------------------------------------------------ */
typedef struct {
    unsigned long long start; /* absolute first byte */
    unsigned long long end;   /* absolute last byte, inclusive */
    unsigned long long done;  /* bytes already on disk from start */
} Segment;

typedef struct {
    CRITICAL_SECTION cs;
    int active;               /* 1 from start until coordinator finishes */
    int id;                   /* history id */
    int route_index;          /* 0..33 mirror, GH_ROUTE_DIRECT = direct */
    int threads_requested;
    int generation;
    wchar_t canonical[GH_MAX_URL];
    wchar_t route_name[128];
    wchar_t filename[GH_MAX_NAME];
    wchar_t final_path[GH_MAX_PATH];
    wchar_t part_path[GH_MAX_PATH];
    wchar_t meta_path[GH_MAX_PATH];
    unsigned long long total;
    unsigned long long done;
    int segment_count;
    Segment segs[GH_MAX_SEGMENTS];
    int range_supported;
    int result;               /* 0 running, 1 success, 2 failed, 3 canceled */
    int cancel_requested;
    int internal_stop;
    wchar_t status[160];
    wchar_t error[512];
    HANDLE cancel_event;
    HANDLE coord_thread;
    DWORD start_tick;
    DWORD end_tick;
    HWND notify_hwnd;
} DownloadJob;

typedef struct {
    int history_id;
    int route_index;
    wchar_t canonical[GH_MAX_URL];
    wchar_t route_name[128];
    wchar_t final_path[GH_MAX_PATH];
    int threads;
    HWND notify_hwnd;
} DownloadRequest;

void download_init(DownloadJob *job);
void download_destroy(DownloadJob *job);
int  download_start(DownloadJob *job, const DownloadRequest *req);
void download_cancel(DownloadJob *job);
void download_join(DownloadJob *job);

/* ------------------------------------------------------------------ */
/* Speed test engine                                                   */
/* ------------------------------------------------------------------ */
typedef struct {
    int state;                /* 0 pending, 1 testing, 2 ok, 3 failed, 4 canceled */
    DWORD http_status;
    double speed_bps;
    double speed_mbps;        /* decimal MB/s, 1e6 bytes/s */
    unsigned long long sample_bytes;
    unsigned long long total;
    int latency_ms;
    wchar_t error[160];
} SpeedResult;

typedef struct {
    int index;                /* built-in mirror index */
    wchar_t url[GH_MAX_URL + 128];
    HANDLE cancel_event;
    void *owner;              /* SpeedJob* */
    int slot_hint;
} SpeedTask;

typedef struct {
    CRITICAL_SECTION cs;
    int testing;
    int cancel;
    int done_count;
    int generation;
    int order[GH_ROUTE_COUNT];        /* route indices in display order */
    SpeedResult res[GH_ROUTE_COUNT];  /* indexed by route index */
    SpeedTask tasks[GH_ROUTE_COUNT];
    HANDLE threads[GH_ROUTE_COUNT];
    int thread_count;
    HANDLE cancel_event;
    HANDLE semaphore;
    wchar_t tested_url[GH_MAX_URL];
    HWND notify_hwnd;
} SpeedJob;

void speed_init(SpeedJob *sj);
void speed_destroy(SpeedJob *sj);
int  speed_start(SpeedJob *sj, HWND hwnd, const wchar_t *canonical);
void speed_cancel(SpeedJob *sj);
void speed_join(SpeedJob *sj);

/* ------------------------------------------------------------------ */
/* App paths                                                           */
/* ------------------------------------------------------------------ */
int gh_init_app_paths(wchar_t *base_dir, size_t base_cap,
                      wchar_t *download_dir, size_t dl_cap,
                      wchar_t *history_path, size_t hist_cap);

/* ------------------------------------------------------------------ */
/* Command-line mode (cli.c)                                           */
/* ------------------------------------------------------------------ */
/*
 * Handles argv when the program is started with arguments.
 * Returns the process exit code, or -1 when the GUI should start instead
 * (--gui, with an optional prefilled startup_url).
 */
int gh_cli_main(int argc, wchar_t **argv, wchar_t *startup_url, size_t startup_cap);

#endif /* GH_COMMON_H */
