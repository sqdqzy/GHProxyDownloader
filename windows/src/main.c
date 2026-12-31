/*
 * main.c - GHProxyDownloader (Windows C edition)
 * Native Win32 UI. No external UI toolkit: a small owner-drawn control set
 * (buttons + progress bar) on top of standard EDIT / COMBOBOX / LISTVIEW.
 */
#include "common.h"

#include <commctrl.h>
#include <shellapi.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#ifndef EM_SETCUEBANNER
#define EM_SETCUEBANNER 0x1501
#endif
#ifndef LVM_SETITEMTEXTW
#define LVM_SETITEMTEXTW (LVM_FIRST + 116)
#endif

#define MAIN_CLASS L"GHProxyMainWnd"
#define BTN_CLASS  L"GHProxyButton"
#define PRG_CLASS  L"GHProxyProgress"

/* Custom control messages (kept far away from WM_APP_SPEED_DONE / _DL_DONE). */
#define GHM_SETSTYLE  (WM_APP + 50)
#define GHM_SETBG     (WM_APP + 51)
#define GHM_SETACTIVE (WM_APP + 52)
#define GHM_SETPOS    (WM_APP + 53)
#define GHM_SETCOLOR  (WM_APP + 54)

enum {
    BTN_PRIMARY = 1,
    BTN_SECONDARY,
    BTN_GHOST,
    BTN_TAB
};

enum {
    IDC_EDIT_URL = 1001,
    IDC_BTN_PASTE,
    IDC_LBL_PARSE,
    IDC_LBL_ROUTE,
    IDC_LBL_THREADS,
    IDC_CB_THREADS,
    IDC_BTN_TEST,
    IDC_BTN_DOWNLOAD,
    IDC_LBL_STATUS,
    IDC_LBL_SPEED,
    IDC_PROGRESS,
    IDC_BTN_CANCEL,
    IDC_BTN_TAB_MIRROR,
    IDC_BTN_TAB_HISTORY,
    IDC_LBL_TABHINT,
    IDC_LIST_MIRROR,
    IDC_LIST_HISTORY,
    IDC_LBL_EMPTY,
    IDC_BTN_OPEN,
    IDC_BTN_FOLDER,
    IDC_BTN_SHARE,
    IDC_BTN_COPYLINK,
    IDC_BTN_RETRY,
    IDC_BTN_DELETE,
    IDC_LBL_TITLE,
    IDC_LBL_SUBTITLE,
    IDC_LBL_URL
};

#define TAB_MIRROR  0
#define TAB_HISTORY 1
#define TIMER_PARSE 1

/* Palette */
#define COL_BG            RGB(243, 245, 249)
#define COL_CARD          RGB(255, 255, 255)
#define COL_BORDER        RGB(224, 230, 238)
#define COL_TEXT          RGB(17, 24, 39)
#define COL_MUTED         RGB(96, 106, 122)
#define COL_ACCENT        RGB(37, 99, 235)
#define COL_ACCENT_HOVER  RGB(29, 78, 216)
#define COL_ACCENT_PRESS  RGB(30, 64, 175)
#define COL_ACCENT_DIS    RGB(191, 211, 247)
#define COL_SUCCESS       RGB(22, 163, 74)
#define COL_DANGER        RGB(220, 38, 38)
#define COL_TRACK         RGB(230, 235, 242)
#define COL_BORDER_INPUT  RGB(203, 213, 225)

static HINSTANCE g_hinst;
static HWND g_hwnd;
static int g_dpi = 96;
static int g_minTrackW, g_minTrackH;

static HFONT g_fontTitle, g_fontSub, g_fontBody, g_fontBold, g_fontSmall, g_fontEdit;
static HBRUSH g_brBg, g_brWhite;
static RECT g_rcCard1, g_rcCard2, g_rcCard3, g_rcLogo;

/* Controls */
static HWND g_editUrl, g_btnPaste, g_btnTest, g_btnDownload, g_btnCancel;
static HWND g_cbThreads, g_progress;
static HWND g_lblTitle, g_lblSubtitle, g_lblUrl, g_lblParse, g_lblRoute, g_lblThreads;
static HWND g_lblStatus, g_lblSpeed, g_lblTabHint, g_lblEmpty;
static HWND g_btnTabMirror, g_btnTabHistory;
static HWND g_listMirror, g_listHistory;
static HWND g_btnOpen, g_btnFolder, g_btnShare, g_btnCopyLink, g_btnRetry, g_btnDelete;

/* State */
static ParsedLink g_parsed;
static wchar_t g_lastCanonical[GH_MAX_URL];
static SpeedJob g_speed;
static DownloadJob g_job;
static History g_hist;
static wchar_t g_downloadDir[GH_MAX_PATH];
static wchar_t g_histPath[GH_MAX_PATH];
static int g_activeTab = TAB_MIRROR;
static int g_dl_busy = 0;
static int g_cancel_requested = 0;
static int g_active_id = 0;
static int g_discard_speed = 0;
static int g_has_results = 0;
static int g_selected_route = -1;       /* auto-selected fastest route, -1 = none */
static double g_selected_speed = -1.0;  /* MB/s, -1 = empty file/unknown */
static wchar_t g_test_target_url[GH_MAX_URL];
static int g_test_for_retry = 0;        /* current speed test belongs to a retry */
static int g_dl_after_test = 0;         /* 0 none, 1 new download, 2 retry pending id */
static int g_pending_dl_id = 0;
static int g_restart_test_after_cancel = 0;
static int g_rendered_state[GH_ROUTE_COUNT];
static int g_refreshing = 0;
static int g_status_kind = 0;
static COLORREF g_progress_color = COL_ACCENT;
static unsigned long long g_lastDone = 0;
static ULONGLONG g_lastTick = 0;
static ULONGLONG g_lastHistSave = 0;
static double g_speed_smooth = 0.0;
static wchar_t g_startup_arg[GH_MAX_URL];

#define S(v) MulDiv((v), g_dpi, 96)

/* ------------------------------------------------------------------ */
/* Small helpers                                                       */
/* ------------------------------------------------------------------ */
static void copy_text(wchar_t *dst, size_t cap, const wchar_t *src)
{
    if (!cap) return;
    if (!src) src = L"";
    wcsncpy(dst, src, cap - 1);
    dst[cap - 1] = 0;
}

static void basename_of(const wchar_t *path, wchar_t *out, size_t cap)
{
    const wchar_t *p = wcsrchr(path, L'\\');
    if (!p) p = wcsrchr(path, L'/');
    copy_text(out, cap, p ? p + 1 : path);
}

static HFONT make_font(int pt, int weight)
{
    return CreateFontW(-MulDiv(pt * 10, g_dpi, 720), 0, 0, 0, weight, FALSE, FALSE, FALSE,
                       DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                       DEFAULT_PITCH | FF_DONTCARE, L"Microsoft YaHei UI");
}

static void fill_round_rect(HDC hdc, RECT rc, int radius, COLORREF fill, COLORREF border)
{
    HBRUSH br = CreateSolidBrush(fill);
    HPEN pen = border ? CreatePen(PS_SOLID, 1, border) : (HPEN)GetStockObject(NULL_PEN);
    HGDIOBJ oldBr = SelectObject(hdc, br);
    HGDIOBJ oldPen = SelectObject(hdc, pen);
    RoundRect(hdc, rc.left, rc.top, rc.right, rc.bottom, radius * 2, radius * 2);
    SelectObject(hdc, oldBr);
    SelectObject(hdc, oldPen);
    DeleteObject(br);
    if (border) DeleteObject(pen);
}

static void paint_header_logo(HDC hdc)
{
    RECT rc = g_rcLogo;
    int w = rc.right - rc.left, h = rc.bottom - rc.top;
    fill_round_rect(hdc, rc, S(11), COL_ACCENT, 0);
    int cx = rc.left + w / 2;
    int penW = S(3) > 2 ? S(3) : 2;
    HPEN pen = CreatePen(PS_SOLID, penW, RGB(255, 255, 255));
    HGDIOBJ oldPen = SelectObject(hdc, pen);
    /* shaft */
    int top = rc.top + h * 20 / 100;
    int bottom = rc.top + h * 56 / 100;
    MoveToEx(hdc, cx, top, NULL);
    LineTo(hdc, cx, bottom);
    /* arrow head */
    int wing = w * 22 / 100;
    MoveToEx(hdc, cx - wing, bottom - wing, NULL);
    LineTo(hdc, cx, bottom);
    LineTo(hdc, cx + wing, bottom - wing);
    /* tray */
    int ty = rc.top + h * 72 / 100;
    int tw = w * 27 / 100;
    MoveToEx(hdc, cx - tw, ty, NULL);
    LineTo(hdc, cx + tw, ty);
    SelectObject(hdc, oldPen);
    DeleteObject(pen);
}

/* ------------------------------------------------------------------ */
/* Owner-drawn button                                                  */
/* ------------------------------------------------------------------ */
typedef struct {
    int style;
    int hover;
    int pressed;
    int active;
    int tracking;
    int enabled;
    HFONT font;
    COLORREF parent_bg;
    wchar_t text[64];
} GhButtonData;

static void btn_send_click(HWND hwnd)
{
    HWND parent = GetParent(hwnd);
    if (!parent) return;
    int id = GetDlgCtrlID(hwnd);
    PostMessageW(parent, WM_COMMAND, MAKEWPARAM(id, BN_CLICKED), (LPARAM)hwnd);
}

static void btn_paint(HWND hwnd, GhButtonData *d, HDC hdc)
{
    RECT rc;
    GetClientRect(hwnd, &rc);
    HDC mem = CreateCompatibleDC(hdc);
    HBITMAP bmp = CreateCompatibleBitmap(hdc, rc.right, rc.bottom);
    HGDIOBJ oldBmp = SelectObject(mem, bmp);

    HBRUSH bg = CreateSolidBrush(d->parent_bg);
    FillRect(mem, &rc, bg);
    DeleteObject(bg);

    int enabled = d->enabled && IsWindowEnabled(hwnd);
    int radius = S(8);
    RECT box = rc;
    box.right -= 1;
    box.bottom -= 1;

    if (d->style == BTN_TAB) {
        COLORREF fg = d->active ? COL_ACCENT : (d->hover ? COL_TEXT : COL_MUTED);
        HFONT font = d->font ? d->font : g_fontBold;
        HGDIOBJ oldFont = SelectObject(mem, font);
        SetBkMode(mem, TRANSPARENT);
        SetTextColor(mem, fg);
        DrawTextW(mem, d->text, -1, &box, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        if (d->active) {
            int uw = S(26), uh = S(3);
            RECT ur;
            ur.left = (rc.left + rc.right) / 2 - uw / 2;
            ur.right = ur.left + uw;
            ur.bottom = rc.bottom - S(1);
            ur.top = ur.bottom - uh;
            fill_round_rect(mem, ur, uh / 2, COL_ACCENT, 0);
        }
        SelectObject(mem, oldFont);
    } else {
        COLORREF fill, border, fg;
        if (d->style == BTN_PRIMARY) {
            fill = enabled ? (d->pressed ? COL_ACCENT_PRESS : (d->hover ? COL_ACCENT_HOVER : COL_ACCENT)) : COL_ACCENT_DIS;
            border = 0;
            fg = RGB(255, 255, 255);
        } else if (d->style == BTN_GHOST) {
            fill = d->pressed ? RGB(223, 231, 242) : (d->hover ? RGB(233, 238, 246) : d->parent_bg);
            border = 0;
            fg = enabled ? COL_TEXT : RGB(160, 168, 180);
        } else {
            fill = enabled ? (d->pressed ? RGB(232, 238, 248) : (d->hover ? RGB(246, 248, 252) : COL_CARD)) : RGB(247, 248, 250);
            border = enabled ? (d->hover ? RGB(180, 192, 208) : COL_BORDER_INPUT) : RGB(229, 231, 235);
            fg = enabled ? COL_TEXT : RGB(160, 168, 180);
        }
        fill_round_rect(mem, box, radius, fill, border);

        HFONT font = d->font ? d->font : g_fontBody;
        HGDIOBJ oldFont = SelectObject(mem, font);
        SetBkMode(mem, TRANSPARENT);
        SetTextColor(mem, fg);
        RECT trc = box;
        trc.left += S(6);
        trc.right -= S(6);
        DrawTextW(mem, d->text, -1, &trc, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        if (GetFocus() == hwnd) {
            RECT fr = box;
            InflateRect(&fr, -S(3), -S(3));
            SetTextColor(mem, d->style == BTN_PRIMARY ? RGB(255, 255, 255) : COL_ACCENT);
            SetBkColor(mem, fill);
            DrawFocusRect(mem, &fr);
        }
        SelectObject(mem, oldFont);
    }

    BitBlt(hdc, 0, 0, rc.right, rc.bottom, mem, 0, 0, SRCCOPY);
    SelectObject(mem, oldBmp);
    DeleteObject(bmp);
    DeleteDC(mem);
}

static LRESULT CALLBACK button_proc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    GhButtonData *d = (GhButtonData *)GetWindowLongPtrW(hwnd, GWLP_USERDATA);
    switch (msg) {
    case WM_NCCREATE: {
        GhButtonData *nd = (GhButtonData *)calloc(1, sizeof(GhButtonData));
        if (!nd) return FALSE;
        nd->style = BTN_SECONDARY;
        nd->enabled = 1;
        nd->parent_bg = COL_CARD;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, (LONG_PTR)nd);
        return DefWindowProcW(hwnd, msg, wParam, lParam);
    }
    case WM_NCDESTROY:
        if (d) { free(d); SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0); }
        return DefWindowProcW(hwnd, msg, wParam, lParam);
    case GHM_SETSTYLE:
        if (d) { d->style = (int)wParam; InvalidateRect(hwnd, NULL, FALSE); }
        return 0;
    case GHM_SETBG:
        if (d) { d->parent_bg = (COLORREF)wParam; InvalidateRect(hwnd, NULL, FALSE); }
        return 0;
    case GHM_SETACTIVE:
        if (d) { d->active = (int)wParam; InvalidateRect(hwnd, NULL, FALSE); }
        return 0;
    case WM_SETFONT: {
        if (d) d->font = (HFONT)wParam;
        InvalidateRect(hwnd, NULL, FALSE);
        return 0;
    }
    case WM_GETFONT:
        return d ? (LRESULT)d->font : 0;
    case WM_SETTEXT: {
        if (!d) return FALSE;
        const wchar_t *s = (const wchar_t *)lParam;
        copy_text(d->text, 64, s ? s : L"");
        InvalidateRect(hwnd, NULL, FALSE);
        return TRUE;
    }
    case WM_GETTEXT: {
        if (!d) return 0;
        size_t n = wcslen(d->text);
        if (wParam == 0) return 0;
        size_t cpy = n < (size_t)wParam - 1 ? n : (size_t)wParam - 1;
        memcpy((wchar_t *)lParam, d->text, cpy * sizeof(wchar_t));
        ((wchar_t *)lParam)[cpy] = 0;
        return (LRESULT)cpy;
    }
    case WM_GETTEXTLENGTH:
        return d ? (LRESULT)wcslen(d->text) : 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_ENABLE:
        if (d) { d->enabled = (int)wParam; d->hover = 0; d->pressed = 0; }
        InvalidateRect(hwnd, NULL, FALSE);
        return 0;
    case WM_MOUSEMOVE:
        if (d) {
            if (!d->tracking) {
                TRACKMOUSEEVENT tme;
                memset(&tme, 0, sizeof(tme));
                tme.cbSize = sizeof(tme);
                tme.dwFlags = TME_LEAVE;
                tme.hwndTrack = hwnd;
                TrackMouseEvent(&tme);
                d->tracking = 1;
            }
            if (!d->hover) { d->hover = 1; InvalidateRect(hwnd, NULL, FALSE); }
        }
        return 0;
    case WM_MOUSELEAVE:
        if (d) { d->tracking = 0; d->hover = 0; d->pressed = 0; InvalidateRect(hwnd, NULL, FALSE); }
        return 0;
    case WM_LBUTTONDOWN:
        if (d && IsWindowEnabled(hwnd)) {
            SetFocus(hwnd);
            d->pressed = 1;
            SetCapture(hwnd);
            InvalidateRect(hwnd, NULL, FALSE);
        }
        return 0;
    case WM_LBUTTONUP:
        if (d && d->pressed) {
            RECT rc;
            GetClientRect(hwnd, &rc);
            POINT pt;
            pt.x = (short)LOWORD(lParam);
            pt.y = (short)HIWORD(lParam);
            int inside = PtInRect(&rc, pt);
            d->pressed = 0;
            ReleaseCapture();
            InvalidateRect(hwnd, NULL, FALSE);
            if (inside && IsWindowEnabled(hwnd)) btn_send_click(hwnd);
        }
        return 0;
    case WM_CAPTURECHANGED:
        if (d && d->pressed) { d->pressed = 0; InvalidateRect(hwnd, NULL, FALSE); }
        return 0;
    case WM_KEYDOWN:
        if (d && (wParam == VK_SPACE || wParam == VK_RETURN)) {
            if (IsWindowEnabled(hwnd)) {
                if (wParam == VK_RETURN) btn_send_click(hwnd);
                else { d->pressed = 1; InvalidateRect(hwnd, NULL, FALSE); }
            }
            return 0;
        }
        break;
    case WM_KEYUP:
        if (d && wParam == VK_SPACE && d->pressed) {
            d->pressed = 0;
            InvalidateRect(hwnd, NULL, FALSE);
            if (IsWindowEnabled(hwnd)) btn_send_click(hwnd);
            return 0;
        }
        break;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(hwnd, &ps);
        if (d) btn_paint(hwnd, d, hdc);
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_GETDLGCODE:
        return DLGC_BUTTON | DLGC_WANTCHARS;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

static HWND mk_button(HWND parent, int id, const wchar_t *text, int style, COLORREF parentBg,
                      HFONT font, int x, int y, int w, int h, int visible)
{
    HWND hw = CreateWindowExW(0, BTN_CLASS, text,
                              WS_CHILD | WS_VISIBLE | WS_TABSTOP,
                              x, y, w, h, parent, (HMENU)(INT_PTR)id, g_hinst, NULL);
    SetWindowTextW(hw, text);
    SendMessageW(hw, GHM_SETSTYLE, (WPARAM)style, 0);
    SendMessageW(hw, GHM_SETBG, (WPARAM)parentBg, 0);
    if (font) SendMessageW(hw, WM_SETFONT, (WPARAM)font, TRUE);
    if (!visible) ShowWindow(hw, SW_HIDE);
    return hw;
}

/* ------------------------------------------------------------------ */
/* Owner-drawn progress bar                                            */
/* ------------------------------------------------------------------ */
typedef struct {
    int pos;          /* 0..1000 */
    COLORREF color;
} GhProgressData;

static LRESULT CALLBACK progress_proc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    GhProgressData *d = (GhProgressData *)GetWindowLongPtrW(hwnd, GWLP_USERDATA);
    switch (msg) {
    case WM_NCCREATE: {
        GhProgressData *nd = (GhProgressData *)calloc(1, sizeof(GhProgressData));
        if (!nd) return FALSE;
        nd->color = COL_ACCENT;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, (LONG_PTR)nd);
        return DefWindowProcW(hwnd, msg, wParam, lParam);
    }
    case WM_NCDESTROY:
        if (d) { free(d); SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0); }
        return DefWindowProcW(hwnd, msg, wParam, lParam);
    case GHM_SETPOS:
        if (d) {
            int np = (int)wParam;
            if (np < 0) np = 0;
            if (np > 1000) np = 1000;
            if (np != d->pos) { d->pos = np; InvalidateRect(hwnd, NULL, FALSE); }
        }
        return 0;
    case GHM_SETCOLOR:
        if (d) { d->color = (COLORREF)wParam; InvalidateRect(hwnd, NULL, FALSE); }
        return 0;
    case WM_SIZE:
        InvalidateRect(hwnd, NULL, FALSE);
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(hwnd, &ps);
        RECT rc;
        GetClientRect(hwnd, &rc);
        HBRUSH white = CreateSolidBrush(COL_CARD);
        FillRect(hdc, &rc, white);
        DeleteObject(white);
        int rad = (rc.bottom - rc.top) / 2;
        if (rad < 2) rad = 2;
        fill_round_rect(hdc, rc, rad, COL_TRACK, 0);
        int pos = d ? d->pos : 0;
        if (pos > 0) {
            RECT fill = rc;
            int fullW = rc.right - rc.left;
            int fw = (int)((long long)fullW * pos / 1000);
            if (fw > fullW) fw = fullW;
            if (fw < (rc.bottom - rc.top)) fw = rc.bottom - rc.top;
            if (fw > fullW) fw = fullW;
            fill.right = rc.left + fw;
            fill_round_rect(hdc, fill, rad, d ? d->color : COL_ACCENT, 0);
        }
        EndPaint(hwnd, &ps);
        return 0;
    }
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

/* ------------------------------------------------------------------ */
/* Label colours                                                       */
/* ------------------------------------------------------------------ */
static int label_is_on_bg(int id)
{
    return id == IDC_LBL_TITLE || id == IDC_LBL_SUBTITLE || id == IDC_LBL_TABHINT;
}

static COLORREF label_fg_color(int id)
{
    switch (id) {
    case IDC_LBL_TITLE: return COL_TEXT;
    case IDC_LBL_SUBTITLE: return COL_MUTED;
    case IDC_LBL_URL: case IDC_LBL_THREADS: return COL_TEXT;
    case IDC_LBL_ROUTE: return (g_selected_route >= 0 && g_has_results) ? COL_ACCENT : COL_MUTED;
    case IDC_LBL_PARSE:
        if (g_parsed.status == PARSE_OK) return COL_SUCCESS;
        if (g_parsed.status == PARSE_INVALID) return COL_DANGER;
        return COL_MUTED;
    case IDC_LBL_STATUS:
        switch (g_status_kind) {
        case 1: return COL_SUCCESS;
        case 2: return COL_DANGER;
        case 3: return COL_ACCENT;
        case 4: return COL_TEXT;
        default: return COL_MUTED;
        }
    case IDC_LBL_SPEED: return COL_MUTED;
    case IDC_LBL_TABHINT: return COL_MUTED;
    case IDC_LBL_EMPTY: return RGB(148, 158, 172);
    default: return COL_TEXT;
    }
}

static HWND mk_label(HWND parent, int id, const wchar_t *text, DWORD extraStyle, HFONT font)
{
    HWND hw = CreateWindowExW(0, L"STATIC", text,
                              WS_CHILD | WS_VISIBLE | SS_NOPREFIX | extraStyle,
                              0, 0, 10, 10, parent, (HMENU)(INT_PTR)id, g_hinst, NULL);
    if (font) SendMessageW(hw, WM_SETFONT, (WPARAM)font, TRUE);
    return hw;
}

static void set_label_text(HWND lbl, const wchar_t *text)
{
    SetWindowTextW(lbl, text);
    InvalidateRect(lbl, NULL, TRUE);
}

static void set_status_text(const wchar_t *text, int kind)
{
    g_status_kind = kind;
    set_label_text(g_lblStatus, text);
}

static void set_speed_label(const wchar_t *text)
{
    set_label_text(g_lblSpeed, text);
}

static void set_progress(int pos, COLORREF color)
{
    g_progress_color = color;
    SendMessageW(g_progress, GHM_SETPOS, (WPARAM)pos, 0);
    SendMessageW(g_progress, GHM_SETCOLOR, (WPARAM)color, 0);
}

/* ------------------------------------------------------------------ */
/* ListView helpers                                                    */
/* ------------------------------------------------------------------ */
static void lv_add_column(HWND lv, int idx, const wchar_t *title, int width)
{
    LVCOLUMNW col;
    memset(&col, 0, sizeof(col));
    col.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_SUBITEM | LVCF_FMT;
    col.fmt = LVCFMT_LEFT;
    col.cx = width;
    col.pszText = (LPWSTR)title;
    col.iSubItem = idx;
    SendMessageW(lv, LVM_INSERTCOLUMNW, (WPARAM)idx, (LPARAM)&col);
}

static void lv_set_text(HWND lv, int row, int sub, const wchar_t *text)
{
    LVITEMW it;
    memset(&it, 0, sizeof(it));
    it.iSubItem = sub;
    it.pszText = (LPWSTR)text;
    SendMessageW(lv, LVM_SETITEMTEXTW, (WPARAM)row, (LPARAM)&it);
}

static void lv_add_row(HWND lv, int row, const wchar_t *const *cols, int ncols, LPARAM lparam)
{
    LVITEMW it;
    memset(&it, 0, sizeof(it));
    it.mask = LVIF_TEXT | LVIF_PARAM;
    it.iItem = row;
    it.pszText = (LPWSTR)(ncols > 0 ? cols[0] : L"");
    it.lParam = lparam;
    SendMessageW(lv, LVM_INSERTITEMW, 0, (LPARAM)&it);
    for (int i = 1; i < ncols; i++) lv_set_text(lv, row, i, cols[i]);
}

static int lv_get_lparam(HWND lv, int row)
{
    LVITEMW it;
    memset(&it, 0, sizeof(it));
    it.mask = LVIF_PARAM;
    it.iItem = row;
    if (!SendMessageW(lv, LVM_GETITEMW, 0, (LPARAM)&it)) return 0;
    return (int)it.lParam;
}

static void lv_set_cols_width(HWND lv, const int *pct, int n, int totalW)
{
    int used = 0;
    for (int i = 0; i < n; i++) {
        int w;
        if (i == n - 1) w = totalW - used - S(4);
        else { w = totalW * pct[i] / 100; used += w; }
        if (w < S(40)) w = S(40);
        SendMessageW(lv, LVM_SETCOLUMNWIDTH, (WPARAM)i, MAKELPARAM(w, 0));
    }
}

/* ------------------------------------------------------------------ */
/* Forward declarations                                                */
/* ------------------------------------------------------------------ */
static void parse_now(void);
static void start_speed_test(int for_retry);
static void update_route_label(void);
static void fill_mirror_placeholders(void);
static void refresh_history_list(int select_id);
static void update_controls(void);
static void switch_tab(int tab);
static int start_download_for_item(int id, int route, int threads);
static void on_download_clicked(void);

/* ------------------------------------------------------------------ */
/* Combobox + mirror table                                             */
/* ------------------------------------------------------------------ */
static int selected_threads(void)
{
    int sel = (int)SendMessageW(g_cbThreads, CB_GETCURSEL, 0, 0);
    if (sel == CB_ERR) return 8;
    LRESULT d = SendMessageW(g_cbThreads, CB_GETITEMDATA, (WPARAM)sel, 0);
    if (d == CB_ERR) return 8;
    return (int)d;
}

static void mirror_row_format(const SpeedResult *r, wchar_t *c1, wchar_t *c2, wchar_t *c3,
                              size_t c1cap, size_t c2cap, size_t c3cap)
{
    switch (r->state) {
    case 0:
        copy_text(c1, c1cap, L"等待测速"); copy_text(c2, c2cap, L"—"); copy_text(c3, c3cap, L"—");
        break;
    case 1:
        copy_text(c1, c1cap, L"测速中…"); copy_text(c2, c2cap, L"…"); copy_text(c3, c3cap, L"…");
        break;
    case 2:
        copy_text(c1, c1cap, L"可用");
        if (r->speed_mbps < 0) copy_text(c2, c2cap, L"空文件");
        else swprintf(c2, c2cap, L"%.2f MB/s", r->speed_mbps);
        swprintf(c3, c3cap, L"%d ms", r->latency_ms);
        break;
    case 4:
        copy_text(c1, c1cap, L"已取消"); copy_text(c2, c2cap, L"—"); copy_text(c3, c3cap, L"—");
        break;
    default:
        copy_text(c1, c1cap, L"失败"); copy_text(c2, c2cap, L"—"); copy_text(c3, c3cap, L"—");
        break;
    }
}

static void update_mirror_row(int row, int idx, const SpeedResult *r)
{
    (void)idx;
    wchar_t c1[32], c2[40], c3[32], c4[220];
    mirror_row_format(r, c1, c2, c3, 32, 40, 32);
    if (r->state == 2) {
        if (r->http_status) swprintf(c4, 220, L"HTTP %lu · 连接正常", (unsigned long)r->http_status);
        else copy_text(c4, 220, L"连接正常");
    } else if (r->state == 3) {
        copy_text(c4, 220, r->error[0] ? r->error : L"测速失败");
    } else if (r->state == 4) {
        copy_text(c4, 220, L"已取消测速");
    } else if (r->state == 0) {
        copy_text(c4, 220, L"等待中");
    } else {
        copy_text(c4, 220, L"正在测试 512 KB 样本");
    }
    lv_set_text(g_listMirror, row, 1, c1);
    lv_set_text(g_listMirror, row, 2, c2);
    lv_set_text(g_listMirror, row, 3, c3);
    lv_set_text(g_listMirror, row, 4, c4);
}

static void fill_mirror_placeholders(void)
{
    SendMessageW(g_listMirror, LVM_DELETEALLITEMS, 0, 0);
    for (int r = 0; r < GH_ROUTE_COUNT; r++) {
        int idx = (r == 0) ? GH_ROUTE_DIRECT : (r - 1); /* direct first, then mirrors */
        const wchar_t *cols[5] = { gh_route_name(idx), L"等待测速", L"—", L"—", L"—" };
        lv_add_row(g_listMirror, r, cols, 5, idx);
        g_rendered_state[idx] = 0;
    }
    for (int r = 0; r < GH_ROUTE_COUNT; r++) {
        SendMessageW(g_listMirror, LVM_SETITEMSTATE, (WPARAM)r,
                     (LPARAM)&(LVITEMW){ .stateMask = LVIS_SELECTED | LVIS_FOCUSED, .state = 0 });
    }
}

static void rebuild_mirror_rows_sorted(void)
{
    SendMessageW(g_listMirror, LVM_DELETEALLITEMS, 0, 0);
    for (int r = 0; r < GH_ROUTE_COUNT; r++) {
        int idx = g_speed.order[r];
        const SpeedResult *sr = &g_speed.res[idx];
        wchar_t c1[32], c2[40], c3[32], c4[220];
        mirror_row_format(sr, c1, c2, c3, 32, 40, 32);
        if (sr->state == 2) {
            if (sr->http_status) swprintf(c4, 220, L"HTTP %lu · 连接正常", (unsigned long)sr->http_status);
            else copy_text(c4, 220, L"连接正常");
        } else {
            copy_text(c4, 220, sr->error[0] ? sr->error : L"测速失败");
        }
        const wchar_t *cols[5] = { gh_route_name(idx), c1, c2, c3, c4 };
        lv_add_row(g_listMirror, r, cols, 5, idx);
        g_rendered_state[idx] = sr->state;
    }
    if (GH_ROUTE_COUNT > 0) {
        SendMessageW(g_listMirror, LVM_SETITEMSTATE, 0,
                     (LPARAM)&(LVITEMW){ .stateMask = LVIS_SELECTED | LVIS_FOCUSED,
                                         .state = LVIS_SELECTED | LVIS_FOCUSED });
    }
}

/* ------------------------------------------------------------------ */
/* Status / controls                                                   */
/* ------------------------------------------------------------------ */
static int selected_hist_id(void)
{
    if (!g_listHistory) return 0;
    int row = (int)SendMessageW(g_listHistory, LVM_GETNEXTITEM, (WPARAM)-1, LVNI_SELECTED);
    if (row < 0) return 0;
    return lv_get_lparam(g_listHistory, row);
}

static HistoryItem *selected_history_item(void)
{
    int id = selected_hist_id();
    return id > 0 ? history_find(&g_hist, id) : NULL;
}

static void update_history_buttons(void)
{
    HistoryItem *it = selected_history_item();
    int completed = it && it->status == HS_COMPLETED;
    int incomplete = it && it->status != HS_COMPLETED;
    EnableWindow(g_btnOpen, completed);
    EnableWindow(g_btnFolder, completed);
    EnableWindow(g_btnShare, completed);
    EnableWindow(g_btnCopyLink, it != NULL);
    EnableWindow(g_btnRetry, incomplete && !g_dl_busy && !g_speed.testing);
    EnableWindow(g_btnDelete, it != NULL && !(g_dl_busy && g_active_id == it->id));
}

static void update_route_label(void)
{
    if (!g_lblRoute) return;
    wchar_t buf[360];
    if (g_speed.testing) {
        copy_text(buf, 360, L"优选线路：正在自动测速…");
    } else if (g_selected_route >= 0 && g_has_results) {
        if (g_selected_speed < 0)
            swprintf(buf, 360, L"优选线路：%ls（空文件）", gh_route_name(g_selected_route));
        else
            swprintf(buf, 360, L"优选线路：%ls（%.2f MB/s）", gh_route_name(g_selected_route), g_selected_speed);
    } else if (g_has_results) {
        copy_text(buf, 360, L"优选线路：无可用线路（点击“下载”可自动重试测速）");
    } else {
        copy_text(buf, 360, L"优选线路：自动测速后选择最快线路（GitHub 直连 + 34 个镜像）");
    }
    set_label_text(g_lblRoute, buf);
}

static void update_controls(void)
{
    int parse_ok = g_parsed.status == PARSE_OK;
    int speed_busy = g_speed.testing;
    EnableWindow(g_btnTest, parse_ok && !g_dl_busy);
    SetWindowTextW(g_btnTest, speed_busy ? L"取消测速" : (g_has_results ? L"重新测速" : L"开始测速"));
    EnableWindow(g_btnDownload, parse_ok && !g_dl_busy && !speed_busy);
    EnableWindow(g_btnCancel, g_dl_busy && !g_cancel_requested);
    EnableWindow(g_cbThreads, !g_dl_busy);
    update_route_label();
    update_history_buttons();
}

/* ------------------------------------------------------------------ */
/* History list                                                        */
/* ------------------------------------------------------------------ */
static void history_status_text(int status, wchar_t *buf, size_t cap)
{
    switch (status) {
    case HS_DOWNLOADING: copy_text(buf, cap, L"下载中"); break;
    case HS_COMPLETED:   copy_text(buf, cap, L"已完成"); break;
    case HS_FAILED:      copy_text(buf, cap, L"失败"); break;
    case HS_CANCELED:    copy_text(buf, cap, L"已取消"); break;
    case HS_INTERRUPTED: copy_text(buf, cap, L"已中断"); break;
    default:             copy_text(buf, cap, L"—"); break;
    }
}

static void history_row_texts(const HistoryItem *it, wchar_t *sizeTxt, wchar_t *statusTxt,
                              wchar_t *pctTxt, wchar_t *timeTxt, size_t cap)
{
    if (it->size > 0) gh_fmt_size(it->size, sizeTxt, cap);
    else if (it->downloaded > 0) gh_fmt_size(it->downloaded, sizeTxt, cap);
    else copy_text(sizeTxt, cap, L"—");
    history_status_text(it->status, statusTxt, cap);
    if (it->status == HS_COMPLETED) copy_text(pctTxt, cap, L"100%");
    else if (it->size > 0) {
        double p = (double)it->downloaded * 100.0 / (double)it->size;
        if (p < 0) p = 0;
        if (p > 100) p = 100;
        swprintf(pctTxt, cap, L"%.0f%%", p);
    } else if (it->status == HS_DOWNLOADING) copy_text(pctTxt, cap, L"0%");
    else copy_text(pctTxt, cap, L"—");
    gh_fmt_time(it->time_ms, timeTxt, cap);
}

static void refresh_history_list(int select_id)
{
    if (!g_listHistory) return;
    int keep = select_id > 0 ? select_id : selected_hist_id();
    g_refreshing = 1;
    SendMessageW(g_listHistory, LVM_DELETEALLITEMS, 0, 0);
    int selRow = -1;
    wchar_t sizeTxt[32], statusTxt[32], pctTxt[16], timeTxt[32];
    for (int r = 0; r < g_hist.count; r++) {
        int i = g_hist.count - 1 - r;
        const HistoryItem *it = &g_hist.items[i];
        history_row_texts(it, sizeTxt, statusTxt, pctTxt, timeTxt, 32);
        const wchar_t *cols[6] = { it->filename, sizeTxt, statusTxt, pctTxt, timeTxt, it->mirror };
        lv_add_row(g_listHistory, r, cols, 6, it->id);
        if (it->id == keep) selRow = r;
    }
    g_refreshing = 0;
    if (selRow < 0 && g_hist.count > 0) selRow = 0;
    if (selRow >= 0) {
        SendMessageW(g_listHistory, LVM_SETITEMSTATE, (WPARAM)selRow,
                     (LPARAM)&(LVITEMW){ .stateMask = LVIS_SELECTED | LVIS_FOCUSED,
                                         .state = LVIS_SELECTED | LVIS_FOCUSED });
        SendMessageW(g_listHistory, LVM_ENSUREVISIBLE, (WPARAM)selRow, FALSE);
    }
    int empty = (g_hist.count == 0);
    if (g_activeTab == TAB_HISTORY && empty) {
        set_label_text(g_lblEmpty, L"暂无下载记录，完成下载后会显示在这里");
        ShowWindow(g_lblEmpty, SW_SHOW);
        SetWindowPos(g_lblEmpty, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    } else {
        ShowWindow(g_lblEmpty, SW_HIDE);
    }
    update_history_buttons();
}

/* ------------------------------------------------------------------ */
/* Clipboard helpers                                                   */
/* ------------------------------------------------------------------ */
static int clipboard_set_text(HWND owner, const wchar_t *text)
{
    size_t bytes = (wcslen(text) + 1) * sizeof(wchar_t);
    if (!OpenClipboard(owner)) return 0;
    EmptyClipboard();
    HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (!h) { CloseClipboard(); return 0; }
    void *p = GlobalLock(h);
    if (!p) { GlobalFree(h); CloseClipboard(); return 0; }
    memcpy(p, text, bytes);
    GlobalUnlock(h);
    if (!SetClipboardData(CF_UNICODETEXT, h)) { GlobalFree(h); CloseClipboard(); return 0; }
    CloseClipboard();
    return 1;
}

typedef struct {
    DWORD pFiles;
    POINT pt;
    BOOL fNC;
    BOOL fWide;
} GhDropFiles;

static int clipboard_set_file(HWND owner, const wchar_t *path)
{
    if (!OpenClipboard(owner)) return 0;
    EmptyClipboard();

    size_t chars = wcslen(path) + 2;
    SIZE_T bytes = sizeof(GhDropFiles) + chars * sizeof(wchar_t);
    HGLOBAL hDrop = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, bytes);
    if (hDrop) {
        GhDropFiles *df = (GhDropFiles *)GlobalLock(hDrop);
        if (df) {
            df->pFiles = sizeof(GhDropFiles);
            df->fWide = TRUE;
            memcpy((char *)df + sizeof(GhDropFiles), path, chars * sizeof(wchar_t));
            GlobalUnlock(hDrop);
            if (!SetClipboardData(CF_HDROP, hDrop)) GlobalFree(hDrop);
        } else {
            GlobalFree(hDrop);
        }
    }
    /* Also provide plain text so pasting into text fields stays useful. */
    size_t tbytes = (wcslen(path) + 1) * sizeof(wchar_t);
    HGLOBAL hText = GlobalAlloc(GMEM_MOVEABLE, tbytes);
    if (hText) {
        void *p = GlobalLock(hText);
        if (p) {
            memcpy(p, path, tbytes);
            GlobalUnlock(hText);
            if (!SetClipboardData(CF_UNICODETEXT, hText)) GlobalFree(hText);
        } else {
            GlobalFree(hText);
        }
    }
    CloseClipboard();
    return 1;
}

static int clipboard_get_text(HWND owner, wchar_t *out, size_t cap)
{
    if (!OpenClipboard(owner)) return 0;
    HANDLE h = GetClipboardData(CF_UNICODETEXT);
    int ok = 0;
    if (h) {
        const wchar_t *p = (const wchar_t *)GlobalLock(h);
        if (p) {
            copy_text(out, cap, p);
            GlobalUnlock(h);
            ok = 1;
        }
    }
    CloseClipboard();
    return ok;
}

/* ------------------------------------------------------------------ */
/* Parsing                                                             */
/* ------------------------------------------------------------------ */
static void show_parse_state(void)
{
    wchar_t buf[640];
    if (g_parsed.status == PARSE_OK) {
        swprintf(buf, 640, L"已解析：%ls", g_parsed.message);
        set_label_text(g_lblParse, buf);
    } else if (g_parsed.status == PARSE_INVALID) {
        swprintf(buf, 640, L"无法解析：%ls", g_parsed.message);
        set_label_text(g_lblParse, buf);
    } else {
        set_label_text(g_lblParse, L"支持 Release 资源、仓库源码包、blob/raw 文件及 owner/repo 简写；带镜像前缀的链接会自动还原");
    }
}

static void parse_now(void)
{
    wchar_t text[GH_MAX_URL];
    GetWindowTextW(g_editUrl, text, GH_MAX_URL);
    ParsedLink np;
    parse_github_input(text, &np);

    int changed;
    if (np.status == PARSE_OK && g_parsed.status == PARSE_OK) {
        changed = (wcscmp(np.canonical, g_lastCanonical) != 0);
    } else {
        changed = (np.status != g_parsed.status);
    }

    g_parsed = np;
    show_parse_state();
    if (np.status == PARSE_OK) copy_text(g_lastCanonical, GH_MAX_URL, np.canonical);
    else g_lastCanonical[0] = 0;

    if (changed) {
        g_selected_route = -1;
        g_selected_speed = -1.0;
        g_has_results = 0;
        g_dl_after_test = 0;
        g_pending_dl_id = 0;
        g_test_for_retry = 0;
        g_restart_test_after_cancel = 0;
        g_test_target_url[0] = 0;
        int valid = (np.status == PARSE_OK);
        if (g_speed.testing) {
            /* Do not start a second test while workers are still winding down. */
            g_discard_speed = 1;
            g_restart_test_after_cancel = valid;
            speed_cancel(&g_speed);
            update_route_label();
        } else if (valid && !g_dl_busy) {
            /* Automatic speed test: GitHub direct + 34 mirrors, fastest wins. */
            start_speed_test(0);
        } else {
            fill_mirror_placeholders();
            if (!g_dl_busy) {
                set_progress(0, COL_ACCENT);
                set_speed_label(L"");
                if (np.status == PARSE_INVALID) set_status_text(L"链接无效，请修正后重试", 2);
                else set_status_text(L"就绪：输入 GitHub 链接后会自动解析并测速", 0);
            }
            update_route_label();
        }
    }
    update_controls();
    InvalidateRect(g_lblParse, NULL, TRUE);
}

/* ------------------------------------------------------------------ */
/* Speed test actions (always automatic: 35 routes, fastest selected)  */
/* ------------------------------------------------------------------ */
static void start_speed_test(int for_retry)
{
    if (g_speed.testing || g_dl_busy) return;
    const wchar_t *url = NULL;
    if (for_retry) {
        HistoryItem *it = history_find(&g_hist, g_pending_dl_id);
        if (!it || it->status == HS_COMPLETED) {
            g_dl_after_test = 0;
            g_pending_dl_id = 0;
            g_test_for_retry = 0;
            return;
        }
        url = it->url;
        g_test_for_retry = 1;
    } else {
        if (g_parsed.status != PARSE_OK) return;
        url = g_parsed.canonical;
        g_test_for_retry = 0;
    }
    copy_text(g_test_target_url, GH_MAX_URL, url);
    g_has_results = 0;
    g_selected_route = -1;
    g_selected_speed = -1.0;
    g_discard_speed = 0;
    g_restart_test_after_cancel = 0;
    fill_mirror_placeholders();
    update_route_label();

    if (!speed_start(&g_speed, g_hwnd, url)) {
        g_dl_after_test = 0;
        g_pending_dl_id = 0;
        set_status_text(L"测速启动失败，请稍后重试", 2);
        update_route_label();
        update_controls();
        return;
    }
    set_progress(0, COL_ACCENT);
    set_status_text(for_retry
                        ? L"正在自动测速，为重试选择最快线路（GitHub 直连 + 34 个镜像）…"
                        : L"正在自动测速：GitHub 直连 + 34 个镜像，完成后自动选择最快线路…", 3);
    set_speed_label(L"并发 10 · 每个样本 512 KB");
    update_route_label();
    update_controls();
}

static void finish_speed_test(void)
{
    speed_join(&g_speed);
    int was_user_cancel = g_speed.cancel;
    /* In retry mode the tested URL belongs to a history item, not to the link box. */
    int retry_mode = g_test_for_retry;
    HistoryItem *retry_item = retry_mode ? history_find(&g_hist, g_pending_dl_id) : NULL;
    int target_ok = retry_mode ? (retry_item != NULL && retry_item->status != HS_COMPLETED)
                               : (g_parsed.status == PARSE_OK);
    int discard = g_discard_speed || g_speed.cancel || !target_ok ||
                  wcscmp(g_speed.tested_url, g_test_target_url) != 0;
    g_discard_speed = 0;

    if (discard) {
        g_has_results = 0;
        g_selected_route = -1;
        g_selected_speed = -1.0;
        g_dl_after_test = 0;
        g_pending_dl_id = 0;
        g_test_for_retry = 0;
        fill_mirror_placeholders();
        int restart = g_restart_test_after_cancel && g_parsed.status == PARSE_OK && !g_dl_busy;
        g_restart_test_after_cancel = 0;
        if (restart) {
            start_speed_test(0);
            return;
        }
        if (!g_dl_busy) {
            set_progress(0, COL_ACCENT);
            set_speed_label(L"");
            if (retry_mode) {
                set_status_text(was_user_cancel
                                    ? L"已取消测速；选中历史记录点击“重试下载”可重新自动测速并继续"
                                    : L"已取消重试前的自动测速", 0);
            } else if (g_parsed.status == PARSE_OK) {
                set_status_text(was_user_cancel
                                    ? L"已取消测速；点击“下载”会自动重新测速并选择最快线路"
                                    : L"测速已取消", 0);
            } else if (g_parsed.status == PARSE_INVALID) {
                set_status_text(L"链接无效，请修正后重试", 2);
            } else {
                set_status_text(L"就绪：输入 GitHub 链接后会自动解析并测速", 0);
            }
        }
        update_route_label();
        update_controls();
        return;
    }

    /* Rank: working routes by speed (desc), then failed routes by route index. */
    int ok[GH_ROUTE_COUNT], bad[GH_ROUTE_COUNT];
    int nok = 0, nbad = 0;
    for (int i = 0; i < GH_ROUTE_COUNT; i++) {
        if (g_speed.res[i].state == 2) ok[nok++] = i;
        else bad[nbad++] = i;
    }
    for (int i = 1; i < nok; i++) {
        int v = ok[i], j = i - 1;
        double sv = g_speed.res[v].speed_mbps;
        while (j >= 0) {
            double su = g_speed.res[ok[j]].speed_mbps;
            if (su > sv || (su == sv && ok[j] < v)) break;
            ok[j + 1] = ok[j];
            j--;
        }
        ok[j + 1] = v;
    }
    int p = 0;
    for (int i = 0; i < nok; i++) g_speed.order[p++] = ok[i];
    for (int i = 0; i < nbad; i++) g_speed.order[p++] = bad[i];

    g_has_results = 1;
    if (nok > 0) {
        g_selected_route = ok[0];
        g_selected_speed = g_speed.res[ok[0]].speed_mbps;
    } else {
        g_selected_route = -1;
        g_selected_speed = -1.0;
    }
    rebuild_mirror_rows_sorted(); /* also highlights the fastest row */
    set_progress(1000, nok > 0 ? COL_ACCENT : COL_DANGER);

    wchar_t st[700], sp[220];
    if (nok > 0) {
        int best = ok[0];
        swprintf(st, 700, L"测速完成：%d / %d 条线路可用，已自动选择最快线路 %ls",
                 nok, GH_ROUTE_COUNT, gh_route_name(best));
        if (g_selected_speed >= 0) {
            wchar_t tmp[700];
            swprintf(tmp, 700, L"%ls（%.2f MB/s）", st, g_selected_speed);
            copy_text(st, 700, tmp);
        }
        set_status_text(st, 1);
    } else {
        set_status_text(L"测速完成：GitHub 直连与 34 个镜像均不可用，请检查网络、代理或稍后重试", 2);
    }
    swprintf(sp, 220, L"%d / %d 可用 · 样本 512 KB（含直连）", nok, GH_ROUTE_COUNT);
    set_speed_label(sp);
    update_route_label();

    int action = g_dl_after_test;
    int pending_id = g_pending_dl_id;
    g_dl_after_test = 0;
    g_pending_dl_id = 0;
    g_test_for_retry = 0;
    update_controls();

    if (action == 1) {
        if (nok > 0 && g_parsed.status == PARSE_OK &&
            wcscmp(g_speed.tested_url, g_parsed.canonical) == 0) {
            on_download_clicked(); /* starts immediately with the auto-selected route */
        } else if (!g_dl_busy) {
            set_status_text(L"自动测速完成，但链接已变化，未开始下载", 0);
        }
    } else if (action == 2) {
        if (nok > 0 && pending_id > 0 && history_find(&g_hist, pending_id)) {
            start_download_for_item(pending_id, g_selected_route, selected_threads());
        } else if (nok <= 0) {
            HistoryItem *it = history_find(&g_hist, pending_id);
            if (it) copy_text(it->error, 256, L"自动测速失败：直连与 34 个镜像均不可用");
            history_save(&g_hist, g_histPath);
            refresh_history_list(pending_id);
            set_status_text(L"自动测速失败：GitHub 直连与 34 个镜像均不可用，无法重试下载", 2);
        }
    }
}

static int partial_exists_for_path(const wchar_t *final_path, const wchar_t *canonical)
{
    wchar_t part[GH_MAX_PATH], meta[GH_MAX_PATH];
    swprintf(part, GH_MAX_PATH, L"%ls.ghdl.part", final_path);
    swprintf(meta, GH_MAX_PATH, L"%ls.ghdl.meta", final_path);
    if (GetFileAttributesW(part) == INVALID_FILE_ATTRIBUTES) return 0;
    return gh_meta_matches(meta, canonical);
}

static void choose_final_path(const wchar_t *dir, const wchar_t *filename, const wchar_t *canonical,
                              wchar_t *out, size_t cap)
{
    wchar_t cand[GH_MAX_PATH];
    swprintf(cand, GH_MAX_PATH, L"%ls\\%ls", dir, filename);

    if (GetFileAttributesW(cand) == INVALID_FILE_ATTRIBUTES) {
        /* Reuse the plain name for an orphan partial of this URL, or when no
         * partial/meta files exist at all. */
        if (partial_exists_for_path(cand, canonical)) { copy_text(out, cap, cand); return; }
        wchar_t part[GH_MAX_PATH], metaPath[GH_MAX_PATH];
        swprintf(part, GH_MAX_PATH, L"%ls.ghdl.part", cand);
        swprintf(metaPath, GH_MAX_PATH, L"%ls.ghdl.meta", cand);
        if (GetFileAttributesW(part) == INVALID_FILE_ATTRIBUTES &&
            GetFileAttributesW(metaPath) == INVALID_FILE_ATTRIBUTES) {
            copy_text(out, cap, cand);
            return;
        }
    }

    /* Split name into stem + extension, then try "stem (n).ext". */
    wchar_t stem[GH_MAX_NAME], ext[GH_MAX_NAME];
    copy_text(stem, GH_MAX_NAME, filename);
    ext[0] = 0;
    wchar_t *dot = wcsrchr(stem, L'.');
    if (dot && dot != stem) { copy_text(ext, GH_MAX_NAME, dot); *dot = 0; }
    for (int n = 1; n < 10000; n++) {
        swprintf(cand, GH_MAX_PATH, L"%ls\\%ls (%d)%ls", dir, stem, n, ext);
        wchar_t part[GH_MAX_PATH], metaPath[GH_MAX_PATH];
        swprintf(part, GH_MAX_PATH, L"%ls.ghdl.part", cand);
        swprintf(metaPath, GH_MAX_PATH, L"%ls.ghdl.meta", cand);
        if (GetFileAttributesW(cand) == INVALID_FILE_ATTRIBUTES &&
            GetFileAttributesW(part) == INVALID_FILE_ATTRIBUTES &&
            GetFileAttributesW(metaPath) == INVALID_FILE_ATTRIBUTES) {
            copy_text(out, cap, cand);
            return;
        }
    }
    copy_text(out, cap, cand);
}

static int start_download_for_item(int id, int route, int threads)
{
    HistoryItem *it = history_find(&g_hist, id);
    if (!it) return 0;
    if (route < 0 || route >= GH_ROUTE_COUNT) route = 0;
    if (threads < 1) threads = 8;
    if (threads > 16) threads = 16;

    it->mirror[0] = 0;
    copy_text(it->mirror, 128, gh_route_name(route));
    it->threads = threads;
    it->status = HS_DOWNLOADING;
    it->error[0] = 0;
    it->time_ms = (long long)gh_now_ms();

    DownloadRequest req;
    memset(&req, 0, sizeof(req));
    req.history_id = id;
    req.route_index = route;
    copy_text(req.canonical, GH_MAX_URL, it->url);
    copy_text(req.route_name, 128, it->mirror);
    copy_text(req.final_path, GH_MAX_PATH, it->path);
    req.threads = threads;
    req.notify_hwnd = g_hwnd;

    g_dl_busy = 1;
    g_cancel_requested = 0;
    g_active_id = id;
    g_lastTick = 0;
    g_lastDone = 0;
    g_speed_smooth = 0.0;
    g_lastHistSave = GetTickCount64();
    set_progress(0, COL_ACCENT);
    set_speed_label(L"0% · 正在连接…");
    wchar_t st[300];
    swprintf(st, 300, L"正在通过优选线路 %ls 连接并解析文件信息…", gh_route_name(route));
    set_status_text(st, 3);

    if (!download_start(&g_job, &req)) {
        g_dl_busy = 0;
        g_active_id = 0;
        it->status = HS_FAILED;
        copy_text(it->error, 256, L"无法创建下载线程");
        history_save(&g_hist, g_histPath);
        set_status_text(L"下载启动失败：无法创建下载线程", 2);
        refresh_history_list(id);
        update_controls();
        return 0;
    }
    history_save(&g_hist, g_histPath);
    switch_tab(TAB_HISTORY);
    refresh_history_list(id);
    update_controls();
    return 1;
}

static void on_download_clicked(void)
{
    if (g_parsed.status != PARSE_OK || g_dl_busy || g_speed.testing) return;

    /* No valid auto-selected route yet: run the speed test (direct + mirrors)
     * and start the download automatically once the fastest route is known. */
    if (!g_has_results || g_selected_route < 0) {
        g_dl_after_test = 1;
        g_pending_dl_id = 0;
        start_speed_test(0);
        if (g_speed.testing) {
            set_status_text(L"正在自动测速，完成后将自动开始下载（GitHub 直连 + 34 个镜像中选择最快线路）…", 3);
        }
        return;
    }

    int route = g_selected_route;
    int threads = selected_threads();
    int id = 0;

    /* If an incomplete record for this exact URL already owns resumable
     * partial data, continue it instead of creating a duplicate row. */
    for (int i = g_hist.count - 1; i >= 0; i--) {
        HistoryItem *it = &g_hist.items[i];
        if (it->status != HS_COMPLETED && wcscmp(it->url, g_parsed.canonical) == 0 &&
            partial_exists_for_path(it->path, g_parsed.canonical)) {
            id = it->id;
            break;
        }
    }
    if (id == 0) {
        wchar_t final_path[GH_MAX_PATH], fname[GH_MAX_NAME];
        choose_final_path(g_downloadDir, g_parsed.filename, g_parsed.canonical, final_path, GH_MAX_PATH);
        basename_of(final_path, fname, GH_MAX_NAME);
        HistoryItem it;
        memset(&it, 0, sizeof(it));
        copy_text(it.url, GH_MAX_URL, g_parsed.canonical);
        copy_text(it.filename, GH_MAX_NAME, fname);
        copy_text(it.path, GH_MAX_PATH, final_path);
        copy_text(it.mirror, 128, gh_route_name(route));
        it.size = 0;
        it.downloaded = 0;
        it.status = HS_DOWNLOADING;
        it.time_ms = (long long)gh_now_ms();
        it.threads = threads;
        HistoryItem *added = history_add(&g_hist, &it);
        if (!added) {
            set_status_text(L"无法添加下载记录（内存不足）", 2);
            return;
        }
        id = added->id;
    }
    start_download_for_item(id, route, threads);
}

static void on_dl_done(void)
{
    download_join(&g_job);
    int id, result;
    unsigned long long total, done;
    DWORD start_tick, end_tick;
    wchar_t err[512], final_path[GH_MAX_PATH];
    EnterCriticalSection(&g_job.cs);
    id = g_job.id;
    result = g_job.result;
    total = g_job.total;
    done = g_job.done;
    start_tick = g_job.start_tick;
    end_tick = g_job.end_tick;
    copy_text(err, 512, g_job.error);
    copy_text(final_path, GH_MAX_PATH, g_job.final_path);
    LeaveCriticalSection(&g_job.cs);

    if (!g_dl_busy || id != g_active_id) return; /* stale notification */
    g_dl_busy = 0;
    g_cancel_requested = 0;
    g_active_id = 0;

    HistoryItem *it = history_find(&g_hist, id);
    if (it) {
        it->size = total;
        it->downloaded = (result == 1) ? total : done;
        it->time_ms = (long long)gh_now_ms();
        if (result == 1) {
            it->status = HS_COMPLETED;
            it->error[0] = 0;
        } else if (result == 3) {
            it->status = HS_CANCELED;
            copy_text(it->error, 256, L"已取消，点击“重试下载”继续");
        } else {
            it->status = HS_FAILED;
            copy_text(it->error, 256, err[0] ? err : L"下载失败，请重试");
        }
    }
    history_save(&g_hist, g_histPath);

    int pos = 0;
    if (result == 1) pos = 1000;
    else if (total > 0) {
        pos = (int)(done * 1000ULL / total);
        if (pos < 0) pos = 0;
        if (pos > 1000) pos = 1000;
    }

    wchar_t st[700], sp[200];
    if (result == 1) {
        wchar_t fname[GH_MAX_NAME], sizeTxt[32];
        basename_of(final_path, fname, GH_MAX_NAME);
        gh_fmt_size(total, sizeTxt, 32);
        double secs = (end_tick > start_tick) ? (double)(end_tick - start_tick) / 1000.0 : 0.0;
        swprintf(st, 700, L"下载完成：%ls（%ls，用时 %.1f 秒）", fname, sizeTxt, secs);
        set_progress(1000, COL_SUCCESS);
        set_status_text(st, 1);
        set_speed_label(L"100% · 已保存到 download 目录");
    } else if (result == 3) {
        if (total > 0) swprintf(sp, 200, L"%d%% · 可断点续传", (int)(done * 100 / total));
        else copy_text(sp, 200, L"已取消");
        set_progress(pos, COL_ACCENT);
        set_status_text(L"已取消，已保存进度；点击“重试下载”可继续（断点续传）", 0);
        set_speed_label(sp);
    } else {
        if (total > 0) swprintf(sp, 200, L"%d%% · 进度已保留", (int)(done * 100 / total));
        else copy_text(sp, 200, L"下载失败");
        set_progress(pos, COL_DANGER);
        swprintf(st, 700, L"下载失败：%ls", err[0] ? err : L"请重试");
        set_status_text(st, 2);
        set_speed_label(sp);
    }
    refresh_history_list(id);
    update_controls();
}

/* ------------------------------------------------------------------ */
/* History actions                                                     */
/* ------------------------------------------------------------------ */
static void on_btn_open(void)
{
    HistoryItem *it = selected_history_item();
    if (!it || it->status != HS_COMPLETED) return;
    if (GetFileAttributesW(it->path) == INVALID_FILE_ATTRIBUTES) {
        MessageBoxW(g_hwnd, L"文件不存在，可能已被移动或删除。", L"打开文件", MB_OK | MB_ICONWARNING);
        return;
    }
    HINSTANCE r = ShellExecuteW(g_hwnd, L"open", it->path, NULL, NULL, SW_SHOWNORMAL);
    if ((INT_PTR)r <= 32) {
        MessageBoxW(g_hwnd, L"无法用默认程序打开该文件（可能没有关联的应用）。", L"打开文件", MB_OK | MB_ICONWARNING);
    }
}

static void on_btn_folder(void)
{
    HistoryItem *it = selected_history_item();
    if (!it) return;
    wchar_t args[GH_MAX_PATH + 32];
    swprintf(args, GH_MAX_PATH + 32, L"/select,\"%ls\"", it->path);
    if (GetFileAttributesW(it->path) == INVALID_FILE_ATTRIBUTES) {
        ShellExecuteW(g_hwnd, L"open", g_downloadDir, NULL, NULL, SW_SHOWNORMAL);
        return;
    }
    ShellExecuteW(g_hwnd, L"open", L"explorer.exe", args, NULL, SW_SHOWNORMAL);
}

static void on_btn_share(void)
{
    HistoryItem *it = selected_history_item();
    if (!it || it->status != HS_COMPLETED) return;
    if (GetFileAttributesW(it->path) == INVALID_FILE_ATTRIBUTES) {
        MessageBoxW(g_hwnd, L"文件不存在，无法分享。", L"分享文件", MB_OK | MB_ICONWARNING);
        return;
    }
    if (clipboard_set_file(g_hwnd, it->path)) {
        set_status_text(L"已把文件复制到剪贴板，可直接粘贴到聊天窗口分享", 1);
    } else {
        MessageBoxW(g_hwnd, L"无法访问剪贴板，请稍后重试。", L"分享文件", MB_OK | MB_ICONWARNING);
    }
}

static void on_btn_copylink(void)
{
    HistoryItem *it = selected_history_item();
    if (!it) return;
    if (clipboard_set_text(g_hwnd, it->url)) {
        set_status_text(L"已复制 GitHub 原始链接", 1);
    }
}

static void on_btn_retry(void)
{
    if (g_dl_busy || g_speed.testing) return;
    HistoryItem *it = selected_history_item();
    if (!it || it->status == HS_COMPLETED) return;
    int id = it->id;
    int threads = selected_threads();

    /* Reuse auto-test results if they were computed for this exact URL. */
    if (g_has_results && g_selected_route >= 0 && wcscmp(g_test_target_url, it->url) == 0) {
        start_download_for_item(id, g_selected_route, threads);
        return;
    }

    /* Otherwise auto speed test (direct + 34 mirrors) and resume automatically. */
    g_dl_after_test = 2;
    g_pending_dl_id = id;
    start_speed_test(1);
    if (g_speed.testing) {
        wchar_t st[420];
        swprintf(st, 420, L"正在为“%ls”自动测速，完成后将自动选择最快线路并继续下载…", it->filename);
        set_status_text(st, 3);
    } else {
        g_dl_after_test = 0;
        g_pending_dl_id = 0;
    }
}

static void on_btn_delete(void)
{
    HistoryItem *it = selected_history_item();
    if (!it) return;
    if (g_dl_busy && g_active_id == it->id) return;
    int id = it->id;
    int idx = history_index_of(&g_hist, id);
    if (idx < 0) return;
    wchar_t msg[700];
    swprintf(msg, 700,
             L"确定删除这条下载记录吗？\n\n%ls\n\n未完成的临时文件会一并删除；已经下载完成的文件不会被删除。",
             it->filename);
    if (MessageBoxW(g_hwnd, msg, L"删除记录", MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) != IDYES) return;
    if (it->status != HS_COMPLETED) {
        wchar_t tmp[GH_MAX_PATH];
        swprintf(tmp, GH_MAX_PATH, L"%ls.ghdl.part", it->path); DeleteFileW(tmp);
        swprintf(tmp, GH_MAX_PATH, L"%ls.ghdl.meta", it->path); DeleteFileW(tmp);
    }
    history_remove_at(&g_hist, idx);
    history_save(&g_hist, g_histPath);
    refresh_history_list(0);
    set_status_text(L"已删除记录（已完成的文件不会被删除）", 0);
}

/* ------------------------------------------------------------------ */
/* Tabs                                                                */
/* ------------------------------------------------------------------ */
static void update_tab_hint(void)
{
    if (g_activeTab == TAB_MIRROR) {
        set_label_text(g_lblTabHint, L"GitHub 直连 + 34 个内置镜像 · 自动测速并选择最快线路（首行高亮）");
    } else {
        wchar_t t[160];
        swprintf(t, 160, L"共 %d 条记录 · 最新在最上方 · 双击可打开文件", g_hist.count);
        set_label_text(g_lblTabHint, t);
    }
}

static void switch_tab(int tab)
{
    if (tab != TAB_MIRROR && tab != TAB_HISTORY) return;
    g_activeTab = tab;
    int hist = (tab == TAB_HISTORY);
    ShowWindow(g_listMirror, hist ? SW_HIDE : SW_SHOW);
    ShowWindow(g_listHistory, hist ? SW_SHOW : SW_HIDE);
    ShowWindow(g_btnOpen, hist ? SW_SHOW : SW_HIDE);
    ShowWindow(g_btnFolder, hist ? SW_SHOW : SW_HIDE);
    ShowWindow(g_btnShare, hist ? SW_SHOW : SW_HIDE);
    ShowWindow(g_btnCopyLink, hist ? SW_SHOW : SW_HIDE);
    ShowWindow(g_btnRetry, hist ? SW_SHOW : SW_HIDE);
    ShowWindow(g_btnDelete, hist ? SW_SHOW : SW_HIDE);
    SendMessageW(g_btnTabMirror, GHM_SETACTIVE, hist ? 0 : 1, 0);
    SendMessageW(g_btnTabHistory, GHM_SETACTIVE, hist ? 1 : 0, 0);
    update_tab_hint();
    /* Reposition inside the content card, since history reserves a button row. */
    RECT rc;
    GetClientRect(g_hwnd, &rc);
    SendMessageW(g_hwnd, WM_SIZE, SIZE_RESTORED, MAKELPARAM(rc.right, rc.bottom));
    if (hist) {
        refresh_history_list(0);
    } else {
        ShowWindow(g_lblEmpty, SW_HIDE);
        update_history_buttons();
    }
    InvalidateRect(g_hwnd, NULL, FALSE);
}

/* ------------------------------------------------------------------ */
/* Layout                                                              */
/* ------------------------------------------------------------------ */
static void apply_columns(int w)
{
    (void)w;
    HWND lv = (g_activeTab == TAB_MIRROR) ? g_listMirror : g_listHistory;
    RECT rc;
    GetClientRect(lv, &rc);
    int lw = rc.right - GetSystemMetrics(SM_CXVSCROLL) - S(2);
    if (lw < S(300)) lw = S(300);
    if (g_activeTab == TAB_MIRROR) {
        int pct[5] = { 33, 11, 15, 10, 31 };
        lv_set_cols_width(g_listMirror, pct, 5, lw);
    } else {
        int pct[6] = { 31, 10, 10, 8, 16, 25 };
        lv_set_cols_width(g_listHistory, pct, 6, lw);
    }
}

static void layout_controls(int w, int h)
{
    int m = S(24);
    int cw = w - 2 * m;
    if (cw < S(600)) cw = S(600);
    g_rcLogo.left = m; g_rcLogo.top = S(18); g_rcLogo.right = m + S(44); g_rcLogo.bottom = S(18) + S(44);

    MoveWindow(g_lblTitle, m + S(56), S(11), cw - S(56), S(34), TRUE);
    MoveWindow(g_lblSubtitle, m + S(57), S(45), cw - S(57), S(22), TRUE);

    /* Card 1: link + options */
    int y = S(82);
    g_rcCard1.left = m; g_rcCard1.top = y; g_rcCard1.right = m + cw; g_rcCard1.bottom = y + S(158);
    int ix = m + S(18), iw = cw - S(36);
    MoveWindow(g_lblUrl, ix, y + S(12), iw, S(20), TRUE);
    int btnW = S(64), editH = S(34);
    MoveWindow(g_btnPaste, ix + iw - btnW, y + S(34), btnW, editH, TRUE);
    MoveWindow(g_editUrl, ix, y + S(34), iw - btnW - S(8), editH, TRUE);
    MoveWindow(g_lblParse, ix, y + S(74), iw, S(22), TRUE);

    int rowY = y + S(105), rowH = S(32);
    int rightW = S(104) + S(8) + S(104);
    int lblThreadsW = S(34), cbThreadsW = S(92);
    int cx = ix;
    MoveWindow(g_lblThreads, cx, rowY + S(7), lblThreadsW, S(20), TRUE);
    cx += lblThreadsW + S(6);
    MoveWindow(g_cbThreads, cx, rowY, cbThreadsW, S(160), TRUE);
    cx += cbThreadsW + S(16);
    int routeW = (ix + iw - rightW - S(12)) - cx;
    if (routeW < S(140)) routeW = S(140);
    MoveWindow(g_lblRoute, cx, rowY + S(6), routeW, S(22), TRUE);
    int bx = ix + iw - rightW;
    MoveWindow(g_btnTest, bx, rowY, S(104), rowH, TRUE);
    MoveWindow(g_btnDownload, bx + S(104) + S(8), rowY, S(104), rowH, TRUE);

    /* Card 2: status + progress */
    y = g_rcCard1.bottom + S(12);
    g_rcCard2.left = m; g_rcCard2.top = y; g_rcCard2.right = m + cw; g_rcCard2.bottom = y + S(92);
    int speedW = S(330);
    MoveWindow(g_lblStatus, ix, y + S(12), iw - speedW - S(8), S(24), TRUE);
    MoveWindow(g_lblSpeed, ix + iw - speedW, y + S(12), speedW, S(24), TRUE);
    int cancelW = S(70);
    MoveWindow(g_btnCancel, ix + iw - cancelW, y + S(38), cancelW, S(30), TRUE);
    MoveWindow(g_progress, ix, y + S(43), iw - cancelW - S(10), S(20), TRUE);

    /* Tabs */
    int tabY = g_rcCard2.bottom + S(6);
    MoveWindow(g_btnTabMirror, m, tabY, S(110), S(34), TRUE);
    MoveWindow(g_btnTabHistory, m + S(110) + S(4), tabY, S(110), S(34), TRUE);
    MoveWindow(g_lblTabHint, m + S(238), tabY + S(8), cw - S(238), S(20), TRUE);

    /* Card 3: list + history actions */
    int card3Top = tabY + S(38);
    g_rcCard3.left = m; g_rcCard3.top = card3Top; g_rcCard3.right = m + cw; g_rcCard3.bottom = h - S(16);
    int lx = m + S(10), lw = cw - S(20), ly = card3Top + S(10);
    int reserve = (g_activeTab == TAB_HISTORY) ? S(54) : S(10);
    int lh = g_rcCard3.bottom - reserve - ly;
    if (lh < S(80)) lh = S(80);
    MoveWindow(g_listMirror, lx, ly, lw, lh, TRUE);
    MoveWindow(g_listHistory, lx, ly, lw, lh, TRUE);

    int bw = S(92), gap = S(8);
    int ay = g_rcCard3.bottom - S(43);
    MoveWindow(g_btnOpen, lx + 0 * (bw + gap), ay, bw, S(32), TRUE);
    MoveWindow(g_btnFolder, lx + 1 * (bw + gap), ay, bw, S(32), TRUE);
    MoveWindow(g_btnShare, lx + 2 * (bw + gap), ay, bw, S(32), TRUE);
    MoveWindow(g_btnCopyLink, lx + 3 * (bw + gap), ay, bw, S(32), TRUE);
    MoveWindow(g_btnRetry, lx + 4 * (bw + gap), ay, bw, S(32), TRUE);
    MoveWindow(g_btnDelete, lx + 5 * (bw + gap), ay, bw, S(32), TRUE);

    MoveWindow(g_lblEmpty, lx + S(20), ly + S(86), lw - S(40), S(26), TRUE);

    apply_columns(w);
    InvalidateRect(g_hwnd, NULL, FALSE);
}

/* ------------------------------------------------------------------ */
/* Creation                                                            */
/* ------------------------------------------------------------------ */
static void create_controls(void)
{
    g_lblTitle = mk_label(g_hwnd, IDC_LBL_TITLE, L"GitHub 加速下载器", SS_LEFT | SS_ENDELLIPSIS, g_fontTitle);
    g_lblSubtitle = mk_label(g_hwnd, IDC_LBL_SUBTITLE, L"自动解析 GitHub 链接 · 直连 + 34 个镜像自动测速选优 · 多线程下载 · 断点续传", SS_LEFT | SS_ENDELLIPSIS, g_fontSub);

    g_lblUrl = mk_label(g_hwnd, IDC_LBL_URL, L"GitHub 链接", SS_LEFT, g_fontBold);
    g_editUrl = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", g_startup_arg,
                                WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL | ES_LEFT,
                                0, 0, 10, 10, g_hwnd, (HMENU)(INT_PTR)IDC_EDIT_URL, g_hinst, NULL);
    SendMessageW(g_editUrl, WM_SETFONT, (WPARAM)g_fontEdit, TRUE);
    SendMessageW(g_editUrl, EM_SETCUEBANNER, TRUE,
                 (LPARAM)L"https://github.com/owner/repo/releases/download/...");
    SendMessageW(g_editUrl, EM_SETLIMITTEXT, GH_MAX_URL - 1, 0);
    g_btnPaste = mk_button(g_hwnd, IDC_BTN_PASTE, L"粘贴", BTN_SECONDARY, COL_CARD, g_fontBody, 0, 0, 10, 10, 1);

    g_lblParse = mk_label(g_hwnd, IDC_LBL_PARSE, L"", SS_LEFT | SS_ENDELLIPSIS, g_fontSmall);

    g_lblThreads = mk_label(g_hwnd, IDC_LBL_THREADS, L"线程", SS_LEFT, g_fontBody);
    g_cbThreads = CreateWindowExW(WS_EX_CLIENTEDGE, L"COMBOBOX", L"",
                                  WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_VSCROLL | CBS_DROPDOWNLIST,
                                  0, 0, 10, 160, g_hwnd, (HMENU)(INT_PTR)IDC_CB_THREADS, g_hinst, NULL);
    SendMessageW(g_cbThreads, WM_SETFONT, (WPARAM)g_fontBody, TRUE);
    {
        static const int values[5] = { 1, 2, 4, 8, 16 };
        for (int i = 0; i < 5; i++) {
            wchar_t t[32];
            swprintf(t, 32, L"%d 线程", values[i]);
            LRESULT idx = SendMessageW(g_cbThreads, CB_ADDSTRING, 0, (LPARAM)t);
            SendMessageW(g_cbThreads, CB_SETITEMDATA, (WPARAM)idx, (LPARAM)values[i]);
            if (values[i] == 8) SendMessageW(g_cbThreads, CB_SETCURSEL, (WPARAM)idx, 0);
        }
    }
    g_lblRoute = mk_label(g_hwnd, IDC_LBL_ROUTE, L"", SS_LEFT | SS_ENDELLIPSIS, g_fontBody);
    g_btnTest = mk_button(g_hwnd, IDC_BTN_TEST, L"重新测速", BTN_SECONDARY, COL_CARD, g_fontBody, 0, 0, 10, 10, 1);
    g_btnDownload = mk_button(g_hwnd, IDC_BTN_DOWNLOAD, L"下载", BTN_PRIMARY, COL_CARD, g_fontBody, 0, 0, 10, 10, 1);

    g_lblStatus = mk_label(g_hwnd, IDC_LBL_STATUS, L"", SS_LEFT | SS_ENDELLIPSIS, g_fontBold);
    g_lblSpeed = mk_label(g_hwnd, IDC_LBL_SPEED, L"", SS_RIGHT | SS_ENDELLIPSIS, g_fontSmall);
    g_progress = CreateWindowExW(0, PRG_CLASS, L"", WS_CHILD | WS_VISIBLE, 0, 0, 10, 10, g_hwnd,
                                 (HMENU)(INT_PTR)IDC_PROGRESS, g_hinst, NULL);
    g_btnCancel = mk_button(g_hwnd, IDC_BTN_CANCEL, L"取消", BTN_SECONDARY, COL_CARD, g_fontBody, 0, 0, 10, 10, 1);

    g_btnTabMirror = mk_button(g_hwnd, IDC_BTN_TAB_MIRROR, L"线路测速", BTN_TAB, COL_BG, g_fontBold, 0, 0, 10, 10, 1);
    g_btnTabHistory = mk_button(g_hwnd, IDC_BTN_TAB_HISTORY, L"下载历史", BTN_TAB, COL_BG, g_fontBold, 0, 0, 10, 10, 1);
    SendMessageW(g_btnTabMirror, GHM_SETACTIVE, 1, 0);
    g_lblTabHint = mk_label(g_hwnd, IDC_LBL_TABHINT, L"", SS_RIGHT | SS_ENDELLIPSIS, g_fontSmall);

    g_listMirror = CreateWindowExW(0, WC_LISTVIEWW, L"",
                                   WS_CHILD | WS_VISIBLE | WS_TABSTOP | LVS_REPORT | LVS_SINGLESEL |
                                   LVS_SHOWSELALWAYS | LVS_NOSORTHEADER,
                                   0, 0, 10, 10, g_hwnd, (HMENU)(INT_PTR)IDC_LIST_MIRROR, g_hinst, NULL);
    g_listHistory = CreateWindowExW(0, WC_LISTVIEWW, L"",
                                    WS_CHILD | WS_TABSTOP | LVS_REPORT | LVS_SINGLESEL |
                                    LVS_SHOWSELALWAYS | LVS_NOSORTHEADER,
                                    0, 0, 10, 10, g_hwnd, (HMENU)(INT_PTR)IDC_LIST_HISTORY, g_hinst, NULL);
    SendMessageW(g_listMirror, LVM_SETEXTENDEDLISTVIEWSTYLE, 0,
                 LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_INFOTIP);
    SendMessageW(g_listHistory, LVM_SETEXTENDEDLISTVIEWSTYLE, 0,
                 LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_INFOTIP);
    lv_add_column(g_listMirror, 0, L"线路（直连 + 镜像）", S(300));
    lv_add_column(g_listMirror, 1, L"状态", S(100));
    lv_add_column(g_listMirror, 2, L"速度", S(130));
    lv_add_column(g_listMirror, 3, L"延迟", S(90));
    lv_add_column(g_listMirror, 4, L"说明", S(250));
    lv_add_column(g_listHistory, 0, L"文件名", S(270));
    lv_add_column(g_listHistory, 1, L"大小", S(86));
    lv_add_column(g_listHistory, 2, L"状态", S(84));
    lv_add_column(g_listHistory, 3, L"进度", S(64));
    lv_add_column(g_listHistory, 4, L"时间", S(140));
    lv_add_column(g_listHistory, 5, L"优选线路", S(200));
    {
        HWND hdr1 = (HWND)SendMessageW(g_listMirror, LVM_GETHEADER, 0, 0);
        HWND hdr2 = (HWND)SendMessageW(g_listHistory, LVM_GETHEADER, 0, 0);
        if (hdr1) SendMessageW(hdr1, WM_SETFONT, (WPARAM)g_fontSmall, TRUE);
        if (hdr2) SendMessageW(hdr2, WM_SETFONT, (WPARAM)g_fontSmall, TRUE);
    }
    ListView_SetBkColor(g_listMirror, COL_CARD);
    ListView_SetTextBkColor(g_listMirror, COL_CARD);
    ListView_SetTextColor(g_listMirror, COL_TEXT);
    ListView_SetBkColor(g_listHistory, COL_CARD);
    ListView_SetTextBkColor(g_listHistory, COL_CARD);
    ListView_SetTextColor(g_listHistory, COL_TEXT);

    g_btnOpen = mk_button(g_hwnd, IDC_BTN_OPEN, L"打开文件", BTN_SECONDARY, COL_CARD, g_fontBody, 0, 0, 10, 10, 0);
    g_btnFolder = mk_button(g_hwnd, IDC_BTN_FOLDER, L"打开文件夹", BTN_SECONDARY, COL_CARD, g_fontBody, 0, 0, 10, 10, 0);
    g_btnShare = mk_button(g_hwnd, IDC_BTN_SHARE, L"分享文件", BTN_SECONDARY, COL_CARD, g_fontBody, 0, 0, 10, 10, 0);
    g_btnCopyLink = mk_button(g_hwnd, IDC_BTN_COPYLINK, L"复制链接", BTN_SECONDARY, COL_CARD, g_fontBody, 0, 0, 10, 10, 0);
    g_btnRetry = mk_button(g_hwnd, IDC_BTN_RETRY, L"重试下载", BTN_SECONDARY, COL_CARD, g_fontBody, 0, 0, 10, 10, 0);
    g_btnDelete = mk_button(g_hwnd, IDC_BTN_DELETE, L"删除记录", BTN_SECONDARY, COL_CARD, g_fontBody, 0, 0, 10, 10, 0);

    g_lblEmpty = mk_label(g_hwnd, IDC_LBL_EMPTY, L"", SS_CENTER, g_fontBody);
    ShowWindow(g_lblEmpty, SW_HIDE);

    fill_mirror_placeholders();

    set_status_text(L"就绪：输入 GitHub 链接后会自动解析并测速", 0);
    update_route_label();
    set_speed_label(L"");
    set_progress(0, COL_ACCENT);
    g_parsed.status = PARSE_EMPTY;
}

/* ------------------------------------------------------------------ */
/* Window procedure                                                    */
/* ------------------------------------------------------------------ */
static void on_timer_tick(void)
{
    if (g_dl_busy) {
        unsigned long long done = 0, total = 0;
        wchar_t status[160];
        EnterCriticalSection(&g_job.cs);
        done = g_job.done;
        total = g_job.total;
        copy_text(status, 160, g_job.status);
        LeaveCriticalSection(&g_job.cs);
        ULONGLONG now = GetTickCount64();
        if (g_lastTick == 0) { g_lastTick = now; g_lastDone = done; g_speed_smooth = 0.0; }
        if (now > g_lastTick) {
            if (done >= g_lastDone) {
                double inst = (double)(done - g_lastDone) * 1000.0 / (double)(now - g_lastTick);
                g_speed_smooth = (g_speed_smooth <= 0.0) ? inst : (g_speed_smooth * 0.65 + inst * 0.35);
            } else {
                g_speed_smooth = 0.0;
            }
            g_lastTick = now;
            g_lastDone = done;
        }
        int pos = total > 0 ? (int)(done * 1000ULL / total) : 0;
        if (pos < 0) pos = 0;
        if (pos > 1000) pos = 1000;
        set_progress(pos, g_progress_color);
        if (status[0]) set_status_text(status, 3);

        wchar_t speedTxt[200];
        if (total > 0) {
            wchar_t dTxt[32], tTxt[32], spTxt[32], eta[32];
            gh_fmt_size(done, dTxt, 32);
            gh_fmt_size(total, tTxt, 32);
            gh_fmt_size_dec((unsigned long long)(g_speed_smooth > 0 ? g_speed_smooth : 0.0), spTxt, 32);
            unsigned long long remSec = 360000ULL;
            if (g_speed_smooth > 1.0 && total > done) {
                double s = (double)(total - done) / g_speed_smooth;
                remSec = (unsigned long long)(s + 0.5);
            }
            gh_fmt_duration(remSec, eta, 32);
            swprintf(speedTxt, 200, L"%d%% · %ls/%ls · %ls/s · 剩余 %ls", (int)(done * 100ULL / total), dTxt, tTxt, spTxt, eta);
        } else {
            copy_text(speedTxt, 200, g_cancel_requested ? L"正在取消…" : L"0% · 正在连接…");
        }
        set_speed_label(speedTxt);

        int hi = history_index_of(&g_hist, g_active_id);
        if (hi >= 0) {
            HistoryItem *it = &g_hist.items[hi];
            if (total > 0) { it->size = total; it->downloaded = done; }
            if (g_activeTab == TAB_HISTORY) {
                int row = g_hist.count - 1 - hi;
                wchar_t sizeTxt[32], statusTxt[32], pctTxt[16], timeTxt[32];
                history_row_texts(it, sizeTxt, statusTxt, pctTxt, timeTxt, 32);
                lv_set_text(g_listHistory, row, 1, sizeTxt);
                lv_set_text(g_listHistory, row, 3, pctTxt);
            }
            if (now - g_lastHistSave >= 1200) {
                history_save(&g_hist, g_histPath);
                g_lastHistSave = now;
            }
        }
    }

    if (g_speed.testing) {
        int remaining;
        EnterCriticalSection(&g_speed.cs);
        remaining = g_speed.done_count;
        LeaveCriticalSection(&g_speed.cs);
        int finished = GH_ROUTE_COUNT - remaining;
        if (finished < 0) finished = 0;
        if (finished > GH_ROUTE_COUNT) finished = GH_ROUTE_COUNT;
        set_progress(finished * 1000 / GH_ROUTE_COUNT, COL_ACCENT);
        wchar_t st[160];
        if (g_test_for_retry)
            swprintf(st, 160, L"正在自动测速（为重试选择最快线路）… %d / %d 条线路已完成", finished, GH_ROUTE_COUNT);
        else
            swprintf(st, 160, L"正在自动测速… %d / %d 条线路已完成", finished, GH_ROUTE_COUNT);
        set_status_text(st, 3);
        set_speed_label(L"并发 10 · 每个样本 512 KB（含直连）");

        /* While a test is running, rows stay in fixed order: direct first, then mirrors. */
        for (int row = 0; row < GH_ROUTE_COUNT; row++) {
            int idx = (row == 0) ? GH_ROUTE_DIRECT : (row - 1);
            SpeedResult snap;
            int changed = 0;
            EnterCriticalSection(&g_speed.cs);
            if (g_speed.res[idx].state != g_rendered_state[idx]) {
                snap = g_speed.res[idx];
                changed = 1;
            }
            LeaveCriticalSection(&g_speed.cs);
            if (changed) {
                update_mirror_row(row, idx, &snap);
                g_rendered_state[idx] = snap.state;
            }
        }
    }
}

static void paint_main(HDC hdc)
{
    RECT rc;
    GetClientRect(g_hwnd, &rc);
    FillRect(hdc, &rc, g_brBg);

    paint_header_logo(hdc);

    int rad = S(12);
    fill_round_rect(hdc, g_rcCard1, rad, COL_CARD, COL_BORDER);
    fill_round_rect(hdc, g_rcCard2, rad, COL_CARD, COL_BORDER);
    fill_round_rect(hdc, g_rcCard3, rad, COL_CARD, COL_BORDER);

    if (g_activeTab == TAB_HISTORY) {
        int sy = g_rcCard3.bottom - S(50);
        HPEN pen = CreatePen(PS_SOLID, 1, RGB(236, 240, 246));
        HGDIOBJ old = SelectObject(hdc, pen);
        MoveToEx(hdc, g_rcCard3.left + S(12), sy, NULL);
        LineTo(hdc, g_rcCard3.right - S(12), sy);
        SelectObject(hdc, old);
        DeleteObject(pen);
    }
}

static int open_file_from_row(int row)
{
    if (row < 0) return 0;
    int id = lv_get_lparam(g_listHistory, row);
    HistoryItem *it = history_find(&g_hist, id);
    if (!it || it->status != HS_COMPLETED) return 0;
    if (GetFileAttributesW(it->path) == INVALID_FILE_ATTRIBUTES) return 0;
    HINSTANCE r = ShellExecuteW(g_hwnd, L"open", it->path, NULL, NULL, SW_SHOWNORMAL);
    return (INT_PTR)r > 32;
}

static void on_edit_changed(void)
{
    KillTimer(g_hwnd, TIMER_PARSE);
    SetTimer(g_hwnd, TIMER_PARSE, 280, NULL);
}

static void on_paste_clicked(void)
{
    wchar_t buf[GH_MAX_URL];
    if (!clipboard_get_text(g_hwnd, buf, GH_MAX_URL) || !buf[0]) {
        set_status_text(L"剪贴板中没有可用的文本", 2);
        return;
    }
    /* Replace line breaks so pasted multi-line snippets still parse. */
    for (wchar_t *p = buf; *p; p++) {
        if (*p == L'\r' || *p == L'\n' || *p == L'\t') *p = L' ';
    }
    size_t len = wcslen(buf);
    while (len > 0 && buf[len - 1] == L' ') buf[--len] = 0;
    SetWindowTextW(g_editUrl, buf);
    SendMessageW(g_editUrl, EM_SETSEL, (WPARAM)len, (LPARAM)len);
    KillTimer(g_hwnd, TIMER_PARSE);
    parse_now();
    SetFocus(g_editUrl);
}

static LRESULT CALLBACK main_proc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    switch (msg) {
    case WM_CREATE: {
        g_hwnd = hwnd;
        create_controls();
        refresh_history_list(0);
        RECT crc;
        GetClientRect(hwnd, &crc);
        layout_controls(crc.right, crc.bottom);
        SetTimer(hwnd, 100, 120, NULL); /* progress refresh timer */
        /* Parse initial text (if any) without waiting for the debounce. */
        parse_now();
        update_controls();
        SetFocus(g_editUrl);
        return 0;
    }

    case WM_SIZE:
        if (wParam != SIZE_MINIMIZED) {
            layout_controls(LOWORD(lParam), HIWORD(lParam));
        }
        return 0;

    case WM_GETMINMAXINFO: {
        MINMAXINFO *mmi = (MINMAXINFO *)lParam;
        mmi->ptMinTrackSize.x = g_minTrackW;
        mmi->ptMinTrackSize.y = g_minTrackH;
        return 0;
    }

    case WM_ERASEBKGND:
        return 1;

    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(hwnd, &ps);
        paint_main(hdc);
        EndPaint(hwnd, &ps);
        return 0;
    }

    case WM_CTLCOLORSTATIC: {
        HDC hdc = (HDC)wParam;
        HWND child = (HWND)lParam;
        int id = GetDlgCtrlID(child);
        SetBkMode(hdc, TRANSPARENT);
        SetTextColor(hdc, label_fg_color(id));
        return (LRESULT)(INT_PTR)(label_is_on_bg(id) ? g_brBg : g_brWhite);
    }
    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORLISTBOX: {
        HDC hdc = (HDC)wParam;
        SetBkColor(hdc, COL_CARD);
        SetTextColor(hdc, COL_TEXT);
        return (LRESULT)(INT_PTR)g_brWhite;
    }

    case WM_COMMAND: {
        int id = LOWORD(wParam);
        int code = HIWORD(wParam);
        switch (id) {
        case IDC_EDIT_URL:
            if (code == EN_CHANGE) on_edit_changed();
            return 0;
        case IDC_BTN_PASTE: on_paste_clicked(); return 0;
        case IDC_BTN_TEST:
            if (g_speed.testing) {
                g_dl_after_test = 0;
                g_pending_dl_id = 0;
                g_restart_test_after_cancel = 0;
                speed_cancel(&g_speed);
                set_status_text(L"正在取消测速，请稍候…", 0);
                update_controls();
            } else {
                g_dl_after_test = 0;
                g_pending_dl_id = 0;
                g_test_for_retry = 0;
                start_speed_test(0);
            }
            return 0;
        case IDC_BTN_DOWNLOAD: on_download_clicked(); return 0;
        case IDC_BTN_CANCEL:
            if (g_dl_busy && !g_cancel_requested) {
                g_cancel_requested = 1;
                download_cancel(&g_job);
                set_status_text(L"正在取消并保存进度…", 3);
                update_controls();
            }
            return 0;
        case IDC_BTN_TAB_MIRROR: switch_tab(TAB_MIRROR); return 0;
        case IDC_BTN_TAB_HISTORY: switch_tab(TAB_HISTORY); return 0;
        case IDC_BTN_OPEN: on_btn_open(); return 0;
        case IDC_BTN_FOLDER: on_btn_folder(); return 0;
        case IDC_BTN_SHARE: on_btn_share(); return 0;
        case IDC_BTN_COPYLINK: on_btn_copylink(); return 0;
        case IDC_BTN_RETRY: on_btn_retry(); return 0;
        case IDC_BTN_DELETE: on_btn_delete(); return 0;
        default: break;
        }
        return 0;
    }

    case WM_NOTIFY: {
        NMHDR *nh = (NMHDR *)lParam;
        if (nh->hwndFrom == g_listHistory && nh->code == LVN_ITEMCHANGED) {
            if (!g_refreshing) {
                NMLISTVIEW *nm = (NMLISTVIEW *)lParam;
                if ((nm->uChanged & LVIF_STATE) &&
                    ((nm->uNewState & LVIS_SELECTED) != (nm->uOldState & LVIS_SELECTED))) {
                    update_history_buttons();
                }
            }
        } else if (nh->hwndFrom == g_listHistory && nh->code == NM_DBLCLK) {
            NMITEMACTIVATE *ia = (NMITEMACTIVATE *)lParam;
            open_file_from_row(ia->iItem);
        }
        return 0;
    }

    case WM_TIMER:
        if (wParam == 100) {
            on_timer_tick();
        } else if (wParam == TIMER_PARSE) {
            KillTimer(hwnd, TIMER_PARSE);
            parse_now();
        }
        return 0;

    case WM_APP_SPEED_DONE:
        finish_speed_test();
        return 0;

    case WM_APP_DL_DONE:
        on_dl_done();
        return 0;

    case WM_CLOSE:
        if (g_dl_busy) {
            if (MessageBoxW(hwnd,
                            L"当前下载仍在进行。\n退出会中断下载，但已下载的进度会保留，下次点击“重试下载”可断点续传。\n\n确定退出吗？",
                            L"退出下载器", MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) != IDYES) {
                return 0;
            }
            download_cancel(&g_job);
            download_join(&g_job);
            HistoryItem *it = history_find(&g_hist, g_active_id);
            if (it) {
                EnterCriticalSection(&g_job.cs);
                it->size = g_job.total;
                it->downloaded = g_job.done;
                LeaveCriticalSection(&g_job.cs);
                it->status = g_job.result == 1 ? HS_COMPLETED : HS_CANCELED;
                it->time_ms = (long long)gh_now_ms();
            }
            history_save(&g_hist, g_histPath);
        }
        if (g_speed.testing) {
            speed_cancel(&g_speed);
            speed_join(&g_speed);
        }
        DestroyWindow(hwnd);
        return 0;

    case WM_DESTROY:
        KillTimer(hwnd, 100);
        KillTimer(hwnd, TIMER_PARSE);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

/* ------------------------------------------------------------------ */
/* Entry point                                                         */
/* ------------------------------------------------------------------ */
static void register_classes(void)
{
    WNDCLASSEXW wc;
    memset(&wc, 0, sizeof(wc));
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = main_proc;
    wc.hInstance = g_hinst;
    wc.hIcon = (HICON)LoadImageW(g_hinst, MAKEINTRESOURCEW(101), IMAGE_ICON, 0, 0, LR_DEFAULTSIZE);
    wc.hIconSm = (HICON)LoadImageW(g_hinst, MAKEINTRESOURCEW(101), IMAGE_ICON, 16, 16, 0);
    wc.hCursor = LoadCursorW(NULL, IDC_ARROW);
    wc.hbrBackground = NULL;
    wc.lpszClassName = MAIN_CLASS;
    RegisterClassExW(&wc);

    memset(&wc, 0, sizeof(wc));
    wc.cbSize = sizeof(wc);
    wc.style = CS_DBLCLKS;
    wc.lpfnWndProc = button_proc;
    wc.hInstance = g_hinst;
    wc.hCursor = LoadCursorW(NULL, IDC_HAND);
    wc.lpszClassName = BTN_CLASS;
    RegisterClassExW(&wc);

    memset(&wc, 0, sizeof(wc));
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = progress_proc;
    wc.hInstance = g_hinst;
    wc.hCursor = LoadCursorW(NULL, IDC_ARROW);
    wc.lpszClassName = PRG_CLASS;
    RegisterClassExW(&wc);
}

int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE hPrevInstance, PWSTR lpCmdLine, int nCmdShow)
{
    (void)hPrevInstance;
    (void)lpCmdLine; /* arguments are read via CommandLineToArgvW below */
    g_hinst = hInstance;
    SetProcessDPIAware();
    HDC screen = GetDC(NULL);
    g_dpi = GetDeviceCaps(screen, LOGPIXELSX);
    ReleaseDC(NULL, screen);
    if (g_dpi < 96) g_dpi = 96;

    /* Any command-line argument enables CLI mode (see cli.c); --gui asks for
     * the window instead, optionally with a link prefilled in the URL box. */
    g_startup_arg[0] = 0;
    {
        int argc = 0;
        wchar_t **argv = CommandLineToArgvW(GetCommandLineW(), &argc);
        if (argv) {
            if (argc > 1) {
                int rc = gh_cli_main(argc, argv, g_startup_arg, GH_MAX_URL);
                if (rc >= 0) {
                    LocalFree(argv);
                    return rc;
                }
            }
            LocalFree(argv);
        }
    }

    g_brBg = CreateSolidBrush(COL_BG);
    g_brWhite = CreateSolidBrush(COL_CARD);
    g_fontTitle = make_font(19, FW_SEMIBOLD);
    g_fontSub = make_font(9, FW_NORMAL);
    g_fontBody = make_font(10, FW_NORMAL);
    g_fontBold = make_font(10, FW_SEMIBOLD);
    g_fontSmall = make_font(9, FW_NORMAL);
    g_fontEdit = make_font(11, FW_NORMAL);

    history_init(&g_hist);
    speed_init(&g_speed);
    download_init(&g_job);

    wchar_t base_dir[GH_MAX_PATH];
    if (!gh_init_app_paths(base_dir, GH_MAX_PATH, g_downloadDir, GH_MAX_PATH, g_histPath, GH_MAX_PATH)) {
        wcscpy(g_downloadDir, L"download");
        wcscpy(g_histPath, L"history.tsv");
    }
    history_load(&g_hist, g_histPath);

    register_classes();
    InitCommonControls();

    DWORD style = WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN;
    RECT rc = { 0, 0, S(1000), S(760) };
    AdjustWindowRectEx(&rc, style, FALSE, 0);
    int ww = rc.right - rc.left, wh = rc.bottom - rc.top;
    RECT minrc = { 0, 0, S(900), S(620) };
    AdjustWindowRectEx(&minrc, style, FALSE, 0);
    g_minTrackW = minrc.right - minrc.left;
    g_minTrackH = minrc.bottom - minrc.top;

    RECT work;
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
    int workW = work.right - work.left, workH = work.bottom - work.top;
    if (ww > workW) ww = workW;
    if (wh > workH) wh = workH;
    int x = work.left + (workW - ww) / 2;
    int y = work.top + (workH - wh) / 2;

    HWND hwnd = CreateWindowExW(0, MAIN_CLASS, L"GitHub 加速下载器", style, x, y, ww, wh,
                                NULL, NULL, g_hinst, NULL);
    if (!hwnd) return 1;
    (void)nCmdShow;
    ShowWindow(hwnd, SW_SHOW);
    UpdateWindow(hwnd);

    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0) > 0) {
        if (!IsDialogMessageW(hwnd, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }

    /* Safety cleanup (WM_CLOSE normally joins already). */
    if (g_speed.testing) { speed_cancel(&g_speed); speed_join(&g_speed); }
    download_destroy(&g_job);
    speed_destroy(&g_speed);
    history_save(&g_hist, g_histPath);
    history_free(&g_hist);

    DeleteObject(g_fontTitle); DeleteObject(g_fontSub); DeleteObject(g_fontBody);
    DeleteObject(g_fontBold); DeleteObject(g_fontSmall); DeleteObject(g_fontEdit);
    DeleteObject(g_brBg); DeleteObject(g_brWhite);
    return 0;
}
