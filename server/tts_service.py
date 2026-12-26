import asyncio
from collections import OrderedDict
import contextlib
import shutil
import threading
import urllib.parse
import urllib.request
from typing import List, Tuple

_CACHE_LOCK = threading.Lock()
_TTS_CACHE: "OrderedDict[Tuple[str, str], bytes]" = OrderedDict()
_MAX_TTS_CACHE = 128
_ALLOWED_LANGS = {"zh-CN", "zh-TW", "vi", "en"}


def _split_tts_chunks(text: str, max_len: int = 160) -> List[str]:
    clean = " ".join((text or "").split())[:220].strip()
    if not clean:
        return []
    if len(clean) <= max_len:
        return [clean]

    chunks: List[str] = []
    pos = 0
    n = len(clean)
    while pos < n:
        end = min(n, pos + max_len)
        if end < n:
            split_at = -1
            for sep in ("。", "！", "？", ".", "!", "?", "，", ",", ";", " "):
                idx = clean.rfind(sep, pos, end)
                if idx > pos + 20:
                    split_at = idx + 1
                    break
            if split_at > pos:
                end = split_at
        part = clean[pos:end].strip()
        if part:
            chunks.append(part)
        pos = end
    return chunks


def _fetch_tts_mp3_sync(text: str, lang: str = "zh-CN") -> bytes:
    tl = lang if lang in _ALLOWED_LANGS else "zh-CN"
    chunks = _split_tts_chunks(text, max_len=160)
    if not chunks:
        return b""

    out = bytearray()
    for part in chunks:
        url = (
            "https://translate.google.com/translate_tts?ie=UTF-8"
            f"&tl={urllib.parse.quote(tl)}&client=tw-ob&q={urllib.parse.quote(part)}"
        )
        req = urllib.request.Request(
            url,
            headers={
                "User-Agent": (
                    "Mozilla/5.0 (Windows NT 10.0; Win64; x64) "
                    "AppleWebKit/537.36 (KHTML, like Gecko) Chrome/126.0.0.0 Safari/537.36"
                ),
                "Referer": "https://translate.google.com/",
            },
        )
        try:
            with urllib.request.urlopen(req, timeout=5.0) as resp:
                data = resp.read()
                if data:
                    out.extend(data)
        except Exception as exc:
            print(f"[TTS] Fetch error ({tl}): {exc}")
            if not out:
                return b""
    return bytes(out)


async def synthesize_tts_pcm(text: str, lang: str = "zh-CN") -> bytes:
    clean = " ".join((text or "").split())[:220].strip()
    tl = lang if lang in _ALLOWED_LANGS else "zh-CN"
    if not clean:
        return b""

    key = (tl, clean)
    with _CACHE_LOCK:
        cached = _TTS_CACHE.get(key)
        if cached is not None:
            _TTS_CACHE.move_to_end(key)
            return cached

    mp3_bytes = await asyncio.to_thread(_fetch_tts_mp3_sync, clean, tl)
    if not mp3_bytes:
        return b""

    ffmpeg_bin = shutil.which("ffmpeg") or "ffmpeg"
    proc = await asyncio.create_subprocess_exec(
        ffmpeg_bin,
        "-hide_banner", "-loglevel", "error",
        "-f", "mp3",
        "-i", "pipe:0",
        "-ac", "1",
        "-ar", "22050",
        "-af", "volume=1.15,alimiter=limit=0.92:attack=3:release=40",
        "-acodec", "pcm_s16le",
        "-f", "s16le",
        "pipe:1",
        stdin=asyncio.subprocess.PIPE,
        stdout=asyncio.subprocess.PIPE,
        stderr=asyncio.subprocess.PIPE,
    )
    try:
        stdout_data, stderr_data = await asyncio.wait_for(proc.communicate(mp3_bytes), timeout=8.0)
    except asyncio.TimeoutError:
        with contextlib.suppress(Exception):
            proc.kill()
        print("[TTS] ffmpeg transcode timeout")
        return b""
    except Exception as exc:
        with contextlib.suppress(Exception):
            proc.kill()
        print(f"[TTS] ffmpeg error: {exc}")
        return b""

    if proc.returncode != 0:
        err = (stderr_data or b"").decode(errors="ignore").strip()
        if err:
            print(f"[TTS] ffmpeg exit={proc.returncode}: {err}")
        return b""

    even_len = len(stdout_data) & ~1
    if even_len <= 0:
        return b""
    pcm = stdout_data[:even_len]

    with _CACHE_LOCK:
        _TTS_CACHE[key] = pcm
        _TTS_CACHE.move_to_end(key)
        while len(_TTS_CACHE) > _MAX_TTS_CACHE:
            _TTS_CACHE.popitem(last=False)
    return pcm
