#!/usr/bin/env python3
"""Emulator UI end-to-end test for the Android Material 3 build.

Drives the real app through adb (uiautomator dump + input tap + screencap):
  PHASE A: share a GitHub link into the app -> auto parse -> auto speed test (35 routes,
           direct included) -> auto-select fastest -> tap 下载 -> verify file sha256.
  PHASE B: download again, cancel mid-transfer, check history, tap 重试下载 ->
           auto speed test for retry -> resume -> verify sha256 + history.
Screenshots are written to android/screenshots/.
"""
import os
import re
import subprocess
import sys
import time
import xml.etree.ElementTree as ET

PKG = "com.ghproxy.downloader"
ACT = f"{PKG}/.MainActivity"
URL = "https://github.com/jqlang/jq/releases/download/jq-1.7.1/jq-linux-amd64"
SHA = "5942c9b0934e510ee61eb3e30273f1b3fe2590df93933a93d7c58b81d19c8ff5"
SIZE = 2319424
ADR = "/sdcard/Android/data/%s/files/download" % PKG
HERE = os.path.dirname(os.path.abspath(__file__))
SHOTS = os.path.join(os.path.dirname(HERE), "screenshots")
ADB = r"C:\Android\platform-tools\adb.exe"


def adb(*args, timeout=60, binary=False):
    p = subprocess.run([ADB, *args], capture_output=True, timeout=timeout)
    if p.returncode != 0:
        raise RuntimeError("adb %s failed: %s" % (" ".join(args), p.stderr.decode("utf-8", "replace")))
    return p.stdout if binary else p.stdout.decode("utf-8", "replace")


def shot(name):
    os.makedirs(SHOTS, exist_ok=True)
    data = adb("exec-out", "screencap", "-p", binary=True)
    path = os.path.join(SHOTS, name)
    with open(path, "wb") as f:
        f.write(data)
    print("  [shot]", name, len(data), "bytes")
    return path


def dump():
    for _ in range(4):
        try:
            adb("shell", "rm -f", "/sdcard/ui.xml", timeout=10)
            out = adb("shell", "uiautomator", "dump", "/sdcard/ui.xml", timeout=25)
            if "dumped" not in out.lower():
                time.sleep(0.25)
                continue
            xml = adb("exec-out", "cat", "/sdcard/ui.xml", timeout=20)
            if "<hierarchy" not in xml:
                time.sleep(0.25)
                continue
            return ET.fromstring(xml)
        except Exception:
            time.sleep(0.25)
    return None


def texts(root):
    out = []
    if root is None:
        return out
    for n in root.iter("node"):
        t = n.get("text") or n.get("content-desc") or ""
        if t:
            out.append((t, n.get("bounds", "")))
    return out


def find(root, needle, exact=False):
    """Returns (cx, cy) center of first node whose text matches, else None."""
    for t, b in texts(root):
        ok = (t == needle) if exact else (needle in t)
        if ok:
            m = re.match(r"\[(\d+),(\d+)\]\[(\d+),(\d+)\]", b)
            if m:
                x1, y1, x2, y2 = map(int, m.groups())
                return (x1 + x2) // 2, (y1 + y2) // 2
    return None


def all_text(root):
    return " | ".join(t for t, _ in texts(root))


def wait_for(pred, timeout, interval=0.25, desc=""):
    t0 = time.time()
    root = None
    while time.time() - t0 < timeout:
        root = dump()
        if root is not None and pred(root):
            return root
        time.sleep(interval)
    raise AssertionError("timeout waiting for %s; screen=%s" % (desc, all_text(root)))


def has(root, needle):
    return any(needle in t for t, _ in texts(root))


def tap(root, needle, exact=True, desc=None):
    pos = find(root, needle, exact=exact)
    if pos is None:
        raise AssertionError("cannot find '%s' on screen: %s" % (needle, all_text(root)))
    adb("shell", "input", "tap", str(pos[0]), str(pos[1]))
    print("  [tap]", desc or needle, pos)
    return pos


def ls_download():
    try:
        return adb("shell", "ls", "-l", ADR)
    except Exception as e:
        return "ERR " + str(e)


def sha_remote(name):
    out = adb("shell", "sha256sum '%s/%s'" % (ADR, name))
    return out.split()[0].strip() if out.strip() else ""


def main():
    print("== install ==")
    apk = os.path.join(os.path.dirname(HERE), "dist", "GHProxyDownloader-debug.apk")
    print(adb("install", "-r", "-t", apk, timeout=180))
    adb("shell", "am", "force-stop", PKG)
    adb("shell", "pm", "clear", PKG)
    adb("shell", "rm", "-rf", ADR)
    adb("logcat", "-c")

    print("== PHASE A: share link -> auto parse -> auto speed test -> download ==")
    adb("shell", "am", "start", "-a", "android.intent.action.SEND", "-t", "text/plain",
        "-n", ACT, "--es", "android.intent.extra.TEXT", URL)
    root = wait_for(lambda r: has(r, "已解析"), 30, desc="parse")
    t0 = time.time()
    while time.time() - t0 < 10:
        r = dump()
        if r is not None and (has(r, "正在自动测速") or has(r, "正在为") or has(r, "测速完成：")):
            root = r
            break
        time.sleep(0.1)
    shot("a0_parsed_testing.png")
    print("  parsed:", [t for t, _ in texts(root) if "已解析" in t or "解析失败" in t][:2])

    root = wait_for(lambda r: has(r, "测速完成：") or has(r, "均不可用"), 180, interval=0.5, desc="speed test")
    shot("a1_results.png")
    lines = [t for t, _ in texts(root) if "MB/s" in t or "最快" in t or "测速" in t]
    print("  result text:", lines[:8])
    route_txt = [t for t, _ in texts(root) if t.startswith("优选线路：") and "（" in t]
    best_name = route_txt[0].split("（")[0].replace("优选线路：", "").strip() if route_txt else ""
    print("  auto-selected:", best_name)
    assert best_name, "no auto-selected route: " + all_text(root)
    if not has(root, "GitHub 直连"):
        print("  WARN: direct route row not visible in viewport (list is scrollable)")

    started = False
    for attempt in range(3):
        tap(root, "下载", exact=True, desc="download button")
        t0 = time.time()
        while time.time() - t0 < 4:
            r = dump()
            if r is not None and (has(r, "正在下载") or has(r, "正在通过优选线路") or has(r, "下载完成：")):
                started = True
                root = r
                break
            time.sleep(0.1)
        if started:
            break
        print("  tap did not start a download, retrying (%d)" % (attempt + 1))
        root = dump()
    assert started, "download did not start: " + all_text(root)
    shot("a2_downloading.png")
    root = wait_for(lambda r: has(r, "下载完成："), 180, interval=0.5, desc="download finish")
    shot("a3_done.png")
    print("  status:", [t for t, _ in texts(root) if "下载完成" in t][:2])
    print("  files:\n" + ls_download())
    got = sha_remote("jq-linux-amd64")
    print("  sha256:", got)
    assert got == SHA, "sha mismatch"
    hist = adb("shell", "run-as", PKG, "cat", "files/history.tsv")
    rows = [ln.split("\t") for ln in hist.replace("\r", "").splitlines() if ln and not ln.startswith("GHASPART-")]
    assert any(len(r) >= 11 and r[7] == "1" and r[4] == best_name and r[5] == str(SIZE) and r[6] == str(SIZE) for r in rows), \
        "history not completed (need status=1 COMPLETED, chosen route, size/downloaded):\n" + hist
    print("  history ok (status=COMPLETED, route=%s, size/downloaded match)" % best_name)

    print("== PHASE B: cancel mid-transfer -> history -> retry (auto speed test + resume) ==")
    # Throttle the emulator NAT so the transfer stays in "downloading" long enough for the
    # UI driver to observe it and tap 取消 deterministically (2.2 MB finishes in ~2 s at full speed).
    adb("emu", "network", "speed", "gsm")
    adb("emu", "network", "delay", "0")
    canceled = False
    try:
        for attempt in range(1, 5):
            root = dump()
            tap(root, "线路测速", exact=True, desc="links tab")
            time.sleep(0.4)
            root = dump()
            if find(root, "下载", exact=True) is None:
                adb("shell", "input", "swipe", "540", "800", "540", "2000", "200")
                time.sleep(0.4)
                root = dump()
            tap(root, "下载", exact=True, desc="download button (attempt %d)" % attempt)
            r = wait_for(
                lambda x: has(x, "正在下载（") or has(x, "下载完成：") or has(x, "下载失败"),
                25, interval=0.1, desc="transfer started")
            if has(r, "下载完成："):
                print("  attempt %d: finished before it could be canceled" % attempt)
                continue
            assert has(r, "正在下载（"), "unexpected download state: " + all_text(r)
            tap(r, "取消", exact=True, desc="cancel button")
            root = wait_for(lambda x: has(x, "已取消") and has(x, "重试下载"), 20, interval=0.2, desc="canceled state")
            shot("b0_canceled.png")
            print("  status:", [t for t, _ in texts(root) if "已取消" in t][:3])
            print("  files after cancel:\n" + ls_download())
            canceled = True
            break
    finally:
        adb("emu", "network", "speed", "full")
        adb("emu", "network", "delay", "0")
    assert canceled, "could not cancel a download mid-transfer"
    parts = ls_download()
    assert ".ghdl.part" in parts and ".ghdl.meta" in parts, "partial files not kept:\n" + parts
    print("  partial + meta kept")

    tap(root, "下载历史", exact=True, desc="history tab")
    root = wait_for(lambda r: has(r, "重试下载") and has(r, "已取消"), 15, desc="history list")
    shot("b1_history.png")
    print("  history screen:", [t for t, _ in texts(root) if "已取消" in t or "重试下载" in t or "下载历史" in t][:8])

    tap(root, "重试下载", exact=True, desc="retry button")
    saw_testing = False
    t0 = time.time()
    while time.time() - t0 < 150:
        r = dump()
        if r is not None and (has(r, "正在自动测速") or has(r, "自动测速，完成后")):
            if not saw_testing:
                saw_testing = True
                shot("b2_retry_testing.png")
        if r is not None and has(r, "下载完成"):
            root = r
            break
        time.sleep(0.5)
    else:
        raise AssertionError("retry did not finish: " + all_text(dump()))
    shot("b3_retry_done.png")
    print("  saw retry auto-testing:", saw_testing)
    print("  status:", [t for t, _ in texts(root) if "下载完成" in t][:3])
    print("  files:\n" + ls_download())
    time.sleep(1.5)
    shot("b4_history_done.png")
    got2 = sha_remote("jq-linux-amd64 (1)")
    print("  sha256 (1):", got2)
    assert got2 == SHA, "resumed sha mismatch"
    hist = adb("shell", "run-as", PKG, "cat", "files/history.tsv")
    print("  history.tsv:\n" + hist)
    assert ".ghdl" not in ls_download(), "temp files left behind:\n" + ls_download()

    print("== PHASE C: cold start -> history -> retry -> auto speed test -> resume ==")
    # Create one more canceled partial (throttled again), then kill the app so that no speed
    # results are in memory: tapping 重试下载 must run the 35-route test first, then resume.
    adb("emu", "network", "speed", "gsm")
    adb("emu", "network", "delay", "0")
    canceled = False
    try:
        for attempt in range(1, 4):
            root = dump()
            tap(root, "线路测速", exact=True, desc="links tab")
            time.sleep(0.4)
            root = dump()
            if find(root, "下载", exact=True) is None:
                adb("shell", "input", "swipe", "540", "800", "540", "2000", "200")
                time.sleep(0.4)
                root = dump()
            tap(root, "下载", exact=True, desc="download button (attempt %d)" % attempt)
            r = wait_for(
                lambda x: has(x, "正在下载（") or has(x, "下载完成：") or has(x, "下载失败"),
                25, interval=0.1, desc="transfer started")
            if has(r, "下载完成："):
                continue
            tap(r, "取消", exact=True, desc="cancel button")
            root = wait_for(lambda x: has(x, "已取消"), 20, interval=0.2, desc="canceled state")
            canceled = True
            break
    finally:
        adb("emu", "network", "speed", "full")
        adb("emu", "network", "delay", "0")
    assert canceled, "could not create canceled partial for phase C"
    time.sleep(0.5)

    adb("shell", "am", "force-stop", PKG)
    time.sleep(0.5)
    adb("shell", "am", "start", "-n", ACT)
    root = wait_for(lambda r: has(r, "下载历史") and has(r, "GitHub 链接"), 25, desc="cold relaunch")
    shot("c0_cold_start.png")
    tap(root, "下载历史", exact=True, desc="history tab")
    root = wait_for(lambda r: find(r, "重试下载", exact=True) is not None and has(r, "已取消"), 15, desc="history list")
    tap(root, "重试下载", exact=True, desc="retry button (cold start)")
    saw_testing = False
    root = None
    t0 = time.time()
    while time.time() - t0 < 180:
        r = dump()
        if r is not None and (has(r, "正在为") or has(r, "自动测速，完成后") or has(r, "正在自动测速")):
            if not saw_testing:
                saw_testing = True
                shot("c1_retry_testing.png")
                print("  retry status:", [t for t, _ in texts(r) if "测速" in t][:3])
        if r is not None and has(r, "下载完成："):
            root = r
            break
        time.sleep(0.25)
    assert root is not None, "cold retry did not finish: " + all_text(dump())
    assert saw_testing, "cold retry did not run an automatic speed test"
    shot("c2_retry_done.png")
    print("  saw retry auto-testing:", saw_testing)
    print("  status:", [t for t, _ in texts(root) if "下载完成" in t][:2])
    print("  files:\n" + ls_download())
    got3 = sha_remote("jq-linux-amd64 (2)")
    print("  sha256 (2):", got3)
    assert got3 == SHA, "cold-start resumed sha mismatch"
    hist = adb("shell", "run-as", PKG, "cat", "files/history.tsv")
    rows = [ln.split("\t") for ln in hist.replace("\r", "").splitlines() if ln and not ln.startswith("GHASPART-")]
    done_rows = [r for r in rows if len(r) >= 11 and r[7] == "1" and r[5] == str(SIZE) and r[6] == str(SIZE)]
    assert len(done_rows) == 3, "expected 3 completed history rows:\n" + hist
    assert ".ghdl" not in ls_download(), "temp files left behind:\n" + ls_download()
    shot("c3_history_all_done.png")
    print("  cold retry + history ok (3 completed rows, no temp files)")

    print("== logcat errors ==")
    log = adb("logcat", "-d", "-s", "AndroidRuntime:E")
    print(log[-1500:])
    print("E2E_OK")


if __name__ == "__main__":
    try:
        main()
    except Exception as e:
        print("E2E_FAIL:", e)
        try:
            shot("zz_failure.png")
        except Exception:
            pass
        sys.exit(1)
