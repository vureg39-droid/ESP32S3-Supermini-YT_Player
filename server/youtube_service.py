import asyncio
import gzip
import io
import json
import re
import shutil
import tempfile
import threading
import time
import urllib.parse
import urllib.request
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
from typing import Any, Dict, List, Optional, Tuple

try:
    from PIL import Image, ImageOps
except ImportError:
    Image = None  # type: ignore
    ImageOps = None  # type: ignore
import yt_dlp

_CACHE_LOCK = threading.Lock()
_SEARCH_CACHE: Dict[str, Tuple[float, List[Dict[str, Any]]]] = {}
_SUGGEST_CACHE: Dict[str, Tuple[float, List[str]]] = {}
_RESOLVE_CACHE: Dict[str, Tuple[float, Dict[str, Any]]] = {}
_RECOMMEND_CACHE: Dict[str, Tuple[float, List[Dict[str, Any]]]] = {}
_SEARCH_TTL_SEC = 300.0
_RESOLVE_TTL_SEC = 900.0
_RECOMMEND_TTL_SEC = 300.0
_INFO_CACHE_DIR = Path(tempfile.gettempdir()) / "espyt_info_cache"
_INFO_CACHE_DIR.mkdir(parents=True, exist_ok=True)
_YT_INITIAL_DATA_RE = re.compile(r"var ytInitialData\s*=\s*(\{.*?\});</script>")


def _prune_cache(cache: Dict[str, Tuple[float, Any]], ttl: float, max_entries: int = 24) -> None:
    now = time.monotonic()
    expired = [k for k, (ts, _) in cache.items() if (now - ts) > ttl]
    for k in expired:
        cache.pop(k, None)
    while len(cache) > max_entries:
        oldest_key = min(cache.items(), key=lambda kv: kv[1][0])[0]
        cache.pop(oldest_key, None)


def format_duration(seconds: Any) -> str:
    try:
        s = int(seconds or 0)
    except Exception:
        return ""
    if s <= 0:
        return "LIVE"
    h, rem = divmod(s, 3600)
    m, sec = divmod(rem, 60)
    if h > 0:
        return f"{h}:{m:02d}:{sec:02d}"
    return f"{m:02d}:{sec:02d}"


def _parse_duration_str(dur_str: str) -> int:
    if not dur_str:
        return 0
    parts = [p for p in dur_str.strip().split(":") if p.isdigit()]
    if not parts:
        return 0
    sec = 0
    for p in parts:
        sec = sec * 60 + int(p)
    return sec


def _clean_esp_str(text: str) -> str:
    # Keep BMP characters cleanly (strip 4-byte emojis that aren't in embedded TFT font)
    return "".join(ch for ch in (text or "") if ord(ch) <= 0xFFFF).strip()


def _fast_yt_html_search(query: str, limit: int = 8) -> List[Dict[str, Any]]:
    url = "https://www.youtube.com/results?search_query=" + urllib.parse.quote(query)
    req = urllib.request.Request(
        url,
        headers={
            "User-Agent": (
                "Mozilla/5.0 (Windows NT 10.0; Win64; x64) "
                "AppleWebKit/537.36 (KHTML, like Gecko) Chrome/126.0.0.0 Safari/537.36"
            ),
            "Accept-Language": "vi-VN,vi;q=0.9,en;q=0.8",
            "Accept-Encoding": "gzip",
        },
    )
    with urllib.request.urlopen(req, timeout=4.5) as resp:
        raw = resp.read()
        if resp.headers.get("Content-Encoding") == "gzip":
            raw = gzip.decompress(raw)
        html = raw.decode("utf-8", errors="ignore")

    m = _YT_INITIAL_DATA_RE.search(html)
    if not m:
        return []
    data = json.loads(m.group(1))

    def iter_renderers(obj: Any):
        if isinstance(obj, dict):
            if "videoRenderer" in obj:
                yield obj["videoRenderer"]
            for v in obj.values():
                yield from iter_renderers(v)
        elif isinstance(obj, list):
            for v in obj:
                yield from iter_renderers(v)

    results: List[Dict[str, Any]] = []
    seen_ids = set()
    for vr in iter_renderers(data):
        vid_id = str(vr.get("videoId") or "")
        if not vid_id or vid_id in seen_ids:
            continue
        title = "".join(r.get("text", "") for r in vr.get("title", {}).get("runs", []))
        if not title:
            continue
        seen_ids.add(vid_id)
        channel = "".join(r.get("text", "") for r in vr.get("ownerText", {}).get("runs", [])) or "YouTube"
        dur_str = str(vr.get("lengthText", {}).get("simpleText") or "")
        dur = _parse_duration_str(dur_str)
        results.append({
            "id": vid_id,
            "title": _clean_esp_str(title) or "Untitled",
            "channel": _clean_esp_str(channel) or "YouTube",
            "duration": dur,
            "duration_str": dur_str if dur_str else (format_duration(dur) if dur > 0 else ""),
            "url": f"https://www.youtube.com/watch?v={vid_id}",
            "thumbnail": f"https://i.ytimg.com/vi/{vid_id}/hqdefault.jpg",
        })
        if len(results) >= limit:
            break
    return results


def _search_sync(query: str, limit: int = 8) -> List[Dict[str, Any]]:
    cache_key = f"{limit}:{query.strip().lower()}"
    with _CACHE_LOCK:
        _prune_cache(_SEARCH_CACHE, _SEARCH_TTL_SEC)
        hit = _SEARCH_CACHE.get(cache_key)
        if hit and (time.monotonic() - hit[0]) <= _SEARCH_TTL_SEC:
            return [dict(item) for item in hit[1]]

    results: List[Dict[str, Any]] = []
    try:
        results = _fast_yt_html_search(query, limit=limit)
    except Exception:
        results = []

    if not results:
        ydl_opts = {
            "quiet": True,
            "no_warnings": True,
            "extract_flat": True,
            "skip_download": True,
            "noplaylist": True,
            "socket_timeout": 6,
            "source_address": "0.0.0.0",
        }
        with yt_dlp.YoutubeDL(ydl_opts) as ydl:
            info = ydl.extract_info(f"ytsearch{limit}:{query}", download=False)
            for entry in (info or {}).get("entries") or []:
                if not entry:
                    continue
                vid_id = entry.get("id") or ""
                url = entry.get("url") or (f"https://www.youtube.com/watch?v={vid_id}" if vid_id else "")
                if vid_id and not url.startswith("http"):
                    url = f"https://www.youtube.com/watch?v={vid_id}"
                dur = int(entry.get("duration") or 0)
                thumb = entry.get("thumbnail") or (f"https://i.ytimg.com/vi/{vid_id}/hqdefault.jpg" if vid_id else "")
                results.append({
                    "id": vid_id,
                    "title": _clean_esp_str(entry.get("title") or "Untitled"),
                    "channel": _clean_esp_str(entry.get("channel") or entry.get("uploader") or "YouTube"),
                    "duration": dur,
                    "duration_str": format_duration(dur) if dur > 0 else "",
                    "url": url,
                    "thumbnail": thumb,
                })

    if results:
        with _CACHE_LOCK:
            _SEARCH_CACHE[cache_key] = (time.monotonic(), [dict(item) for item in results])
    return results


def _resolve_meta_sync(url_or_query: str, cookies_browser: str = "none", cookies_file: str = "") -> Dict[str, Any]:
    target = url_or_query.strip()
    cache_key = target.lower()
    is_tiktok = "tiktok.com" in cache_key
    with _CACHE_LOCK:
        _prune_cache(_RESOLVE_CACHE, _RESOLVE_TTL_SEC)
        hit = _RESOLVE_CACHE.get(cache_key)
        if hit and (time.monotonic() - hit[0]) <= _RESOLVE_TTL_SEC:
            cached = dict(hit[1])
            ij = cached.get("info_json_path", "")
            if not ij or Path(ij).is_file():
                return cached

    if not target.startswith(("http://", "https://")):
        if len(target) == 11 and " " not in target:
            target = f"https://www.youtube.com/watch?v={target}"
        else:
            target = f"ytsearch1:{target}"

    ydl_opts: Dict[str, Any] = {
        "quiet": True,
        "no_warnings": True,
        "noplaylist": True,
        "skip_download": True,
        "socket_timeout": 10 if is_tiktok else 8,
        "source_address": "0.0.0.0",
        "format": "best[width<=576][ext=mp4]/best[ext=mp4]/best" if is_tiktok else "best[height<=480][ext=mp4]/best[height<=480]/best",
    }
    if is_tiktok:
        if cookies_file and Path(cookies_file).is_file():
            ydl_opts["cookiefile"] = cookies_file
        elif cookies_browser == "firefox":
            ydl_opts["cookiesfrombrowser"] = ("firefox",)
    with yt_dlp.YoutubeDL(ydl_opts) as ydl:
        info = ydl.extract_info(target, download=False)
        if info and "entries" in info and info["entries"]:
            info = info["entries"][0]
        if not info:
            raise ValueError("Khong tim thay video hop le")

        vid_id = info.get("id") or ""
        dur = int(info.get("duration") or 0)
        webpage = info.get("webpage_url") or (
            f"https://www.youtube.com/watch?v={vid_id}" if vid_id else url_or_query
        )
        chan = info.get("channel") or info.get("uploader") or info.get("uploader_id") or ("@tiktok" if is_tiktok else "YouTube")
        if is_tiktok and chan and not str(chan).startswith("@"):
            chan = f"@{chan}"
        info_json_path = ""
        try:
            sanitized = ydl.sanitize_info(info)
            safe_name = "".join(c for c in (vid_id or "video") if c.isalnum() or c in "-_") or "video"
            json_file = _INFO_CACHE_DIR / f"{safe_name}.info.json"
            json_file.write_text(json.dumps(sanitized), encoding="utf-8")
            info_json_path = str(json_file)
        except Exception:
            info_json_path = ""

        resolved = {
            "id": vid_id,
            "title": info.get("title") or ("TikTok Video" if is_tiktok else "YouTube Video"),
            "channel": chan,
            "duration": dur,
            "duration_str": format_duration(dur),
            "url": webpage,
            "stream_url": info.get("url") or "",
            "http_headers": info.get("http_headers") or {},
            "info_json_path": info_json_path,
            "thumbnail": info.get("thumbnail") or (f"https://i.ytimg.com/vi/{vid_id}/hqdefault.jpg" if (vid_id and not is_tiktok) else ""),
            "is_live": bool(info.get("is_live")),
            "is_tiktok": is_tiktok,
        }

    with _CACHE_LOCK:
        _RESOLVE_CACHE[cache_key] = (time.monotonic(), dict(resolved))
        if webpage:
            _RESOLVE_CACHE[webpage.lower()] = (time.monotonic(), dict(resolved))
    return resolved


async def search_youtube(query: str, limit: int = 8) -> List[Dict[str, Any]]:
    return await asyncio.to_thread(_search_sync, query, limit)


async def resolve_video(url_or_query: str, cookies_browser: str = "none", cookies_file: str = "") -> Dict[str, Any]:
    return await asyncio.to_thread(_resolve_meta_sync, url_or_query, cookies_browser, cookies_file)


def _suggest_sync(query: str, limit: int = 6) -> List[str]:
    q = query.strip()
    if not q:
        return []
    key = f"{limit}:{q.lower()}"
    with _CACHE_LOCK:
        _prune_cache(_SUGGEST_CACHE, _SEARCH_TTL_SEC, max_entries=48)
        hit = _SUGGEST_CACHE.get(key)
        if hit and (time.monotonic() - hit[0]) <= _SEARCH_TTL_SEC:
            return list(hit[1])

    url = (
        "https://suggestqueries.google.com/complete/search?client=firefox&ds=yt&hl=vi&q="
        + urllib.parse.quote(q)
    )
    suggestions: List[str] = []
    try:
        req = urllib.request.Request(url, headers={"User-Agent": "Mozilla/5.0"})
        with urllib.request.urlopen(req, timeout=2.5) as resp:
            data = json.loads(resp.read().decode("utf-8", errors="ignore"))
            if isinstance(data, list) and len(data) > 1 and isinstance(data[1], list):
                for s in data[1]:
                    txt = str(s).strip()
                    if txt and txt.lower() != q.lower() and txt not in suggestions:
                        suggestions.append(txt)
                        if len(suggestions) >= limit:
                            break
    except Exception:
        pass

    if suggestions:
        with _CACHE_LOCK:
            _SUGGEST_CACHE[key] = (time.monotonic(), list(suggestions))
    return suggestions


async def suggest_youtube(query: str, limit: int = 6) -> List[str]:
    return await asyncio.to_thread(_suggest_sync, query, limit)


def invalidate_recommend_cache() -> None:
    with _CACHE_LOCK:
        _RECOMMEND_CACHE.clear()


def invalidate_resolve_cache(url_or_id: str) -> None:
    key = (url_or_id or "").strip().lower()
    if not key:
        return
    paths_to_remove: List[str] = []
    with _CACHE_LOCK:
        to_pop = []
        for k, (_, info) in _RESOLVE_CACHE.items():
            if (
                k == key
                or str(info.get("url") or "").strip().lower() == key
                or str(info.get("id") or "").strip().lower() == key
            ):
                to_pop.append(k)
                ij = str(info.get("info_json_path") or "")
                if ij:
                    paths_to_remove.append(ij)
        for k in to_pop:
            _RESOLVE_CACHE.pop(k, None)
    for ij in paths_to_remove:
        try:
            Path(ij).unlink(missing_ok=True)
        except Exception:
            pass


def _seed_to_query(seed: Dict[str, Any]) -> str:
    title = str(seed.get("title") or "")
    channel = str(seed.get("channel") or "").strip()
    cleaned = re.sub(r"[\(\[\|].*?[\)\]]", " ", title)
    cleaned = re.sub(r"\b(official|mv|lyrics|lyric|video|hd|4k|audio)\b", " ", cleaned, flags=re.IGNORECASE)
    words = [w for w in re.split(r"\s+", cleaned) if len(w) > 1][:4]
    if channel and channel.lower() != "youtube":
        if words:
            return f"{channel} {' '.join(words[:3])}".strip()
        return channel
    return " ".join(words).strip() or title[:40]


def _recommend_sync(seeds: List[Dict[str, Any]], limit: int = 10) -> List[Dict[str, Any]]:
    queries: List[str] = []
    watched_ids = set()
    for s in seeds:
        vid = str(s.get("id") or "")
        if vid:
            watched_ids.add(vid)
        q = _seed_to_query(s)
        if q and q.lower() not in [x.lower() for x in queries]:
            queries.append(q)
        if len(queries) >= 2:
            break

    if not queries:
        queries = ["nhạc trẻ remix hot", "nhạc chill hay nhất"]

    cache_key = "|".join(q.lower() for q in queries) + f":{limit}"
    with _CACHE_LOCK:
        _prune_cache(_RECOMMEND_CACHE, _RECOMMEND_TTL_SEC, max_entries=8)
        hit = _RECOMMEND_CACHE.get(cache_key)
        if hit and (time.monotonic() - hit[0]) <= _RECOMMEND_TTL_SEC:
            return [dict(item) for item in hit[1]]

    buckets: List[List[Dict[str, Any]]] = []
    with ThreadPoolExecutor(max_workers=len(queries)) as pool:
        futs = [pool.submit(_search_sync, q, 6) for q in queries]
        for fut in futs:
            try:
                buckets.append(fut.result(timeout=6.0))
            except Exception:
                buckets.append([])

    merged: List[Dict[str, Any]] = []
    seen = set()
    # Interleave fresh related videos first
    max_len = max((len(b) for b in buckets), default=0)
    for idx in range(max_len):
        for b in buckets:
            if idx >= len(b):
                continue
            item = b[idx]
            vid = item.get("id") or item.get("url")
            if not vid or vid in seen or vid in watched_ids:
                continue
            seen.add(vid)
            merged.append(dict(item))
            if len(merged) >= limit:
                break
        if len(merged) >= limit:
            break

    # If still short, append top frequently watched items as quick replays
    if len(merged) < limit:
        for s in seeds:
            vid = s.get("id") or s.get("url")
            if vid and vid not in seen:
                seen.add(vid)
                merged.append(dict(s))
                if len(merged) >= limit:
                    break

    if merged:
        with _CACHE_LOCK:
            _RECOMMEND_CACHE[cache_key] = (time.monotonic(), [dict(item) for item in merged])
    return merged


async def recommend_videos(seeds: List[Dict[str, Any]], limit: int = 10) -> List[Dict[str, Any]]:
    return await asyncio.to_thread(_recommend_sync, seeds, limit)


RADIO_STATIONS: List[Dict[str, Any]] = [
    {"id": "radio:vov1", "title": "VOV1 - Thời sự", "channel": "Đài Tiếng nói Việt Nam", "duration": 0, "duration_str": "LIVE", "url": "https://audio-lss.vov.vn/live/vov1.m3u8", "is_live": True},
    {"id": "radio:vov2", "title": "VOV2 - Văn hóa", "channel": "Đài Tiếng nói Việt Nam", "duration": 0, "duration_str": "LIVE", "url": "https://audio-lss.vov.vn/live/vov2.m3u8", "is_live": True},
    {"id": "radio:vov3", "title": "VOV3 - Âm nhạc", "channel": "Đài Tiếng nói Việt Nam", "duration": 0, "duration_str": "LIVE", "url": "https://audio-lss.vov.vn/live/vov3.m3u8", "is_live": True},
    {"id": "radio:sonata", "title": "VOV Sonata", "channel": "Nhạc cổ điển & giao hưởng", "duration": 0, "duration_str": "LIVE", "url": "https://audio-lss.vov.vn/live/sonata.m3u8", "is_live": True},
    {"id": "radio:gthn", "title": "VOV Giao thông Hà Nội", "channel": "FM 91MHz", "duration": 0, "duration_str": "LIVE", "url": "https://str.vov.gov.vn/vovlive/vovGTHN.sdp_aac/playlist.m3u8", "is_live": True},
    {"id": "radio:gthcm", "title": "VOV Giao thông TP.HCM", "channel": "FM 91MHz", "duration": 0, "duration_str": "LIVE", "url": "https://str.vov.gov.vn/vovlive/vovGTHCM.sdp_aac/playlist.m3u8", "is_live": True},
    {"id": "radio:gtmk", "title": "VOV Giao thông Mekong", "channel": "FM 90MHz", "duration": 0, "duration_str": "LIVE", "url": "https://str.vov.gov.vn/vovlive/vovgtMeKong.sdp_aac/playlist.m3u8", "is_live": True},
]


def get_radio_stations() -> List[Dict[str, Any]]:
    return [dict(s) for s in RADIO_STATIONS]


def find_radio_station(url_or_id: str) -> Optional[Dict[str, Any]]:
    for s in RADIO_STATIONS:
        if s["id"] == url_or_id or s["url"] == url_or_id:
            return dict(s)
    return None


def _fetch_sponsor_sync(vid: str) -> List[Tuple[float, float]]:
    if not vid or vid.startswith("radio:") or len(vid) != 11:
        return []
    cats = ["sponsor", "selfpromo", "interaction"]
    q = urllib.parse.urlencode([("videoID", vid)] + [("category", c) for c in cats])
    url = f"https://sponsor.ajay.app/api/skipSegments?{q}"
    try:
        req = urllib.request.Request(url, headers={"User-Agent": "ESP32YouTubeServer/1.0"})
        with urllib.request.urlopen(req, timeout=3.0) as resp:
            data = json.loads(resp.read().decode("utf-8", errors="ignore"))
        out: List[Tuple[float, float]] = []
        for x in data:
            if x.get("actionType", "skip") != "skip":
                continue
            seg = x.get("segment") or (0, 0)
            a, b = float(seg[0]), float(seg[1])
            if b - a >= 3.0:
                out.append((a, b))
        merged: List[Tuple[float, float]] = []
        for a, b in sorted(out):
            if merged and a <= merged[-1][1] + 1.0:
                merged[-1] = (merged[-1][0], max(merged[-1][1], b))
            else:
                merged.append((a, b))
        return merged
    except Exception:
        return []


async def fetch_sponsor_segments(vid: str) -> List[Tuple[float, float]]:
    return await asyncio.to_thread(_fetch_sponsor_sync, vid)


def build_audio_filter(norm: bool = True) -> str:
    if norm:
        return "highpass=f=60,dynaudnorm=f=250:g=15:p=0.9:m=6:r=0.25,aresample=async=1:first_pts=0,volume=0.84,alimiter=limit=0.88:attack=3:release=40"
    return "highpass=f=60,aresample=async=1:first_pts=0,volume=0.84,alimiter=limit=0.88:attack=3:release=40"


def build_video_filter(scale_mode: str, portrait: bool = False) -> str:
    w, h = (240, 320) if portrait else (320, 240)
    if scale_mode == "stretch":
        return f"scale={w}:{h}:flags=lanczos,setsar=1,unsharp=3:3:0.30:3:3:0.0"
    if scale_mode == "crop":
        return f"scale={w}:{h}:force_original_aspect_ratio=increase:flags=lanczos,crop={w}:{h},setsar=1,unsharp=3:3:0.30:3:3:0.0"
    return f"scale={w}:{h}:force_original_aspect_ratio=decrease:flags=lanczos,setsar=1,unsharp=3:3:0.30:3:3:0.0"


_HTTP_RECONNECT_ARGS: Tuple[str, ...] = (
    "-reconnect", "1",
    "-reconnect_streamed", "1",
    "-reconnect_on_network_error", "1",
    "-reconnect_on_http_error", "4xx,5xx",
    "-reconnect_delay_max", "5",
    "-rw_timeout", "15000000",
)

_YTDLP_RETRY_ARGS: Tuple[str, ...] = (
    "--retries", "10",
    "--fragment-retries", "10",
    "--socket-timeout", "15",
)


async def spawn_audio_only_pipeline(
    source_url: str,
    start_sec: float = 0.0,
    is_live: bool = False,
    stream_url: str = "",
    http_headers: Optional[Dict[str, str]] = None,
    info_json_path: str = "",
    norm: bool = True,
) -> Tuple[Optional[asyncio.subprocess.Process], asyncio.subprocess.Process]:
    ytdlp_bin = shutil.which("yt-dlp") or "yt-dlp"
    ffmpeg_bin = shutil.which("ffmpeg") or "ffmpeg"
    af = build_audio_filter(norm)

    if is_live or ".m3u8" in source_url:
        ff_cmd = [
            ffmpeg_bin,
            "-hide_banner", "-loglevel", "error",
            *_HTTP_RECONNECT_ARGS,
            "-i", source_url,
            "-vn",
            "-ac", "1",
            "-ar", "22050",
            "-af", af,
            "-acodec", "pcm_s16le",
            "-f", "s16le",
            "pipe:1",
        ]
        ff_proc = await asyncio.create_subprocess_exec(
            *ff_cmd,
            stdin=asyncio.subprocess.DEVNULL,
            stdout=asyncio.subprocess.PIPE,
            stderr=asyncio.subprocess.PIPE,
        )
        return None, ff_proc

    use_direct = (
        bool(stream_url)
        and ".m3u8" not in stream_url
        and "/manifest/" not in stream_url
    )
    if use_direct:
        hdr_args: List[str] = []
        if http_headers:
            hdr_blob = "".join(f"{k}: {v}\r\n" for k, v in http_headers.items())
            if hdr_blob:
                hdr_args = ["-headers", hdr_blob]
        seek_args = ["-ss", f"{start_sec:.2f}"] if start_sec > 0.5 else []
        ff_cmd = [
            ffmpeg_bin,
            "-hide_banner", "-loglevel", "error",
            *hdr_args,
            *_HTTP_RECONNECT_ARGS,
            "-probesize", "65536",
            "-analyzeduration", "250000",
            *seek_args,
            "-i", stream_url,
            "-vn",
            "-ac", "1",
            "-ar", "22050",
            "-af", af,
            "-acodec", "pcm_s16le",
            "-f", "s16le",
            "pipe:1",
        ]
        ff_proc = await asyncio.create_subprocess_exec(
            *ff_cmd,
            stdin=asyncio.subprocess.DEVNULL,
            stdout=asyncio.subprocess.PIPE,
            stderr=asyncio.subprocess.PIPE,
        )
        return None, ff_proc

    yt_source_args = (
        ["--load-info-json", info_json_path]
        if (info_json_path and Path(info_json_path).is_file())
        else [source_url]
    )
    yt_cmd = [
        ytdlp_bin,
        "--no-playlist",
        "--no-part",
        "--quiet",
        "--no-warnings",
        *_YTDLP_RETRY_ARGS,
        "--http-chunk-size", "2M",
        "-f", "bestaudio[ext=m4a]/bestaudio/best[height<=480]",
        "-o", "-",
        *yt_source_args,
    ]
    yt_proc = await asyncio.create_subprocess_exec(
        *yt_cmd,
        stdout=asyncio.subprocess.PIPE,
        stderr=asyncio.subprocess.PIPE,
    )
    seek_args = ["-ss", f"{start_sec:.2f}"] if start_sec > 0.5 else []
    ff_cmd = [
        ffmpeg_bin,
        "-hide_banner", "-loglevel", "error",
        "-probesize", "65536",
        "-analyzeduration", "250000",
        "-i", "pipe:0",
        *seek_args,
        "-vn",
        "-ac", "1",
        "-ar", "22050",
        "-af", af,
        "-acodec", "pcm_s16le",
        "-f", "s16le",
        "pipe:1",
    ]
    ff_proc = await asyncio.create_subprocess_exec(
        *ff_cmd,
        stdin=asyncio.subprocess.PIPE,
        stdout=asyncio.subprocess.PIPE,
        stderr=asyncio.subprocess.PIPE,
    )
    return yt_proc, ff_proc


async def spawn_local_avi_pipeline(
    local_path: str,
    scale_mode: str,
    target_fps: int,
    jpeg_quality: int,
    start_sec: float = 0.0,
    norm: bool = True,
    portrait: bool = True,
) -> Tuple[Optional[asyncio.subprocess.Process], asyncio.subprocess.Process]:
    ffmpeg_bin = shutil.which("ffmpeg") or "ffmpeg"
    af = build_audio_filter(norm)
    vf = build_video_filter(scale_mode, portrait=portrait)
    seek_args = ["-ss", f"{start_sec:.2f}"] if start_sec > 0.5 else []
    ff_cmd = [
        ffmpeg_bin,
        "-hide_banner", "-loglevel", "error",
        "-probesize", "32768",
        "-analyzeduration", "100000",
        *seek_args,
        "-i", local_path,
        "-vf", vf,
        "-sws_flags", "fast_bilinear",
        "-pix_fmt", "yuvj420p",
        "-r", str(target_fps),
        "-fps_mode", "cfr",
        "-vcodec", "mjpeg",
        "-q:v", str(jpeg_quality),
        "-ac", "1",
        "-ar", "22050",
        "-af", af,
        "-acodec", "pcm_s16le",
        "-f", "avi",
        "pipe:1",
    ]
    ff_proc = await asyncio.create_subprocess_exec(
        *ff_cmd,
        stdin=asyncio.subprocess.DEVNULL,
        stdout=asyncio.subprocess.PIPE,
        stderr=asyncio.subprocess.PIPE,
    )
    return None, ff_proc


async def spawn_yt_avi_pipeline(
    youtube_url: str,
    scale_mode: str,
    target_fps: int,
    jpeg_quality: int,
    start_sec: float = 0.0,
    stream_url: str = "",
    http_headers: Optional[Dict[str, str]] = None,
    info_json_path: str = "",
    norm: bool = True,
    portrait: bool = False,
    cookies_browser: str = "none",
    cookies_file: str = "",
) -> Tuple[Optional[asyncio.subprocess.Process], asyncio.subprocess.Process]:
    ytdlp_bin = shutil.which("yt-dlp") or "yt-dlp"
    ffmpeg_bin = shutil.which("ffmpeg") or "ffmpeg"
    af = build_audio_filter(norm)
    vf = build_video_filter(scale_mode, portrait=portrait)

    use_direct = (
        (start_sec > 1.0 or portrait)
        and bool(stream_url)
        and ".m3u8" not in stream_url
        and "/manifest/" not in stream_url
    )

    if use_direct:
        hdr_args: List[str] = []
        if http_headers:
            hdr_blob = "".join(f"{k}: {v}\r\n" for k, v in http_headers.items())
            if hdr_blob:
                hdr_args = ["-headers", hdr_blob]
        seek_args = ["-ss", f"{start_sec:.2f}"] if start_sec > 0.5 else []
        ff_cmd = [
            ffmpeg_bin,
            "-hide_banner", "-loglevel", "error",
            *hdr_args,
            *_HTTP_RECONNECT_ARGS,
            "-probesize", "65536",
            "-analyzeduration", "250000",
            *seek_args,
            "-i", stream_url,
            "-vf", vf,
            "-pix_fmt", "yuvj420p",
            "-r", str(target_fps),
            "-fps_mode", "cfr",
            "-vcodec", "mjpeg",
            "-q:v", str(jpeg_quality),
            "-ac", "1",
            "-ar", "22050",
            "-af", af,
            "-acodec", "pcm_s16le",
            "-f", "avi",
            "pipe:1",
        ]
        ff_proc = await asyncio.create_subprocess_exec(
            *ff_cmd,
            stdin=asyncio.subprocess.DEVNULL,
            stdout=asyncio.subprocess.PIPE,
            stderr=asyncio.subprocess.PIPE,
        )
        return None, ff_proc

    yt_source_args = (
        ["--load-info-json", info_json_path]
        if (info_json_path and Path(info_json_path).is_file())
        else [youtube_url]
    )
    cookie_args: List[str] = []
    if not (info_json_path and Path(info_json_path).is_file()):
        if cookies_file and Path(cookies_file).is_file():
            cookie_args = ["--cookies", cookies_file]
        elif cookies_browser == "firefox":
            cookie_args = ["--cookies-from-browser", "firefox"]
    yt_fmt = (
        "best[width<=576][ext=mp4]/best[ext=mp4]/best"
        if portrait
        else "best[height<=480][ext=mp4]/best[height<=480]/best"
    )
    yt_cmd = [
        ytdlp_bin,
        "--no-playlist",
        "--no-part",
        "--quiet",
        "--no-warnings",
        *_YTDLP_RETRY_ARGS,
        *cookie_args,
        "--http-chunk-size", "2M",
        "-f", yt_fmt,
        "-o", "-",
        *yt_source_args,
    ]
    yt_proc = await asyncio.create_subprocess_exec(
        *yt_cmd,
        stdout=asyncio.subprocess.PIPE,
        stderr=asyncio.subprocess.PIPE,
    )

    seek_args = ["-ss", f"{start_sec:.2f}"] if start_sec > 0.5 else []
    ff_cmd = [
        ffmpeg_bin,
        "-hide_banner", "-loglevel", "error",
        "-probesize", "65536",
        "-analyzeduration", "250000",
        "-i", "pipe:0",
        *seek_args,
        "-vf", vf,
        "-pix_fmt", "yuvj420p",
        "-r", str(target_fps),
        "-fps_mode", "cfr",
        "-vcodec", "mjpeg",
        "-q:v", str(jpeg_quality),
        "-ac", "1",
        "-ar", "22050",
        "-af", af,
        "-acodec", "pcm_s16le",
        "-f", "avi",
        "pipe:1",
    ]
    ff_proc = await asyncio.create_subprocess_exec(
        *ff_cmd,
        stdin=asyncio.subprocess.PIPE,
        stdout=asyncio.subprocess.PIPE,
        stderr=asyncio.subprocess.PIPE,
    )
    return yt_proc, ff_proc


async def spawn_local_avi_pipeline(
    local_path: str,
    scale_mode: str,
    target_fps: int,
    jpeg_quality: int,
    start_sec: float = 0.0,
    norm: bool = True,
    portrait: bool = True,
) -> Tuple[Optional[asyncio.subprocess.Process], asyncio.subprocess.Process]:
    ffmpeg_bin = shutil.which("ffmpeg") or "ffmpeg"
    af = build_audio_filter(norm)
    vf = build_video_filter(scale_mode, portrait=portrait)
    seek_args = ["-ss", f"{start_sec:.2f}"] if start_sec > 0.5 else []
    ff_cmd = [
        ffmpeg_bin,
        "-hide_banner", "-loglevel", "error",
        "-probesize", "32768",
        "-analyzeduration", "100000",
        *seek_args,
        "-i", local_path,
        "-vf", vf,
        "-sws_flags", "fast_bilinear",
        "-pix_fmt", "yuvj420p",
        "-r", str(target_fps),
        "-fps_mode", "cfr",
        "-vcodec", "mjpeg",
        "-q:v", str(jpeg_quality),
        "-ac", "1",
        "-ar", "22050",
        "-af", af,
        "-acodec", "pcm_s16le",
        "-f", "avi",
        "pipe:1",
    ]
    ff_proc = await asyncio.create_subprocess_exec(
        *ff_cmd,
        stdin=asyncio.subprocess.DEVNULL,
        stdout=asyncio.subprocess.PIPE,
        stderr=asyncio.subprocess.PIPE,
    )
    return None, ff_proc


_THUMB_CACHE: Dict[Tuple[int, str], bytes] = {}
_THUMB_LOCK = threading.Lock()


def _fetch_thumbnail_sync(vid: str, kind: int = 0) -> Optional[bytes]:
    if not vid or vid.startswith("radio:") or len(vid) != 11 or Image is None:
        return None
    key = (kind, vid)
    with _THUMB_LOCK:
        hit = _THUMB_CACHE.get(key)
        if hit:
            return hit

    url = f"https://i.ytimg.com/vi/{vid}/mqdefault.jpg"
    try:
        req = urllib.request.Request(url, headers={"User-Agent": "Mozilla/5.0"})
        with urllib.request.urlopen(req, timeout=4.0) as resp:
            raw = resp.read()
        im = Image.open(io.BytesIO(raw)).convert("RGB")
        if kind == 1:
            # 66x66 square cover art for Music Mode
            im = ImageOps.fit(im, (66, 66), method=Image.Resampling.LANCZOS)
            q = 82
        else:
            # 64x36 16:9 thumbnail for video lists
            im = ImageOps.fit(im, (64, 36), method=Image.Resampling.LANCZOS)
            q = 80
        out = io.BytesIO()
        im.save(out, format="JPEG", quality=q, optimize=False, progressive=False)
        data = out.getvalue()
        if len(data) > 12000:
            return None
        with _THUMB_LOCK:
            if len(_THUMB_CACHE) > 200:
                for k in list(_THUMB_CACHE.keys())[:50]:
                    _THUMB_CACHE.pop(k, None)
            _THUMB_CACHE[key] = data
        return data
    except Exception:
        return None


async def fetch_thumbnail_jpeg(vid: str, kind: int = 0) -> Optional[bytes]:
    return await asyncio.to_thread(_fetch_thumbnail_sync, vid, kind)
