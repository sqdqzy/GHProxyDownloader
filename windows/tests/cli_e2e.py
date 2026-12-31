# -*- coding: utf-8 -*-
"""End-to-end test for the Windows command-line mode.

Covers: --help / --version / --list-routes, argument errors, automatic
speed test (direct + 34 mirrors) with automatic fastest-route download,
-o file / -d dir resolution, specified mirror, -m direct, -q quiet mode,
default download dir + history, and killed-process resume via .ghdl.part/.meta.

Run:  python tests/cli_e2e.py
"""
import hashlib
import os
import re
import shutil
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
WIN_DIR = os.path.dirname(HERE)
BUILD = os.path.join(WIN_DIR, "build")
EXE = os.path.join(BUILD, "GHProxyDownloader.exe")
WORK = os.path.join(BUILD, "cli_e2e")
URL = "https://github.com/jqlang/jq/releases/download/jq-1.7.1/jq-linux-amd64"
SIZE = 2319424
SHA_REF = "5942c9b0934e510ee61eb3e30273f1b3fe2590df93933a93d7c58b81d19c8ff5"
GH_MIRRORS = 34


def sha256(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 16), b""):
            h.update(chunk)
    return h.hexdigest()


def run(args, exe=EXE, timeout=360):
    t0 = time.time()
    r = subprocess.run([exe] + args, capture_output=True, timeout=timeout)
    return r.returncode, r.stdout.decode("utf-8", "replace"), r.stderr.decode("utf-8", "replace"), time.time() - t0


def check(cond, msg):
    if not cond:
        raise AssertionError(msg)


def ghdl_files(directory):
    return [f for f in os.listdir(directory) if ".ghdl" in f]


def test_meta():
    print("== meta: --version / --help / --list-routes / argument errors ==")
    rc, out, err, _ = run(["--version"])
    check(rc == 0 and "1.1.0" in out, "version failed: rc=%s out=%r err=%r" % (rc, out, err))
    rc, out, err, _ = run(["--help"])
    for needle in ("用法", "-o, --output", "-d, --dir", "-t, --threads", "-m, --mirror", "auto", "direct",
                   "GitHub 直连", "35 条线路", "退出码"):
        check(needle in out, "help missing %r:\n%s" % (needle, out))
    check(rc == 0, "help rc=%s" % rc)
    rc, out, err, _ = run(["--list-routes"])
    check(rc == 0, "list-routes rc=%s" % rc)
    for needle in ("0  shturl.cc/", "33  gh.xx9527.cn", "34  GitHub 直连", "gh.monlor.com"):
        check(needle in out, "routes missing %r:\n%s" % (needle, out))
    route_lines = [ln for ln in out.splitlines() if re.match(r"^\s+\d+\s", ln)]
    check(len(route_lines) == GH_MIRRORS + 1, "expected 35 route lines, got %d" % len(route_lines))

    bad_cases = [
        (["--bogus"], "未知参数"),
        (["-q"], "缺少 GitHub 链接"),
        (["not-a-link"], "解析失败"),
        ([URL, "-t", "99"], "1-16"),
        ([URL, "-m", "nosuchmirror"], "未知线路"),
        ([URL, "-o", "x", "-d", "y"], "-o 与 -d 不能同时指定"),
        ([URL, "-t"], "1-16"),
        ([URL, "extra"], "只能指定一个 GitHub 链接"),
    ]
    for args, needle in bad_cases:
        rc, out, err, _ = run(args, timeout=30)
        check(rc == 2, "args %r expected rc=2 got %s (err=%r)" % (args, rc, err))
        check(needle in err, "args %r stderr missing %r: %r" % (args, needle, err))
    print("  meta ok")


def test_auto_file_output():
    print("== A: auto speed test (direct + 34 mirrors) -> fastest route -> -o file ==")
    out = os.path.join(WORK, "custom", "deep", "jq-auto.bin")
    rc, stdout, stderr, secs = run([URL, "-o", out, "-t", "8", "--no-history"])
    check(rc == 0, "rc=%s stderr=%r\n%s" % (rc, stderr, stdout))
    for needle in ("已解析：", "正在自动测速：GitHub 直连 + 34 个加速站点", "测速结果（按速度降序）：",
                   "GitHub 直连", "测速完成：", "已自动选择最快线路", "下载完成："):
        check(needle in stdout, "stdout missing %r:\n%s" % (needle, stdout))
    check(re.search(r"\d+ / 35 条线路可用", stdout) is not None, "missing N / 35 summary:\n" + stdout)
    check(re.search(r"\d+% · .* MB/s", stdout) is not None, "missing progress lines:\n" + stdout)
    check(os.path.isfile(out) and os.path.getsize(out) == SIZE, "bad output file")
    check(sha256(out) == SHA_REF, "sha256 mismatch")
    check(not ghdl_files(os.path.dirname(out)), "leftover temp files: %r" % ghdl_files(os.path.dirname(out)))
    m = re.search(r"已自动选择最快线路 (.+?)（([\d.]+) MB/s）", stdout)
    check(m is not None, "cannot parse fastest route")
    best, speed = m.group(1), m.group(2)
    print("  ok in %.1fs: fastest=%s (%s MB/s), sha256 verified" % (secs, best, speed))
    return best


def test_specified_mirror(best):
    print("== B: -m %s -d dir -q (specified mirror, quiet) ==" % best)
    d = os.path.join(WORK, "dirout")
    rc, stdout, stderr, secs = run([URL, "-m", best, "-d", d, "-t", "4", "--no-history", "-q"])
    check(rc == 0, "rc=%s stderr=%r out=%r" % (rc, stderr, stdout))
    check("正在自动测速" not in stdout and "测速结果" not in stdout, "quiet mode should skip speed test:\n" + stdout)
    check("下载完成：" in stdout, "missing completion line:\n" + stdout)
    f = os.path.join(d, "jq-linux-amd64")
    check(os.path.isfile(f) and sha256(f) == SHA_REF, "-d dir output bad")
    check(not ghdl_files(d), "leftover temp files")
    print("  ok in %.1fs: %s" % (secs, f))

    print("== B2: -m domain (non-quiet, --mirror=value form) -> explicit route line ==")
    out2 = os.path.join(WORK, "spec", "explicit.bin")
    rc, stdout, stderr, secs = run([URL, "--mirror=" + best, "--output=" + out2, "-t", "4", "--no-history"])
    check(rc == 0, "rc=%s stderr=%r\n%s" % (rc, stderr, stdout))
    check(("已指定线路：%s（跳过测速）" % best) in stdout, "missing specified-route line:\n" + stdout)
    check("正在自动测速" not in stdout, "should not run full speed test when -m is given:\n" + stdout)
    check(sha256(out2) == SHA_REF, "sha mismatch")
    print("  ok in %.1fs" % secs)


def test_direct():
    print("== C: -m direct (no accelerator site, GitHub direct only) ==")
    out = os.path.join(WORK, "direct", "jq-direct.bin")
    rc, stdout, stderr, secs = run([URL, "-m", "direct", "-o", out, "-t", "4", "--no-history"])
    check("已指定线路：GitHub 直连（跳过测速）" in stdout, "missing direct-route line:\n%s\nerr=%s" % (stdout, stderr))
    check("正在自动测速" not in stdout, "direct mode must not test mirrors")
    if rc == 0:
        check(sha256(out) == SHA_REF, "direct download sha mismatch")
        print("  ok in %.1fs: direct route downloaded and verified" % secs)
    else:
        # Direct GitHub access can be flaky on some networks; the CLI must then
        # report a clean failure (exit 3) instead of falling back to mirrors.
        check(rc == 3 and "下载失败：" in stderr, "unexpected rc=%s stderr=%r" % (rc, stderr))
        print("  direct route unavailable on this network (clean exit 3): %s" % stderr.strip().splitlines()[0])


def test_resume(best):
    print("== D: kill mid-download -> rerun same command -> resume from .ghdl.part/.meta ==")
    d = os.path.join(WORK, "resume")
    out = os.path.join(d, "jq-resume.bin")
    args = [EXE, URL, "-m", best, "-o", out, "-t", "8", "--no-history"]
    p = subprocess.Popen(args, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    part = out + ".ghdl.part"
    meta = out + ".ghdl.meta"
    t0 = time.time()
    killed = False
    progress = 0
    while time.time() - t0 < 90:
        if p.poll() is not None:
            break
        if os.path.exists(part) and os.path.exists(meta) and os.path.getsize(meta) > 0:
            # meta lists "<start> <end> <done>" per segment; wait until some
            # bytes have really been written before killing the process.
            try:
                txt = open(meta, encoding="utf-8", errors="replace").read()
                progress = 0
                for ln in txt.replace("\r", "").splitlines()[4:]:
                    cols = ln.split()
                    if len(cols) == 3:
                        progress += int(cols[2])
            except (OSError, ValueError):
                progress = 0
            if progress > 200 * 1024:
                p.kill()
                killed = True
                break
        time.sleep(0.05)
    p.wait(timeout=20)
    check(killed, "download finished or stalled before it could be killed (rc=%s)" % p.returncode)
    check(os.path.exists(part) and os.path.exists(meta) and os.path.getsize(meta) > 0,
          "partial/meta not kept after kill")
    check(progress > 200 * 1024, "meta progress too small before kill: %d" % progress)
    part_size = os.path.getsize(part)
    print("  killed at meta progress=%d bytes (part preallocated=%d), meta=%d bytes"
          % (progress, part_size, os.path.getsize(meta)))

    rc, stdout, stderr, secs = run([URL, "-m", best, "-o", out, "-t", "8", "--no-history"])
    check(rc == 0, "resume rc=%s stderr=%r\n%s" % (rc, stderr, stdout))
    check("检测到未完成的下载进度，将从断点继续（断点续传）" in stdout, "missing resume notice:\n" + stdout)
    check("下载完成：" in stdout, "missing completion:\n" + stdout)
    check(os.path.getsize(out) == SIZE and sha256(out) == SHA_REF, "resumed file invalid")
    check(not ghdl_files(d), "leftover temp files after resume")
    print("  ok in %.1fs: resumed and sha256 verified" % secs)


def test_default_dir_and_history():
    print("== E: copied exe, single-line command with no options -> default download dir + history ==")
    appdir = os.path.join(WORK, "appdir")
    os.makedirs(appdir, exist_ok=True)
    exe2 = os.path.join(appdir, "GHProxyDownloader.exe")
    shutil.copy2(EXE, exe2)
    rc, stdout, stderr, secs = run([URL, "-t", "8"], exe=exe2)
    check(rc == 0, "rc=%s stderr=%r\n%s" % (rc, stderr, stdout))
    for needle in ("正在自动测速", "已自动选择最快线路", "下载完成：", "已记录到下载历史："):
        check(needle in stdout, "missing %r:\n%s" % (needle, stdout))
    out = os.path.join(appdir, "download", "jq-linux-amd64")
    check(os.path.isfile(out) and os.path.getsize(out) == SIZE and sha256(out) == SHA_REF,
          "default download dir output bad: %s" % out)
    check(not ghdl_files(os.path.join(appdir, "download")), "leftover temp files")
    hist_path = os.path.join(appdir, "history.tsv")
    check(os.path.isfile(hist_path), "history.tsv not created next to exe")
    hist = open(hist_path, encoding="utf-8").read()
    check(hist.startswith("GHASPART-HISTORY-1"), "history header bad")
    rows = [ln.split("\t") for ln in hist.replace("\r", "").splitlines() if ln and not ln.startswith("GHASPART-")]
    ok_rows = [r for r in rows if len(r) >= 11 and r[7] == "1" and r[5] == str(SIZE) and r[6] == str(SIZE)]
    check(len(ok_rows) == 1, "history completed row not found:\n" + hist)
    check(ok_rows[0][1] == URL and ok_rows[0][2] == "jq-linux-amd64" and ok_rows[0][4] != "" and ok_rows[0][9] == "8",
          "history row fields bad: %r" % (ok_rows[0],))
    print("  ok in %.1fs: default dir=%s, history route=%s" % (secs, os.path.join(appdir, "download"), ok_rows[0][4]))
    return ok_rows[0][4]


def main():
    check(os.path.isfile(EXE), "exe not built: %s" % EXE)
    shutil.rmtree(WORK, ignore_errors=True)
    os.makedirs(WORK, exist_ok=True)
    t0 = time.time()
    test_meta()
    best = test_auto_file_output()
    test_specified_mirror(best)
    test_direct()
    test_resume(best)
    hist_route = test_default_dir_and_history()
    print("ALL CLI TESTS PASSED in %.1fs (auto best=%s, default-dir run picked=%s)" % (time.time() - t0, best, hist_route))
    shutil.rmtree(WORK, ignore_errors=True)


if __name__ == "__main__":
    try:
        main()
    except Exception as e:
        print("CLI_E2E_FAILED:", e)
        sys.exit(1)
