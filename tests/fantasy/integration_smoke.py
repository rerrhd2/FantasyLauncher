"""Exercise the real launcher in a NEW, isolated data directory on Windows.

Usage: python tests/fantasy/integration_smoke.py path/to/fantasylauncher.exe
Requires Pillow; never accesses the user's launcher accounts or instance directories.
First-run setup is dismissed only in this disposable test process.
"""
import ctypes
import ctypes.wintypes as wt
import json
import os
from pathlib import Path
import subprocess
import sys
import time
import uuid

from PIL import Image

u32 = ctypes.WinDLL("user32", use_last_error=True)
g32 = ctypes.WinDLL("gdi32", use_last_error=True)
u32.SetProcessDPIAware()
u32.GetDC.restype = wt.HDC
u32.GetWindowRect.argtypes = [wt.HWND, ctypes.POINTER(wt.RECT)]
u32.GetClientRect.argtypes = [wt.HWND, ctypes.POINTER(wt.RECT)]
u32.ReleaseDC.argtypes = [wt.HWND, wt.HDC]
u32.PrintWindow.argtypes = [wt.HWND, wt.HDC, wt.UINT]
u32.PostMessageW.argtypes = [wt.HWND, wt.UINT, wt.WPARAM, wt.LPARAM]
g32.CreateCompatibleDC.argtypes = [wt.HDC]
g32.CreateCompatibleDC.restype = wt.HDC
g32.CreateCompatibleBitmap.argtypes = [wt.HDC, ctypes.c_int, ctypes.c_int]
g32.CreateCompatibleBitmap.restype = wt.HBITMAP
g32.SelectObject.argtypes = [wt.HDC, wt.HGDIOBJ]
g32.SelectObject.restype = wt.HGDIOBJ
g32.DeleteObject.argtypes = [wt.HGDIOBJ]
g32.DeleteDC.argtypes = [wt.HDC]
g32.GetDIBits.argtypes = [wt.HDC, wt.HBITMAP, wt.UINT, wt.UINT, ctypes.c_void_p, ctypes.c_void_p, wt.UINT]


class BitmapInfoHeader(ctypes.Structure):
    _fields_ = [("size", wt.DWORD), ("width", wt.LONG), ("height", wt.LONG),
                ("planes", wt.WORD), ("bits", wt.WORD), ("compression", wt.DWORD),
                ("image_size", wt.DWORD), ("xppm", wt.LONG), ("yppm", wt.LONG),
                ("colors", wt.DWORD), ("important", wt.DWORD)]


def windows(pid):
    result = []
    @ctypes.WINFUNCTYPE(wt.BOOL, wt.HWND, wt.LPARAM)
    def visit(hwnd, unused):
        process_id = wt.DWORD()
        u32.GetWindowThreadProcessId(hwnd, ctypes.byref(process_id))
        if process_id.value == pid and u32.IsWindowVisible(hwnd):
            title = ctypes.create_unicode_buffer(512)
            u32.GetWindowTextW(hwnd, title, 512)
            cls = ctypes.create_unicode_buffer(256)
            u32.GetClassNameW(hwnd, cls, 256)
            result.append((hwnd, title.value, cls.value))
        return True
    u32.EnumWindows(visit, 0)
    return result


def screenshot(hwnd, destination):
    rect = wt.RECT()
    if not u32.GetWindowRect(hwnd, ctypes.byref(rect)):
        raise ctypes.WinError(ctypes.get_last_error())
    width, height = rect.right - rect.left, rect.bottom - rect.top
    dc = u32.GetDC(hwnd)
    memdc = g32.CreateCompatibleDC(dc)
    bitmap = g32.CreateCompatibleBitmap(dc, width, height)
    previous = g32.SelectObject(memdc, bitmap)
    try:
        if not u32.PrintWindow(hwnd, memdc, 2):
            raise RuntimeError("PrintWindow failed")
        header = BitmapInfoHeader(ctypes.sizeof(BitmapInfoHeader), width, -height, 1, 32, 0, width * height * 4, 0, 0, 0, 0)
        pixels = ctypes.create_string_buffer(width * height * 4)
        g32.SelectObject(memdc, previous)
        if not g32.GetDIBits(memdc, bitmap, 0, height, pixels, ctypes.byref(header), 0):
            raise RuntimeError("GetDIBits failed")
        image = Image.frombuffer("RGB", (width, height), pixels, "raw", "BGRX", 0, 1)
        image.save(destination)
        return [width, height]
    finally:
        g32.SelectObject(memdc, previous)
        g32.DeleteObject(bitmap)
        g32.DeleteDC(memdc)
        u32.ReleaseDC(hwnd, dc)


def click(hwnd, x, y):
    rect = wt.RECT()
    u32.GetClientRect(hwnd, ctypes.byref(rect))
    x, y = round(x * rect.right / 1040), round(y * rect.bottom / 640)
    point = (y << 16) | x
    # Qt routes child-widget input using its last mouse position. A press without
    # a preceding move can hit the previous tab instead of the intended card.
    u32.PostMessageW(hwnd, 0x0200, 0, point)
    u32.PostMessageW(hwnd, 0x0201, 1, point)
    u32.PostMessageW(hwnd, 0x0202, 0, point)
    time.sleep(0.7)


def main():
    exe = Path(sys.argv[1]).resolve(strict=True)
    project = Path(__file__).resolve().parents[2]
    data = project / ("fantasy-integration-" + uuid.uuid4().hex[:8])
    data.mkdir()
    report = {"exe": str(exe), "data": str(data), "checks": []}
    config = "[General]\nLanguage=en_US\nApplicationTheme=dark\nIconTheme=flat_white\nPastebinURL=\nAutomaticJavaDownload=true\nAutomaticJavaSwitch=true\nUserAskedAboutAutomaticJavaDownload=true\nIgnoreJavaWizard=true\nCheckForUpdates=false\n"
    (data / "prismlauncher.cfg").write_text(config, encoding="utf-8")
    (data / "fantasylauncher.cfg").write_text(config, encoding="utf-8")
    log = (data / "process.log").open("wb")
    process = subprocess.Popen([str(exe), "--dir", str(data)], cwd=exe.parent, stdout=log, stderr=log)
    main_hwnd = None
    dismissed = set()
    try:
        deadline = time.monotonic() + 50
        while time.monotonic() < deadline:
            if process.poll() is not None:
                raise RuntimeError(f"Launcher exited before home: {process.returncode}")
            for hwnd, title, cls in windows(process.pid):
                if title.startswith("Fantasy Launcher"):
                    main_hwnd = hwnd
                    break
                if ("QWizard" in cls or "Setup" in title or "Quick Setup" in title) and hwnd not in dismissed:
                    u32.PostMessageW(hwnd, 0x0010, 0, 0)
                    dismissed.add(hwnd)
            if main_hwnd:
                break
            time.sleep(.2)
        if not main_hwnd:
            raise RuntimeError(f"No Fantasy home; windows: {windows(process.pid)}")
        time.sleep(1)
        report["checks"].append({"name": "real-home", "size": screenshot(main_hwnd, data / "real-home.png")})
        click(main_hwnd, 281, 28)
        screenshot(main_hwnd, data / "real-library.png")
        report["checks"].append({"name": "embedded-instance-manager", "process_alive": process.poll() is None})
        click(main_hwnd, 503, 28)
        screenshot(main_hwnd, data / "real-profile.png")
        report["checks"].append({"name": "real-profile", "process_alive": process.poll() is None})
        click(main_hwnd, 601, 28)
        time.sleep(.8)
        dialogs = [(h, t, c) for h, t, c in windows(process.pid) if h != main_hwnd and ("Dialog" in c or "Settings" in t)]
        report["checks"].append({"name": "real-settings-dialog", "found": bool(dialogs), "titles": [t for h,t,c in dialogs]})
        for h, t, c in dialogs:
            screenshot(h, data / "real-settings.png")
            u32.PostMessageW(h, 0x0010, 0, 0)
        time.sleep(.7)
        click(main_hwnd, 365, 28)
        dialogs = [(h, t, c) for h, t, c in windows(process.pid) if h != main_hwnd and ("Dialog" in c or "Settings" in t)]
        report["checks"].append({"name": "real-accounts-dialog", "found": bool(dialogs)})
        for h, t, c in dialogs:
            screenshot(h, data / "real-accounts.png")
            u32.PostMessageW(h, 0x0010, 0, 0)
        time.sleep(.7)
        click(main_hwnd, 183, 28)
        click(main_hwnd, 98, 568)
        # Frameless Qt dialogs may have no Win32 title or a generic window class.
        news = [(h,t,c) for h,t,c in windows(process.pid) if h != main_hwnd]
        report["checks"].append({"name": "real-news-dialog", "found": bool(news),
                                 "main_disabled_by_modal": not bool(u32.IsWindowEnabled(main_hwnd)),
                                 "titles": [t for h,t,c in news], "classes": [c for h,t,c in news]})
        for h,t,c in news:
            screenshot(h, data / "real-news.png")
            u32.PostMessageW(h, 0x0010, 0, 0)
        time.sleep(.5)
        # A frameless article dialog may use Qt's generic window class, so close
        # every remaining owned test window rather than relying on its class name.
        for h,t,c in windows(process.pid):
            if h != main_hwnd:
                u32.PostMessageW(h, 0x0010, 0, 0)
        time.sleep(.5)
        click(main_hwnd, 1008, 28)
        process.wait(timeout=12)
        report["exit_code"] = process.returncode
        report["success"] = process.returncode == 0 and all(c.get("found", True) for c in report["checks"])
    except Exception as error:
        report["success"] = False
        report["error"] = str(error)
    finally:
        if process.poll() is None:
            # Terminate only our own isolated test process, never other launchers.
            process.terminate()
            process.wait(timeout=8)
        log.close()
        (data / "integration-report.json").write_text(json.dumps(report, ensure_ascii=False, indent=2), encoding="utf-8")
        print(json.dumps(report, ensure_ascii=False, indent=2))
    return 0 if report["success"] else 1


if __name__ == "__main__":
    raise SystemExit(main())
