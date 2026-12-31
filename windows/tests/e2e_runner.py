# -*- coding: utf-8 -*-
"""End-to-end GUI test for GHProxyDownloader (auto speed test + auto route)."""
import ctypes, os, sys, time, shutil, hashlib, subprocess
from ctypes import wintypes
from PIL import Image

BASE = r"C:\Users\zyh13\Desktop\桌面上的文件夹\编程\2027-01-01-01-25-10\windows\build"
EXE_SRC = os.path.join(BASE, "GHProxyDownloader.exe")
E2E = os.path.join(BASE, "e2e")
SHOTS = os.path.join(E2E, "shots")
URL = "https://github.com/jqlang/jq/releases/download/jq-1.7.1/jq-linux-amd64"
SHA_REF = "5942c9b0934e510ee61eb3e30273f1b3fe2590df93933a93d7c58b81d19c8ff5"

ID_EDIT = 1001
ID_PARSE = 1003
ID_ROUTE = 1004
ID_TEST = 1007
ID_DL = 1008
ID_STATUS = 1009
ID_SPEED = 1010
ID_PROGRESS = 1011
ID_CANCEL = 1012
ID_TAB_MIRROR = 1013
ID_TAB_HISTORY = 1014
ID_LIST_MIRROR = 1016
ID_LIST_HISTORY = 1017
ID_SHARE = 1021
ID_COPYLINK = 1022
ID_RETRY = 1023

user32 = ctypes.WinDLL("user32", use_last_error=True)
gdi32 = ctypes.WinDLL("gdi32", use_last_error=True)
kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
shell32 = ctypes.WinDLL("shell32", use_last_error=True)
try:
    ctypes.windll.shcore.SetProcessDpiAwareness(2)
except Exception:
    user32.SetProcessDPIAware()

LRESULT = ctypes.c_ssize_t
user32.SendMessageW.argtypes = [wintypes.HWND, wintypes.UINT, wintypes.WPARAM, wintypes.LPARAM]
user32.SendMessageW.restype = LRESULT
user32.PostMessageW.argtypes = [wintypes.HWND, wintypes.UINT, wintypes.WPARAM, wintypes.LPARAM]
user32.PostMessageW.restype = wintypes.BOOL
user32.GetDlgItem.argtypes = [wintypes.HWND, ctypes.c_int]
user32.GetDlgItem.restype = wintypes.HWND
user32.GetWindowTextW.argtypes = [wintypes.HWND, wintypes.LPWSTR, ctypes.c_int]
user32.GetWindowTextW.restype = ctypes.c_int
user32.GetWindowThreadProcessId.argtypes = [wintypes.HWND, ctypes.POINTER(wintypes.DWORD)]
user32.GetWindowThreadProcessId.restype = wintypes.DWORD
user32.FindWindowW.argtypes = [wintypes.LPCWSTR, wintypes.LPCWSTR]
user32.FindWindowW.restype = wintypes.HWND
user32.GetWindowRect.argtypes = [wintypes.HWND, ctypes.POINTER(wintypes.RECT)]
user32.GetWindowRect.restype = wintypes.BOOL
user32.GetClientRect.argtypes = [wintypes.HWND, ctypes.POINTER(wintypes.RECT)]
user32.GetClientRect.restype = wintypes.BOOL
user32.PrintWindow.argtypes = [wintypes.HWND, wintypes.HDC, wintypes.UINT]
user32.PrintWindow.restype = wintypes.BOOL
user32.GetDC.argtypes = [wintypes.HWND]
user32.GetDC.restype = wintypes.HDC
user32.ReleaseDC.argtypes = [wintypes.HWND, wintypes.HDC]
user32.ClientToScreen.argtypes = [wintypes.HWND, ctypes.POINTER(wintypes.POINT)]
user32.IsWindowVisible.argtypes = [wintypes.HWND]
user32.OpenClipboard.argtypes = [wintypes.HWND]
user32.OpenClipboard.restype = wintypes.BOOL
user32.CloseClipboard.restype = wintypes.BOOL
user32.GetClipboardData.argtypes = [wintypes.UINT]
user32.GetClipboardData.restype = wintypes.HANDLE
user32.IsClipboardFormatAvailable.argtypes = [wintypes.UINT]
user32.IsClipboardFormatAvailable.restype = wintypes.BOOL

gdi32.CreateCompatibleDC.argtypes = [wintypes.HDC]
gdi32.CreateCompatibleDC.restype = wintypes.HDC
gdi32.CreateCompatibleBitmap.argtypes = [wintypes.HDC, ctypes.c_int, ctypes.c_int]
gdi32.CreateCompatibleBitmap.restype = wintypes.HBITMAP
gdi32.SelectObject.argtypes = [wintypes.HDC, wintypes.HGDIOBJ]
gdi32.SelectObject.restype = wintypes.HGDIOBJ
gdi32.DeleteObject.argtypes = [wintypes.HGDIOBJ]
gdi32.DeleteObject.restype = wintypes.BOOL
gdi32.DeleteDC.argtypes = [wintypes.HDC]
gdi32.DeleteDC.restype = wintypes.BOOL
gdi32.GetDIBits.argtypes = [wintypes.HDC, wintypes.HBITMAP, wintypes.UINT, wintypes.UINT,
                            ctypes.c_void_p, ctypes.c_void_p, wintypes.UINT]
gdi32.GetDIBits.restype = ctypes.c_int

kernel32.GlobalLock.argtypes = [wintypes.HGLOBAL]
kernel32.GlobalLock.restype = ctypes.c_void_p
kernel32.GlobalUnlock.argtypes = [wintypes.HGLOBAL]
kernel32.GlobalUnlock.restype = wintypes.BOOL
shell32.DragQueryFileW.argtypes = [wintypes.HANDLE, wintypes.UINT, wintypes.LPWSTR, wintypes.UINT]
shell32.DragQueryFileW.restype = wintypes.UINT

class BITMAPINFOHEADER(ctypes.Structure):
    _fields_ = [("biSize", wintypes.DWORD), ("biWidth", wintypes.LONG), ("biHeight", wintypes.LONG),
                ("biPlanes", wintypes.WORD), ("biBitCount", wintypes.WORD), ("biCompression", wintypes.DWORD),
                ("biSizeImage", wintypes.DWORD), ("biXPelsPerMeter", wintypes.LONG),
                ("biYPelsPerMeter", wintypes.LONG), ("biClrUsed", wintypes.DWORD),
                ("biClrImportant", wintypes.DWORD)]

class LVITEMW(ctypes.Structure):
    _fields_ = [("mask", wintypes.UINT), ("iItem", ctypes.c_int), ("iSubItem", ctypes.c_int),
                ("state", wintypes.UINT), ("stateMask", wintypes.UINT),
                ("pszText", ctypes.c_void_p), ("cchTextMax", ctypes.c_int),
                ("iImage", ctypes.c_int), ("lParam", ctypes.c_ssize_t),
                ("iIndent", ctypes.c_int), ("iGroupId", ctypes.c_int),
                ("cColumns", wintypes.UINT), ("puColumns", ctypes.c_void_p),
                ("piColFmt", ctypes.c_void_p), ("iGroup", ctypes.c_int)]

T0 = time.time()
def log(*a):
    print("[%6.1fs]" % (time.time() - T0), *a, flush=True)

def window_pid(hwnd):
    pid = wintypes.DWORD(0)
    user32.GetWindowThreadProcessId(hwnd, ctypes.byref(pid))
    return pid.value

def find_main(pid=None, timeout=15.0):
    end = time.time() + timeout
    while time.time() < end:
        h = user32.FindWindowW("GHProxyMainWnd", None)
        if h and (pid is None or window_pid(h) == pid):
            return h
        time.sleep(0.1)
    return None

def text_of(hwnd, cid):
    c = user32.GetDlgItem(hwnd, cid)
    if not c:
        return ""
    n = user32.GetWindowTextLengthW(c)
    buf = ctypes.create_unicode_buffer(n + 4)
    user32.GetWindowTextW(c, buf, n + 4)
    return buf.value

def set_edit_text(hwnd, cid, s):
    c = user32.GetDlgItem(hwnd, cid)
    buf = ctypes.create_unicode_buffer(s)
    user32.SendMessageW(c, 0x000C, 0, ctypes.addressof(buf))

def cmd(hwnd, cid):
    user32.SendMessageW(hwnd, 0x0111, cid, 0)

kernel32.OpenProcess.argtypes = [wintypes.DWORD, wintypes.BOOL, wintypes.DWORD]
kernel32.OpenProcess.restype = wintypes.HANDLE
kernel32.VirtualAllocEx.argtypes = [wintypes.HANDLE, ctypes.c_void_p, ctypes.c_size_t, wintypes.DWORD, wintypes.DWORD]
kernel32.VirtualAllocEx.restype = ctypes.c_void_p
kernel32.VirtualFreeEx.argtypes = [wintypes.HANDLE, ctypes.c_void_p, ctypes.c_size_t, wintypes.DWORD]
kernel32.VirtualFreeEx.restype = wintypes.BOOL
kernel32.WriteProcessMemory.argtypes = [wintypes.HANDLE, ctypes.c_void_p, ctypes.c_void_p, ctypes.c_size_t, ctypes.POINTER(ctypes.c_size_t)]
kernel32.WriteProcessMemory.restype = wintypes.BOOL
kernel32.ReadProcessMemory.argtypes = [wintypes.HANDLE, ctypes.c_void_p, ctypes.c_void_p, ctypes.c_size_t, ctypes.POINTER(ctypes.c_size_t)]
kernel32.ReadProcessMemory.restype = wintypes.BOOL
kernel32.CloseHandle.argtypes = [wintypes.HANDLE]
kernel32.CloseHandle.restype = wintypes.BOOL

def list_item_text(hwnd, list_id, row, sub):
    """LVM_GETITEMTEXTW needs the LVITEM and text buffer inside the target process."""
    lv = user32.GetDlgItem(hwnd, list_id)
    pid = window_pid(hwnd)
    proc = kernel32.OpenProcess(0x0008 | 0x0010 | 0x0020, False, pid)  # VM_OPERATION|VM_READ|VM_WRITE
    if not proc:
        return "<openprocess failed>"
    remote = kernel32.VirtualAllocEx(proc, None, 4096, 0x3000, 0x04)
    try:
        if not remote:
            return "<alloc failed>"
        lvi = LVITEMW()
        lvi.iSubItem = sub
        lvi.pszText = ctypes.c_void_p(remote + ctypes.sizeof(LVITEMW))
        lvi.cchTextMax = 512
        written = ctypes.c_size_t(0)
        kernel32.WriteProcessMemory(proc, ctypes.c_void_p(remote), ctypes.byref(lvi),
                                     ctypes.sizeof(lvi), ctypes.byref(written))
        user32.SendMessageW(lv, 0x1073, row, remote)  # LVM_GETITEMTEXTW
        rbuf = ctypes.create_string_buffer(1024)
        got = ctypes.c_size_t(0)
        ok = kernel32.ReadProcessMemory(proc, ctypes.c_void_p(remote + ctypes.sizeof(LVITEMW)),
                                        rbuf, 1020, ctypes.byref(got))
        if not ok:
            return "<read failed>"
        return rbuf.raw.decode("utf-16-le", "replace").split("\x00")[0]
    finally:
        if remote:
            kernel32.VirtualFreeEx(proc, ctypes.c_void_p(remote), 0, 0x8000)
        kernel32.CloseHandle(proc)

def list_count(hwnd, list_id):
    lv = user32.GetDlgItem(hwnd, list_id)
    return user32.SendMessageW(lv, 0x1004, 0, 0)  # LVM_GETITEMCOUNT

def shot(hwnd, name):
    rc = wintypes.RECT()
    user32.GetWindowRect(hwnd, ctypes.byref(rc))
    w, h = rc.right - rc.left, rc.bottom - rc.top
    hdc = user32.GetDC(0)
    mdc = gdi32.CreateCompatibleDC(hdc)
    bmp = gdi32.CreateCompatibleBitmap(hdc, w, h)
    old = gdi32.SelectObject(mdc, bmp)
    ok = user32.PrintWindow(hwnd, mdc, 2)  # PW_RENDERFULLCONTENT
    bmi = BITMAPINFOHEADER()
    bmi.biSize = ctypes.sizeof(BITMAPINFOHEADER)
    bmi.biWidth = w
    bmi.biHeight = -h
    bmi.biPlanes = 1
    bmi.biBitCount = 32
    bmi.biCompression = 0
    buf = ctypes.create_string_buffer(w * h * 4)
    gdi32.GetDIBits(mdc, bmp, 0, h, buf, ctypes.byref(bmi), 0)
    img = Image.frombuffer("RGB", (w, h), buf, "raw", "BGRX", 0, 1)
    # detect empty/black capture
    extrema = img.convert("L").getextrema()
    path = os.path.join(SHOTS, name)
    img.save(path)
    gdi32.SelectObject(mdc, old)
    gdi32.DeleteObject(bmp)
    gdi32.DeleteDC(mdc)
    user32.ReleaseDC(0, hdc)
    log("screenshot", name, "ok=%s" % ok, "size=%dx%d" % (w, h), "extrema=", extrema)
    return path

def wait_status(hwnd, pred, timeout, label):
    end = time.time() + timeout
    last = None
    while time.time() < end:
        st = text_of(hwnd, ID_STATUS)
        if st != last:
            log("  status:", st)
            last = st
        if pred(st):
            return st
        time.sleep(0.25)
    log("TIMEOUT waiting for", label, "current status:", text_of(hwnd, ID_STATUS))
    return None

def clip_text():
    if not user32.OpenClipboard(None):
        return None
    try:
        if not user32.IsClipboardFormatAvailable(13):
            return None
        h = user32.GetClipboardData(13)
        p = kernel32.GlobalLock(h)
        if not p:
            return None
        try:
            return ctypes.wstring_at(p)
        finally:
            kernel32.GlobalUnlock(h)
    finally:
        user32.CloseClipboard()

def clip_files():
    if not user32.OpenClipboard(None):
        return None
    try:
        if not user32.IsClipboardFormatAvailable(15):
            return None
        h = user32.GetClipboardData(15)
        n = shell32.DragQueryFileW(h, 0xFFFFFFFF, None, 0)
        out = []
        for i in range(n):
            buf = ctypes.create_unicode_buffer(1024)
            shell32.DragQueryFileW(h, i, buf, 1024)
            out.append(buf.value)
        return out
    finally:
        user32.CloseClipboard()

def sha256(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()

def launch():
    p = subprocess.Popen([os.path.join(E2E, "GHProxyDownloader.exe")], cwd=E2E)
    h = find_main(p.pid, 15)
    log("launched pid", p.pid, "hwnd", h)
    time.sleep(0.8)
    return p, h

def close_app(p, h):
    user32.PostMessageW(h, 0x0010, 0, 0)  # WM_CLOSE
    try:
        p.wait(timeout=10)
    except subprocess.TimeoutExpired:
        p.kill()
    log("closed, exit code", p.returncode)

def dump_labels(h, tag):
    log("---- labels", tag)
    for name, cid in [("parse", ID_PARSE), ("route", ID_ROUTE), ("status", ID_STATUS),
                      ("speed", ID_SPEED)]:
        log("   %-7s: %s" % (name, text_of(h, cid)))

def dump_history_tsv():
    hp = os.path.join(E2E, "history.tsv")
    if not os.path.exists(hp):
        log("history.tsv MISSING")
        return []
    with open(hp, "rb") as f:
        raw = f.read()
    try:
        s = raw.decode("utf-8")
    except Exception:
        s = raw.decode("gbk", "replace")
    log("---- history.tsv ----")
    for line in s.splitlines():
        log("   ", line.replace("\t", " | "))
    return s.splitlines()

def main():
    # clean env
    subprocess.run(["taskkill", "/F", "/IM", "GHProxyDownloader.exe"], capture_output=True)
    if os.path.isdir(E2E):
        shutil.rmtree(E2E)
    os.makedirs(SHOTS)
    shutil.copy2(EXE_SRC, os.path.join(E2E, "GHProxyDownloader.exe"))

    results = {}

    # ================= Phase 1: paste -> auto speed test -> download =================
    log("=== PHASE 1: auto parse / auto speed test / auto select / download ===")
    p, h = launch()
    if not h:
        log("FATAL: main window not found")
        return 1
    dump_labels(h, "initial")
    shot(h, "p1_0_initial.png")

    set_edit_text(h, ID_EDIT, URL)
    # wait for parse (parse label)
    time.sleep(0.6)
    log("after paste parse label:", text_of(h, ID_PARSE))
    log("after paste route label:", text_of(h, ID_ROUTE))
    # poll status
    deadline = time.time() + 120
    shot_taken = False
    st_done = None
    while time.time() < deadline:
        s = text_of(h, ID_STATUS)
        if "测速完成" in s or "测速启动失败" in s:
            st_done = s
            break
        if not shot_taken and "自动测速" in s:
            shot(h, "p1_1_testing.png")
            shot_taken = True
        if os.path.exists(os.path.join(E2E, "detect_stop")):
            break
        time.sleep(0.2)
    log("speed test final status:", st_done)
    time.sleep(0.3)
    dump_labels(h, "after auto speed test")
    log("mirror list count:", list_count(h, ID_LIST_MIRROR))
    for r in range(min(6, list_count(h, ID_LIST_MIRROR))):
        log("   row %d: %s | %s | %s | %s" % (r, list_item_text(h, ID_LIST_MIRROR, r, 0),
                                              list_item_text(h, ID_LIST_MIRROR, r, 1),
                                              list_item_text(h, ID_LIST_MIRROR, r, 2),
                                              list_item_text(h, ID_LIST_MIRROR, r, 3)))
    shot(h, "p1_2_results.png")
    results["after_test_status"] = st_done
    results["route_label"] = text_of(h, ID_ROUTE)
    results["top_row"] = list_item_text(h, ID_LIST_MIRROR, 0, 0)

    if not st_done or "测速完成" not in st_done:
        log("ABORT: speed test did not complete")
        shot(h, "p1_abort.png")
        close_app(p, h)
        return 2

    # click download
    log("clicking download (ID %d)" % ID_DL)
    cmd(h, ID_DL)
    time.sleep(0.5)
    log("after click: IsWindow=%s proc.poll=%s" % (user32.IsWindow(h), p.poll()))
    dump_labels(h, "right after download click")
    shot(h, "p1_3_downloading.png")
    st = wait_status(h, lambda s: ("下载完成" in s) or ("下载失败" in s) or ("下载启动失败" in s), 180, "download finish")
    log("download final status:", st)
    time.sleep(0.5)
    dump_labels(h, "after download")
    shot(h, "p1_4_done.png")
    results["download_status"] = st

    fpath = os.path.join(E2E, "download", "jq-linux-amd64")
    log("file exists:", os.path.exists(fpath), "size:", os.path.getsize(fpath) if os.path.exists(fpath) else -1)
    if os.path.exists(fpath):
        results["sha256"] = sha256(fpath)
        results["sha_ok"] = (results["sha256"] == SHA_REF)
        log("sha256:", results["sha256"], "match:", results["sha_ok"])
    log("download dir listing:", os.listdir(os.path.join(E2E, "download")) if os.path.isdir(os.path.join(E2E, "download")) else [])
    log("history list count:", list_count(h, ID_LIST_HISTORY))
    for r in range(list_count(h, ID_LIST_HISTORY)):
        log("   hist row %d: %s | %s | %s | %s | %s | %s" % tuple(
            [r] + [list_item_text(h, ID_LIST_HISTORY, r, c) for c in range(6)]))
    dump_history_tsv()

    # share + copylink
    log("clicking share (ID %d)" % ID_SHARE)
    cmd(h, ID_SHARE)
    time.sleep(0.4)
    log("share status:", text_of(h, ID_STATUS), "| clipboard files:", clip_files())
    results["share_status"] = text_of(h, ID_STATUS)
    results["share_clip"] = clip_files()
    log("clicking copylink (ID %d)" % ID_COPYLINK)
    cmd(h, ID_COPYLINK)
    time.sleep(0.4)
    log("copylink status:", text_of(h, ID_STATUS), "| clipboard text:", clip_text())
    results["copylink_status"] = text_of(h, ID_STATUS)
    results["copylink_clip"] = clip_text()

    # ================= Phase 2: second download -> cancel -> keep partial =================
    log("=== PHASE 2: download again, cancel mid-way ===")
    st_cancel = None
    for attempt in range(6):
        cmd(h, ID_TAB_MIRROR)
        time.sleep(0.25)
        cmd(h, ID_DL)
        t0 = time.time()
        while time.time() - t0 < 8:
            s = text_of(h, ID_STATUS)
            if "正在下载" in s or "下载完成" in s or "下载失败" in s:
                break
            time.sleep(0.012)
        cur = text_of(h, ID_STATUS)
        log("attempt %d: status before cancel: %s | speed: %s" % (attempt, cur, text_of(h, ID_SPEED)))
        if "正在下载" in cur:
            time.sleep(0.12)
            shot(h, "p2_1_downloading.png")
            cmd(h, ID_CANCEL)
            st_cancel = wait_status(h, lambda s: ("已取消" in s) or ("下载完成" in s) or ("下载失败" in s), 30, "cancel")
            log("cancel result status:", st_cancel)
            if st_cancel and "已取消" in st_cancel:
                break
            time.sleep(0.3)
        else:
            wait_status(h, lambda s: ("下载完成" in s) or ("下载失败" in s), 30, "fast finish")
            time.sleep(0.4)
    time.sleep(0.4)
    dump_labels(h, "after cancel")
    shot(h, "p2_2_canceled.png")
    results["cancel_status"] = st_cancel
    listing = sorted(os.listdir(os.path.join(E2E, "download")))
    log("download dir after cancel:", listing)
    results["after_cancel_listing"] = listing
    dump_history_tsv()
    close_app(p, h)
    time.sleep(0.5)

    # ================= Phase 3: relaunch -> history -> retry -> auto speed test + resume =================
    log("=== PHASE 3: relaunch, history tab, retry -> auto speed test + resume ===")
    p, h = launch()
    if not h:
        log("FATAL: main window not found on relaunch")
        return 1
    cmd(h, ID_TAB_HISTORY)
    time.sleep(0.4)
    log("history list count:", list_count(h, ID_LIST_HISTORY))
    for r in range(list_count(h, ID_LIST_HISTORY)):
        log("   hist row %d: %s | %s | %s | %s | %s" % tuple(
            [r] + [list_item_text(h, ID_LIST_HISTORY, r, c) for c in range(5)]))
    log("retry button enabled state (via status before click):", text_of(h, ID_STATUS))
    shot(h, "p3_0_history.png")
    row0_status = list_item_text(h, ID_LIST_HISTORY, 0, 2) if list_count(h, ID_LIST_HISTORY) > 0 else ""
    log("row0 status:", row0_status)
    if not ("已取消" in row0_status or "中断" in row0_status or "失败" in row0_status):
        log("SKIP PHASE 3: no pending record to retry")
        close_app(p, h)
        return 3
    log("clicking retry (ID %d)" % ID_RETRY)
    cmd(h, ID_RETRY)
    time.sleep(0.4)
    log("after retry click status:", text_of(h, ID_STATUS))
    shot_retry_test = False
    deadline = time.time() + 150
    st = None
    while time.time() < deadline:
        s = text_of(h, ID_STATUS)
        if "测速" in s and not shot_retry_test and "测速完成" not in s:
            shot(h, "p3_1_retry_testing.png")
            shot_retry_test = True
        if "下载完成" in s or "下载失败" in s or "无法重试" in s or "自动测速失败" in s:
            st = s
            break
        time.sleep(0.25)
    log("phase3 final status:", st)
    time.sleep(0.4)
    dump_labels(h, "phase3 end")
    shot(h, "p3_2_retry_done.png")
    results["retry_status"] = st
    listing = sorted(os.listdir(os.path.join(E2E, "download")))
    log("download dir at end:", listing)
    for f in listing:
        fp = os.path.join(E2E, "download", f)
        if os.path.isfile(fp) and not f.endswith(".part") and not f.endswith(".meta"):
            log("   %s size=%d sha=%s match=%s" % (f, os.path.getsize(fp), sha256(fp), sha256(fp) == SHA_REF))
    dump_history_tsv()
    close_app(p, h)

    import json
    with open(os.path.join(E2E, "e2e_results.json"), "w", encoding="utf-8") as f:
        json.dump(results, f, ensure_ascii=False, indent=2)
    log("DONE")
    return 0

if __name__ == "__main__":
    sys.exit(main())
