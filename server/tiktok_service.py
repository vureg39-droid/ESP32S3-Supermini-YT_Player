import asyncio
from collections import deque
import contextlib
import json
import os
import re
import shutil
import subprocess
import tempfile
import threading
import time
import urllib.request
from pathlib import Path
from typing import Any, Dict, List, Optional, Set, Tuple

import requests

from youtube_service import build_audio_filter, build_video_filter

DATA_DIR = Path(__file__).parent / "data"
TIKTOK_FILE = DATA_DIR / "tiktok_feed.json"
TIKTOK_ACCOUNT_PROFILE = DATA_DIR / "tiktok_account_profile"
TIKTOK_COOKIES_FILE = DATA_DIR / "tiktok_cookies.txt"
TIKTOK_CACHE_DIR = Path(tempfile.gettempdir()) / "espyt_tk_cache"

ACCOUNT_CDP_PORT = 9223
LOGIN_QR_URL = "https://www.tiktok.com/login/qrcode"
FORYOU_URL = "https://www.tiktok.com/foryou"
FOLLOWING_URL = "https://www.tiktok.com/following"

TIKWM_FEED_URL = "https://www.tikwm.com/api/feed/list"
TIKWM_RESOLVE_URL = "https://www.tikwm.com/api/"
TIKWM_USER_URL = "https://www.tikwm.com/api/user/posts"

VALID_REGIONS = ("VN", "US", "JP", "KR", "GB", "SG", "TH")
VALID_FEED_MODES = ("foryou", "following", "server")

_BROWSER_CANDIDATES: Dict[str, List[str]] = {
    "edge": [
        r"C:\Program Files (x86)\Microsoft\Edge\Application\msedge.exe",
        r"C:\Program Files\Microsoft\Edge\Application\msedge.exe",
    ],
    "chrome": [
        r"C:\Program Files\Google\Chrome\Application\chrome.exe",
        r"C:\Program Files (x86)\Google\Chrome\Application\chrome.exe",
    ],
}

_REQ_HEADERS = {
    "User-Agent": (
        "Mozilla/5.0 (Windows NT 10.0; Win64; x64) "
        "AppleWebKit/537.36 (KHTML, like Gecko) Chrome/126.0.0.0 Safari/537.36"
    ),
    "Accept": "application/json, text/plain, */*",
    "Referer": "https://www.tikwm.com/",
}


def _clean_text(s: str, limit: int = 120) -> str:
    # Strip 4-byte emojis so embedded TFT font renders cleanly without boxes
    bmp = "".join(ch for ch in str(s or "") if ord(ch) <= 0xFFFF)
    txt = re.sub(r"\s+", " ", bmp).strip()
    return txt[:limit]


def _is_direct_tiktok_video(url: str) -> bool:
    low = url.lower()
    return (
        "/video/" in low
        or "/photo/" in low
        or "vt.tiktok.com/" in low
        or "vm.tiktok.com/" in low
    )


def normalize_tiktok_source(raw: str) -> Optional[str]:
    s = str(raw or "").strip()
    if not s or len(s) > 300 or s.startswith("-"):
        return None
    if s.startswith("@"):
        handle = re.sub(r"[^a-zA-Z0-9._]", "", s[1:])
        return f"https://www.tiktok.com/@{handle}" if handle else None
    if s.startswith("#"):
        tag = re.sub(r"[^\w]", "", s[1:], flags=re.UNICODE)
        return f"https://www.tiktok.com/tag/{tag}" if tag else None
    low = s.lower()
    if low.startswith(("http://", "https://")) and "tiktok.com" in low:
        return s
    clean = re.sub(r"\s+", "", s)
    if re.fullmatch(r"[a-zA-Z0-9._]{2,32}", clean):
        return f"https://www.tiktok.com/@{clean}"
    return None


def find_browser_exe(preferred: str = "edge") -> Optional[str]:
    order = ["edge", "chrome"]
    pref = str(preferred or "").lower()
    if pref in order:
        order.remove(pref)
        order.insert(0, pref)

    for br in order:
        for p in _BROWSER_CANDIDATES.get(br, []):
            if Path(p).is_file():
                return p
        which_name = "msedge" if br == "edge" else br
        found = shutil.which(which_name)
        if found:
            return found
    return None


def format_netscape_cookies(cookies: List[Dict[str, Any]]) -> str:
    lines = [
        "# Netscape HTTP Cookie File",
        "# Exported from TikTok account session",
    ]
    for ck in cookies:
        domain = str(ck.get("domain") or "").strip()
        name = str(ck.get("name") or "").strip()
        value = str(ck.get("value") or "")
        path = str(ck.get("path") or "/")
        if not domain or not name or "\t" in value or "\n" in value or "\r" in value:
            continue
        include_sub = "TRUE" if domain.startswith(".") else "FALSE"
        secure = "TRUE" if ck.get("secure") else "FALSE"
        exp = ck.get("expires")
        try:
            exp_int = max(0, int(float(exp))) if exp and float(exp) > 0 else 0
        except Exception:
            exp_int = 0
        lines.append(f"{domain}\t{include_sub}\t{path}\t{secure}\t{exp_int}\t{name}\t{value}")
    return "\n".join(lines) + "\n"


_CDP_EXTRACT_JS = r"""
(() => {
  const out = [];
  const seen = new Set();
  const pushItem = (id, author, title, url) => {
    const vid = String(id || '').replace(/\D/g, '');
    if (!vid || vid.length < 15) return;
    let au = String(author || '').replace(/^@+/, '').trim();
    let fullUrl = String(url || '').split('?')[0].trim();
    if (!fullUrl || !fullUrl.includes('/video/')) {
      fullUrl = au ? `https://www.tiktok.com/@${au}/video/${vid}` : `https://www.tiktok.com/@tiktok/video/${vid}`;
    } else if (fullUrl.startsWith('/')) {
      fullUrl = 'https://www.tiktok.com' + fullUrl;
    }
    if (!au) {
      const mAu = fullUrl.match(/tiktok\.com\/@([^/?#]+)/i);
      if (mAu) au = mAu[1];
    }
    if (seen.has(vid)) return;
    seen.add(vid);
    const cleanTitle = String(title || '').replace(/\s+/g, ' ').trim().slice(0, 96);
    out.push({
      raw_id: vid,
      id: 'tk_' + vid,
      title: cleanTitle || 'TikTok For You',
      channel: au ? ('@' + au) : '@tiktok',
      url: fullUrl,
    });
  };

  for (const a of document.querySelectorAll('a[href*="/video/"]')) {
    const href = a.getAttribute('href') || a.href || '';
    const m = href.match(/\/@?([^/?#]*)\/?video\/(\d{15,22})/);
    if (!m) continue;
    const vid = m[2];
    let author = m[1] || '';
    const card = a.closest('article, [data-e2e="recommend-list-item-container"], [data-e2e="feed-item"], div[class*="ItemContainer"]') || a.parentElement;
    let title = '';
    if (card) {
      const descEl = card.querySelector('[data-e2e="video-desc"], h1');
      if (descEl) title = descEl.innerText || descEl.textContent || '';
      if (!author) {
        const auEl = card.querySelector('[data-e2e="video-author-uniqueid"], a[href^="/@"]');
        if (auEl) {
          const auHref = auEl.getAttribute('href') || '';
          const m2 = auHref.match(/\/@([^/?#]+)/);
          author = m2 ? m2[1] : (auEl.innerText || auEl.textContent || '');
        }
      }
      if (!title) {
        const img = card.querySelector('img[alt]');
        if (img) title = img.getAttribute('alt') || '';
      }
    }
    pushItem(vid, author, title, href);
  }

  for (const card of document.querySelectorAll('article, [data-e2e="recommend-list-item-container"], [data-e2e="feed-item"], [id^="xgwrapper-"]')) {
    let vid = '';
    const wrap = card.matches('[id^="xgwrapper-"]') ? card : card.querySelector('[id^="xgwrapper-"]');
    if (wrap && wrap.id) {
      const m = wrap.id.match(/(\d{15,22})$/);
      if (m) vid = m[1];
    }
    if (!vid) {
      const html = card.outerHTML ? card.outerHTML.slice(0, 2500) : '';
      const m = html.match(/\/video\/(\d{15,22})/);
      if (m) vid = m[1];
    }
    if (!vid) continue;
    const root = card.closest('article, [data-e2e="recommend-list-item-container"], [data-e2e="feed-item"]') || card;
    const auEl = root.querySelector('[data-e2e="video-author-uniqueid"], a[href^="/@"]');
    let author = '';
    if (auEl) {
      const auHref = auEl.getAttribute('href') || '';
      const mAu = auHref.match(/\/@([^/?#]+)/);
      author = mAu ? mAu[1] : (auEl.innerText || auEl.textContent || '');
    }
    const descEl = root.querySelector('[data-e2e="video-desc"], h1');
    let title = descEl ? (descEl.innerText || descEl.textContent || '') : '';
    if (!title) {
      const img = root.querySelector('img[alt]');
      if (img) title = img.getAttribute('alt') || '';
    }
    pushItem(vid, author, title, '');
  }

  let accountHandle = '';
  try {
    const profLink = document.querySelector('[data-e2e="nav-profile"]');
    if (profLink) {
      const ph = profLink.getAttribute('href') || '';
      const mp = ph.match(/\/@([^/?#]+)/);
      if (mp) accountHandle = '@' + mp[1];
    }
    const raw = window.__UNIVERSAL_DATA_FOR_REHYDRATION__;
    if (raw && typeof raw === 'object') {
      const walk = (node, depth) => {
        if (!node || depth > 6) return;
        if (Array.isArray(node)) {
          for (const el of node) walk(el, depth + 1);
          return;
        }
        if (typeof node === 'object') {
          if (!accountHandle && node.user && typeof node.user.uniqueId === 'string' && node.user.uniqueId) {
            accountHandle = '@' + node.user.uniqueId;
          }
          if (node.id && node.video && node.author && typeof node.id === 'string' && /^\d{15,22}$/.test(node.id)) {
            const au = node.author.uniqueId || '';
            pushItem(node.id, au, node.desc || '', '');
          }
          for (const k of Object.keys(node)) {
            if (k === 'webapp.video-detail' || k === 'webapp.app-context' || k === 'defaultScope' || k === 'itemList' || k === 'items' || k === 'recommendList') {
              walk(node[k], depth + 1);
            }
          }
        }
      };
      walk(raw, 0);
    }
  } catch (_) {}

  const gated = !!document.querySelector('[id*="captcha"], .captcha-verify-container, #captcha-verify-image');
  return {
    items: out.slice(0, 40),
    url: location.href,
    account: accountHandle,
    gated,
    ready: document.readyState || '',
  };
})()
"""


def _tikwm_to_item(raw: Dict[str, Any], source: str = "feed") -> Optional[Dict[str, Any]]:
    if not isinstance(raw, dict):
        return None
    vid = str(raw.get("video_id") or raw.get("id") or "").strip()
    play_url = str(raw.get("play") or raw.get("wmplay") or "").strip()
    dur = int(raw.get("duration") or 0)
    if not vid or not play_url or dur <= 0:
        return None
    author_obj = raw.get("author") if isinstance(raw.get("author"), dict) else {}
    uid = str(author_obj.get("unique_id") or raw.get("unique_id") or "tiktok").strip()
    channel = f"@{uid}" if uid and not uid.startswith("@") else (uid or "@tiktok")
    title = _clean_text(raw.get("title") or "TikTok For You", 96) or "TikTok For You"
    page_url = f"https://www.tiktok.com/@{uid}/video/{vid}" if uid else f"https://www.tiktok.com/@tiktok/video/{vid}"
    return {
        "id": f"tk_{vid}" if not vid.startswith("tk_") else vid,
        "raw_id": vid,
        "title": title,
        "channel": _clean_text(channel, 40) or "@tiktok",
        "duration": dur,
        "duration_str": f"{dur}s",
        "url": page_url,
        "play_url": play_url,
        "source": source,
        "is_tiktok": True,
    }


class TikTokService:
    def __init__(self) -> None:
        DATA_DIR.mkdir(parents=True, exist_ok=True)
        TIKTOK_CACHE_DIR.mkdir(parents=True, exist_ok=True)
        for stale in list(TIKTOK_CACHE_DIR.glob("*.tmp*")) + list(TIKTOK_CACHE_DIR.glob("*.part")):
            try:
                stale.unlink(missing_ok=True)
            except Exception:
                pass
        self.region: str = "VN"
        self.feed_mode: str = "server"  # "foryou" | "following" | "server"
        self.logged_in: bool = False
        self.account_name: str = ""
        self.login_pending: bool = False
        self.needs_relogin: bool = False

        self.sources: List[str] = []
        self.items: List[Dict[str, Any]] = []
        self.index: int = 0
        self.clip_seq: int = 1
        self.status: str = "Đang chuẩn bị luồng TikTok..."
        self.updated_at: int = 0

        self._browser_proc: Optional[subprocess.Popen] = None
        self._need_page_reload: bool = False
        self._gated_streak: int = 0
        self._seen_ids: deque = deque(maxlen=1000)
        self._seen_set: Set[str] = set()
        self._cache: Dict[str, Dict[str, Any]] = {}
        self._prefetch_inflight: Set[str] = set()
        self._prefetch_events: Dict[str, asyncio.Event] = {}
        self._prefetch_tasks: Set[asyncio.Task[Any]] = set()
        self._prefetch_sem: Optional[asyncio.Semaphore] = None
        self._transcode_sem: Optional[asyncio.Semaphore] = None
        self._fetch_lock: Optional[asyncio.Lock] = None
        self._pref_fps: int = 16
        self._pref_qual: int = 12
        self._pref_norm: bool = True
        self._pref_portrait: bool = True
        self._api_lock = threading.Lock()
        self._last_api_ts: float = 0.0
        self._http = requests.Session()
        self._http.headers.update(_REQ_HEADERS)
        self._load()

    def _get_fetch_lock(self) -> asyncio.Lock:
        if self._fetch_lock is None:
            self._fetch_lock = asyncio.Lock()
        return self._fetch_lock

    def _get_prefetch_sem(self) -> asyncio.Semaphore:
        if self._prefetch_sem is None:
            self._prefetch_sem = asyncio.Semaphore(3)
        return self._prefetch_sem

    def _get_transcode_sem(self) -> asyncio.Semaphore:
        if self._transcode_sem is None:
            self._transcode_sem = asyncio.Semaphore(2)
        return self._transcode_sem

    def set_stream_profile(self, fps: int, qual: int, norm: bool, portrait: bool) -> None:
        self._pref_fps = int(fps)
        self._pref_qual = int(qual)
        self._pref_norm = bool(norm)
        self._pref_portrait = bool(portrait)

    @staticmethod
    def _make_prefetch_key(url: str, fps: int, qual: int, norm: bool, portrait: bool) -> str:
        return f"{str(url or '').strip()}|{1 if portrait else 0}|{int(fps)}|{int(qual)}|{1 if norm else 0}"

    def is_prefetching(
        self,
        url: str,
        fps: Optional[int] = None,
        qual: Optional[int] = None,
        norm: Optional[bool] = None,
        portrait: Optional[bool] = None,
    ) -> bool:
        k = self._make_prefetch_key(
            url,
            self._pref_fps if fps is None else int(fps),
            self._pref_qual if qual is None else int(qual),
            self._pref_norm if norm is None else bool(norm),
            self._pref_portrait if portrait is None else bool(portrait),
        )
        return k in self._prefetch_inflight

    async def wait_for_prefetch(
        self,
        url: str,
        timeout: float = 0.35,
        fps: Optional[int] = None,
        qual: Optional[int] = None,
        norm: Optional[bool] = None,
        portrait: Optional[bool] = None,
    ) -> None:
        k = self._make_prefetch_key(
            url,
            self._pref_fps if fps is None else int(fps),
            self._pref_qual if qual is None else int(qual),
            self._pref_norm if norm is None else bool(norm),
            self._pref_portrait if portrait is None else bool(portrait),
        )
        ev = self._prefetch_events.get(k)
        if ev and not ev.is_set():
            with contextlib.suppress(asyncio.TimeoutError, Exception):
                await asyncio.wait_for(ev.wait(), timeout=timeout)

    @staticmethod
    def _norm_vid(vid: str) -> str:
        raw = str(vid or "").strip()
        if raw.startswith("tk_"):
            raw = raw[3:]
        digits = re.sub(r"\D", "", raw)
        return digits if len(digits) >= 8 else raw

    def _is_seen(self, vid: str) -> bool:
        nv = self._norm_vid(vid)
        return bool(nv and nv in self._seen_set)

    def _remember_id(self, vid: str) -> bool:
        nv = self._norm_vid(vid)
        if not nv or nv in self._seen_set:
            return False
        if len(self._seen_ids) == self._seen_ids.maxlen:
            evicted = self._seen_ids.popleft()
            self._seen_set.discard(evicted)
        self._seen_ids.append(nv)
        self._seen_set.add(nv)
        return True

    def _load(self) -> None:
        if not TIKTOK_FILE.exists():
            return
        try:
            raw = json.loads(TIKTOK_FILE.read_text(encoding="utf-8"))
            if isinstance(raw, dict):
                reg = str(raw.get("region") or "VN").upper()
                self.region = reg if reg in VALID_REGIONS else "VN"
                self.logged_in = bool(raw.get("logged_in", False))
                self.account_name = str(raw.get("account_name") or "")
                mode = str(raw.get("feed_mode") or ("foryou" if self.logged_in else "server")).lower()
                self.feed_mode = mode if mode in VALID_FEED_MODES else "server"
                if not self.logged_in and self.feed_mode in ("foryou", "following"):
                    self.feed_mode = "server"
                self.sources = [str(x) for x in (raw.get("sources") or []) if isinstance(x, str)]
                for x in (raw.get("seen_ids") or []):
                    if isinstance(x, (str, int)):
                        self._remember_id(str(x))
        except Exception:
            pass

    def _save(self) -> None:
        payload = {
            "region": self.region,
            "logged_in": self.logged_in,
            "account_name": self.account_name,
            "feed_mode": self.feed_mode,
            "sources": self.sources[:20],
            "seen_ids": list(self._seen_ids)[-1000:],
            "updated_at": self.updated_at,
        }
        try:
            TIKTOK_FILE.write_text(json.dumps(payload, indent=2, ensure_ascii=False), encoding="utf-8")
        except Exception:
            pass

    def set_region(self, region: str) -> str:
        reg = str(region or "VN").upper().strip()
        if reg not in VALID_REGIONS:
            reg = "VN"
        if reg != self.region:
            self.region = reg
            if self.items:
                self.items = self.items[: self.index + 1]
            self.status = f"Đã chuyển vùng {reg} — đang nạp clip mới..."
            self._save()
        return self.region

    def set_feed_mode(self, mode: str) -> str:
        m = str(mode or "server").lower().strip()
        if m not in VALID_FEED_MODES:
            m = "server"
        if m in ("foryou", "following") and not self.logged_in:
            m = "server"
        if m != self.feed_mode:
            self.feed_mode = m
            self.items.clear()
            self.index = 0
            self.clip_seq = 1
            label = {"foryou": "For You cá nhân", "following": "Đang follow", "server": "Luồng Server"}[m]
            self.status = f"Đã chuyển sang {label} — đang nạp clip..."
            self._save()
        return self.feed_mode

    def remaining_ahead(self) -> int:
        if not self.items:
            return 0
        return max(0, len(self.items) - 1 - self.index)

    @staticmethod
    def cookies_file_path() -> Optional[str]:
        try:
            if TIKTOK_COOKIES_FILE.is_file() and TIKTOK_COOKIES_FILE.stat().st_size > 32:
                return str(TIKTOK_COOKIES_FILE)
        except Exception:
            pass
        return None

    # -------------------------------------------------------------------------
    # Persistent 1-Time QR Account Login + Muted Background Worker
    # -------------------------------------------------------------------------
    @staticmethod
    def _cdp_targets() -> List[Dict[str, Any]]:
        try:
            with urllib.request.urlopen(f"http://127.0.0.1:{ACCOUNT_CDP_PORT}/json/list", timeout=1.0) as resp:
                data = json.loads(resp.read().decode("utf-8", errors="replace"))
                return data if isinstance(data, list) else []
        except Exception:
            return []

    def close_gracefully_sync(self) -> None:
        # Flush SQLite cookies/WAL cleanly via CDP Browser.close before terminating process
        targets = self._cdp_targets()
        if targets:
            try:
                import websocket  # optional sync check
                _ = websocket
            except Exception:
                pass
            ver_ws = ""
            try:
                with urllib.request.urlopen(f"http://127.0.0.1:{ACCOUNT_CDP_PORT}/json/version", timeout=0.8) as resp:
                    ver = json.loads(resp.read().decode("utf-8", errors="replace"))
                    ver_ws = str(ver.get("webSocketDebuggerUrl") or "")
            except Exception:
                ver_ws = ""
            if ver_ws:
                try:
                    import websockets

                    async def _close_cdp() -> None:
                        async with websockets.connect(ver_ws, open_timeout=1.5) as ws:
                            await ws.send(json.dumps({"id": 99, "method": "Browser.close"}))
                            await asyncio.sleep(0.25)

                    asyncio.run(_close_cdp())
                except Exception:
                    pass

        proc = self._browser_proc
        self._browser_proc = None
        if proc is not None:
            try:
                if proc.poll() is None:
                    proc.wait(timeout=2.5)
            except Exception:
                try:
                    proc.terminate()
                    proc.wait(timeout=1.5)
                except Exception:
                    try:
                        proc.kill()
                    except Exception:
                        pass

    async def reset_session(self, clear_disk: bool = True) -> None:
        # Cancel in-flight prefetches so stale files/entries cannot repopulate after exit,
        # while preserving persisted _seen_ids/_seen_set so watched videos never repeat on restart.
        for task in list(self._prefetch_tasks):
            if not task.done():
                task.cancel()
        self._prefetch_tasks.clear()
        self._prefetch_inflight.clear()
        self._cache.clear()
        self.items.clear()
        self.index = 0
        self.clip_seq = 1
        self._need_page_reload = True
        self.status = "Đã làm mới — sẵn sàng nạp đề xuất mới"
        self._save()

        if clear_disk:
            def _wipe_dir() -> None:
                try:
                    for f in TIKTOK_CACHE_DIR.iterdir():
                        if f.is_file():
                            f.unlink(missing_ok=True)
                except Exception:
                    pass
            await asyncio.to_thread(_wipe_dir)

    async def reset_session_sync_safe(self) -> None:
        await self.reset_session(clear_disk=True)

    async def _cdp_call(
        self,
        ws: Any,
        req_id: int,
        method: str,
        params: Optional[Dict[str, Any]] = None,
        net_req_ids: Optional[List[str]] = None,
    ) -> Dict[str, Any]:
        payload: Dict[str, Any] = {"id": req_id, "method": method}
        if params:
            payload["params"] = params
        await ws.send(json.dumps(payload))
        while True:
            raw = await asyncio.wait_for(ws.recv(), timeout=8.0)
            msg = json.loads(raw)
            if net_req_ids is not None and msg.get("method") == "Network.responseReceived":
                p = msg.get("params") or {}
                r_url = str((p.get("response") or {}).get("url") or "").lower()
                rid = str(p.get("requestId") or "")
                if rid and ("/api/recommend/item_list" in r_url or "/api/following/item_list" in r_url or "/api/post/item_list" in r_url):
                    if rid not in net_req_ids:
                        net_req_ids.append(rid)
            if msg.get("id") == req_id:
                return msg

    async def start_login_qr(self) -> Tuple[bool, str]:
        await asyncio.to_thread(self.close_gracefully_sync)
        await asyncio.sleep(0.3)

        exe = find_browser_exe("edge")
        if not exe:
            return False, "Không tìm thấy Microsoft Edge hoặc Chrome trên PC"

        TIKTOK_ACCOUNT_PROFILE.mkdir(parents=True, exist_ok=True)
        cmd = [
            exe,
            f"--remote-debugging-port={ACCOUNT_CDP_PORT}",
            f"--user-data-dir={TIKTOK_ACCOUNT_PROFILE}",
            "--window-size=1280,900",
            "--lang=vi-VN",
            "--no-first-run",
            "--no-default-browser-check",
            f"--app={LOGIN_QR_URL}",
        ]
        try:
            self._browser_proc = subprocess.Popen(
                cmd,
                stdin=subprocess.DEVNULL,
                stdout=subprocess.DEVNULL,
                stderr=subprocess.DEVNULL,
            )
        except Exception as exc:
            return False, f"Không mở được cửa sổ đăng nhập: {_clean_text(str(exc), 70)}"

        self.login_pending = True
        self.needs_relogin = False
        self._gated_streak = 0
        self.status = "Hãy quét mã QR trên cửa sổ TikTok vừa mở..."
        return True, self.status

    async def poll_login_status(self) -> Tuple[bool, str]:
        if not self.login_pending:
            return self.logged_in, self.status

        targets = await asyncio.to_thread(self._cdp_targets)
        if not targets:
            if self._browser_proc is not None and self._browser_proc.poll() is not None:
                self.login_pending = False
                self.status = "Đã đóng cửa sổ đăng nhập"
                return False, self.status
            return False, self.status

        pages = [t for t in targets if t.get("type") == "page" and t.get("webSocketDebuggerUrl")]
        tk_page = next((t for t in pages if "tiktok.com" in str(t.get("url") or "").lower()), pages[0] if pages else None)
        if not tk_page:
            return False, self.status

        try:
            import websockets
        except ImportError:
            self.login_pending = False
            return False, "Thiếu thư viện Python websockets"

        ws_url = str(tk_page["webSocketDebuggerUrl"])
        authed = False
        handle = ""
        extracted_items: List[Dict[str, Any]] = []
        try:
            async with websockets.connect(ws_url, max_size=8_000_000, open_timeout=3.0) as ws:
                ck_res = await self._cdp_call(
                    ws, 1, "Network.getCookies",
                    {"urls": ["https://www.tiktok.com", "https://www.tiktokv.com"]},
                )
                cookies = (ck_res.get("result") or {}).get("cookies") or []
                for ck in cookies:
                    nm = str(ck.get("name") or "")
                    val = str(ck.get("value") or "")
                    if nm in ("sessionid", "sessionid_ss", "sid_tt") and len(val) >= 8:
                        authed = True
                        break

                if authed:
                    # Wait briefly so TikTok completes redirect & writes ttwid/localStorage/IndexedDB cleanly
                    await asyncio.sleep(2.4)
                    ck_res2 = await self._cdp_call(
                        ws, 2, "Network.getCookies",
                        {"urls": ["https://www.tiktok.com", "https://www.tiktokv.com"]},
                    )
                    cookies2 = (ck_res2.get("result") or {}).get("cookies") or cookies
                    TIKTOK_COOKIES_FILE.write_text(format_netscape_cookies(cookies2), encoding="utf-8")

                    ev = await self._cdp_call(ws, 3, "Runtime.evaluate", {"expression": _CDP_EXTRACT_JS, "returnByValue": True})
                    val_obj = ((ev.get("result") or {}).get("result") or {}).get("value") or {}
                    if isinstance(val_obj, dict):
                        handle = str(val_obj.get("account") or "")
                        for entry in val_obj.get("items") or []:
                            if isinstance(entry, dict) and entry.get("url"):
                                extracted_items.append({
                                    "id": str(entry.get("id") or f"tk_{abs(hash(entry['url'])) % 10000000}"),
                                    "raw_id": str(entry.get("raw_id") or ""),
                                    "title": _clean_text(entry.get("title") or "TikTok For You", 96) or "TikTok For You",
                                    "channel": _clean_text(entry.get("channel") or "@tiktok", 40) or "@tiktok",
                                    "duration": 0,
                                    "duration_str": "",
                                    "url": str(entry["url"]),
                                    "play_url": "",
                                    "source": FORYOU_URL,
                                    "is_tiktok": True,
                                })
                    try:
                        await self._cdp_call(ws, 4, "Browser.close")
                    except Exception:
                        pass
        except Exception:
            return False, self.status

        if not authed:
            return False, self.status

        await asyncio.to_thread(self.close_gracefully_sync)
        self.logged_in = True
        self.login_pending = False
        self.needs_relogin = False
        self._gated_streak = 0
        self.account_name = handle or self.account_name or "Tài khoản TikTok"
        self.feed_mode = "foryou"
        self.items.clear()
        self.index = 0
        self.clip_seq = 1
        for it in extracted_items:
            raw_id = str(it.get("raw_id") or it.get("id") or "")
            if raw_id and raw_id in self._seen_set:
                continue
            self._remember_id(raw_id)
            self.items.append(it)
        self.status = f"Đã lưu phiên {self.account_name} — For You cá nhân"
        self.updated_at = int(time.time())
        self._save()
        self.ensure_prefetch(window_ahead=4, window_behind=1)
        return True, self.status

    async def logout(self) -> Tuple[bool, str]:
        await asyncio.to_thread(self.close_gracefully_sync)
        await asyncio.sleep(0.25)
        try:
            TIKTOK_COOKIES_FILE.unlink(missing_ok=True)
        except Exception:
            pass
        shutil.rmtree(TIKTOK_ACCOUNT_PROFILE, ignore_errors=True)
        self.logged_in = False
        self.account_name = ""
        self.login_pending = False
        self.needs_relogin = False
        self._gated_streak = 0
        self._seen_ids.clear()
        self._seen_set.clear()
        self.feed_mode = "server"
        if self.items:
            self.items = self.items[: self.index + 1]
        self.status = "Đã đăng xuất tài khoản — dùng luồng Server chung"
        self.updated_at = int(time.time())
        self._save()
        return True, self.status

    def _ensure_headless_worker_sync(self, target_url: str) -> bool:
        if self.login_pending:
            return False
        targets = self._cdp_targets()
        if any(t.get("type") == "page" and "tiktok.com" in str(t.get("url") or "").lower() for t in targets):
            return True

        self.close_gracefully_sync()
        exe = find_browser_exe("edge")
        if not exe:
            return False
        TIKTOK_ACCOUNT_PROFILE.mkdir(parents=True, exist_ok=True)
        creationflags = getattr(subprocess, "CREATE_NO_WINDOW", 0x08000000) if os.name == "nt" else 0
        try:
            self._browser_proc = subprocess.Popen(
                [
                    exe,
                    "--headless=new",
                    "--mute-audio",
                    "--window-size=1280,900",
                    "--lang=vi-VN",
                    f"--remote-debugging-port={ACCOUNT_CDP_PORT}",
                    f"--user-data-dir={TIKTOK_ACCOUNT_PROFILE}",
                    "--no-first-run",
                    "--no-default-browser-check",
                    target_url,
                ],
                stdin=subprocess.DEVNULL,
                stdout=subprocess.DEVNULL,
                stderr=subprocess.DEVNULL,
                creationflags=creationflags,
            )
        except Exception:
            return False

        deadline = time.monotonic() + 5.5
        while time.monotonic() < deadline:
            if self._cdp_targets():
                return True
            time.sleep(0.35)
        return False

    async def _fetch_account_batch(self, scroll_steps: int = 3) -> Tuple[List[Dict[str, Any]], str, bool]:
        target_url = FOLLOWING_URL if self.feed_mode == "following" else FORYOU_URL
        ready = await asyncio.to_thread(self._ensure_headless_worker_sync, target_url)
        if not ready:
            return [], "Không khởi tạo được phiên nền TikTok", False

        targets = await asyncio.to_thread(self._cdp_targets)
        pages = [t for t in targets if t.get("type") == "page" and t.get("webSocketDebuggerUrl")]
        chosen = next((t for t in pages if "tiktok.com" in str(t.get("url") or "").lower()), pages[0] if pages else None)
        if not chosen:
            return [], "Không tìm thấy trang TikTok", False

        try:
            import websockets
        except ImportError:
            return [], "Thiếu websockets", False

        ws_url = str(chosen["webSocketDebuggerUrl"])
        req_id = 1
        collected_map: Dict[str, Dict[str, Any]] = {}
        net_req_ids: List[str] = []
        gated = False
        has_session = False
        cur_page_url = str(chosen.get("url") or "").lower()

        def _add_entry(vid: str, author: str, title: str, dur: int = 0, url: str = "", play_url: str = "") -> None:
            vclean = re.sub(r"\D", "", str(vid or ""))
            if len(vclean) < 15 or self._is_seen(vclean):
                return
            au = str(author or "").lstrip("@").strip() or "tiktok"
            full_u = str(url or "").split("?")[0].strip()
            if not full_u or "/video/" not in full_u:
                full_u = f"https://www.tiktok.com/@{au}/video/{vclean}"
            if vclean not in collected_map:
                collected_map[vclean] = {
                    "id": f"tk_{vclean}",
                    "raw_id": vclean,
                    "title": _clean_text(title or "TikTok For You", 96) or "TikTok For You",
                    "channel": _clean_text(f"@{au}", 40) or "@tiktok",
                    "duration": int(dur or 0),
                    "duration_str": f"{int(dur)}s" if int(dur or 0) > 0 else "",
                    "url": full_u,
                    "play_url": str(play_url or ""),
                    "source": target_url,
                    "is_tiktok": True,
                }
            elif play_url and not collected_map[vclean].get("play_url"):
                collected_map[vclean]["play_url"] = str(play_url)

        try:
            async with websockets.connect(ws_url, max_size=8_000_000, open_timeout=4.0) as ws:
                req_id += 1
                await self._cdp_call(ws, req_id, "Network.enable", net_req_ids=net_req_ids)

                want_path = "/following" if self.feed_mode == "following" else "/foryou"
                if want_path not in cur_page_url:
                    self._need_page_reload = False
                    req_id += 1
                    await self._cdp_call(ws, req_id, "Page.navigate", {"url": target_url}, net_req_ids=net_req_ids)
                    await asyncio.sleep(2.5)
                elif self._need_page_reload:
                    self._need_page_reload = False
                    req_id += 1
                    await self._cdp_call(ws, req_id, "Page.reload", {"ignoreCache": True}, net_req_ids=net_req_ids)
                    await asyncio.sleep(2.5)

                # Wait briefly on cold load until DOM is ready and at least 1 card or itemList appears
                for _wait in range(6):
                    req_id += 1
                    eval_res = await self._cdp_call(ws, req_id, "Runtime.evaluate", {"expression": _CDP_EXTRACT_JS, "returnByValue": True}, net_req_ids=net_req_ids)
                    val = ((eval_res.get("result") or {}).get("result") or {}).get("value")
                    if isinstance(val, dict):
                        cur_page_url = str(val.get("url") or cur_page_url).lower()
                        gated = bool(val.get("gated"))
                        if val.get("account"):
                            self.account_name = str(val["account"])
                        for entry in val.get("items") or []:
                            _add_entry(entry.get("raw_id") or "", entry.get("channel") or "", entry.get("title") or "", 0, entry.get("url") or "")
                        if collected_map or gated or "/login" in cur_page_url:
                            break
                    await asyncio.sleep(1.1)

                # Scroll past already-seen items until genuinely fresh unseen recommendations load
                max_scrolls = max(scroll_steps, 8)
                for step_i in range(max_scrolls):
                    if len(collected_map) >= 5 and step_i >= min(scroll_steps, 2):
                        break
                    req_id += 1
                    await self._cdp_call(
                        ws, req_id, "Input.dispatchKeyEvent",
                        {"type": "keyDown", "key": "ArrowDown", "code": "ArrowDown", "windowsVirtualKeyCode": 40},
                        net_req_ids=net_req_ids,
                    )
                    req_id += 1
                    await self._cdp_call(
                        ws, req_id, "Input.dispatchKeyEvent",
                        {"type": "keyUp", "key": "ArrowDown", "code": "ArrowDown", "windowsVirtualKeyCode": 40},
                        net_req_ids=net_req_ids,
                    )
                    req_id += 1
                    await self._cdp_call(
                        ws, req_id, "Runtime.evaluate",
                        {"expression": "window.scrollBy(0, Math.max(700, window.innerHeight * 0.95))"},
                        net_req_ids=net_req_ids,
                    )
                    await asyncio.sleep(1.0)
                    req_id += 1
                    eval_res = await self._cdp_call(ws, req_id, "Runtime.evaluate", {"expression": _CDP_EXTRACT_JS, "returnByValue": True}, net_req_ids=net_req_ids)
                    val = ((eval_res.get("result") or {}).get("result") or {}).get("value")
                    if isinstance(val, dict):
                        gated = gated or bool(val.get("gated"))
                        cur_page_url = str(val.get("url") or cur_page_url).lower()
                        if val.get("account"):
                            self.account_name = str(val["account"])
                        for entry in val.get("items") or []:
                            _add_entry(entry.get("raw_id") or "", entry.get("channel") or "", entry.get("title") or "", 0, entry.get("url") or "")

                # Parse captured TikTok item_list API responses for rich personalized feed items
                for rid in net_req_ids[-6:]:
                    try:
                        req_id += 1
                        body_res = await self._cdp_call(ws, req_id, "Network.getResponseBody", {"requestId": rid})
                        body_txt = (body_res.get("result") or {}).get("body") or ""
                        if not body_txt:
                            continue
                        payload = json.loads(body_txt)
                        for obj in (payload.get("itemList") or payload.get("items") or []):
                            if not isinstance(obj, dict):
                                continue
                            vid = str(obj.get("id") or "")
                            desc = str(obj.get("desc") or "")
                            au = str(((obj.get("author") or {}).get("uniqueId")) or "")
                            vobj = obj.get("video") or {}
                            dur = int(vobj.get("duration") or 0)
                            p_url = str(vobj.get("playAddr") or vobj.get("downloadAddr") or "")
                            if vid and (vobj or dur > 0):
                                _add_entry(vid, au, desc, dur, play_url=p_url)
                    except Exception:
                        pass

                req_id += 1
                ck_res = await self._cdp_call(
                    ws, req_id, "Network.getCookies",
                    {"urls": ["https://www.tiktok.com", "https://www.tiktokv.com"]},
                )
                cookies = (ck_res.get("result") or {}).get("cookies") or []
                for ck in cookies:
                    if str(ck.get("name") or "") in ("sessionid", "sessionid_ss", "sid_tt") and ck.get("value"):
                        has_session = True
                        break
                if cookies:
                    TIKTOK_COOKIES_FILE.write_text(format_netscape_cookies(cookies), encoding="utf-8")
        except Exception as exc:
            return list(collected_map.values()), _clean_text(str(exc), 70), False

        found_items = list(collected_map.values())
        if found_items:
            self._gated_streak = 0
            self.needs_relogin = False
            return found_items, "", False

        if not has_session and "/login" in cur_page_url:
            self.needs_relogin = True
            await asyncio.to_thread(self.close_gracefully_sync)
            return [], "Phiên TikTok hết hạn — bấm Đăng nhập lại (QR)", True

        if gated:
            self._gated_streak += 1
            if self._gated_streak >= 2:
                self.needs_relogin = True
                await asyncio.to_thread(self.close_gracefully_sync)
                return [], "TikTok yêu cầu xác minh trên trình duyệt", True

        return [], "Đang lấy đề xuất cá nhân từ tài khoản...", False

    # -------------------------------------------------------------------------
    # Direct MP4 Pre-fetching & Unlimited Server Feed
    # -------------------------------------------------------------------------
    def _avi_cache_path(self, safe_id: str, fps: int, qual: int, norm: bool, portrait: bool = True) -> Path:
        ori = "p" if portrait else "l"
        return TIKTOK_CACHE_DIR / f"{safe_id}_{ori}_f{int(fps)}_q{int(qual)}_n{1 if norm else 0}.avi"

    def get_cached_avi(self, url: str, fps: int = 16, qual: int = 12, norm: bool = True, portrait: bool = True) -> Optional[str]:
        entry = self.get_cached_clip(url)
        if not entry:
            return None
        avi_p = self._avi_cache_path(str(entry["id"]), fps, qual, norm, portrait=portrait)
        if avi_p.is_file() and avi_p.stat().st_size > 16384:
            return str(avi_p)
        return None

    def _transcode_avi_sync(self, mp4_path: str, safe_id: str, fps: int, qual: int, norm: bool, portrait: bool = True) -> Optional[str]:
        avi_path = self._avi_cache_path(safe_id, fps, qual, norm, portrait=portrait)
        if avi_path.is_file() and avi_path.stat().st_size > 16384:
            return str(avi_path)
        ffmpeg_bin = shutil.which("ffmpeg") or "ffmpeg"
        tmp_path = TIKTOK_CACHE_DIR / f"{safe_id}_{'p' if portrait else 'l'}_f{int(fps)}_q{int(qual)}_n{1 if norm else 0}.tmp.avi"
        vf = build_video_filter("fit", portrait=portrait)
        af = build_audio_filter(norm)
        cmd = [
            ffmpeg_bin,
            "-hide_banner", "-loglevel", "error",
            "-y",
            "-threads", "4",
            "-sws_flags", "fast_bilinear",
            "-probesize", "32768",
            "-analyzeduration", "100000",
            "-i", mp4_path,
            "-vf", vf,
            "-pix_fmt", "yuvj420p",
            "-r", str(int(fps)),
            "-fps_mode", "cfr",
            "-vcodec", "mjpeg",
            "-q:v", str(int(qual)),
            "-ac", "1",
            "-ar", "22050",
            "-af", af,
            "-acodec", "pcm_s16le",
            "-f", "avi",
            str(tmp_path),
        ]
        try:
            proc = subprocess.run(cmd, capture_output=True, text=True, timeout=45)
            if proc.returncode == 0 and tmp_path.is_file() and tmp_path.stat().st_size > 16384:
                tmp_path.replace(avi_path)
                return str(avi_path)
        except Exception:
            pass
        tmp_path.unlink(missing_ok=True)
        return None

    def get_cached_clip(self, url: str) -> Optional[Dict[str, Any]]:
        key = str(url or "").strip()
        if not key:
            return None
        entry = self._cache.get(key)
        if not entry:
            return None
        p = Path(str(entry.get("path") or ""))
        if p.is_file() and p.stat().st_size > 8192:
            return dict(entry)
        self._cache.pop(key, None)
        return None

    def _prune_disk_cache(self, max_files: int = 24) -> None:
        try:
            keep_paths: Set[str] = set()
            for it in self.items:
                c = self._cache.get(str(it.get("url") or ""))
                if c:
                    if c.get("path"):
                        keep_paths.add(str(c["path"]))
                    if c.get("avi_path"):
                        keep_paths.add(str(c["avi_path"]))
            files = [f for f in TIKTOK_CACHE_DIR.iterdir() if f.is_file()]
            files.sort(key=lambda f: f.stat().st_mtime, reverse=True)
            if len(files) <= max_files:
                return
            for f in files[max_files:]:
                if str(f) not in keep_paths:
                    f.unlink(missing_ok=True)
        except Exception:
            pass

    def _polite_api_wait(self, min_gap_sec: float = 1.2) -> None:
        with self._api_lock:
            now = time.monotonic()
            wait = (self._last_api_ts + min_gap_sec) - now
            if wait > 0:
                time.sleep(wait)
            self._last_api_ts = time.monotonic()

    def _fetch_feed_batch_sync(self, region: str, count: int = 15) -> Tuple[List[Dict[str, Any]], str]:
        self._polite_api_wait(1.2)
        try:
            resp = self._http.get(
                TIKWM_FEED_URL,
                params={"region": region, "count": count},
                timeout=10,
            )
            if resp.status_code != 200:
                return [], f"HTTP {resp.status_code}"
            data = resp.json()
        except Exception as exc:
            return [], _clean_text(str(exc), 70)

        if int(data.get("code", -1)) != 0:
            return [], _clean_text(str(data.get("msg") or "Lỗi nguồn TikTok"), 70)

        raw_list = data.get("data") or []
        if isinstance(raw_list, dict):
            raw_list = raw_list.get("videos") or []

        out: List[Dict[str, Any]] = []
        for entry in raw_list:
            it = _tikwm_to_item(entry, source=f"feed:{region}")
            if it:
                out.append(it)
        return out, ""

    def _resolve_direct_sync(self, raw_url: str) -> Optional[Dict[str, Any]]:
        self._polite_api_wait(1.0)
        try:
            resp = self._http.get(TIKWM_RESOLVE_URL, params={"url": raw_url}, timeout=10)
            if resp.status_code != 200:
                return None
            data = resp.json()
            if int(data.get("code", -1)) != 0 or not isinstance(data.get("data"), dict):
                return None
            return _tikwm_to_item(data["data"], source=raw_url)
        except Exception:
            return None

    def _fetch_user_posts_sync(self, handle: str, count: int = 12) -> Tuple[List[Dict[str, Any]], str]:
        self._polite_api_wait(1.2)
        uid = handle.lstrip("@").strip()
        try:
            resp = self._http.get(
                TIKWM_USER_URL,
                params={"unique_id": uid, "count": count},
                timeout=10,
            )
            if resp.status_code != 200:
                return [], f"HTTP {resp.status_code}"
            data = resp.json()
            if int(data.get("code", -1)) != 0:
                return [], _clean_text(str(data.get("msg") or "Không tìm thấy kênh"), 70)
            vids = (data.get("data") or {}).get("videos") or []
            out: List[Dict[str, Any]] = []
            for entry in vids:
                it = _tikwm_to_item(entry, source=f"https://www.tiktok.com/@{uid}")
                if it:
                    out.append(it)
            return out, ""
        except Exception as exc:
            return [], _clean_text(str(exc), 70)

    def _download_clip_sync(self, item: Dict[str, Any]) -> Optional[Dict[str, Any]]:
        url = str(item.get("url") or "").strip()
        if not url:
            return None
        vid = str(item.get("id") or f"tk_{abs(hash(url)) % 10000000}")
        safe_id = re.sub(r"[^a-zA-Z0-9_-]", "", vid)[:36] or f"tk_{abs(hash(url)) % 10000000}"
        mp4_path = TIKTOK_CACHE_DIR / f"{safe_id}.mp4"

        if mp4_path.is_file() and mp4_path.stat().st_size > 8192:
            return {
                "id": safe_id,
                "title": str(item.get("title") or "TikTok For You"),
                "channel": str(item.get("channel") or "@tiktok"),
                "duration": int(item.get("duration") or 0),
                "duration_str": str(item.get("duration_str") or ""),
                "url": url,
                "play_url": str(item.get("play_url") or ""),
                "path": str(mp4_path),
                "ts": time.time(),
            }

        play_url = str(item.get("play_url") or "").strip()
        if not play_url:
            resolved = self._resolve_direct_sync(url)
            if resolved:
                play_url = str(resolved.get("play_url") or "")
                item["title"] = resolved.get("title") or item.get("title")
                item["channel"] = resolved.get("channel") or item.get("channel")
                item["duration"] = resolved.get("duration") or item.get("duration")
                item["duration_str"] = resolved.get("duration_str") or item.get("duration_str")

        downloaded = False
        if play_url:
            tmp_path = TIKTOK_CACHE_DIR / f"{safe_id}.part"
            try:
                with self._http.get(play_url, stream=True, timeout=16) as r:
                    if r.status_code == 200:
                        with open(tmp_path, "wb") as fh:
                            for chunk in r.iter_content(chunk_size=65536):
                                if chunk:
                                    fh.write(chunk)
                        if tmp_path.is_file() and tmp_path.stat().st_size > 8192:
                            tmp_path.replace(mp4_path)
                            downloaded = True
            except Exception:
                tmp_path.unlink(missing_ok=True)

        if not downloaded:
            ytdlp_bin = shutil.which("yt-dlp") or "yt-dlp"
            out_tmpl = str(TIKTOK_CACHE_DIR / f"{safe_id}.%(ext)s")
            cmd = [
                ytdlp_bin,
                "--no-playlist",
                "--no-part",
                "--quiet",
                "--no-warnings",
                "--socket-timeout", "10",
                "-f", "best[width<=576][ext=mp4]/best[ext=mp4]/best",
                "-o", out_tmpl,
            ]
            ck_file = self.cookies_file_path()
            if ck_file:
                cmd.extend(["--cookies", ck_file])
            cmd.append(url)
            try:
                proc = subprocess.run(cmd, capture_output=True, text=True, timeout=18)
                if proc.returncode == 0:
                    existing = next(
                        (
                            p for p in TIKTOK_CACHE_DIR.glob(f"{safe_id}.*")
                            if p.suffix.lower() in (".mp4", ".mov", ".mkv", ".webm") and p.stat().st_size > 8192
                        ),
                        None,
                    )
                    if existing:
                        mp4_path = existing
                        downloaded = True
            except Exception:
                pass

        if not downloaded or not mp4_path.is_file():
            return None

        return {
            "id": safe_id,
            "title": str(item.get("title") or "TikTok For You"),
            "channel": str(item.get("channel") or "@tiktok"),
            "duration": int(item.get("duration") or 0),
            "duration_str": str(item.get("duration_str") or ""),
            "url": url,
            "play_url": play_url,
            "path": str(mp4_path),
            "ts": time.time(),
        }

    async def _prefetch_one(
        self,
        item: Dict[str, Any],
        fps: int = 16,
        qual: int = 12,
        norm: bool = True,
        portrait: bool = True,
        transcode_avi: bool = True,
        delay_sec: float = 0.0,
    ) -> None:
        url = str(item.get("url") or "").strip()
        if not url:
            return
        pk = self._make_prefetch_key(url, fps, qual, norm, portrait)
        ev = self._prefetch_events.get(pk)
        if ev is None:
            ev = asyncio.Event()
            self._prefetch_events[pk] = ev
        try:
            if delay_sec > 0:
                await asyncio.sleep(delay_sec)
            async with self._get_prefetch_sem():
                entry = self.get_cached_clip(url)
                if not entry:
                    entry = await asyncio.to_thread(self._download_clip_sync, item)
                if entry:
                    # Expose MP4 cache immediately while AVI finishes transcoding
                    self._cache[url] = entry
                    for it in self.items:
                        if str(it.get("url") or "") == url:
                            it["title"] = entry["title"]
                            it["channel"] = entry["channel"]
                            it["duration"] = entry["duration"]
                            it["duration_str"] = entry["duration_str"]
                            it["play_url"] = entry["play_url"]
                    mp4_sz = 0
                    with contextlib.suppress(Exception):
                        mp4_sz = Path(str(entry["path"])).stat().st_size
                    if transcode_avi and mp4_sz <= (24 * 1024 * 1024) and not self.get_cached_avi(url, fps, qual, norm, portrait=portrait):
                        async with self._get_transcode_sem():
                            avi_p = await asyncio.to_thread(
                                self._transcode_avi_sync,
                                str(entry["path"]),
                                str(entry["id"]),
                                fps,
                                qual,
                                norm,
                                portrait,
                            )
                        if avi_p:
                            entry["avi_path"] = avi_p
                            self._cache[url] = entry
                    self._prune_disk_cache()
        finally:
            self._prefetch_inflight.discard(pk)
            ev.set()
            if self._prefetch_events.get(pk) is ev:
                self._prefetch_events.pop(pk, None)

    def ensure_prefetch(
        self,
        window_ahead: int = 4,
        window_behind: int = 1,
        fps: Optional[int] = None,
        qual: Optional[int] = None,
        norm: Optional[bool] = None,
        portrait: Optional[bool] = None,
        skip_current: bool = False,
    ) -> None:
        if fps is not None:
            self._pref_fps = int(fps)
        if qual is not None:
            self._pref_qual = int(qual)
        if norm is not None:
            self._pref_norm = bool(norm)
        if portrait is not None:
            self._pref_portrait = bool(portrait)

        use_fps = self._pref_fps
        use_qual = self._pref_qual
        use_norm = self._pref_norm
        use_portrait = self._pref_portrait

        if not self.items:
            return
        try:
            asyncio.get_running_loop()
        except RuntimeError:
            return

        total = len(self.items)
        # Prioritize IMMEDIATE NEXT clips (index+1..3) and previous clip while current clip plays
        ordered: List[Tuple[int, bool]] = []
        end_idx = min(total, self.index + window_ahead + 1)
        for offset, idx in enumerate(range(self.index + 1, end_idx), start=1):
            ordered.append((idx, offset <= 3))
        if not skip_current and 0 <= self.index < total:
            ordered.insert(0, (self.index, True))
        for off in range(1, window_behind + 1):
            idx = self.index - off
            if idx >= 0:
                ordered.append((idx, True))

        seen_idx: Set[int] = set()
        prio_slot = 0
        for idx, want_avi in ordered:
            if idx in seen_idx:
                continue
            seen_idx.add(idx)
            it = dict(self.items[idx])
            url = str(it.get("url") or "").strip()
            if not url:
                continue
            pk = self._make_prefetch_key(url, use_fps, use_qual, use_norm, use_portrait)
            if pk in self._prefetch_inflight:
                continue
            mp4_ok = self.get_cached_clip(url) is not None
            avi_ok = (not want_avi) or (self.get_cached_avi(url, use_fps, use_qual, use_norm, portrait=use_portrait) is not None)
            if mp4_ok and avi_ok:
                continue
            delay = prio_slot * 0.08
            prio_slot += 1
            self._prefetch_inflight.add(pk)
            task = asyncio.create_task(
                self._prefetch_one(
                    it,
                    fps=use_fps,
                    qual=use_qual,
                    norm=use_norm,
                    portrait=use_portrait,
                    transcode_avi=want_avi,
                    delay_sec=delay,
                )
            )
            self._prefetch_tasks.add(task)
            task.add_done_callback(self._prefetch_tasks.discard)

    async def fetch_more(
        self,
        min_new: int = 4,
        max_calls: int = 3,
        region: Optional[str] = None,
        quiet: bool = False,
    ) -> Tuple[bool, str]:
        reg = self.set_region(region) if region else self.region
        async with self._get_fetch_lock():
            added = 0
            last_err = ""
            personal_active = (
                self.logged_in
                and not self.needs_relogin
                and not self.login_pending
                and self.feed_mode in ("foryou", "following")
            )

            if personal_active:
                p_items, p_err, relogin = await self._fetch_account_batch(scroll_steps=3)
                if p_items:
                    for it in p_items:
                        raw_id = str(it.get("raw_id") or it.get("id") or "")
                        if self._is_seen(raw_id):
                            continue
                        self._remember_id(raw_id)
                        self.items.append(it)
                        added += 1
                elif p_err:
                    last_err = p_err

                if added > 0:
                    mode_lbl = "Đang follow" if self.feed_mode == "following" else "For You cá nhân"
                    self.status = f"{mode_lbl} ({self.account_name}) · {len(self.items)} clip"
                    self.updated_at = int(time.time())
                    self._save()
                    self.ensure_prefetch(window_ahead=4, window_behind=1)
                    return True, self.status

                # Strictly avoid polluting an active personalized feed with random clips when items already exist
                if not relogin and self.items:
                    return True, self.status
                if not relogin and not self.items:
                    self.status = last_err or "Đang tải đề xuất tài khoản TikTok..."
                    return False, self.status

            # Server feed when logged out, feed_mode == "server", or logged-in account genuinely needs re-login and queue is empty
            for _ in range(max(1, max_calls)):
                batch, err = await asyncio.to_thread(self._fetch_feed_batch_sync, reg, 15)
                if err:
                    last_err = err
                for it in batch:
                    raw_id = str(it.get("raw_id") or it.get("id") or "")
                    if self._is_seen(raw_id):
                        continue
                    self._remember_id(raw_id)
                    self.items.append(it)
                    added += 1
                if added >= min_new:
                    break

            if added > 0:
                if self.needs_relogin:
                    self.status = "Phiên cần xác minh lại (đang phát luồng Server dự phòng)"
                else:
                    self.status = f"Nguồn Server ({reg}) · {len(self.items)} clip"
                self.updated_at = int(time.time())
                self._save()
                self.ensure_prefetch(window_ahead=4, window_behind=1)
                return True, self.status

            if self.items and quiet:
                return True, self.status

            if last_err:
                self.status = f"Lỗi nguồn TikTok: {last_err}"
            elif self.items:
                self.status = f"Đang sẵn {len(self.items)} clip"
            else:
                self.status = "Chưa lấy được clip từ server nguồn"
            return bool(self.items), self.status

    async def add_source_async(self, raw_text: str) -> Tuple[bool, str, Optional[Dict[str, Any]]]:
        norm = normalize_tiktok_source(raw_text)
        if not norm:
            return False, "Link TikTok hoặc @kênh không hợp lệ", None

        if _is_direct_tiktok_video(norm):
            resolved = await asyncio.to_thread(self._resolve_direct_sync, norm)
            item = resolved or {
                "id": f"tk_{abs(hash(norm)) % 10000000}",
                "raw_id": "",
                "title": "Video TikTok",
                "channel": "@tiktok",
                "duration": 0,
                "duration_str": "",
                "url": norm,
                "play_url": "",
                "source": norm,
                "is_tiktok": True,
            }
            if item.get("raw_id"):
                self._remember_id(str(item["raw_id"]))
            insert_pos = self.index if self.items else 0
            self.items.insert(insert_pos, item)
            self.index = insert_pos
            self.status = f"Đã thêm video ({len(self.items)} clip)"
            self.updated_at = int(time.time())
            self._save()
            self.ensure_prefetch()
            return True, "Đã thêm video vào hàng đợi", item

        m = re.search(r"/@([^/?#]+)", norm)
        if m:
            handle = m.group(1)
            posts, err = await asyncio.to_thread(self._fetch_user_posts_sync, handle, 12)
            if not posts:
                return False, err or f"Không lấy được video của @{handle}", None
            insert_pos = self.index if self.items else 0
            for offset, it in enumerate(posts):
                self._remember_id(str(it.get("raw_id") or it["id"]))
                self.items.insert(insert_pos + offset, it)
            self.index = insert_pos
            self.status = f"Đã nạp {len(posts)} clip từ @{handle}"
            self.updated_at = int(time.time())
            self._save()
            self.ensure_prefetch()
            return True, self.status, posts[0]

        return False, "Hãy dán link video TikTok hoặc @tên_kênh", None

    def snapshot(self, fps: int = 16, qual: int = 12, norm: bool = True, portrait: bool = True) -> Dict[str, Any]:
        enriched: List[Dict[str, Any]] = []
        cached_count = 0
        for it in self.items:
            copy_it = {k: v for k, v in it.items() if k != "play_url"}
            u = str(it.get("url") or "")
            is_avi = self.get_cached_avi(u, fps, qual, norm, portrait=portrait) is not None
            is_c = is_avi or (self.get_cached_clip(u) is not None)
            copy_it["cached"] = is_c
            copy_it["ready_instant"] = is_avi
            if is_c:
                cached_count += 1
            enriched.append(copy_it)
        return {
            "sources": list(self.sources),
            "items": enriched,
            "index": self.index,
            "total": len(self.items),
            "clip_seq": self.clip_seq,
            "cached_count": cached_count,
            "remaining_ahead": self.remaining_ahead(),
            "region": self.region,
            "logged_in": self.logged_in,
            "account_name": self.account_name,
            "feed_mode": self.feed_mode,
            "login_pending": self.login_pending,
            "needs_relogin": self.needs_relogin,
            "status": self.status,
            "updated_at": self.updated_at,
            "server_direct": True,
        }

    def remove_item(self, idx: int) -> None:
        if 0 <= idx < len(self.items):
            self.items.pop(idx)
            if not self.items:
                self.index = 0
            elif self.index >= len(self.items):
                self.index = len(self.items) - 1
            self.ensure_prefetch()

    def get_current(self) -> Optional[Dict[str, Any]]:
        if not self.items:
            return None
        self.index = max(0, min(self.index, len(self.items) - 1))
        cur = self.items[self.index]
        if self._remember_id(str(cur.get("raw_id") or cur.get("id") or "")):
            self._save()
        self.ensure_prefetch(window_ahead=4, window_behind=1)
        return dict(cur)

    def set_index(self, idx: int) -> Optional[Dict[str, Any]]:
        if not self.items:
            return None
        new_idx = max(0, min(idx, len(self.items) - 1))
        if new_idx != self.index:
            self.clip_seq = max(1, self.clip_seq + (new_idx - self.index))
        self.index = new_idx
        cur = self.items[self.index]
        if self._remember_id(str(cur.get("raw_id") or cur.get("id") or "")):
            self._save()
        self.ensure_prefetch(window_ahead=4, window_behind=1)
        return dict(cur)

    def step(self, delta: int) -> Optional[Dict[str, Any]]:
        if not self.items:
            return None
        if delta > 0:
            if self.index + 1 < len(self.items):
                self.index += 1
                self.clip_seq += 1
            elif len(self.items) > 1:
                self.index = 0
                self.clip_seq += 1
            while self.index > 12:
                self.items.pop(0)
                self.index -= 1
        elif delta < 0:
            if self.index > 0:
                self.index -= 1
                self.clip_seq = max(1, self.clip_seq - 1)
        cur = self.items[self.index]
        if self._remember_id(str(cur.get("raw_id") or cur.get("id") or "")):
            self._save()
        self.ensure_prefetch(window_ahead=4, window_behind=1)
        return dict(cur)
