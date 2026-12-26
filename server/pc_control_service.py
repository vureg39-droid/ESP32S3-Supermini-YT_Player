import ctypes
from ctypes import wintypes
import ipaddress
import json
import os
import re
import shutil
import subprocess
import sys
import threading
import time
from datetime import datetime
from pathlib import Path
from typing import Any, Dict, List, Optional, Tuple
from urllib.parse import urlparse

try:
    import psutil
except ImportError:
    psutil = None  # type: ignore

try:
    from PIL import ImageGrab
except ImportError:
    ImageGrab = None  # type: ignore

DATA_DIR = Path(__file__).parent / "data"
APPS_FILE = DATA_DIR / "pc_apps.json"
QUICK_ORDER_FILE = DATA_DIR / "pc_quick_order.json"
MAX_APPS = 24

# Dangerous Windows binaries blocked from being added as custom app launchers
BLOCKED_EXECUTABLES = frozenset({
    "cmd.exe",
    "powershell.exe",
    "pwsh.exe",
    "wscript.exe",
    "cscript.exe",
    "mshta.exe",
    "regedit.exe",
    "rundll32.exe",
    "wmic.exe",
    "msiexec.exe",
    "net.exe",
    "net1.exe",
    "sc.exe",
    "schtasks.exe",
    "certutil.exe",
    "bitsadmin.exe",
    "reg.exe",
    "format.com",
    "diskpart.exe",
})

# Critical system processes that cannot be closed remotely
PROTECTED_PROCS = frozenset({
    "explorer.exe",
    "taskmgr.exe",
    "dwm.exe",
    "csrss.exe",
    "winlogon.exe",
    "lsass.exe",
    "services.exe",
    "smss.exe",
    "system",
    "python.exe",
    "pythonw.exe",
})

# Multi-window utilities that should open a fresh window rather than just restoring an old one
MULTI_WINDOW_PROCS = frozenset({
    "explorer.exe",
    "notepad.exe",
    "calc.exe",
    "calculatorapp.exe",
})

DEFAULT_APPS: List[Dict[str, Any]] = [
    {"id": "edge", "name": "Microsoft Edge", "sub": "Trình duyệt", "kind": "app", "proc": "msedge.exe", "target": "msedge.exe"},
    {"id": "chrome", "name": "Google Chrome", "sub": "Trình duyệt", "kind": "app", "proc": "chrome.exe", "target": "chrome.exe"},
    {"id": "zalo", "name": "Zalo", "sub": "Nhắn tin", "kind": "app", "proc": "Zalo.exe", "target": "Zalo.exe"},
    {"id": "vscode", "name": "VS Code", "sub": "Lập trình", "kind": "app", "proc": "Code.exe", "target": "Code.exe"},
    {"id": "explorer", "name": "File Explorer", "sub": "Tệp tin", "kind": "app", "proc": "explorer.exe", "target": "explorer.exe"},
    {"id": "taskmgr", "name": "Task Manager", "sub": "Quản lý tác vụ", "kind": "app", "proc": "Taskmgr.exe", "target": "taskmgr.exe"},
    {"id": "notepad", "name": "Notepad", "sub": "Ghi chú", "kind": "app", "proc": "notepad.exe", "target": "notepad.exe"},
    {"id": "calc", "name": "Máy tính bỏ túi", "sub": "Tiện ích", "kind": "app", "proc": "CalculatorApp.exe", "target": "calc.exe"},
    {"id": "spotify", "name": "Spotify", "sub": "Âm nhạc", "kind": "app", "proc": "Spotify.exe", "target": "Spotify.exe"},
    {"id": "discord", "name": "Discord", "sub": "Trò chuyện", "kind": "app", "proc": "Discord.exe", "target": "Discord.exe"},
    {"id": "youtube_web", "name": "YouTube Web", "sub": "Trang web", "kind": "url", "proc": "", "target": "https://www.youtube.com"},
    {"id": "facebook_web", "name": "Facebook Web", "sub": "Trang web", "kind": "url", "proc": "", "target": "https://www.facebook.com"},
]

QUICK_COMMANDS: List[Dict[str, str]] = [
    {"cmd": "media_play", "name": "Phát / Dừng nhạc PC", "badge": "PLAY"},
    {"cmd": "media_next", "name": "Bài tiếp theo PC", "badge": "NEXT"},
    {"cmd": "media_prev", "name": "Bài trước PC", "badge": "PREV"},
    {"cmd": "vol_up", "name": "Tăng âm lượng PC", "badge": "VOL+"},
    {"cmd": "vol_down", "name": "Giảm âm lượng PC", "badge": "VOL-"},
    {"cmd": "vol_mute", "name": "Tắt / Bật loa PC", "badge": "MUTE"},
    {"cmd": "lock", "name": "Khóa màn hình PC", "badge": "LOCK"},
    {"cmd": "screen_off", "name": "Tắt màn hình PC", "badge": "DISP"},
    {"cmd": "screenshot", "name": "Chụp màn hình PC", "badge": "SHOT"},
    {"cmd": "show_desktop", "name": "Về màn hình chính", "badge": "DESK"},
    {"cmd": "sleep", "name": "Chế độ Ngủ PC", "badge": "SLEEP"},
]

QUICK_COMMAND_IDS = frozenset(q["cmd"] for q in QUICK_COMMANDS)

# Windows virtual-key codes
_VK_LWIN = 0x5B
_VK_D = 0x44
_VK_VOLUME_MUTE = 0xAD
_VK_VOLUME_DOWN = 0xAE
_VK_VOLUME_UP = 0xAF
_VK_MEDIA_NEXT_TRACK = 0xB0
_VK_MEDIA_PREV_TRACK = 0xB1
_VK_MEDIA_PLAY_PAUSE = 0xB3
_KEYEVENTF_KEYUP = 0x0002
_SW_RESTORE = 9
_WM_CLOSE = 0x0010
_WM_SYSCOMMAND = 0x0112
_SC_MONITORPOWER = 0xF170
_HWND_BROADCAST = 0xFFFF
_GW_OWNER = 4
_DWMWA_CLOAKED = 14
_PWA_PROXY_EXES = frozenset({"msedge_proxy.exe", "chrome_proxy.exe"})

# 64-bit safe Win32 bindings (initialized lazily on Windows)
_WIN32_READY = False
_WNDENUMPROC = None
_user32 = None
_dwmapi = None


def _ensure_win32_apis() -> bool:
    global _WIN32_READY, _WNDENUMPROC, _user32, _dwmapi
    if sys.platform != "win32":
        return False
    if _WIN32_READY:
        return True
    try:
        _WNDENUMPROC = ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)
        u32 = ctypes.windll.user32
        u32.EnumWindows.argtypes = [_WNDENUMPROC, wintypes.LPARAM]
        u32.EnumWindows.restype = wintypes.BOOL
        u32.EnumChildWindows.argtypes = [wintypes.HWND, _WNDENUMPROC, wintypes.LPARAM]
        u32.EnumChildWindows.restype = wintypes.BOOL
        u32.IsWindowVisible.argtypes = [wintypes.HWND]
        u32.IsWindowVisible.restype = wintypes.BOOL
        u32.GetWindow.argtypes = [wintypes.HWND, wintypes.UINT]
        u32.GetWindow.restype = wintypes.HWND
        u32.GetWindowTextLengthW.argtypes = [wintypes.HWND]
        u32.GetWindowTextLengthW.restype = ctypes.c_int
        u32.GetWindowTextW.argtypes = [wintypes.HWND, wintypes.LPWSTR, ctypes.c_int]
        u32.GetWindowTextW.restype = ctypes.c_int
        u32.GetClassNameW.argtypes = [wintypes.HWND, wintypes.LPWSTR, ctypes.c_int]
        u32.GetClassNameW.restype = ctypes.c_int
        u32.GetWindowThreadProcessId.argtypes = [wintypes.HWND, ctypes.POINTER(wintypes.DWORD)]
        u32.GetWindowThreadProcessId.restype = wintypes.DWORD
        u32.PostMessageW.argtypes = [wintypes.HWND, wintypes.UINT, wintypes.WPARAM, wintypes.LPARAM]
        u32.PostMessageW.restype = wintypes.BOOL
        u32.ShowWindow.argtypes = [wintypes.HWND, ctypes.c_int]
        u32.ShowWindow.restype = wintypes.BOOL
        u32.SetForegroundWindow.argtypes = [wintypes.HWND]
        u32.SetForegroundWindow.restype = wintypes.BOOL
        _user32 = u32

        dwm = ctypes.windll.dwmapi
        dwm.DwmGetWindowAttribute.argtypes = [wintypes.HWND, wintypes.DWORD, ctypes.c_void_p, wintypes.DWORD]
        dwm.DwmGetWindowAttribute.restype = ctypes.c_long
        _dwmapi = dwm
        _WIN32_READY = True
        return True
    except Exception as exc:
        print(f"[PC] Win32 init error: {exc}")
        return False


def _resolve_lnk_proc(lnk_path: str) -> str:
    if sys.platform != "win32" or not lnk_path:
        return ""
    try:
        env = dict(os.environ)
        env["ESPYT_LNK"] = lnk_path
        flags = getattr(subprocess, "CREATE_NO_WINDOW", 0)
        res = subprocess.run(
            [
                "powershell.exe",
                "-NoProfile",
                "-NonInteractive",
                "-Command",
                "(New-Object -ComObject WScript.Shell).CreateShortcut($env:ESPYT_LNK).TargetPath",
            ],
            capture_output=True,
            text=True,
            timeout=3,
            env=env,
            creationflags=flags,
        )
        if res.returncode != 0:
            return ""
        target = (res.stdout or "").strip()
        if not target:
            return ""
        name = Path(target).name
        low = name.lower()
        if low in _PWA_PROXY_EXES:
            return "__title__"
        if low.endswith(".exe"):
            return name
    except Exception:
        pass
    return ""


def _is_valid_public_url(url: str) -> bool:
    val = (url or "").strip()
    if not val or len(val) > 500:
        return False
    if any(ord(c) < 32 or c in ' \t\r\n"\'<>' for c in val):
        return False
    parsed = urlparse(val)
    if parsed.scheme.lower() not in ("http", "https"):
        return False
    host = (parsed.hostname or "").strip().lower()
    if not host:
        return False
    return True


def _known_app_candidates(exe_name: str) -> List[Path]:
    pf = os.environ.get("ProgramFiles", r"C:\Program Files")
    pf86 = os.environ.get("ProgramFiles(x86)", r"C:\Program Files (x86)")
    local = os.environ.get("LOCALAPPDATA", "")
    win = os.environ.get("SystemRoot", r"C:\Windows")
    low = exe_name.lower()

    candidates: List[Path] = []
    if low == "msedge.exe":
        candidates += [
            Path(pf86) / "Microsoft" / "Edge" / "Application" / "msedge.exe",
            Path(pf) / "Microsoft" / "Edge" / "Application" / "msedge.exe",
        ]
    elif low == "chrome.exe":
        candidates += [
            Path(pf) / "Google" / "Chrome" / "Application" / "chrome.exe",
            Path(pf86) / "Google" / "Chrome" / "Application" / "chrome.exe",
        ]
        if local:
            candidates.append(Path(local) / "Google" / "Chrome" / "Application" / "chrome.exe")
    elif low == "zalo.exe" and local:
        zalo_root = Path(local) / "Programs" / "Zalo"
        candidates.append(zalo_root / "Zalo.exe")
        if zalo_root.is_dir():
            for child in sorted(zalo_root.glob("Zalo-*/Zalo.exe"), reverse=True):
                candidates.append(child)
    elif low == "code.exe":
        if local:
            candidates.append(Path(local) / "Programs" / "Microsoft VS Code" / "Code.exe")
        candidates.append(Path(pf) / "Microsoft VS Code" / "Code.exe")
    elif low == "spotify.exe":
        roaming = os.environ.get("APPDATA", "")
        if roaming:
            candidates.append(Path(roaming) / "Spotify" / "Spotify.exe")
        if local:
            candidates.append(Path(local) / "Microsoft" / "WindowsApps" / "Spotify.exe")
    elif low == "discord.exe" and local:
        disc_root = Path(local) / "Discord"
        candidates.append(disc_root / "Update.exe")
        if disc_root.is_dir():
            for child in sorted(disc_root.glob("app-*/Discord.exe"), reverse=True):
                candidates.append(child)
    elif low == "explorer.exe":
        candidates.append(Path(win) / "explorer.exe")
    elif low in ("taskmgr.exe", "notepad.exe", "calc.exe"):
        candidates.append(Path(win) / "System32" / low)

    return candidates


def _resolve_exe_path(target: str) -> Optional[str]:
    if not target:
        return None
    p = Path(target)
    if p.is_absolute():
        return str(p) if p.is_file() else None
    found = shutil.which(target)
    if found:
        return found
    for cand in _known_app_candidates(target):
        if cand.is_file():
            return str(cand)
    return None


def _send_vk(vk: int, times: int = 1) -> None:
    if sys.platform != "win32":
        return
    user32 = ctypes.windll.user32
    for _ in range(max(1, times)):
        user32.keybd_event(vk, 0, 0, 0)
        time.sleep(0.015)
        user32.keybd_event(vk, 0, _KEYEVENTF_KEYUP, 0)
        if times > 1:
            time.sleep(0.02)


def _proc_aliases(proc_low: str) -> set:
    low = (proc_low or "").strip().lower()
    if not low:
        return set()
    if low in ("calculatorapp.exe", "calculator.exe", "calc.exe"):
        return {"calculatorapp.exe", "calculator.exe", "calc.exe"}
    return {low}


def _scan_open_windows() -> Dict[str, Any]:
    all_procs: set = set()
    pid_map: Dict[int, str] = {}
    if psutil is not None:
        for p in psutil.process_iter(["pid", "name"]):
            try:
                n = p.info.get("name")
                if n:
                    low = str(n).lower()
                    all_procs.add(low)
                    pid_map[int(p.info["pid"])] = low
            except Exception:
                continue

    visible_procs: set = set()
    explorer_hwnds: List[int] = []
    proc_hwnds: Dict[str, List[int]] = {}
    visible_windows: List[Tuple[int, str, str]] = []
    total_enum_windows = 0

    if _ensure_win32_apis() and _user32 is not None and _WNDENUMPROC is not None:
        u32 = _user32
        dwm = _dwmapi

        def _enum_cb(hwnd: int, _lparam: int) -> bool:
            nonlocal total_enum_windows
            total_enum_windows += 1
            try:
                if not u32.IsWindowVisible(hwnd):
                    return True
                if u32.GetWindow(hwnd, _GW_OWNER):
                    return True
                if dwm is not None:
                    cloaked = wintypes.DWORD(0)
                    if dwm.DwmGetWindowAttribute(hwnd, _DWMWA_CLOAKED, ctypes.byref(cloaked), ctypes.sizeof(cloaked)) == 0:
                        if cloaked.value != 0:
                            return True
                tlen = u32.GetWindowTextLengthW(hwnd)
                if tlen <= 0:
                    return True
                tbuf = ctypes.create_unicode_buffer(min(tlen + 1, 256))
                u32.GetWindowTextW(hwnd, tbuf, len(tbuf))
                title = (tbuf.value or "").strip()
                if not title:
                    return True
                cbuf = ctypes.create_unicode_buffer(128)
                u32.GetClassNameW(hwnd, cbuf, len(cbuf))
                cls_name = cbuf.value or ""

                pid = wintypes.DWORD(0)
                u32.GetWindowThreadProcessId(hwnd, ctypes.byref(pid))
                pname = pid_map.get(int(pid.value), "")
                if not pname:
                    return True

                if pname == "explorer.exe":
                    if cls_name == "CabinetWClass":
                        visible_procs.add("explorer.exe")
                        explorer_hwnds.append(int(hwnd))
                        proc_hwnds.setdefault("explorer.exe", []).append(int(hwnd))
                        visible_windows.append((int(hwnd), "explorer.exe", title.lower()))
                    return True

                if pname == "applicationframehost.exe":
                    child_procs: set = set()

                    def _child_cb(chwnd: int, _clp: int) -> bool:
                        try:
                            cpid = wintypes.DWORD(0)
                            u32.GetWindowThreadProcessId(chwnd, ctypes.byref(cpid))
                            cname = pid_map.get(int(cpid.value), "")
                            if cname and cname != "applicationframehost.exe":
                                child_procs.add(cname)
                        except Exception:
                            pass
                        return True

                    child_proc = _WNDENUMPROC(_child_cb)
                    u32.EnumChildWindows(hwnd, child_proc, 0)
                    if child_procs:
                        for cp in child_procs:
                            visible_procs.add(cp)
                            proc_hwnds.setdefault(cp, []).append(int(hwnd))
                            visible_windows.append((int(hwnd), cp, title.lower()))
                    else:
                        visible_procs.add(pname)
                        proc_hwnds.setdefault(pname, []).append(int(hwnd))
                        visible_windows.append((int(hwnd), pname, title.lower()))
                    return True

                visible_procs.add(pname)
                proc_hwnds.setdefault(pname, []).append(int(hwnd))
                visible_windows.append((int(hwnd), pname, title.lower()))
            except Exception:
                pass
            return True

        cb_ref = _WNDENUMPROC(_enum_cb)
        u32.EnumWindows(cb_ref, 0)

    return {
        "window_mode": (total_enum_windows > 0),
        "all_procs": all_procs,
        "visible_procs": visible_procs,
        "explorer_hwnds": explorer_hwnds,
        "proc_hwnds": proc_hwnds,
        "visible_windows": visible_windows,
    }


def _foreground_hwnd(hwnd: int) -> bool:
    if not hwnd or not _ensure_win32_apis() or _user32 is None:
        return False
    try:
        _user32.ShowWindow(hwnd, _SW_RESTORE)
        _user32.SetForegroundWindow(hwnd)
        return True
    except Exception:
        return False


def _foreground_proc_window(proc_name: str) -> bool:
    if not proc_name:
        return False
    scan = _scan_open_windows()
    for alias in _proc_aliases(proc_name):
        hwnds = scan["proc_hwnds"].get(alias)
        if hwnds:
            return _foreground_hwnd(hwnds[0])
    return False


def _slugify_id(name: str, existing: set) -> str:
    base = re.sub(r"[^a-z0-9]+", "_", name.lower()).strip("_")[:18] or "app"
    cand = base
    idx = 2
    while cand in existing:
        cand = f"{base}_{idx}"
        idx += 1
    return cand


class PcControlService:
    def __init__(self) -> None:
        self._lock = threading.Lock()
        DATA_DIR.mkdir(parents=True, exist_ok=True)
        self.apps: List[Dict[str, Any]] = self._load_apps()
        self.quick_order: List[str] = self._load_quick_order()

    @staticmethod
    def _normalize_quick_order(raw: Any) -> List[str]:
        default_ids = [q["cmd"] for q in QUICK_COMMANDS]
        ordered: List[str] = []
        seen = set()
        if isinstance(raw, list):
            for item in raw:
                cid = str(item or "").strip()
                if cid in QUICK_COMMAND_IDS and cid not in seen:
                    ordered.append(cid)
                    seen.add(cid)
        for cid in default_ids:
            if cid not in seen:
                ordered.append(cid)
                seen.add(cid)
        return ordered

    def _load_quick_order(self) -> List[str]:
        if QUICK_ORDER_FILE.exists():
            try:
                raw = json.loads(QUICK_ORDER_FILE.read_text(encoding="utf-8"))
                return self._normalize_quick_order(raw)
            except Exception:
                pass
        return [q["cmd"] for q in QUICK_COMMANDS]

    def _save_quick_order_unlocked(self, order: List[str]) -> None:
        DATA_DIR.mkdir(parents=True, exist_ok=True)
        QUICK_ORDER_FILE.write_text(json.dumps(order, indent=2, ensure_ascii=False), encoding="utf-8")

    def _load_apps(self) -> List[Dict[str, Any]]:
        if APPS_FILE.exists():
            try:
                raw = json.loads(APPS_FILE.read_text(encoding="utf-8"))
                if isinstance(raw, list) and raw:
                    clean: List[Dict[str, Any]] = []
                    for item in raw[:MAX_APPS]:
                        if not isinstance(item, dict):
                            continue
                        aid = str(item.get("id") or "").strip()
                        name = str(item.get("name") or "").strip()[:36]
                        kind = "url" if item.get("kind") == "url" else "app"
                        target = str(item.get("target") or "").strip()
                        proc = str(item.get("proc") or "").strip()
                        sub = str(item.get("sub") or ("Trang web" if kind == "url" else "Ứng dụng")).strip()[:28]
                        if aid and name and target:
                            clean.append({
                                "id": aid,
                                "name": name,
                                "sub": sub,
                                "kind": kind,
                                "proc": proc,
                                "target": target,
                            })
                    if clean:
                        dirty = False
                        for item in clean:
                            if (
                                item["kind"] == "app"
                                and not item["proc"]
                                and item["target"].lower().endswith(".lnk")
                                and Path(item["target"]).is_file()
                            ):
                                resolved_proc = _resolve_lnk_proc(item["target"])
                                if resolved_proc:
                                    item["proc"] = resolved_proc
                                    dirty = True
                        if dirty:
                            self._save_apps_unlocked(clean)
                        return clean
            except Exception:
                pass
        defaults = [dict(a) for a in DEFAULT_APPS]
        self._save_apps_unlocked(defaults)
        return defaults

    def _save_apps_unlocked(self, apps: List[Dict[str, Any]]) -> None:
        DATA_DIR.mkdir(parents=True, exist_ok=True)
        APPS_FILE.write_text(json.dumps(apps, indent=2, ensure_ascii=False), encoding="utf-8")

    @staticmethod
    def _running_proc_names() -> set:
        names = set()
        if psutil is None:
            return names
        for p in psutil.process_iter(["name"]):
            try:
                n = p.info.get("name")
                if n:
                    names.add(str(n).lower())
            except Exception:
                continue
        return names

    @classmethod
    def _is_proc_running(cls, proc_low: str, running_set: Optional[set] = None) -> bool:
        aliases = _proc_aliases(proc_low)
        if not aliases:
            return False
        if running_set is None:
            running_set = cls._running_proc_names()
        return any(a in running_set for a in aliases)

    @classmethod
    def _get_app_hwnds(cls, app: Dict[str, Any], scan: Dict[str, Any]) -> List[int]:
        if app.get("kind", "app") != "app":
            return []
        proc_low = str(app.get("proc") or "").strip().lower()
        target_low = str(app.get("target") or "").strip().lower()
        if proc_low == "explorer.exe":
            return list(scan.get("explorer_hwnds") or [])
        if proc_low == "__title__" or (not proc_low and target_low.endswith(".lnk")):
            needle = str(app.get("name") or "").strip().lower()
            if not needle:
                return []
            return [hwnd for hwnd, _pname, title_low in scan.get("visible_windows", []) if needle in title_low]
        hwnds: List[int] = []
        proc_hwnds = scan.get("proc_hwnds") or {}
        for alias in _proc_aliases(proc_low):
            for h in proc_hwnds.get(alias, []):
                if h not in hwnds:
                    hwnds.append(h)
        return hwnds

    @classmethod
    def _is_app_open(cls, app: Dict[str, Any], scan: Dict[str, Any]) -> bool:
        if app.get("kind", "app") != "app":
            return False
        proc_low = str(app.get("proc") or "").strip().lower()
        target_low = str(app.get("target") or "").strip().lower()
        if scan.get("window_mode"):
            if proc_low == "explorer.exe":
                return bool(scan.get("explorer_hwnds"))
            if proc_low == "__title__" or (not proc_low and target_low.endswith(".lnk")):
                needle = str(app.get("name") or "").strip().lower()
                if not needle:
                    return False
                return any(needle in title_low for _h, _p, title_low in scan.get("visible_windows", []))
            vis = scan.get("visible_procs") or set()
            return any(alias in vis for alias in _proc_aliases(proc_low))
        # Headless/non-interactive fallback (no EnumWindows desktop)
        if proc_low == "explorer.exe" or proc_low == "__title__":
            return False
        return cls._is_proc_running(proc_low, scan.get("all_procs") or set())

    def list_apps_with_status(self) -> List[Dict[str, Any]]:
        with self._lock:
            snapshot = [dict(a) for a in self.apps]
        scan = _scan_open_windows()
        out: List[Dict[str, Any]] = []
        for a in snapshot:
            kind = a.get("kind", "app")
            is_running = self._is_app_open(a, scan)
            available = True if kind == "url" else (_resolve_exe_path(str(a.get("target") or "")) is not None)
            out.append({
                "id": a["id"],
                "name": a["name"],
                "sub": a.get("sub", "Ứng dụng"),
                "kind": kind,
                "target": a["target"],
                "running": is_running,
                "available": available,
            })
        return out

    def list_apps_for_esp(self) -> List[Dict[str, Any]]:
        # Compact payload for ESP32-S3 (omit full local exe paths)
        return [
            {
                "id": a["id"],
                "name": a["name"],
                "sub": a["sub"],
                "kind": a["kind"],
                "running": a["running"],
            }
            for a in self.list_apps_with_status()
        ]

    def list_quick_commands(self) -> List[Dict[str, str]]:
        by_cmd = {q["cmd"]: q for q in QUICK_COMMANDS}
        with self._lock:
            order = list(self.quick_order)
        return [dict(by_cmd[c]) for c in order if c in by_cmd]

    def save_quick_order(self, order: Any) -> Tuple[bool, str, List[Dict[str, str]]]:
        if not isinstance(order, list) or not order:
            return False, "Thứ tự phím tắt không hợp lệ", self.list_quick_commands()
        normalized = self._normalize_quick_order(order)
        with self._lock:
            self.quick_order = normalized
            self._save_quick_order_unlocked(normalized)
        return True, "Đã lưu thứ tự phím nhanh", self.list_quick_commands()

    def _find_app(self, app_id: str) -> Optional[Dict[str, Any]]:
        with self._lock:
            for a in self.apps:
                if a["id"] == app_id:
                    return dict(a)
        return None

    def exec_app(self, app_id: str, action: str = "open") -> Tuple[bool, str, bool]:
        app = self._find_app(str(app_id or "").strip())
        if not app:
            return False, "Không tìm thấy ứng dụng", False

        act = "close" if action == "close" else "open"
        kind = app.get("kind", "app")
        name = app["name"]
        target = str(app.get("target") or "")
        proc_name = str(app.get("proc") or "")

        if kind == "url":
            if act == "close":
                return False, "Không hỗ trợ đóng tab web", False
            if not _is_valid_public_url(target):
                return False, "URL không hợp lệ", False
            try:
                if sys.platform == "win32":
                    os.startfile(target)  # type: ignore[attr-defined]
                else:
                    return False, "Chỉ hỗ trợ trên Windows", False
                return True, f"Đã mở {name}", False
            except Exception as exc:
                print(f"[PC] URL open error for {app_id}: {exc}")
                return False, f"Lỗi mở {name}", False

        # Local Windows app
        proc_low = proc_name.lower()
        aliases = _proc_aliases(proc_low)
        if act == "close":
            scan = _scan_open_windows()
            hwnds = self._get_app_hwnds(app, scan)

            # Special safe close for File Explorer: close folder windows ONLY (never kill shell!)
            if proc_low == "explorer.exe":
                if not hwnds:
                    return True, f"{name} đã đóng", False
                if _ensure_win32_apis() and _user32 is not None:
                    for h in hwnds:
                        try:
                            _user32.PostMessageW(h, _WM_CLOSE, 0, 0)
                        except Exception:
                            pass
                deadline = time.monotonic() + 0.8
                while time.monotonic() < deadline:
                    if not self._is_app_open(app, _scan_open_windows()):
                        return True, f"Đã đóng {name}", False
                    time.sleep(0.1)
                return (not self._is_app_open(app, _scan_open_windows())), f"Đã đóng {name}", self._is_app_open(app, _scan_open_windows())

            if proc_low in PROTECTED_PROCS:
                return False, f"Không được phép đóng {name}", False

            # Step 1: graceful WM_CLOSE on visible uncloaked windows (works for UWP, PWAs, normal apps)
            if hwnds and _ensure_win32_apis() and _user32 is not None:
                for h in hwnds:
                    try:
                        _user32.PostMessageW(h, _WM_CLOSE, 0, 0)
                    except Exception:
                        pass
                deadline_wm = time.monotonic() + 0.7
                while time.monotonic() < deadline_wm:
                    if not self._is_app_open(app, _scan_open_windows()):
                        return True, f"Đã đóng {name}", False
                    time.sleep(0.1)

            # Step 2: if still open and we have a real non-protected exe process name, terminate/kill
            if proc_low and proc_low != "__title__" and psutil is not None:
                matched: List[Any] = []
                for p in psutil.process_iter(["name"]):
                    try:
                        if (p.info.get("name") or "").lower() in aliases:
                            p.terminate()
                            matched.append(p)
                    except Exception:
                        continue
                if matched:
                    deadline = time.monotonic() + 0.5
                    while time.monotonic() < deadline:
                        if not self._is_app_open(app, _scan_open_windows()):
                            return True, f"Đã đóng {name}", False
                        time.sleep(0.1)
                    for p in psutil.process_iter(["name"]):
                        try:
                            if (p.info.get("name") or "").lower() in aliases:
                                p.kill()
                        except Exception:
                            continue
                    deadline_kill = time.monotonic() + 0.4
                    while time.monotonic() < deadline_kill:
                        if not self._is_app_open(app, _scan_open_windows()):
                            return True, f"Đã đóng {name}", False
                        time.sleep(0.1)

            still_open = self._is_app_open(app, _scan_open_windows())
            if not still_open:
                return True, f"Đã đóng {name}", False
            return False, f"Không thể đóng {name}", True

        # Action == "open"
        if proc_low not in MULTI_WINDOW_PROCS:
            scan_now = _scan_open_windows()
            hwnds_now = self._get_app_hwnds(app, scan_now)
            if hwnds_now and _foreground_hwnd(hwnds_now[0]):
                return True, f"Đang mở {name}", True

        exe_path = _resolve_exe_path(target)
        if not exe_path:
            return False, f"Chưa cài {name}", False

        if Path(exe_path).name.lower() in BLOCKED_EXECUTABLES:
            return False, "Ứng dụng này bị chặn bảo mật", False

        try:
            ext = Path(exe_path).suffix.lower()
            app_cwd = str(Path(exe_path).parent)
            if ext == ".lnk":
                os.startfile(exe_path)  # type: ignore[attr-defined]
            elif Path(exe_path).name.lower() == "update.exe" and proc_low == "discord.exe":
                subprocess.Popen([exe_path, "--processStart", "Discord.exe"], shell=False, cwd=app_cwd)
            else:
                subprocess.Popen([exe_path], shell=False, cwd=app_cwd)

            detected = False
            deadline_open = time.monotonic() + 1.8
            while time.monotonic() < deadline_open:
                if self._is_app_open(app, _scan_open_windows()):
                    detected = True
                    break
                time.sleep(0.15)
            is_open = detected if detected else self._is_app_open(app, _scan_open_windows())
            return True, f"Đã mở {name}", is_open
        except Exception as exc:
            print(f"[PC] App launch error for {app_id}: {exc}")
            return False, f"Không thể mở {name}", False

    def add_custom_app(self, name: str, target: str, kind: str) -> Tuple[bool, str, List[Dict[str, Any]]]:
        clean_name = str(name or "").strip()[:36]
        clean_target = str(target or "").strip().strip('"').strip("'").strip()
        clean_kind = "url" if kind == "url" else "app"

        if clean_target.lower().startswith(("http://", "https://")):
            clean_kind = "url"

        if not clean_name:
            return False, "Vui lòng nhập tên hiển thị", self.list_apps_with_status()
        if not clean_target:
            return False, "Vui lòng nhập đường dẫn hoặc URL", self.list_apps_with_status()

        with self._lock:
            if len(self.apps) >= MAX_APPS:
                return False, f"Tối đa {MAX_APPS} mục", self.list_apps_with_status()

        if clean_kind == "url":
            if "://" not in clean_target and not clean_target.startswith(("/", "\\")) and "." in clean_target:
                clean_target = "https://" + clean_target
            if not _is_valid_public_url(clean_target):
                return False, "URL không hợp lệ (hỗ trợ http:// hoặc https://)", self.list_apps_with_status()
            proc = ""
            sub = "Trang web"
        else:
            p = Path(clean_target)
            if not p.suffix and "\\" not in clean_target and "/" not in clean_target:
                resolved_short = _resolve_exe_path(clean_target + ".exe")
                if resolved_short:
                    clean_target = resolved_short
                    p = Path(resolved_short)
            if p.suffix.lower() not in (".exe", ".lnk"):
                return False, "Chỉ cho phép tệp .exe hoặc lối tắt .lnk", self.list_apps_with_status()
            if p.name.lower() in BLOCKED_EXECUTABLES:
                return False, f"Chặn bảo mật: không được thêm {p.name}", self.list_apps_with_status()
            if not p.is_file():
                resolved = _resolve_exe_path(clean_target)
                if not resolved:
                    return False, "Không tìm thấy tệp ứng dụng trên PC", self.list_apps_with_status()
                clean_target = resolved
                p = Path(resolved)
                if p.name.lower() in BLOCKED_EXECUTABLES:
                    return False, f"Chặn bảo mật: không được thêm {p.name}", self.list_apps_with_status()
            proc = p.name if p.suffix.lower() == ".exe" else _resolve_lnk_proc(clean_target)
            sub = "Ứng dụng PC"

        with self._lock:
            existing_ids = {a["id"] for a in self.apps}
            new_id = _slugify_id(clean_name, existing_ids)
            self.apps.append({
                "id": new_id,
                "name": clean_name,
                "sub": sub,
                "kind": clean_kind,
                "proc": proc,
                "target": clean_target,
            })
            self._save_apps_unlocked(self.apps)

        return True, f"Đã thêm {clean_name}", self.list_apps_with_status()

    def delete_app(self, app_id: str) -> Tuple[bool, str, List[Dict[str, Any]]]:
        aid = str(app_id or "").strip()
        with self._lock:
            before = len(self.apps)
            self.apps = [a for a in self.apps if a["id"] != aid]
            if len(self.apps) == before:
                return False, "Không tìm thấy mục cần xóa", self.list_apps_with_status()
            self._save_apps_unlocked(self.apps)
        return True, "Đã xóa mục", self.list_apps_with_status()

    def execute_quick_cmd(self, cmd: str) -> Tuple[bool, str]:
        c = str(cmd or "").strip()
        if c not in QUICK_COMMAND_IDS:
            return False, "Lệnh nhanh không hợp lệ"
        if sys.platform != "win32":
            return False, "Chỉ hỗ trợ trên Windows"

        try:
            if c == "media_play":
                _send_vk(_VK_MEDIA_PLAY_PAUSE, 1)
                return True, "Đã gửi Phát / Dừng"
            if c == "media_next":
                _send_vk(_VK_MEDIA_NEXT_TRACK, 1)
                return True, "Đã chuyển bài tiếp theo"
            if c == "media_prev":
                _send_vk(_VK_MEDIA_PREV_TRACK, 1)
                return True, "Đã quay lại bài trước"
            if c == "vol_up":
                _send_vk(_VK_VOLUME_UP, 3)
                return True, "Đã tăng âm lượng PC"
            if c == "vol_down":
                _send_vk(_VK_VOLUME_DOWN, 3)
                return True, "Đã giảm âm lượng PC"
            if c == "vol_mute":
                _send_vk(_VK_VOLUME_MUTE, 1)
                return True, "Đã bật / tắt loa PC"
            if c == "lock":
                ctypes.windll.user32.LockWorkStation()
                return True, "Đã khóa màn hình PC"
            if c == "screen_off":
                ctypes.windll.user32.PostMessageW(_HWND_BROADCAST, _WM_SYSCOMMAND, _SC_MONITORPOWER, 2)
                return True, "Đã tắt màn hình PC"
            if c == "show_desktop":
                user32 = ctypes.windll.user32
                user32.keybd_event(_VK_LWIN, 0, 0, 0)
                user32.keybd_event(_VK_D, 0, 0, 0)
                time.sleep(0.02)
                user32.keybd_event(_VK_D, 0, _KEYEVENTF_KEYUP, 0)
                user32.keybd_event(_VK_LWIN, 0, _KEYEVENTF_KEYUP, 0)
                return True, "Đã về màn hình chính"
            if c == "screenshot":
                if ImageGrab is None:
                    return False, "Thiếu Pillow để chụp màn hình"
                shot_dir = Path(r"D:\Document\Screenshots")
                try:
                    shot_dir.mkdir(parents=True, exist_ok=True)
                except OSError:
                    od_desk = Path.home() / "OneDrive" / "Desktop"
                    shot_dir = od_desk if od_desk.is_dir() else Path.home()
                fname = f"ESP32_Shot_{datetime.now().strftime('%Y%m%d_%H%M%S')}.png"
                out_path = shot_dir / fname
                img = ImageGrab.grab()
                img.save(out_path, format="PNG")
                return True, f"Đã lưu {fname}"
            if c == "sleep":
                ctypes.windll.powrprof.SetSuspendState(0, 1, 0)
                return True, "Đang đưa PC vào Ngủ"
        except Exception as exc:
            print(f"[PC] Quick command '{c}' error: {exc}")
            return False, f"Lỗi thực thi {c}"
        return False, "Lệnh không được hỗ trợ"
