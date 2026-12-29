import argparse
import asyncio
from collections import deque
import contextlib
import ctypes
import hashlib
import ipaddress
import json
import mimetypes
import re
import secrets
import socket
import struct
import sys
import time
from pathlib import Path
from typing import Any, Dict, List, Optional, Set, Tuple
from urllib.parse import parse_qs, unquote, urlparse

try:
    import psutil
except ImportError:
    psutil = None  # type: ignore

from pc_control_service import PcControlService
from storage import Storage
from tiktok_service import TikTokService
from tts_service import synthesize_tts_pcm
from weather_service import get_weather
from youtube_service import (
    fetch_sponsor_segments,
    fetch_thumbnail_jpeg,
    find_radio_station,
    format_duration,
    get_radio_stations,
    invalidate_recommend_cache,
    invalidate_resolve_cache,
    recommend_videos,
    resolve_video,
    search_youtube,
    spawn_audio_only_pipeline,
    spawn_local_avi_pipeline,
    spawn_yt_avi_pipeline,
    suggest_youtube,
)

PROTO_MAGIC = 0x5954
HEADER_STRUCT = struct.Struct("<HBBII")  # magic, type, flags, pts_ms, length
UDP_VIDEO_MAGIC = 0x5644
UDP_VIDEO_STRUCT = struct.Struct("<HHIHH")  # magic, frame_id, pts_ms, total_len, offset
UDP_VIDEO_CHUNK = 1360

# Server -> ESP32
PKT_VIDEO_FRAME = 0x01
PKT_AUDIO_PCM = 0x02
PKT_STREAM_START = 0x03
PKT_STREAM_END = 0x04
PKT_SEARCH_RESULT = 0x05
PKT_HISTORY_DATA = 0x06
PKT_SETTINGS = 0x07
PKT_CONTROL = 0x08
PKT_PING = 0x09
PKT_SUGGEST_DATA = 0x0A
PKT_RECOMMEND_DATA = 0x0B
PKT_WEATHER_DATA = 0x0C
PKT_FAVORITES_DATA = 0x0D
PKT_RADIO_DATA = 0x0E
PKT_THUMB_DATA = 0x0F
PKT_PC_STATS_DATA = 0x10
PKT_PC_APPS_DATA = 0x11
PKT_PC_ACTION_RESP = 0x12
PKT_PC_QUICK_DATA = 0x13
PKT_TTS_PCM = 0x14
PKT_TIKTOK_DATA = 0x15

# ESP32 -> Server
PKT_HELLO = 0x80
PKT_SEARCH_REQ = 0x81
PKT_PLAY_REQ = 0x82
PKT_HISTORY_REQ = 0x83
PKT_STOP_REQ = 0x84
PKT_TELEMETRY = 0x85
PKT_PONG = 0x86
PKT_VOLUME_SET = 0x87
PKT_SEEK_REQ = 0x88
PKT_SUGGEST_REQ = 0x89
PKT_RECOMMEND_REQ = 0x8A
PKT_WEATHER_REQ = 0x8B
PKT_FAVORITES_REQ = 0x8C
PKT_FAV_TOGGLE = 0x8D
PKT_RADIO_REQ = 0x8E
PKT_SETTING_UPDATE = 0x8F
PKT_PC_STATS_REQ = 0x90
PKT_PC_APPS_REQ = 0x91
PKT_PC_APP_EXEC = 0x92
PKT_PC_QUICK_CMD = 0x93
PKT_PC_QUICK_REQ = 0x94
PKT_TTS_REQ = 0x95
PKT_TIKTOK_REQ = 0x96

WEB_DIR = Path(__file__).parent / "web"


def get_lan_ips() -> List[str]:
    ips: List[str] = []
    try:
        s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        s.connect(("8.8.8.8", 80))
        ip = s.getsockname()[0]
        s.close()
        if ip and not ip.startswith("127."):
            ips.append(ip)
    except Exception:
        pass
    try:
        for info in socket.getaddrinfo(socket.gethostname(), None, socket.AF_INET):
            ip = info[4][0]
            if ip and not ip.startswith("127.") and ip not in ips:
                ips.append(ip)
    except Exception:
        pass
    return ips or ["127.0.0.1"]


class UdpDiscoveryProtocol(asyncio.DatagramProtocol):
    def __init__(self, tcp_port: int, hub: Optional["ESPYouTubeHub"] = None) -> None:
        self.tcp_port = tcp_port
        self.hub = hub
        self.transport: Optional[asyncio.DatagramTransport] = None

    def connection_made(self, transport: asyncio.BaseTransport) -> None:
        self.transport = transport  # type: ignore

    def datagram_received(self, data: bytes, addr: Tuple[str, int]) -> None:
        if not self.transport:
            return
        msg = data.decode("utf-8", errors="ignore").strip()
        if msg == "ESPYT_DISCOVER":
            reply = f"ESPYT_SERVER:{self.tcp_port}".encode("utf-8")
            self.transport.sendto(reply, addr)
        elif msg.startswith("ESPYT_COMPANION:") and self.hub is not None:
            parts = msg.split(":", 2)
            ip = (parts[1] if len(parts) > 1 and parts[1] else addr[0]).strip()
            if ip and not ip.startswith("127.") and ip != self.hub.companion_ip:
                self.hub.companion_ip = ip
                print(f"[COMPANION] Linked N16R8 at {ip}")


class ESPYouTubeHub:
    def __init__(self, tcp_port: int = 8888, udp_port: int = 8889) -> None:
        self.tcp_port = tcp_port
        self.udp_port = udp_port
        self.storage = Storage()
        self.pc_control = PcControlService()
        self.tiktok = TikTokService()
        self._sync_tk_profile()

        self.esp_reader: Optional[asyncio.StreamReader] = None
        self.esp_writer: Optional[asyncio.StreamWriter] = None
        self.esp_addr: str = ""
        self.esp_info: Dict[str, Any] = {}
        self.esp_udp_video_port: int = 0
        self.esp_tx_lock = asyncio.Lock()

        self.udp_video_sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.udp_video_sock.setsockopt(socket.SOL_SOCKET, socket.SO_SNDBUF, 131072)
        self.udp_video_sock.setblocking(False)
        self.udp_frame_seq: int = 0

        # Parallel N16R8 Companion Node (OLED + Offline TTS/Audio mirror, never in video path)
        self.companion_ip: str = ""
        self._companion_udp_sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self._companion_udp_sock.setsockopt(socket.SOL_SOCKET, socket.SO_BROADCAST, 1)
        self._companion_udp_sock.setblocking(False)
        self._last_companion_bcast: float = 0.0
        self._last_companion_probe: float = 0.0
        self._last_pc_stats: Dict[str, Any] = {}

        self.sse_clients: Set[asyncio.Queue] = set()

        # Streaming state
        self.stream_task: Optional[asyncio.Task] = None
        self._thumb_task: Optional[asyncio.Task] = None
        self._tts_task: Optional[asyncio.Task] = None
        self._tts_gen: int = 0
        self._pc_net_prev: Optional[Tuple[float, int, int]] = None
        self._last_pc_apps_sig: Optional[Tuple[Tuple[str, bool], ...]] = None
        self._stream_op_lock = asyncio.Lock()
        self.stream_gen: int = 0
        self.current_video: Optional[Dict[str, Any]] = None
        self.playback_state: str = "idle"  # idle | loading | playing | paused
        self.stream_elapsed_sec: float = 0.0
        self.stream_start_offset_sec: float = 0.0
        self.esp_audio_ms: float = 0.0
        self.esp_audio_rx_t: float = 0.0
        self.in_tiktok_mode: bool = False
        self._tk_skip_streak: int = 0
        self._tk_req_seq: int = 0
        self._last_tk_sig: Optional[Tuple[Any, ...]] = None
        self.esp_audio_playing: bool = False

        # Telemetry
        self.tx_bytes_accum = 0
        self.tx_frames_accum = 0
        self.tx_window_t0 = time.monotonic()
        self.tx_kbps = 0.0
        self.tx_fps = 0.0

        self.esp_telemetry: Dict[str, Any] = {
            "fps": 0.0,
            "rx_kbps": 0.0,
            "audio_buf_pct": 0,
            "av_sync_ms": 0,
            "rssi": 0,
            "free_psram": 0,
            "free_heap": 0,
            "volume": self.storage.settings["volume"],
            "state": "offline",
        }

    def snapshot_state(self) -> Dict[str, Any]:
        return {
            "esp_connected": self.esp_writer is not None and not self.esp_writer.is_closing(),
            "esp_addr": self.esp_addr,
            "esp_info": self.esp_info,
            "playback_state": self.playback_state,
            "elapsed_sec": round(self.stream_elapsed_sec, 1),
            "current_video": {
                **{
                    k: v for k, v in (self.current_video or {}).items()
                    if k not in ("video_url", "audio_url", "stream_url", "http_headers", "info_json_path", "ydl")
                },
                "is_fav": self.storage.is_favorite(str((self.current_video or {}).get("id") or "")),
            } if self.current_video else None,
            "fav_count": len(self.storage.favorites),
            "hist_count": len(self.storage.history),
            "settings": self.storage.public_settings(),
            "telemetry": {
                **self.esp_telemetry,
                "tx_kbps": round(self.tx_kbps, 1),
                "tx_fps": round(self.tx_fps, 1),
            },
            "history_count": len(self.storage.history),
        }

    def notify_sse_json(self, event_name: str, obj: Any) -> None:
        if not self.sse_clients:
            return
        payload = json.dumps(obj, ensure_ascii=False)
        for q in list(self.sse_clients):
            if q.full():
                try:
                    q.get_nowait()
                except asyncio.QueueEmpty:
                    pass
            try:
                q.put_nowait((event_name, payload))
            except asyncio.QueueFull:
                pass

    def notify_sse(self, event_name: str = "state") -> None:
        if not self.sse_clients:
            return
        self.notify_sse_json(event_name, self.snapshot_state())

    async def broadcast_pc_apps(self, apps: Optional[List[Dict[str, Any]]] = None) -> List[Dict[str, Any]]:
        if apps is None:
            apps = await asyncio.to_thread(self.pc_control.list_apps_with_status)
        self._last_pc_apps_sig = tuple((a["id"], bool(a["running"])) for a in apps)
        if self.esp_writer is not None and not self.esp_writer.is_closing():
            esp_apps = [
                {"id": a["id"], "name": a["name"], "sub": a["sub"], "kind": a["kind"], "running": a["running"]}
                for a in apps
            ]
            await self.send_json(PKT_PC_APPS_DATA, {"apps": esp_apps})
        self.notify_sse_json("pc_apps", {"apps": apps})
        return apps

    async def broadcast_pc_quick(self, quick: Optional[List[Dict[str, str]]] = None) -> List[Dict[str, str]]:
        if quick is None:
            quick = self.pc_control.list_quick_commands()
        if self.esp_writer is not None and not self.esp_writer.is_closing():
            await self.send_json(PKT_PC_QUICK_DATA, {"quick": quick})
        self.notify_sse_json("pc_quick", {"quick": quick})
        return quick

    async def pc_apps_watcher(self) -> None:
        while True:
            await asyncio.sleep(0.6)
            esp_online = self.esp_writer is not None and not self.esp_writer.is_closing()
            if not self.sse_clients and not esp_online:
                continue
            try:
                apps = await asyncio.to_thread(self.pc_control.list_apps_with_status)
                sig = tuple((a["id"], bool(a["running"])) for a in apps)
                if self._last_pc_apps_sig is not None and sig != self._last_pc_apps_sig:
                    await self.broadcast_pc_apps(apps)
                else:
                    self._last_pc_apps_sig = sig
            except Exception as exc:
                print(f"[PC] Apps watcher error: {exc}")

    async def _push_initial_pc_state(self) -> None:
        try:
            await self.send_json(PKT_PC_QUICK_DATA, {"quick": self.pc_control.list_quick_commands()})
            apps = await asyncio.to_thread(self.pc_control.list_apps_with_status)
            self._last_pc_apps_sig = tuple((a["id"], bool(a["running"])) for a in apps)
            esp_apps = [
                {"id": a["id"], "name": a["name"], "sub": a["sub"], "kind": a["kind"], "running": a["running"]}
                for a in apps
            ]
            await self.send_json(PKT_PC_APPS_DATA, {"apps": esp_apps})
        except Exception as exc:
            print(f"[PC] Initial sync error: {exc}")

    async def send_udp_video_frame(self, jpg: bytes, pts_ms: int) -> bool:
        if not self.esp_addr or self.esp_udp_video_port <= 0:
            return await self.send_packet(PKT_VIDEO_FRAME, jpg, pts_ms)
        total_len = len(jpg)
        if total_len == 0 or total_len > 36864:
            return True
        self.udp_frame_seq = (self.udp_frame_seq + 1) & 0xFFFF
        fid = self.udp_frame_seq
        target = (self.esp_addr, self.esp_udp_video_port)
        sent_chunks = 0
        frame_ok = True
        for off in range(0, total_len, UDP_VIDEO_CHUNK):
            chunk = jpg[off : off + UDP_VIDEO_CHUNK]
            pkt = UDP_VIDEO_STRUCT.pack(UDP_VIDEO_MAGIC, fid, pts_ms & 0xFFFFFFFF, total_len, off) + chunk
            try:
                self.udp_video_sock.sendto(pkt, target)
                self.tx_bytes_accum += len(pkt)
            except Exception:
                frame_ok = False
                break
            sent_chunks += 1
            if (sent_chunks % 3) == 0 and (off + UDP_VIDEO_CHUNK) < total_len:
                await asyncio.sleep(0.001)
        if frame_ok:
            self.tx_frames_accum += 1
        return True

    async def send_packet(self, pkt_type: int, payload: bytes = b"", pts_ms: int = 0, flags: int = 0) -> bool:
        writer = self.esp_writer
        if not writer or writer.is_closing():
            return False
        hdr = HEADER_STRUCT.pack(PROTO_MAGIC, pkt_type, flags & 0xFF, pts_ms & 0xFFFFFFFF, len(payload))
        async with self.esp_tx_lock:
            try:
                if payload:
                    writer.write(hdr + payload)
                else:
                    writer.write(hdr)
                if pkt_type not in (PKT_VIDEO_FRAME, PKT_AUDIO_PCM, PKT_TTS_PCM) or writer.transport.get_write_buffer_size() > 32768:
                    await writer.drain()
                self.tx_bytes_accum += len(hdr) + len(payload)
                if pkt_type == PKT_VIDEO_FRAME:
                    self.tx_frames_accum += 1
                return True
            except Exception:
                return False

    async def send_json(self, pkt_type: int, obj: Any, pts_ms: int = 0) -> bool:
        raw = json.dumps(obj, ensure_ascii=False).encode("utf-8")
        return await self.send_packet(pkt_type, raw, pts_ms)

    async def handle_esp_client(self, reader: asyncio.StreamReader, writer: asyncio.StreamWriter) -> None:
        peer = writer.get_extra_info("peername")
        addr = peer[0] if peer else "unknown"
        sock = writer.get_extra_info("socket")
        if sock:
            with contextlib.suppress(Exception):
                sock.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)

        # Replace any stale ESP32 connection
        if self.esp_writer and not self.esp_writer.is_closing():
            self.esp_writer.close()

        self.esp_reader = reader
        self.esp_writer = writer
        self.esp_addr = addr
        self.esp_udp_video_port = 0
        print(f"[TCP] ESP32-S3 connected from {addr}")

        # Push current settings & weather to newly connected ESP32
        await self.send_json(PKT_SETTINGS, self._settings_payload())
        asyncio.create_task(self._handle_esp_weather())
        self.notify_sse()

        try:
            while True:
                hdr_bytes = await reader.readexactly(HEADER_STRUCT.size)
                magic, pkt_type, _flags, pts_ms, length = HEADER_STRUCT.unpack(hdr_bytes)
                if magic != PROTO_MAGIC or length > 256 * 1024:
                    print(f"[TCP] Invalid packet header magic={magic:#x} len={length}")
                    break
                payload = await reader.readexactly(length) if length > 0 else b""
                await self._dispatch_esp_packet(pkt_type, pts_ms, payload)
        except (asyncio.IncompleteReadError, ConnectionResetError, BrokenPipeError):
            pass
        except Exception as exc:
            print(f"[TCP] Client error: {exc}")
        finally:
            if self.esp_writer is writer:
                self.esp_writer = None
                self.esp_reader = None
                self.esp_addr = ""
                self.esp_telemetry["state"] = "offline"
                self._tts_gen += 1
                if self._tts_task and not self._tts_task.done():
                    self._tts_task.cancel()
                async with self._stream_op_lock:
                    await self._stop_stream_locked(notify_esp=False)
                self.notify_sse()
            with contextlib.suppress(Exception):
                writer.close()
            print(f"[TCP] ESP32-S3 disconnected ({addr})")

    async def _dispatch_esp_packet(self, pkt_type: int, pts_ms: int, payload: bytes) -> None:
        if pkt_type == PKT_TELEMETRY:
            with contextlib.suppress(Exception):
                data = json.loads(payload.decode("utf-8"))
                self.esp_telemetry.update(data)
                pkt_gen = int(data.get("gen", -1))
                if (
                    self.playback_state == "playing"
                    and pkt_gen == self.stream_gen
                    and data.get("playing")
                    and "audio_ms" in data
                ):
                    self.esp_audio_ms = float(data["audio_ms"])
                    self.esp_audio_rx_t = time.monotonic()
                    self.esp_audio_playing = True
                elif "playing" in data and not data.get("playing"):
                    self.esp_audio_playing = False
            return

        if pkt_type == PKT_PONG:
            return

        if pkt_type == PKT_HELLO:
            with contextlib.suppress(Exception):
                self.esp_info = json.loads(payload.decode("utf-8"))
                self.esp_udp_video_port = int(self.esp_info.get("udp_video_port") or 0)
                if self.esp_udp_video_port > 0:
                    print(f"[NET] Hybrid UDP video enabled -> {self.esp_addr}:{self.esp_udp_video_port}")
                asyncio.create_task(self._push_initial_pc_state())
                self.notify_sse()
            return

        if pkt_type == PKT_SEARCH_REQ:
            data = json.loads(payload.decode("utf-8"))
            query = str(data.get("query", "")).strip()
            if query:
                asyncio.create_task(self._handle_esp_search(query))
            return

        if pkt_type == PKT_HISTORY_REQ:
            hist = self.storage.history[:20]
            await self.send_json(PKT_HISTORY_DATA, {"history": hist})
            self._schedule_list_thumbs(hist)
            return

        if pkt_type == PKT_PLAY_REQ:
            data = json.loads(payload.decode("utf-8"))
            url = data.get("url") or data.get("id") or data.get("title") or ""
            print(f"[ESP->SRV] PKT_PLAY_REQ: {url}")
            if url:
                asyncio.create_task(self._safe_start_play(url))
            return

        if pkt_type == PKT_STOP_REQ:
            self.in_tiktok_mode = False
            await self.stop_stream(notify_esp=False)
            return

        if pkt_type == PKT_VOLUME_SET:
            data = json.loads(payload.decode("utf-8"))
            vol = int(data.get("volume", 75))
            self.storage.save_settings({"volume": vol})
            self.esp_telemetry["volume"] = self.storage.settings["volume"]
            self.notify_sse()
            return

        if pkt_type == PKT_SEEK_REQ:
            data = json.loads(payload.decode("utf-8"))
            seek_sec = max(0.0, float(data.get("seek_sec", 0)))
            print(f"[ESP->SRV] PKT_SEEK_REQ: {seek_sec:.1f}s")
            if self.current_video and self.playback_state in ("playing", "paused", "loading"):
                asyncio.create_task(self._safe_seek(seek_sec))
            return

        if pkt_type == PKT_SUGGEST_REQ:
            data = json.loads(payload.decode("utf-8"))
            query = str(data.get("query", "")).strip()
            open_list = bool(data.get("open_list", False))
            asyncio.create_task(self._handle_esp_suggest(query, open_list))
            return

        if pkt_type == PKT_RECOMMEND_REQ:
            asyncio.create_task(self._handle_esp_recommend())
            return

        if pkt_type == PKT_WEATHER_REQ:
            asyncio.create_task(self._handle_esp_weather())
            return

        if pkt_type == PKT_FAVORITES_REQ:
            favs = self.storage.favorites[:30]
            await self.send_json(PKT_FAVORITES_DATA, {"favorites": favs})
            self._schedule_list_thumbs(favs)
            return

        if pkt_type == PKT_FAV_TOGGLE:
            data = json.loads(payload.decode("utf-8"))
            if not data.get("id") and self.current_video:
                data = dict(self.current_video)
            added, favs = self.storage.toggle_favorite(data)
            print(f"[FAV] {'Added' if added else 'Removed'}: {data.get('title', '')}")
            await self.send_json(PKT_SETTINGS, self._settings_payload())
            await self.send_json(PKT_FAVORITES_DATA, {"favorites": favs[:30], "toast": "Đã thêm yêu thích" if added else "Đã bỏ yêu thích"})
            self.notify_sse()
            return

        if pkt_type == PKT_RADIO_REQ:
            await self.send_json(PKT_RADIO_DATA, {"stations": get_radio_stations()})
            return

        if pkt_type == PKT_SETTING_UPDATE:
            data = json.loads(payload.decode("utf-8"))
            city_before = self.storage.settings.get("city")
            await self.apply_settings(data, allow_auth=True)
            if "city" in data and data["city"] != city_before:
                asyncio.create_task(self._handle_esp_weather(force=True))
            return

        if pkt_type == PKT_PC_STATS_REQ:
            asyncio.create_task(self._handle_esp_pc_stats())
            return

        if pkt_type == PKT_PC_APPS_REQ:
            apps = await asyncio.to_thread(self.pc_control.list_apps_with_status)
            self._last_pc_apps_sig = tuple((a["id"], bool(a["running"])) for a in apps)
            esp_apps = [
                {"id": a["id"], "name": a["name"], "sub": a["sub"], "kind": a["kind"], "running": a["running"]}
                for a in apps
            ]
            await self.send_json(PKT_PC_APPS_DATA, {"apps": esp_apps})
            return

        if pkt_type == PKT_PC_APP_EXEC:
            data = json.loads(payload.decode("utf-8")) if payload else {}
            app_id = str(data.get("id") or "").strip()
            action = str(data.get("action") or "open").strip()
            asyncio.create_task(self._handle_esp_pc_app_exec(app_id, action))
            return

        if pkt_type == PKT_PC_QUICK_CMD:
            data = json.loads(payload.decode("utf-8")) if payload else {}
            cmd = str(data.get("cmd") or "").strip()
            asyncio.create_task(self._handle_esp_pc_quick(cmd))
            return

        if pkt_type == PKT_PC_QUICK_REQ:
            await self.send_json(PKT_PC_QUICK_DATA, {"quick": self.pc_control.list_quick_commands()})
            return

        if pkt_type == PKT_TTS_REQ:
            data = json.loads(payload.decode("utf-8")) if payload else {}
            text = str(data.get("text") or "").strip()[:220]
            lang = str(data.get("lang") or "zh-CN").strip()
            if lang not in ("zh-CN", "zh-TW", "vi", "en"):
                lang = "zh-CN"
            if text:
                if self._tts_task and not self._tts_task.done():
                    self._tts_task.cancel()
                self._tts_gen += 1
                gen = self._tts_gen
                self._tts_task = asyncio.create_task(self._stream_tts(text, lang, gen))
            return

        if pkt_type == PKT_TIKTOK_REQ:
            data = json.loads(payload.decode("utf-8")) if payload else {}
            action = str(data.get("action") or "open").strip().lower()
            asyncio.create_task(self._handle_esp_tiktok(action))
            return

    def _probe_companion_sync(self) -> str:
        with contextlib.suppress(Exception):
            mdns_ip = socket.gethostbyname("n16r8.local")
            if mdns_ip and not mdns_ip.startswith("127."):
                if mdns_ip != self.companion_ip:
                    print(f"[COMPANION] Resolved n16r8.local -> {mdns_ip}")
                self.companion_ip = mdns_ip
                return mdns_ip
        sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        try:
            sock.setsockopt(socket.SOL_SOCKET, socket.SO_BROADCAST, 1)
            sock.settimeout(0.25)
            targets = ["255.255.255.255"]
            for lip in get_lan_ips():
                parts = lip.split(".")
                if len(parts) == 4:
                    sub = f"{parts[0]}.{parts[1]}.{parts[2]}.255"
                    if sub not in targets:
                        targets.append(sub)
            for tgt in targets:
                with contextlib.suppress(Exception):
                    sock.sendto(b"ESPYT_COMPANION_DISCOVER", (tgt, 8896))
            data, addr = sock.recvfrom(128)
            msg = data.decode("utf-8", errors="ignore").strip()
            if msg.startswith("ESPYT_COMPANION:"):
                ip = msg.split(":", 2)[1] or addr[0]
                self.companion_ip = ip
                return ip
        except Exception:
            pass
        finally:
            with contextlib.suppress(Exception):
                sock.close()
        return ""

    async def _stream_tts(self, text: str, lang: str, gen: int) -> None:
        with contextlib.suppress(asyncio.CancelledError):
            pcm = await synthesize_tts_pcm(text, lang)
            if not pcm or gen != self._tts_gen:
                return
            print(f"[TTS] Streaming '{text[:32]}' ({lang}, {len(pcm)}B PCM)")
            chunk_idx = 0
            for off in range(0, len(pcm), 2048):
                if gen != self._tts_gen or self.esp_writer is None or self.esp_writer.is_closing():
                    break
                pts_ms = int((off // 2) * 1000 // 22050)
                flags = 1 if off == 0 else 0
                ok = await self.send_packet(PKT_TTS_PCM, pcm[off : off + 2048], pts_ms, flags=flags)
                if not ok:
                    break
                if chunk_idx >= 5:
                    await asyncio.sleep(0.038)
                chunk_idx += 1

    async def _handle_esp_pc_app_exec(self, app_id: str, action: str) -> None:
        ok, msg, running = await asyncio.to_thread(self.pc_control.exec_app, app_id, action)
        await self.send_json(PKT_PC_ACTION_RESP, {"ok": ok, "msg": msg, "id": app_id, "running": running})
        await self.broadcast_pc_apps()

    async def _handle_esp_pc_quick(self, cmd: str) -> None:
        ok, msg = await asyncio.to_thread(self.pc_control.execute_quick_cmd, cmd)
        await self.send_json(PKT_PC_ACTION_RESP, {"ok": ok, "msg": msg, "id": "", "running": False})

    async def _handle_esp_suggest(self, query: str, open_list: bool = False) -> None:
        suggestions: List[str] = []
        try:
            if query:
                suggestions = await suggest_youtube(query, limit=6)
            else:
                for h in self.storage.history[:6]:
                    t = str(h.get("title", "")).strip()
                    if t and t not in suggestions:
                        suggestions.append(t)
                if not suggestions:
                    suggestions = [
                        "nhạc trẻ remix",
                        "sơn tùng m-tp",
                        "nhạc chill lofi",
                        "bolero trữ tình",
                        "karaoke nhạc sống",
                    ]
        except Exception as exc:
            print(f"[YT] Suggest error: {exc}")
        await self.send_json(
            PKT_SUGGEST_DATA,
            {"query": query, "suggestions": suggestions, "open_list": open_list},
        )

    async def _handle_esp_search(self, query: str) -> None:
        try:
            results = await asyncio.wait_for(search_youtube(query, limit=8), timeout=8.0)
            slim_results = [
                {
                    "id": r.get("id", ""),
                    "title": r.get("title", "Untitled"),
                    "channel": r.get("channel", ""),
                    "duration": r.get("duration", 0),
                    "duration_str": r.get("duration_str", ""),
                    "url": r.get("url", ""),
                }
                for r in results
            ]
            await self.send_json(PKT_SEARCH_RESULT, {"query": query, "results": slim_results})
            self._schedule_list_thumbs(slim_results)
        except Exception as exc:
            print(f"[YT] Search error: {exc}")
            await self.send_json(PKT_SEARCH_RESULT, {"query": query, "results": []})

    async def _handle_esp_recommend(self) -> None:
        try:
            seeds = self.storage.get_top_seeds(limit=3)
            results = await asyncio.wait_for(recommend_videos(seeds, limit=10), timeout=8.0)
            slim_results = [
                {
                    "id": r.get("id", ""),
                    "title": r.get("title", "Untitled"),
                    "channel": r.get("channel", ""),
                    "duration": r.get("duration", 0),
                    "duration_str": r.get("duration_str", ""),
                    "url": r.get("url", ""),
                }
                for r in results
            ]
            await self.send_json(PKT_RECOMMEND_DATA, {"videos": slim_results})
            self._schedule_list_thumbs(slim_results)
        except Exception as exc:
            print(f"[YT] Recommend error: {exc}")
            await self.send_json(PKT_RECOMMEND_DATA, {"videos": []})

    def _schedule_list_thumbs(self, items: List[Dict[str, Any]]) -> None:
        if self._thumb_task and not self._thumb_task.done():
            self._thumb_task.cancel()
        vids = [str(it.get("id") or "") for it in items[:16] if it.get("id")]
        if vids:
            self._thumb_task = asyncio.create_task(self._push_thumbs(vids, kind=0))

    async def _push_thumbs(self, vids: List[str], kind: int = 0) -> None:
        sem = asyncio.Semaphore(4)

        async def _one(vid: str) -> None:
            async with sem:
                data = await fetch_thumbnail_jpeg(vid, kind=kind)
                if not data or self.esp_writer is None or self.esp_writer.is_closing():
                    return
                vid_b = vid.encode("ascii", errors="ignore")[:18]
                payload = bytes([kind & 0xFF, len(vid_b)]) + vid_b + data
                await self.send_packet(PKT_THUMB_DATA, payload, 0)

        with contextlib.suppress(asyncio.CancelledError):
            await asyncio.gather(*(_one(v) for v in vids), return_exceptions=True)

    async def _prewarm_recommend(self) -> None:
        with contextlib.suppress(Exception):
            seeds = self.storage.get_top_seeds(limit=3)
            await recommend_videos(seeds, limit=10)

    def _settings_payload(self) -> Dict[str, Any]:
        cfg = self.storage.esp_settings()
        cfg["fav_count"] = len(self.storage.favorites)
        cfg["hist_count"] = len(self.storage.history)
        return cfg

    async def _handle_esp_weather(self, force: bool = False) -> None:
        try:
            city_pref = str(self.storage.settings.get("city") or "Tự động")
            weather = await asyncio.wait_for(get_weather(city_pref=city_pref, force=force), timeout=6.0)
            await self.send_json(PKT_WEATHER_DATA, weather)
        except Exception as exc:
            print(f"[WEATHER] Fetch error: {exc}")

    def _collect_pc_stats_sync(self) -> Dict[str, Any]:
        host = socket.gethostname()[:18]
        if psutil is None:
            return {"ok": False, "host": host}
        cpu = round(float(psutil.cpu_percent(interval=None)), 1)
        vm = psutil.virtual_memory()
        ram_pct = round(float(vm.percent), 1)
        ram_used = round(vm.used / (1024 ** 3), 1)
        ram_total = round(vm.total / (1024 ** 3), 1)
        try:
            disk_pct = round(float(psutil.disk_usage("C:\\" if sys.platform == "win32" else "/").percent), 1)
        except Exception:
            disk_pct = 0.0
        now = time.monotonic()
        io_c = psutil.net_io_counters()
        down_bps = 0
        up_bps = 0
        if self._pc_net_prev is not None:
            dt = max(0.2, now - self._pc_net_prev[0])
            down_bps = max(0, int((io_c.bytes_recv - self._pc_net_prev[1]) / dt))
            up_bps = max(0, int((io_c.bytes_sent - self._pc_net_prev[2]) / dt))
        self._pc_net_prev = (now, io_c.bytes_recv, io_c.bytes_sent)
        return {
            "ok": True,
            "host": host,
            "cpu": cpu,
            "ram": ram_pct,
            "used": ram_used,
            "total": ram_total,
            "disk": disk_pct,
            "down": down_bps,
            "up": up_bps,
        }

    async def _handle_esp_pc_stats(self) -> None:
        try:
            stats = await asyncio.to_thread(self._collect_pc_stats_sync)
            self._last_pc_stats = dict(stats)
            await self.send_json(PKT_PC_STATS_DATA, stats)
        except Exception as exc:
            print(f"[PC] Stats error: {exc}")

    async def _safe_start_play(self, url_or_query: str) -> None:
        try:
            await self.start_play(url_or_query)
        except Exception as exc:
            print(f"[PLAY] Error starting '{url_or_query}': {exc}")

    async def _safe_seek(self, seek_sec: float) -> None:
        try:
            async with self._stream_op_lock:
                info = self.current_video
                if not info:
                    return
                dur = float(info.get("duration") or 0)
                if dur > 0 and seek_sec >= dur:
                    seek_sec = max(0.0, dur - 2.0)
                await self._stop_stream_locked(notify_esp=False)
                self.stream_gen += 1
                gen = self.stream_gen
                self.playback_state = "loading"
                self.current_video = info
                self.stream_start_offset_sec = seek_sec
                self.stream_elapsed_sec = seek_sec
                self.esp_audio_ms = 0.0
                self.esp_audio_rx_t = 0.0
                self.esp_audio_playing = False
                self.notify_sse()
                self.stream_task = asyncio.create_task(self._stream_worker(info, seek_sec, gen))
        except Exception as exc:
            print(f"[SEEK] Error seeking to {seek_sec}s: {exc}")

    async def _stop_stream_locked(self, notify_esp: bool = True) -> None:
        self.stream_gen += 1
        task = self.stream_task
        self.stream_task = None
        if task and not task.done():
            task.cancel()
            with contextlib.suppress(asyncio.CancelledError, Exception):
                await task
        self.playback_state = "idle"
        self.stream_elapsed_sec = 0.0
        self.stream_start_offset_sec = 0.0
        self.esp_audio_ms = 0.0
        self.esp_audio_rx_t = 0.0
        self.esp_audio_playing = False
        self.tx_fps = 0.0
        if notify_esp:
            await self.send_json(PKT_STREAM_END, {})
        self.notify_sse()

    async def stop_stream(self, notify_esp: bool = True) -> None:
        was_tk = self.in_tiktok_mode
        self.in_tiktok_mode = False
        async with self._stream_op_lock:
            await self._stop_stream_locked(notify_esp=notify_esp)
        if was_tk:
            await self.tiktok.reset_session(clear_disk=True)
            self.notify_sse_json("tiktok", self._tiktok_snapshot())

    def _tk_is_portrait(self) -> bool:
        return (int(self.storage.settings.get("tiktok_rotation", 0)) & 3) in (0, 2)

    def _tk_profile(self, cfg: Optional[Dict[str, Any]] = None) -> Tuple[int, int, bool, bool]:
        s = cfg if cfg is not None else self.storage.settings
        fps = min(15, max(10, int(s.get("target_fps", 15))))
        qual = max(14, int(s.get("jpeg_quality", 14)))
        norm = bool(s.get("norm", True))
        portrait = (int(s.get("tiktok_rotation", 0)) & 3) in (0, 2)
        return fps, qual, norm, portrait

    def _sync_tk_profile(self) -> None:
        fps, qual, norm, portrait = self._tk_profile()
        self.tiktok.set_stream_profile(
            fps=fps,
            qual=qual,
            norm=norm,
            portrait=portrait,
        )

    def _ensure_tk_prefetch(self, skip_current: bool = False) -> None:
        self._sync_tk_profile()
        fps, qual, norm, portrait = self._tk_profile()
        self.tiktok.ensure_prefetch(
            window_ahead=4,
            window_behind=1,
            fps=fps,
            qual=qual,
            norm=norm,
            portrait=portrait,
            skip_current=skip_current,
        )

    async def tiktok_auto_sync_watcher(self) -> None:
        while True:
            await asyncio.sleep(1.5 if self.tiktok.login_pending else 2.5)
            try:
                if self.tiktok.login_pending:
                    ok_login, _ = await self.tiktok.poll_login_status()
                    if ok_login and self.in_tiktok_mode:
                        await self.tiktok.fetch_more(min_new=5, max_calls=2, quiet=True)
                elif self.in_tiktok_mode:
                    if self.tiktok.remaining_ahead() < 10 or len(self.tiktok.items) < 10:
                        await self.tiktok.fetch_more(min_new=4, max_calls=2, quiet=True)
                    self._ensure_tk_prefetch(skip_current=(self.playback_state == "playing"))

                snap = self._tiktok_snapshot()
                sig = (
                    int(snap.get("total", 0)),
                    int(snap.get("cached_count", 0)),
                    int(snap.get("clip_seq", 1)),
                    str(snap.get("region", "VN")),
                    bool(snap.get("logged_in", False)),
                    bool(snap.get("login_pending", False)),
                    bool(snap.get("needs_relogin", False)),
                    str(snap.get("feed_mode", "server")),
                    bool(self.in_tiktok_mode),
                )
                if sig != self._last_tk_sig:
                    self._last_tk_sig = sig
                    if self.sse_clients:
                        self.notify_sse_json("tiktok", snap)
            except Exception:
                pass

    def _tiktok_snapshot(self) -> Dict[str, Any]:
        s = self.storage.settings
        fps, qual, norm, portrait = self._tk_profile(s)
        snap = self.tiktok.snapshot(
            fps=fps,
            qual=qual,
            norm=norm,
            portrait=portrait,
        )
        snap["rotation"] = int(s.get("tiktok_rotation", 0)) & 3
        return snap

    async def _handle_esp_tiktok(self, action: str, auto: bool = False) -> None:
        self._tk_req_seq += 1
        req_seq = self._tk_req_seq
        was_in_tk = self.in_tiktok_mode
        self.in_tiktok_mode = True
        if not auto:
            self._tk_skip_streak = 0
        if action == "refresh" or (action == "open" and not was_in_tk):
            await self.send_json(PKT_TIKTOK_DATA, {"ok": True, "loading": True, "status": "Đang làm mới đề xuất TikTok...", "total": 0})
            await self.tiktok.reset_session(clear_disk=True)
            await self.tiktok.fetch_more(min_new=5, max_calls=3)
            if req_seq != self._tk_req_seq:
                return
            self._ensure_tk_prefetch(skip_current=True)
            self.notify_sse_json("tiktok", self._tiktok_snapshot())
        elif not self.tiktok.items:
            await self.send_json(PKT_TIKTOK_DATA, {"ok": True, "loading": True, "status": "Đang nạp đề xuất TikTok...", "total": 0})
            await self.tiktok.fetch_more(min_new=5, max_calls=3)
            if req_seq != self._tk_req_seq:
                return
            self._ensure_tk_prefetch(skip_current=True)
            self.notify_sse_json("tiktok", self._tiktok_snapshot())

        if not self.tiktok.items:
            await self.send_json(PKT_TIKTOK_DATA, {"ok": False, "loading": False, "status": self.tiktok.status, "total": 0})
            return

        if action == "next":
            if self.tiktok.remaining_ahead() <= 1:
                await self.tiktok.fetch_more(min_new=4, max_calls=2, quiet=True)
                if req_seq != self._tk_req_seq:
                    return
            item = self.tiktok.step(+1)
            if self.tiktok.remaining_ahead() < 8:
                asyncio.create_task(self.tiktok.fetch_more(min_new=4, max_calls=2, quiet=True))
        elif action == "prev":
            item = self.tiktok.step(-1)
        else:
            item = self.tiktok.get_current()

        if req_seq != self._tk_req_seq:
            return
        if not item:
            self.notify_sse_json("tiktok", self._tiktok_snapshot())
            await self.send_json(PKT_TIKTOK_DATA, {"ok": False, "loading": False, "status": self.tiktok.status, "total": 0})
            return

        slide_dir = 1 if action == "next" else (-1 if action == "prev" else 0)
        try:
            await self.start_play(
                str(item["url"]),
                record_history=False,
                force_tiktok=True,
                tk_idx=self.tiktok.clip_seq,
                tk_total=0,
                fallback_meta=item,
                slide_dir=slide_dir,
            )
            self.notify_sse_json("tiktok", self._tiktok_snapshot())
        except Exception as exc:
            if len(self.tiktok.items) > 1 and self._tk_skip_streak < 3 and self.in_tiktok_mode:
                self._tk_skip_streak += 1
                asyncio.create_task(self._handle_esp_tiktok("next", auto=True))
                return
            msg = f"Không phát được clip: {str(exc)[:48]}"
            await self.send_json(PKT_TIKTOK_DATA, {"ok": False, "loading": False, "status": msg, "total": len(self.tiktok.items)})

    async def start_play(
        self,
        url_or_query: str,
        start_sec: float = 0.0,
        record_history: bool = True,
        force_tiktok: bool = False,
        tk_idx: int = 0,
        tk_total: int = 0,
        fallback_meta: Optional[Dict[str, Any]] = None,
        slide_dir: int = 0,
    ) -> Dict[str, Any]:
        async with self._stream_op_lock:
            await self._stop_stream_locked(notify_esp=False)
            self.stream_gen += 1
            gen = self.stream_gen
            self.playback_state = "loading"
            self.notify_sse()

            print(f"[PLAY] Resolving: {url_or_query}")
            radio = find_radio_station(url_or_query)
            browser = str(self.storage.settings.get("tiktok_browser", "none"))
            is_tk_url = force_tiktok or ("tiktok.com" in str(url_or_query).lower())
            if self.in_tiktok_mode and not is_tk_url:
                self.in_tiktok_mode = False
                await self.tiktok.reset_session(clear_disk=True)
            else:
                self.in_tiktok_mode = is_tk_url
            tk_cookie_file = (self.tiktok.cookies_file_path() or "") if is_tk_url else ""
            cached_tk = self.tiktok.get_cached_clip(url_or_query) if is_tk_url else None
            if is_tk_url and cached_tk is None and self.tiktok.is_prefetching(url_or_query):
                await self.tiktok.wait_for_prefetch(url_or_query, timeout=0.35)
                cached_tk = self.tiktok.get_cached_clip(url_or_query)
            if radio is not None:
                info = radio
            elif cached_tk is not None:
                info = {
                    "id": cached_tk["id"],
                    "title": cached_tk["title"],
                    "channel": cached_tk["channel"],
                    "duration": cached_tk["duration"],
                    "duration_str": cached_tk["duration_str"],
                    "url": cached_tk["url"],
                    "local_path": cached_tk["path"],
                    "thumbnail": "",
                    "is_live": False,
                    "is_tiktok": True,
                }
            elif is_tk_url and fallback_meta and fallback_meta.get("play_url"):
                info = {
                    "id": str(fallback_meta.get("id") or "tk_clip"),
                    "title": str(fallback_meta.get("title") or "TikTok For You"),
                    "channel": str(fallback_meta.get("channel") or "@tiktok"),
                    "duration": int(fallback_meta.get("duration") or 0),
                    "duration_str": str(fallback_meta.get("duration_str") or ""),
                    "url": str(fallback_meta.get("url") or url_or_query),
                    "stream_url": str(fallback_meta["play_url"]),
                    "http_headers": {},
                    "info_json_path": "",
                    "thumbnail": "",
                    "is_live": False,
                    "is_tiktok": True,
                }
            else:
                try:
                    info = await resolve_video(
                        url_or_query,
                        cookies_browser=browser if is_tk_url else "none",
                        cookies_file=tk_cookie_file,
                    )
                except Exception as exc:
                    print(f"[PLAY] Resolve failed: {exc}")
                    self.playback_state = "idle"
                    self.notify_sse()
                    await self.send_json(PKT_STREAM_END, {"error": str(exc)})
                    raise

            if is_tk_url:
                info["is_tiktok"] = True
                if fallback_meta:
                    if not info.get("title") or info.get("title") == "TikTok Video":
                        info["title"] = fallback_meta.get("title") or "TikTok Video"
                    if not info.get("channel") or info.get("channel") == "@tiktok":
                        info["channel"] = fallback_meta.get("channel") or "@tiktok"
                info["tk_idx"] = tk_idx if tk_idx > 0 else self.tiktok.clip_seq
                info["tk_total"] = int(tk_total or 0)
                info["slide_dir"] = int(slide_dir or 0)
                tk_fps, tk_qual, tk_norm, tk_port = self._tk_profile()
                avi_ready = self.tiktok.get_cached_avi(
                    str(info.get("url") or url_or_query),
                    fps=tk_fps,
                    qual=tk_qual,
                    norm=tk_norm,
                    portrait=tk_port,
                )
                if avi_ready:
                    info["local_avi_path"] = avi_ready
                # Immediately prefetch & pre-transcode next clips while current video streams
                self._ensure_tk_prefetch(skip_current=True)

            print(f"[PLAY] Streaming '{info['title']}' (dur={info['duration']}s)")

            self.current_video = info
            self.stream_start_offset_sec = start_sec
            self.stream_elapsed_sec = start_sec
            self.esp_audio_ms = 0.0
            self.esp_audio_rx_t = 0.0
            self.esp_audio_playing = False
            if record_history and not info.get("is_live") and not info.get("is_tiktok"):
                self.storage.add_history(info)
                invalidate_recommend_cache()
                asyncio.create_task(self._prewarm_recommend())
                asyncio.create_task(self.send_json(PKT_SETTINGS, self._settings_payload()))

            self.stream_task = asyncio.create_task(self._stream_worker(info, start_sec, gen))
            return {
                k: v for k, v in info.items()
                if k not in ("video_url", "audio_url", "stream_url", "http_headers", "info_json_path", "ydl")
            }

    async def _auto_next_after_end(self, ended_id: str, gen: int) -> None:
        if gen != self.stream_gen:
            return
        try:
            seeds = self.storage.get_top_seeds(limit=3)
            recs = await asyncio.wait_for(recommend_videos(seeds, limit=8), timeout=6.0)
            nxt = next((r for r in recs if r.get("id") and r.get("id") != ended_id), None)
            if nxt and gen == self.stream_gen and self.esp_writer and not self.esp_writer.is_closing():
                print(f"[AUTO-NEXT] Playing next: {nxt.get('title')}")
                await self.start_play(nxt["url"])
                return
        except Exception as exc:
            print(f"[AUTO-NEXT] Failed: {exc}")
        if gen == self.stream_gen:
            await self.send_json(PKT_STREAM_END, {})

    async def _stream_worker(
        self,
        info: Dict[str, Any],
        start_sec: float,
        gen: int,
        allow_direct: bool = True,
        retry_count: int = 0,
    ) -> None:
        settings = dict(self.storage.settings)
        target_fps = int(settings["target_fps"])
        jpeg_quality = int(settings["jpeg_quality"])
        scale_mode = str(settings["scale_mode"])
        norm = bool(settings.get("norm", True))
        is_live = bool(info.get("is_live")) or str(info.get("id", "")).startswith("radio:")
        is_tiktok = bool(info.get("is_tiktok")) or ("tiktok.com" in str(info.get("url", "")).lower())
        if is_tiktok:
            target_fps, jpeg_quality, norm, portrait = self._tk_profile(settings)
            scale_mode = "fit"
        else:
            portrait = False
        audio_only = (not is_tiktok) and (is_live or (str(settings.get("play_mode", "video")) == "music"))
        sponsor_on = bool(settings.get("sponsor_block", True)) and not is_live and not is_tiktok
        cookies_browser = str(settings.get("tiktok_browser", "none")) if is_tiktok else "none"

        sponsor_segs: List[Tuple[float, float]] = []
        if sponsor_on and info.get("id"):
            async def _load_sb() -> None:
                nonlocal sponsor_segs
                sponsor_segs = await fetch_sponsor_segments(str(info["id"]))
            asyncio.create_task(_load_sb())

        meta_payload = {
            "id": info["id"],
            "title": info["title"],
            "channel": info["channel"],
            "duration": info["duration"],
            "start_sec": int(round(start_sec)),
            "gen": gen,
            "fps": 0 if audio_only else target_fps,
            "sample_rate": 22050,
            "scale_mode": scale_mode,
            "audio_only": audio_only,
            "is_live": is_live,
            "is_fav": self.storage.is_favorite(str(info.get("id") or "")),
            "portrait": portrait,
            "tiktok": is_tiktok,
            "tk_idx": int(info.get("tk_idx") or 0),
            "tk_total": int(info.get("tk_total") or 0),
            "slide_dir": int(info.get("slide_dir") or 0),
        }

        direct_url = "" if (not allow_direct or is_live) else str(info.get("stream_url") or "")
        local_path = str(info.get("local_path") or "")
        local_avi_path = str(info.get("local_avi_path") or "")
        avi_fh: Optional[Any] = None

        class _AsyncAviFileReader:
            def __init__(self, path: str) -> None:
                self._fh = open(path, "rb")

            async def read(self, n: int) -> bytes:
                return await asyncio.to_thread(self._fh.read, max(4096, n))

            def close(self) -> None:
                with contextlib.suppress(Exception):
                    self._fh.close()

        if audio_only:
            yt_proc, ff_proc = await spawn_audio_only_pipeline(
                info["url"],
                start_sec=start_sec,
                is_live=is_live,
                stream_url=direct_url,
                http_headers=info.get("http_headers") or {},
                info_json_path=str(info.get("info_json_path") or "") if allow_direct else "",
                norm=norm,
            )
        elif allow_direct and start_sec <= 0.5 and local_avi_path and Path(local_avi_path).is_file():
            yt_proc = None
            ff_proc = None
            avi_fh = _AsyncAviFileReader(local_avi_path)
            print(f"[PLAY] Instant pre-transcoded AVI hit: {Path(local_avi_path).name}")
        elif allow_direct and local_path and Path(local_path).is_file():
            yt_proc, ff_proc = await spawn_local_avi_pipeline(
                local_path,
                scale_mode=scale_mode,
                target_fps=target_fps,
                jpeg_quality=jpeg_quality,
                start_sec=start_sec,
                norm=norm,
                portrait=portrait,
            )
        else:
            yt_proc, ff_proc = await spawn_yt_avi_pipeline(
                info["url"],
                scale_mode=scale_mode,
                target_fps=target_fps,
                jpeg_quality=jpeg_quality,
                start_sec=start_sec,
                stream_url=direct_url,
                http_headers=info.get("http_headers") or {},
                info_json_path=str(info.get("info_json_path") or "") if allow_direct else "",
                norm=norm,
                portrait=portrait,
                cookies_browser=cookies_browser,
                cookies_file=(self.tiktok.cookies_file_path() or "") if is_tiktok else "",
            )

        aq: deque = deque()
        vq: deque = deque()
        avi_done = False

        async def _drain_stderr(stream: Optional[asyncio.StreamReader], buf: bytearray) -> None:
            if stream is None:
                return
            try:
                while True:
                    chunk = await stream.read(1024)
                    if not chunk:
                        break
                    buf.extend(chunk)
                    if len(buf) > 4096:
                        del buf[: len(buf) - 4096]
            except Exception:
                pass

        stderr_bufs: Dict[str, bytearray] = {}
        stderr_tasks: List[asyncio.Task[Any]] = []
        if yt_proc is not None:
            stderr_bufs["yt-dlp"] = bytearray()
            stderr_tasks.append(asyncio.create_task(_drain_stderr(yt_proc.stderr, stderr_bufs["yt-dlp"])))
        if ff_proc is not None:
            stderr_bufs["ffmpeg"] = bytearray()
            stderr_tasks.append(asyncio.create_task(_drain_stderr(ff_proc.stderr, stderr_bufs["ffmpeg"])))

        async def pump_yt_to_ffmpeg() -> None:
            if yt_proc is None or ff_proc is None or yt_proc.stdout is None or ff_proc.stdin is None:
                return
            try:
                while True:
                    chunk = await yt_proc.stdout.read(65536)
                    if not chunk:
                        break
                    ff_proc.stdin.write(chunk)
                    await ff_proc.stdin.drain()
            except Exception:
                pass
            finally:
                with contextlib.suppress(Exception):
                    ff_proc.stdin.close()

        pump_task: Optional[asyncio.Task[Any]] = (
            asyncio.create_task(pump_yt_to_ffmpeg()) if (yt_proc is not None and ff_proc is not None) else None
        )

        async def read_pcm_stream() -> None:
            nonlocal avi_done
            assert ff_proc is not None and ff_proc.stdout is not None
            stdout = ff_proc.stdout
            a_bytes = 0
            acc = bytearray()
            try:
                while True:
                    while len(aq) > 500:
                        await asyncio.sleep(0.02)
                    chunk = await stdout.read(4096)
                    if not chunk:
                        break
                    acc.extend(chunk)
                    while len(acc) >= 2048:
                        pkt_pcm = bytes(acc[:2048])
                        del acc[:2048]
                        pts_ms = int((a_bytes // 2) * 1000 // 22050)
                        a_bytes += 2048
                        aq.append((pts_ms, pkt_pcm))
                if len(acc) >= 2:
                    even_len = len(acc) & ~1
                    pts_ms = int((a_bytes // 2) * 1000 // 22050)
                    aq.append((pts_ms, bytes(acc[:even_len])))
            except Exception:
                pass
            finally:
                avi_done = True

        async def read_avi_stream() -> None:
            nonlocal avi_done
            stdout: Any = avi_fh if avi_fh is not None else (ff_proc.stdout if ff_proc is not None else None)
            if stdout is None:
                avi_done = True
                return
            v_idx = 0
            a_bytes = 0
            try:
                hdr_buf = bytearray()
                while True:
                    b = await stdout.read(1024)
                    if not b:
                        return
                    hdr_buf.extend(b)
                    movi_pos = hdr_buf.find(b"movi")
                    if movi_pos >= 0:
                        rem = bytes(hdr_buf[movi_pos + 4 :])
                        break
                    if len(hdr_buf) > 65536:
                        return

                class BufferedReader:
                    def __init__(self, initial: bytes) -> None:
                        self.buf = bytearray(initial)

                    async def read_exact(self, n: int) -> bytes:
                        while len(self.buf) < n:
                            chunk = await stdout.read(max(4096, n - len(self.buf)))
                            if not chunk:
                                raise EOFError()
                            self.buf.extend(chunk)
                        out = bytes(self.buf[:n])
                        del self.buf[:n]
                        return out

                br = BufferedReader(rem)
                audio_acc = bytearray()
                while True:
                    while len(aq) > 800 and len(vq) > 500:
                        await asyncio.sleep(0.02)

                    chunk_hdr = await br.read_exact(8)
                    fcc = chunk_hdr[:4]
                    sz = struct.unpack("<I", chunk_hdr[4:8])[0]

                    if fcc == b"idx1":
                        break
                    if fcc == b"LIST":
                        list_type = await br.read_exact(4)
                        if list_type != b"rec " and sz > 4:
                            await br.read_exact((sz - 4) + ((sz - 4) & 1))
                        continue

                    payload = await br.read_exact(sz) if sz > 0 else b""
                    if sz & 1:
                        await br.read_exact(1)

                    if fcc == b"00dc":
                        pts_ms = int(round(v_idx * 1000.0 / target_fps))
                        v_idx += 1
                        if 0 < len(payload) <= 36864:
                            vq.append((pts_ms, payload))
                    elif fcc == b"01wb":
                        audio_acc.extend(payload)
                        while len(audio_acc) >= 2048:
                            pkt_pcm = bytes(audio_acc[:2048])
                            del audio_acc[:2048]
                            pts_ms = int((a_bytes // 2) * 1000 // 22050)
                            a_bytes += 2048
                            aq.append((pts_ms, pkt_pcm))
                if len(audio_acc) >= 2:
                    even_len = len(audio_acc) & ~1
                    pts_ms = int((a_bytes // 2) * 1000 // 22050)
                    aq.append((pts_ms, bytes(audio_acc[:even_len])))
            except (EOFError, asyncio.IncompleteReadError):
                pass
            finally:
                avi_done = True

        avi_reader = asyncio.create_task(read_pcm_stream() if audio_only else read_avi_stream())
        natural_end = False
        premature_end = False
        handed_off = False
        sb_skipped = False

        try:
            pre_deadline = time.monotonic() + (15.0 if is_live else 12.0)
            min_aq = (4 if avi_fh is not None else 3) if is_tiktok else 5
            min_vq = (3 if is_tiktok else 4) if not audio_only else 0
            poll_sleep = 0.003 if is_tiktok else 0.015
            while not avi_done and (len(aq) < min_aq or (not audio_only and len(vq) < min_vq)) and time.monotonic() < pre_deadline:
                if self.esp_writer is None or self.esp_writer.is_closing():
                    return
                await asyncio.sleep(poll_sleep)

            if not aq and not vq:
                if allow_direct and not is_live and (yt_proc is None or info.get("info_json_path")):
                    print("[PLAY] Cached/direct pipeline empty, falling back to fresh yt-dlp...")
                    invalidate_resolve_cache(str(info.get("url") or info.get("id") or ""))
                    if gen == self.stream_gen:
                        handed_off = True
                        self.stream_task = asyncio.create_task(
                            self._stream_worker(info, start_sec, gen, allow_direct=False, retry_count=retry_count)
                        )
                    return
                if is_tiktok and len(self.tiktok.items) > 1 and self._tk_skip_streak < 3 and gen == self.stream_gen:
                    self._tk_skip_streak += 1
                    print("[PLAY] Empty TikTok clip, auto-skipping to next...")
                    handed_off = True
                    asyncio.create_task(self._handle_esp_tiktok("next", auto=True))
                    return
                await self.send_json(PKT_STREAM_END, {})
                return

            if gen != self.stream_gen:
                return

            self.esp_audio_ms = 0.0
            self.esp_audio_rx_t = 0.0
            self.esp_audio_playing = False
            self.playback_state = "playing"
            self.notify_sse()

            if not await self.send_json(PKT_STREAM_START, meta_payload):
                return

            last_pts_ms = 0
            if is_tiktok and not audio_only and vq:
                pts0, data0 = vq.popleft()
                if not await self.send_packet(PKT_VIDEO_FRAME, data0, pts0):
                    return
                last_pts_ms = pts0

            if audio_only and not is_live and info.get("id"):
                asyncio.create_task(self._push_thumbs([str(info["id"])], kind=1))

            wall_t0 = time.monotonic()
            paused_at: Optional[float] = None
            last_pll_rx_t = 0.0
            LEAD_MS = 850.0

            while True:
                if gen != self.stream_gen or self.esp_writer is None or self.esp_writer.is_closing():
                    break

                while self.playback_state == "paused":
                    if paused_at is None:
                        paused_at = time.monotonic()
                    await asyncio.sleep(0.03)
                if paused_at is not None:
                    wall_t0 += (time.monotonic() - paused_at)
                    paused_at = None

                est_ms = (time.monotonic() - wall_t0) * 1000.0

                if self.esp_audio_playing and self.esp_audio_rx_t > last_pll_rx_t:
                    last_pll_rx_t = self.esp_audio_rx_t
                    esp_est_now = self.esp_audio_ms + (time.monotonic() - self.esp_audio_rx_t) * 1000.0
                    drift = esp_est_now - est_ms
                    if abs(drift) > 35.0:
                        step = max(-15.0, min(15.0, drift * 0.25)) if abs(drift) < 600.0 else (drift * 0.4)
                        wall_t0 -= (step / 1000.0)
                        est_ms = (time.monotonic() - wall_t0) * 1000.0

                while vq and (vq[0][0] + 300) < est_ms:
                    vq.popleft()

                horizon = est_ms + LEAD_MS
                a_head = aq[0] if aq else None
                v_head = vq[0] if vq else None

                pick = None
                if a_head is not None and a_head[0] <= horizon:
                    pick = "a"
                if v_head is not None and v_head[0] <= horizon and (pick is None or v_head[0] < a_head[0]):
                    pick = "v"

                if pick is None:
                    if avi_done and not aq and not vq:
                        dur = float(info.get("duration") or 0)
                        if (
                            not is_live
                            and dur > 15.0
                            and self.stream_elapsed_sec < (dur - 8.0)
                            and retry_count < 2
                            and gen == self.stream_gen
                            and self.esp_writer is not None
                            and not self.esp_writer.is_closing()
                        ):
                            premature_end = True
                            handed_off = True
                            break
                        # Wait smoothly for buffered ESP32 playback tail before advancing
                        max_tail = 900.0
                        tail_ms = max(0.0, min(max_tail, float(last_pts_ms) - est_ms))
                        if tail_ms > 40.0:
                            end_wait = time.monotonic() + (tail_ms / 1000.0)
                            while time.monotonic() < end_wait and gen == self.stream_gen:
                                await asyncio.sleep(0.05)
                        natural_end = (gen == self.stream_gen)
                        break
                    await asyncio.sleep(0.002)
                    continue

                if pick == "a":
                    pts_ms, data = aq.popleft()
                    ok = await self.send_packet(PKT_AUDIO_PCM, data, pts_ms)
                else:
                    pts_ms, data = vq.popleft()
                    ok = await self.send_udp_video_frame(data, pts_ms)

                if not ok:
                    break

                if pts_ms > last_pts_ms:
                    last_pts_ms = pts_ms
                if is_tiktok and (pts_ms > 1500 or avi_done):
                    self._tk_skip_streak = 0
                self.stream_elapsed_sec = start_sec + (pts_ms / 1000.0)

                # SponsorBlock auto-skip check
                if sponsor_segs and not sb_skipped:
                    cur_pos = start_sec + (est_ms / 1000.0)
                    for seg_a, seg_b in sponsor_segs:
                        if seg_a <= cur_pos < seg_b - 1.5:
                            sb_skipped = True
                            print(f"[SPONSORBLOCK] Skipping {seg_a:.1f}s -> {seg_b:.1f}s")
                            asyncio.create_task(self._safe_seek(seg_b))
                            break
                    if sb_skipped:
                        break

            if premature_end:
                resume_sec = max(0.0, self.stream_elapsed_sec)
                print(
                    f"[PLAY] Stream interrupted at {resume_sec:.1f}s/{float(info.get('duration') or 0):.0f}s, "
                    f"auto-resuming ({retry_count + 1}/2)..."
                )
                invalidate_resolve_cache(str(info.get("url") or info.get("id") or ""))
                if gen == self.stream_gen:
                    self.stream_task = asyncio.create_task(
                        self._stream_worker(info, resume_sec, gen, allow_direct=False, retry_count=retry_count + 1)
                    )
            elif not sb_skipped and not handed_off:
                if natural_end and is_tiktok and bool(self.storage.settings.get("tiktok_auto_next", True)) and len(self.tiktok.items) > 0 and gen == self.stream_gen:
                    print(f"[TIKTOK] Auto-next after '{info.get('title', '')[:30]}'")
                    asyncio.create_task(self._handle_esp_tiktok("next", auto=True))
                elif natural_end and not is_tiktok and not is_live and bool(self.storage.settings.get("auto_next", True)) and gen == self.stream_gen:
                    asyncio.create_task(self._auto_next_after_end(str(info.get("id") or ""), gen))
                elif gen == self.stream_gen:
                    await self.send_json(PKT_STREAM_END, {})
        finally:
            if avi_fh is not None:
                avi_fh.close()
            if pump_task is not None:
                pump_task.cancel()
            avi_reader.cancel()
            for t in stderr_tasks:
                t.cancel()
            procs: List[Tuple[str, asyncio.subprocess.Process]] = []
            if ff_proc is not None:
                procs.append(("ffmpeg", ff_proc))
            if yt_proc is not None:
                procs.insert(0, ("yt-dlp", yt_proc))
            async def _reap_procs(to_reap: List[asyncio.subprocess.Process]) -> None:
                for p in to_reap:
                    if p.returncode is None:
                        with contextlib.suppress(Exception):
                            await asyncio.wait_for(p.wait(), timeout=1.2)
                        if p.returncode is None:
                            with contextlib.suppress(Exception):
                                p.kill()
                            with contextlib.suppress(Exception):
                                await asyncio.wait_for(p.wait(), timeout=0.5)
                    with contextlib.suppress(Exception):
                        tr = getattr(p, "_transport", None)
                        if tr is not None:
                            tr.close()

            reap_list: List[asyncio.subprocess.Process] = []
            for name, proc in procs:
                if proc.returncode is None:
                    with contextlib.suppress(Exception):
                        proc.terminate()
                    reap_list.append(proc)
                else:
                    with contextlib.suppress(Exception):
                        tr = getattr(proc, "_transport", None)
                        if tr is not None:
                            tr.close()
                if (proc.returncode not in (0, None)) or premature_end or (not aq and not vq):
                    err_txt = bytes(stderr_bufs.get(name, b"")).decode(errors="ignore").strip()
                    if err_txt:
                        print(f"[{name}] exit={proc.returncode}: {err_txt}")
            if reap_list:
                asyncio.create_task(_reap_procs(reap_list))
            if not handed_off:
                print(f"[PLAY] Stream ended for '{info['title']}'")
                if gen == self.stream_gen and self.playback_state != "idle":
                    self.playback_state = "idle"
                    self.tx_fps = 0.0
                    self.notify_sse()

    async def apply_settings(self, patch: Dict[str, Any], allow_auth: bool = False) -> Dict[str, Any]:
        prev = dict(self.storage.settings)
        new_cfg = self.storage.save_settings(patch, allow_auth=allow_auth)
        await self.send_json(PKT_SETTINGS, self._settings_payload())
        self.esp_telemetry["volume"] = new_cfg["volume"]

        # Hot-reload stream seamlessly if video/audio/TikTok orientation parameters changed during playback
        stream_changed = any(
            prev.get(k) != new_cfg.get(k) for k in ("scale_mode", "target_fps", "jpeg_quality", "play_mode", "norm")
        )
        prev_tk_port = (int(prev.get("tiktok_rotation", 0)) & 3) in (0, 2)
        new_tk_port = (int(new_cfg.get("tiktok_rotation", 0)) & 3) in (0, 2)
        self._sync_tk_profile()
        tk_orient_changed = self.in_tiktok_mode and (prev_tk_port != new_tk_port)
        if prev.get("tiktok_rotation") != new_cfg.get("tiktok_rotation") or stream_changed:
            self._ensure_tk_prefetch(skip_current=self.in_tiktok_mode)

        if (stream_changed or tk_orient_changed) and self.current_video and self.playback_state in ("playing", "paused"):
            if self.in_tiktok_mode and self.current_video.get("is_tiktok"):
                self.current_video.pop("local_avi_path", None)
                self.current_video["slide_dir"] = 0
                tk_fps, tk_qual, tk_norm, _ = self._tk_profile(new_cfg)
                avi_new = self.tiktok.get_cached_avi(
                    str(self.current_video.get("url") or ""),
                    fps=tk_fps,
                    qual=tk_qual,
                    norm=tk_norm,
                    portrait=new_tk_port,
                )
                if avi_new:
                    self.current_video["local_avi_path"] = avi_new
                dur = float(self.current_video.get("duration") or 0)
                resume_t = max(0.0, self.stream_elapsed_sec)
                if dur > 0 and resume_t >= max(0.0, dur - 2.5):
                    resume_t = 0.0
                asyncio.create_task(self._safe_seek(resume_t))
            else:
                resume_sec = 0.0 if self.current_video.get("is_live") else max(0.0, self.stream_elapsed_sec)
                asyncio.create_task(
                    self.start_play(self.current_video["url"], start_sec=resume_sec, record_history=False)
                )
        else:
            self.notify_sse()
        return new_cfg

    async def telemetry_broadcaster(self) -> None:
        while True:
            await asyncio.sleep(0.25)
            now = time.monotonic()
            dt = now - self.tx_window_t0
            if dt >= 0.5:
                self.tx_kbps = (self.tx_bytes_accum / 1024.0) / dt
                self.tx_fps = self.tx_frames_accum / dt
                self.tx_bytes_accum = 0
                self.tx_frames_accum = 0
                self.tx_window_t0 = now
            self.notify_sse()

            if (now - self._last_companion_bcast) >= 1.0:
                self._last_companion_bcast = now
                probe_period = 15.0 if not self.companion_ip else 60.0
                if (now - self._last_companion_probe) >= probe_period:
                    self._last_companion_probe = now
                    asyncio.create_task(asyncio.to_thread(self._probe_companion_sync))
                with contextlib.suppress(Exception):
                    if psutil is not None:
                        vm = psutil.virtual_memory()
                        cpu_pct = round(float(psutil.cpu_percent(interval=None)), 1)
                        ram_pct = round(float(vm.percent), 1)
                        ram_used = round(vm.used / (1024 ** 3), 1)
                        ram_total = round(vm.total / (1024 ** 3), 1)
                    else:
                        cpu_pct = float(self._last_pc_stats.get("cpu") or 0.0)
                        ram_pct = float(self._last_pc_stats.get("ram") or 0.0)
                        ram_used = float(self._last_pc_stats.get("used") or 0.0)
                        ram_total = float(self._last_pc_stats.get("total") or 0.0)
                    esp_on = self.esp_writer is not None and not self.esp_writer.is_closing()
                    cv = self.current_video or {}
                    pkt = json.dumps({
                        "playing": self.playback_state in ("playing", "paused"),
                        "paused": self.playback_state == "paused",
                        "esp_online": esp_on,
                        "title": str(cv.get("title") or "")[:64],
                        "state": self.playback_state,
                        "fps": round(float(self.esp_telemetry.get("fps") or self.tx_fps or 0.0), 1),
                        "kbps": round(float(self.esp_telemetry.get("rx_kbps") or self.tx_kbps or 0.0), 1),
                        "pos": int(self.stream_elapsed_sec or 0),
                        "dur": int(cv.get("duration") or 0),
                        "cpu": cpu_pct,
                        "ram": ram_pct,
                        "ram_used": ram_used,
                        "ram_total": ram_total,
                        "host": str(self._last_pc_stats.get("host") or socket.gethostname())[:16],
                    }, ensure_ascii=False).encode("utf-8")
                    if self.companion_ip:
                        self._companion_udp_sock.sendto(pkt, (self.companion_ip, 8895))
                    else:
                        for lip in get_lan_ips():
                            parts = lip.split(".")
                            if len(parts) == 4:
                                with contextlib.suppress(Exception):
                                    self._companion_udp_sock.sendto(pkt, (f"{parts[0]}.{parts[1]}.{parts[2]}.255", 8895))
                        self._companion_udp_sock.sendto(pkt, ("255.255.255.255", 8895))


# ============================================================================
# PURE STDLIB ASYNCIO HTTP + SSE SERVER
# ============================================================================
class HttpServer:
    AUTH_COOKIE = "ytp_auth"
    MAX_FAILS = 5
    LOCK_SECONDS = 300
    MAX_BODY_BYTES = 16384
    MAX_API_RPM = 180
    SESSION_IDLE_SEC = 1800    # 30-minute sliding idle timeout
    SESSION_MAX_SEC = 28800    # 8-hour absolute session cap
    MAX_SESSIONS = 16
    PUBLIC_STATIC = frozenset({"style.css", "login.html", "login.js"})
    AUTH_STATIC = frozenset({"index.html", "app.js"})
    SECURITY_HEADERS = (
        "Content-Security-Policy: default-src 'self'; script-src 'self'; style-src 'self'; "
        "img-src 'self' https://i.ytimg.com https://i9.ytimg.com https://yt3.ggpht.com data:; "
        "connect-src 'self'; font-src 'self'; object-src 'none'; frame-ancestors 'none'; "
        "base-uri 'none'; form-action 'self'\r\n"
        "X-Frame-Options: DENY\r\n"
        "X-Content-Type-Options: nosniff\r\n"
        "Referrer-Policy: no-referrer\r\n"
        "Permissions-Policy: camera=(), microphone=(), geolocation=(), usb=(), serial=()\r\n"
        "Cross-Origin-Opener-Policy: same-origin\r\n"
        "Cross-Origin-Resource-Policy: same-origin\r\n"
        "X-Permitted-Cross-Domain-Policies: none\r\n"
        "Pragma: no-cache\r\n"
    )

    def __init__(self, hub: ESPYouTubeHub) -> None:
        self.hub = hub
        self._auth_fails: Dict[str, Tuple[int, float]] = {}
        self._rate_hits: Dict[str, deque] = {}
        self._sessions: Dict[str, Dict[str, Any]] = {}

    @staticmethod
    def _ua_fingerprint(headers: Dict[str, str]) -> str:
        ua = headers.get("user-agent", "").strip()
        return hashlib.sha256(ua.encode("utf-8", errors="ignore")).hexdigest()

    @classmethod
    def _extract_cookie(cls, headers: Dict[str, str], name: str) -> str:
        cookie_hdr = headers.get("cookie", "")
        prefix = f"{name}="
        for part in cookie_hdr.split(";"):
            p = part.strip()
            if p.startswith(prefix):
                return p[len(prefix):].strip()
        return ""

    def _prune_sessions(self) -> None:
        now = time.monotonic()
        epoch = self.hub.storage.auth_epoch
        dead = [
            sid for sid, s in self._sessions.items()
            if s["epoch"] != epoch or now > s["expires_at"] or now > s["idle_until"]
        ]
        for sid in dead:
            self._sessions.pop(sid, None)

    def _create_session(self, headers: Dict[str, str], client_ip: str) -> Tuple[str, str]:
        self._prune_sessions()
        while len(self._sessions) >= self.MAX_SESSIONS:
            oldest = min(self._sessions.items(), key=lambda kv: kv[1]["created_at"])[0]
            self._sessions.pop(oldest, None)
        now = time.monotonic()
        sid = secrets.token_urlsafe(32)
        csrf = secrets.token_urlsafe(32)
        self._sessions[sid] = {
            "csrf": csrf,
            "ua": self._ua_fingerprint(headers),
            "ip": client_ip,
            "epoch": self.hub.storage.auth_epoch,
            "created_at": now,
            "idle_until": now + self.SESSION_IDLE_SEC,
            "expires_at": now + self.SESSION_MAX_SEC,
        }
        return sid, csrf

    def _get_session(self, headers: Dict[str, str]) -> Optional[Dict[str, Any]]:
        self._prune_sessions()
        sid = self._extract_cookie(headers, self.AUTH_COOKIE)
        if not sid:
            return None
        sess = self._sessions.get(sid)
        if not sess:
            return None
        if not secrets.compare_digest(sess["ua"].encode("ascii"), self._ua_fingerprint(headers).encode("ascii")):
            return None
        sess["idle_until"] = time.monotonic() + self.SESSION_IDLE_SEC
        return sess

    def _revoke_session(self, headers: Dict[str, str]) -> bool:
        sid = self._extract_cookie(headers, self.AUTH_COOKIE)
        if sid and sid in self._sessions:
            self._sessions.pop(sid, None)
            return True
        return False

    def _is_authorized(self, headers: Dict[str, str]) -> bool:
        if not bool(self.hub.storage.settings.get("web_pass_on", True)):
            return True
        return self._get_session(headers) is not None

    def _check_same_origin(self, headers: Dict[str, str]) -> bool:
        # Unforgeable Fetch Metadata header sent by Edge/Chrome/Firefox
        sfs = headers.get("sec-fetch-site", "").strip().lower()
        if sfs and sfs not in ("same-origin", "none"):
            return False
        host = headers.get("host", "").strip().lower()
        origin = headers.get("origin", "").strip().lower()
        if origin:
            if not host:
                return False
            parsed_o = urlparse(origin)
            if parsed_o.netloc.lower() != host:
                return False
        else:
            referer = headers.get("referer", "").strip().lower()
            if referer and host:
                parsed_r = urlparse(referer)
                if parsed_r.netloc.lower() != host:
                    return False
        return True

    def _check_csrf_and_origin(self, headers: Dict[str, str], sess: Optional[Dict[str, Any]]) -> bool:
        if not self._check_same_origin(headers):
            return False
        if bool(self.hub.storage.settings.get("web_pass_on", True)):
            want_csrf = str(sess.get("csrf", "")) if sess else ""
        else:
            want_csrf = str(self.hub.storage.settings.get("web_csrf", ""))
        got_csrf = headers.get("x-csrf-token", "").strip()
        if not want_csrf or not got_csrf:
            return False
        return secrets.compare_digest(got_csrf.encode("utf-8"), want_csrf.encode("utf-8"))

    @staticmethod
    def _validate_play_input(raw: str) -> Optional[str]:
        val = (raw or "").strip()
        if not val or len(val) > 300:
            return None
        # Prevent CLI option injection into yt-dlp
        if val.startswith("-"):
            return None
        if val.startswith("radio:"):
            return val if re.fullmatch(r"radio:[a-zA-Z0-9_-]{1,32}", val) else None
        low = val.lower()
        if "://" in val:
            if not (low.startswith("http://") or low.startswith("https://")):
                return None
            parsed = urlparse(val)
            host = (parsed.hostname or "").strip().lower()
            if not host or host in ("localhost", "ip6-localhost"):
                return None
            try:
                ip = ipaddress.ip_address(host)
                if ip.is_private or ip.is_loopback or ip.is_link_local or ip.is_reserved or ip.is_multicast:
                    return None
            except ValueError:
                pass
            # Allow YouTube and TikTok URLs when passing a full URL
            if not (
                host == "youtu.be"
                or host == "youtube.com"
                or host.endswith(".youtube.com")
                or host.endswith(".youtu.be")
                or host == "tiktok.com"
                or host.endswith(".tiktok.com")
            ):
                return None
        elif re.match(r"^[a-zA-Z][a-zA-Z0-9+.-]*:", val):
            return None
        return val

    def _check_rate_limit(self, client_ip: str) -> bool:
        now = time.monotonic()
        dq = self._rate_hits.get(client_ip)
        if dq is None:
            dq = deque()
            self._rate_hits[client_ip] = dq
        cutoff = now - 60.0
        while dq and dq[0] < cutoff:
            dq.popleft()
        if len(dq) >= self.MAX_API_RPM:
            return False
        dq.append(now)
        return True

    def _check_password(self, client_ip: str, pw: str) -> str:
        now = time.monotonic()
        count, since = self._auth_fails.get(client_ip, (0, now))
        if now - since > self.LOCK_SECONDS:
            count, since = 0, now
        if count >= self.MAX_FAILS:
            return "locked"
        if self.hub.storage.verify_password(pw):
            self._auth_fails.pop(client_ip, None)
            return "ok"
        self._auth_fails[client_ip] = (count + 1, since)
        return "wrong"

    def _auth_cookie_header(self, sid: str = "", clear: bool = False) -> str:
        if clear or not sid:
            return f"Set-Cookie: {self.AUTH_COOKIE}=; Path=/; Max-Age=0; HttpOnly; SameSite=Strict\r\n"
        return f"Set-Cookie: {self.AUTH_COOKIE}={sid}; Path=/; Max-Age={self.SESSION_MAX_SEC}; HttpOnly; SameSite=Strict\r\n"

    async def handle_http(self, reader: asyncio.StreamReader, writer: asyncio.StreamWriter) -> None:
        try:
            raw_head = await asyncio.wait_for(reader.readuntil(b"\r\n\r\n"), timeout=10.0)
        except Exception:
            writer.close()
            return

        lines = raw_head.decode("utf-8", errors="ignore").split("\r\n")
        if not lines or " " not in lines[0]:
            writer.close()
            return

        method, raw_target, *_ = lines[0].split(" ")
        headers: Dict[str, str] = {}
        for line in lines[1:]:
            if ":" in line:
                k, v = line.split(":", 1)
                headers[k.strip().lower()] = v.strip()

        try:
            content_len = int(headers.get("content-length", "0") or "0")
        except ValueError:
            content_len = -1
        if content_len < 0 or content_len > self.MAX_BODY_BYTES:
            await self._send_json(writer, 400, {"error": "Payload quá lớn hoặc không hợp lệ"})
            writer.close()
            return

        body = b""
        if content_len > 0:
            body = await asyncio.wait_for(reader.readexactly(content_len), timeout=10.0)

        parsed = urlparse(raw_target)
        path = unquote(parsed.path)
        query = parse_qs(parsed.query)
        peer = writer.get_extra_info("peername")
        client_ip = peer[0] if peer else "unknown"

        if path == "/api/events" and method == "GET":
            if not self._check_same_origin(headers) or not self._is_authorized(headers):
                await self._send_json(writer, 401, {"error": "auth_required"})
                writer.close()
                return
            await self._serve_sse(writer)
            return

        try:
            if path.startswith("/api/"):
                if not self._check_rate_limit(client_ip):
                    await self._send_json(writer, 429, {"error": "Quá nhiều yêu cầu, vui lòng thử lại sau"})
                    return

                if not self._check_same_origin(headers):
                    await self._send_json(writer, 403, {"error": "origin_forbidden"})
                    return

                # Public auth status endpoint
                if path == "/api/auth/status" and method == "GET":
                    pin_on = bool(self.hub.storage.settings.get("web_pass_on", True))
                    sess = self._get_session(headers) if pin_on else None
                    authed = (not pin_on) or (sess is not None)
                    csrf_val = (sess["csrf"] if sess else "") if pin_on else str(self.hub.storage.settings.get("web_csrf", ""))
                    await self._send_json(writer, 200, {
                        "pin_on": pin_on,
                        "authorized": authed,
                        "csrf": csrf_val if authed else "",
                    })
                    return

                if path == "/api/login" and method == "POST":
                    data = json.loads(body.decode("utf-8")) if body else {}
                    pw = str(data.get("password") or "")
                    res = self._check_password(client_ip, pw)
                    if res == "ok":
                        sid, csrf_val = self._create_session(headers, client_ip)
                        await self._send_json(
                            writer,
                            200,
                            {"ok": True, "csrf": csrf_val},
                            extra_headers=self._auth_cookie_header(sid, clear=False),
                        )
                    elif res == "locked":
                        await self._send_json(writer, 429, {"error": "Sai quá 5 lần, vui lòng đợi 5 phút", "result": "locked"})
                    else:
                        await self._send_json(writer, 401, {"error": "Sai mật khẩu", "result": "wrong"})
                    return

                # Instant DevTools/Tamper session revocation (supports fetch + sendBeacon, same-origin only)
                if path == "/api/security/tamper" and method == "POST":
                    revoked = self._revoke_session(headers)
                    if revoked:
                        print(f"[SECURITY] DevTools/Tamper detected from {client_ip} -> session revoked")
                    await self._send_json(
                        writer,
                        200,
                        {"ok": True, "locked": True},
                        extra_headers=self._auth_cookie_header(clear=True),
                    )
                    return

                # All other /api/* routes require valid server-side HttpOnly session when web_pass_on is enabled
                pin_on = bool(self.hub.storage.settings.get("web_pass_on", True))
                sess = self._get_session(headers) if pin_on else None
                if pin_on and sess is None:
                    await self._send_json(writer, 401, {"error": "auth_required"})
                    return

                # Mutating requests (POST / DELETE) require valid per-session X-CSRF-Token + same-origin check
                if method in ("POST", "DELETE") and not self._check_csrf_and_origin(headers, sess):
                    await self._send_json(writer, 403, {"error": "csrf_invalid"})
                    return

                if path == "/api/logout" and method == "POST":
                    self._revoke_session(headers)
                    await self._send_json(writer, 200, {"ok": True}, extra_headers=self._auth_cookie_header(clear=True))
                    return

                if path == "/api/password" and method == "POST":
                    data = json.loads(body.decode("utf-8")) if body else {}
                    # Require current password verification whenever password lock is currently enabled
                    if pin_on:
                        cur_pw = str(data.get("current_password") or "")
                        chk = self._check_password(client_ip, cur_pw)
                        if chk == "locked":
                            await self._send_json(writer, 429, {"error": "Sai quá 5 lần, vui lòng đợi 5 phút"})
                            return
                        if chk != "ok":
                            await self._send_json(writer, 401, {"error": "Mật khẩu hiện tại không đúng"})
                            return
                    patch: Dict[str, Any] = {}
                    if "web_pass_on" in data:
                        patch["web_pass_on"] = bool(data["web_pass_on"])
                    if "new_password" in data:
                        npw = str(data.get("new_password") or "").strip()
                        if len(npw) < 4 or len(npw) > 24:
                            await self._send_json(writer, 400, {"error": "Mật khẩu phải từ 4 đến 24 ký tự"})
                            return
                        patch["web_password"] = npw
                        patch["web_pass_on"] = True
                    updated = await self.hub.apply_settings(patch, allow_auth=True)
                    # Revoke ALL other browser sessions and issue a fresh session for this browser
                    self._sessions.clear()
                    new_pin_on = bool(self.hub.storage.settings.get("web_pass_on", True))
                    if new_pin_on:
                        new_sid, new_csrf = self._create_session(headers, client_ip)
                        ck_hdr = self._auth_cookie_header(new_sid, clear=False)
                    else:
                        new_csrf = str(self.hub.storage.settings.get("web_csrf", ""))
                        ck_hdr = self._auth_cookie_header(clear=True)
                    await self._send_json(
                        writer,
                        200,
                        {"ok": True, "settings": updated, "csrf": new_csrf},
                        extra_headers=ck_hdr,
                    )
                    return

                status, resp_obj = await self._route_api(method, path, query, body)
                await self._send_json(writer, status, resp_obj)
            else:
                await self._serve_static(writer, path, headers)
        except json.JSONDecodeError:
            await self._send_json(writer, 400, {"error": "Dữ liệu JSON không hợp lệ"})
        except Exception as exc:
            print(f"[HTTP] Internal error on {method} {path}: {exc}")
            await self._send_json(writer, 500, {"error": "Lỗi xử lý máy chủ"})
        finally:
            with contextlib.suppress(Exception):
                writer.close()

    async def _route_api(self, method: str, path: str, query: Dict[str, List[str]], body: bytes) -> Tuple[int, Any]:
        data = json.loads(body.decode("utf-8")) if body else {}
        if not isinstance(data, dict):
            return 400, {"error": "Dữ liệu không hợp lệ"}

        if path == "/api/state" and method == "GET":
            return 200, self.hub.snapshot_state()

        if path == "/api/search" and method == "GET":
            q = (query.get("q") or [""])[0].strip()
            if not q or len(q) > 160:
                return 400, {"error": "Từ khóa tìm kiếm không hợp lệ"}
            results = await search_youtube(q, limit=12)
            for r in results:
                r["is_fav"] = self.hub.storage.is_favorite(str(r.get("id") or ""))
            return 200, {"query": q, "results": results}

        if path == "/api/recommend" and method == "GET":
            seeds = self.hub.storage.get_top_seeds(limit=3)
            results = await recommend_videos(seeds, limit=12)
            for r in results:
                r["is_fav"] = self.hub.storage.is_favorite(str(r.get("id") or ""))
            return 200, {"videos": results}

        if path == "/api/radio" and method == "GET":
            return 200, {"stations": get_radio_stations()}

        if path == "/api/tiktok":
            if method == "GET":
                return 200, self.hub._tiktok_snapshot()
            if method == "POST":
                act = str(data.get("action") or "").strip().lower()
                if act == "add":
                    raw = str(data.get("source") or "").strip()
                    play_now = bool(data.get("play", True))
                    ok, msg, _ = await self.hub.tiktok.add_source_async(raw)
                    if not ok:
                        return 400, {"error": msg}
                    self.hub.notify_sse_json("tiktok", self.hub._tiktok_snapshot())
                    if play_now and self.hub.tiktok.items:
                        self.hub.in_tiktok_mode = True
                        asyncio.create_task(self.hub._handle_esp_tiktok("open"))
                    return 200, {"ok": True, "msg": msg, **self.hub._tiktok_snapshot()}
                if act == "login_start":
                    ok, msg = await self.hub.tiktok.start_login_qr()
                    self.hub.notify_sse_json("tiktok", self.hub._tiktok_snapshot())
                    return (200 if ok else 400), {"ok": ok, "msg": msg, "error": ("" if ok else msg), **self.hub._tiktok_snapshot()}
                if act == "logout":
                    ok, msg = await self.hub.tiktok.logout()
                    await self.hub.tiktok.fetch_more(min_new=5, max_calls=2, quiet=True)
                    self.hub.notify_sse_json("tiktok", self.hub._tiktok_snapshot())
                    return 200, {"ok": ok, "msg": msg, **self.hub._tiktok_snapshot()}
                if act == "set_feed_mode":
                    mode = str(data.get("mode") or "server")
                    self.hub.tiktok.set_feed_mode(mode)
                    ok, msg = await self.hub.tiktok.fetch_more(min_new=5, max_calls=2)
                    self.hub.notify_sse_json("tiktok", self.hub._tiktok_snapshot())
                    return 200, {"ok": ok, "msg": msg, **self.hub._tiktok_snapshot()}
                if act == "set_region":
                    reg = str(data.get("region") or "VN")
                    self.hub.tiktok.set_region(reg)
                    ok, msg = await self.hub.tiktok.fetch_more(min_new=6, max_calls=3)
                    self.hub.notify_sse_json("tiktok", self.hub._tiktok_snapshot())
                    return 200, {"ok": ok, "msg": msg, **self.hub._tiktok_snapshot()}
                if act == "refresh":
                    await self.hub.tiktok.reset_session(clear_disk=True)
                    ok, msg = await self.hub.tiktok.fetch_more(min_new=5, max_calls=3)
                    self.hub.notify_sse_json("tiktok", self.hub._tiktok_snapshot())
                    return 200, {"ok": ok, "msg": msg, **self.hub._tiktok_snapshot()}
                if act == "fetch_more":
                    ok, msg = await self.hub.tiktok.fetch_more(min_new=5, max_calls=3)
                    self.hub.notify_sse_json("tiktok", self.hub._tiktok_snapshot())
                    return 200, {"ok": ok, "msg": msg, **self.hub._tiktok_snapshot()}
                if act == "play":
                    idx = int(data.get("index", 0))
                    item = self.hub.tiktok.set_index(idx)
                    if not item:
                        return 400, {"error": "Danh sách TikTok trống"}
                    self.hub.in_tiktok_mode = True
                    asyncio.create_task(self.hub._handle_esp_tiktok("open"))
                    return 200, {"ok": True, **self.hub._tiktok_snapshot()}
                if act in ("next", "prev", "open"):
                    asyncio.create_task(self.hub._handle_esp_tiktok(act))
                    return 200, {"ok": True, **self.hub._tiktok_snapshot()}
                if act == "remove":
                    idx = int(data.get("index", -1))
                    self.hub.tiktok.remove_item(idx)
                    self.hub.notify_sse_json("tiktok", self.hub._tiktok_snapshot())
                    return 200, {"ok": True, **self.hub._tiktok_snapshot()}
                if act == "remove_source":
                    src = str(data.get("source") or "").strip()
                    self.hub.tiktok.remove_source(src)
                    self.hub.notify_sse_json("tiktok", self.hub._tiktok_snapshot())
                    return 200, {"ok": True, **self.hub._tiktok_snapshot()}
                return 400, {"error": "Lệnh TikTok không hợp lệ"}

        if path == "/api/favorites" and method == "GET":
            return 200, {"favorites": self.hub.storage.favorites}

        if path == "/api/favorites/toggle" and method == "POST":
            item = data if data.get("id") or data.get("url") else (dict(self.hub.current_video) if self.hub.current_video else {})
            if not item:
                return 400, {"error": "Không có video để lưu"}
            added, favs = self.hub.storage.toggle_favorite(item)
            await self.hub.send_json(PKT_SETTINGS, self.hub._settings_payload())
            self.hub.notify_sse()
            return 200, {"added": added, "favorites": favs, "msg": "Đã lưu vào yêu thích" if added else "Đã bỏ khỏi yêu thích"}

        if path == "/api/seek" and method == "POST":
            if not self.hub.current_video or self.hub.playback_state not in ("playing", "paused", "loading"):
                return 400, {"error": "Chưa có video đang phát"}
            if self.hub.current_video.get("is_live"):
                return 400, {"error": "Không thể tua luồng trực tiếp"}
            if "delta" in data:
                target = max(0.0, self.hub.stream_elapsed_sec + float(data["delta"]))
            else:
                target = max(0.0, float(data.get("seek_sec", 0)))
            asyncio.create_task(self.hub._safe_seek(target))
            return 200, {"ok": True, "seek_sec": target}

        if path == "/api/play" and method == "POST":
            url = self._validate_play_input(str(data.get("url") or ""))
            if not url:
                return 400, {"error": "Link YouTube hoặc từ khóa không hợp lệ"}
            info = await self.hub.start_play(url)
            return 200, {"ok": True, "video": info}

        if path == "/api/control" and method == "POST":
            action = str(data.get("action") or "").strip()
            if action == "pause":
                self.hub.playback_state = "paused"
                await self.hub.send_json(PKT_CONTROL, {"action": "pause"})
                self.hub.notify_sse()
            elif action == "resume":
                self.hub.playback_state = "playing"
                await self.hub.send_json(PKT_CONTROL, {"action": "resume"})
                self.hub.notify_sse()
            elif action in ("stop", "home"):
                await self.hub.stop_stream(notify_esp=True)
                await self.hub.send_json(PKT_CONTROL, {"action": "home"})
            elif action == "osd":
                await self.hub.send_json(PKT_CONTROL, {"action": "osd"})
            else:
                return 400, {"error": "Lệnh điều khiển không hợp lệ"}
            return 200, {"ok": True}

        if path == "/api/settings":
            if method == "GET":
                return 200, self.hub.storage.public_settings()
            if method == "POST":
                # Strip all authentication fields — password changes MUST go through /api/password
                safe_patch = {
                    k: v for k, v in data.items()
                    if k not in ("web_pass_on", "web_password", "web_token", "web_csrf", "web_pass_hash", "web_pass_salt")
                }
                updated = await self.hub.apply_settings(safe_patch, allow_auth=False)
                return 200, updated

        if path == "/api/history":
            if method == "GET":
                return 200, {"history": self.hub.storage.history}
            if method == "DELETE":
                self.hub.storage.clear_history()
                self.hub.notify_sse()
                return 200, {"history": []}

        if path.startswith("/api/history/") and method == "DELETE":
            vid_id = path.split("/api/history/", 1)[1]
            if not vid_id or len(vid_id) > 64 or "/" in vid_id:
                return 400, {"error": "ID video không hợp lệ"}
            hist = self.hub.storage.delete_history_item(vid_id)
            self.hub.notify_sse()
            return 200, {"history": hist}

        # PC App Launcher & Quick Control endpoints (protected by HttpOnly session + CSRF)
        if path == "/api/pc/apps" and method == "GET":
            apps = await asyncio.to_thread(self.hub.pc_control.list_apps_with_status)
            return 200, {"apps": apps, "quick": self.hub.pc_control.list_quick_commands()}

        if path == "/api/pc/apps/exec" and method == "POST":
            app_id = str(data.get("id") or "").strip()
            action = str(data.get("action") or "open").strip()
            ok, msg, running = await asyncio.to_thread(self.hub.pc_control.exec_app, app_id, action)
            apps = await self.hub.broadcast_pc_apps()
            return (200 if ok else 400), {"ok": ok, "msg": msg, "running": running, "apps": apps}

        if path == "/api/pc/apps/add" and method == "POST":
            name = str(data.get("name") or "")
            target = str(data.get("target") or "")
            kind = str(data.get("kind") or "app")
            ok, msg, apps = await asyncio.to_thread(self.hub.pc_control.add_custom_app, name, target, kind)
            if ok:
                await self.hub.broadcast_pc_apps(apps)
            return (200 if ok else 400), {"ok": ok, "msg": msg, "error": ("" if ok else msg), "apps": apps}

        if path.startswith("/api/pc/apps/") and method == "DELETE":
            app_id = path.split("/api/pc/apps/", 1)[1].strip()
            if not app_id or len(app_id) > 64 or "/" in app_id:
                return 400, {"error": "ID ứng dụng không hợp lệ"}
            ok, msg, apps = await asyncio.to_thread(self.hub.pc_control.delete_app, app_id)
            if ok:
                await self.hub.broadcast_pc_apps(apps)
            return (200 if ok else 404), {"ok": ok, "msg": msg, "apps": apps}

        if path == "/api/pc/quick/order" and method == "POST":
            order = data.get("order")
            ok, msg, quick = await asyncio.to_thread(self.hub.pc_control.save_quick_order, order)
            if ok:
                await self.hub.broadcast_pc_quick(quick)
            return (200 if ok else 400), {"ok": ok, "msg": msg, "error": ("" if ok else msg), "quick": quick}

        if path == "/api/pc/quick" and method == "POST":
            cmd = str(data.get("cmd") or "").strip()
            ok, msg = await asyncio.to_thread(self.hub.pc_control.execute_quick_cmd, cmd)
            return (200 if ok else 400), {"ok": ok, "msg": msg, "error": ("" if ok else msg)}

        return 404, {"error": "Not found"}

    async def _serve_sse(self, writer: asyncio.StreamWriter) -> None:
        q: asyncio.Queue = asyncio.Queue(maxsize=8)
        self.hub.sse_clients.add(q)
        try:
            header = (
                "HTTP/1.1 200 OK\r\n"
                "Content-Type: text/event-stream; charset=utf-8\r\n"
                "Cache-Control: no-store, no-cache, must-revalidate, private\r\n"
                "Connection: keep-alive\r\n"
                "X-Content-Type-Options: nosniff\r\n\r\n"
            ).encode("utf-8")
            writer.write(header)
            init_payload = json.dumps(self.hub.snapshot_state(), ensure_ascii=False)
            writer.write(f"event: state\ndata: {init_payload}\n\n".encode("utf-8"))
            await writer.drain()

            while True:
                evt_name, payload = await q.get()
                writer.write(f"event: {evt_name}\ndata: {payload}\n\n".encode("utf-8"))
                await writer.drain()
        except Exception:
            pass
        finally:
            self.hub.sse_clients.discard(q)
            with contextlib.suppress(Exception):
                writer.close()

    async def _send_json(self, writer: asyncio.StreamWriter, status: int, obj: Any, extra_headers: str = "") -> None:
        body = json.dumps(obj, ensure_ascii=False).encode("utf-8")
        reason = {
            200: "OK",
            400: "Bad Request",
            401: "Unauthorized",
            403: "Forbidden",
            404: "Not Found",
            429: "Too Many Requests",
            500: "Internal Server Error",
        }.get(status, "OK")
        hdr = (
            f"HTTP/1.1 {status} {reason}\r\n"
            f"Content-Type: application/json; charset=utf-8\r\n"
            f"Content-Length: {len(body)}\r\n"
            f"Cache-Control: no-store, no-cache, must-revalidate, private\r\n"
            f"{self.SECURITY_HEADERS}"
            f"{extra_headers}"
            f"Connection: close\r\n\r\n"
        ).encode("utf-8")
        writer.write(hdr + body)
        await writer.drain()

    async def _serve_static(self, writer: asyncio.StreamWriter, path: str, headers: Dict[str, str]) -> None:
        rel = "index.html" if path in ("", "/") else path.lstrip("/")
        pin_on = bool(self.hub.storage.settings.get("web_pass_on", True))
        authed = (not pin_on) or (self._get_session(headers) is not None)

        # Zero-Exposure Auth Gate: unauthenticated browsers NEVER receive dashboard HTML or app.js!
        if rel == "index.html" and not authed:
            rel = "login.html"
        elif rel in self.AUTH_STATIC and not authed:
            await self._send_json(writer, 401, {"error": "auth_required"})
            return
        elif rel not in self.PUBLIC_STATIC and rel not in self.AUTH_STATIC:
            await self._send_json(writer, 404, {"error": "File not found"})
            return

        web_root = WEB_DIR.resolve()
        file_path = (web_root / rel).resolve()
        if not file_path.is_relative_to(web_root) or not file_path.is_file():
            await self._send_json(writer, 404, {"error": "File not found"})
            return
        ctype, _ = mimetypes.guess_type(str(file_path))
        ctype = ctype or "application/octet-stream"
        data = file_path.read_bytes()
        hdr = (
            f"HTTP/1.1 200 OK\r\n"
            f"Content-Type: {ctype}; charset=utf-8\r\n"
            f"Content-Length: {len(data)}\r\n"
            f"Cache-Control: no-store, no-cache, must-revalidate, private\r\n"
            f"{self.SECURITY_HEADERS}"
            f"Connection: close\r\n\r\n"
        ).encode("utf-8")
        writer.write(hdr + data)
        await writer.drain()


async def main() -> None:
    parser = argparse.ArgumentParser(description="ESP32-S3 YouTube Player Server")
    parser.add_argument("--http-port", type=int, default=8000)
    parser.add_argument("--tcp-port", type=int, default=8888)
    parser.add_argument("--udp-port", type=int, default=8889)
    args = parser.parse_args()

    hub = ESPYouTubeHub(tcp_port=args.tcp_port, udp_port=args.udp_port)
    http = HttpServer(hub)

    loop = asyncio.get_running_loop()
    udp_transport, _ = await loop.create_datagram_endpoint(
        lambda: UdpDiscoveryProtocol(args.tcp_port, hub),
        local_addr=("0.0.0.0", args.udp_port),
        allow_broadcast=True,
    )
    tcp_server = await asyncio.start_server(hub.handle_esp_client, "0.0.0.0", args.tcp_port)
    http_server = await asyncio.start_server(http.handle_http, "0.0.0.0", args.http_port)

    asyncio.create_task(hub.telemetry_broadcaster())
    asyncio.create_task(hub.pc_apps_watcher())
    asyncio.create_task(hub.tiktok_auto_sync_watcher())

    lan_ips = get_lan_ips()
    pw_on = bool(hub.storage.settings.get("web_pass_on", True))
    pw_val = str(hub.storage.settings.get("web_password", "1510"))
    print("=" * 60)
    print("  ESP32-S3 YouTube Player Server Ready!")
    print(f"  Web Dashboard : http://localhost:{args.http_port}")
    for ip in lan_ips:
        print(f"  LAN Web UI    : http://{ip}:{args.http_port}")
    print(f"  Web Password  : {pw_val if pw_on else 'Tắt (không khóa)'}")
    print(f"  ESP32 TCP/UDP : TCP :{args.tcp_port} | UDP Discovery :{args.udp_port}")
    print("=" * 60)

    win_timer_enabled = False
    if sys.platform == "win32":
        with contextlib.suppress(Exception):
            ctypes.windll.winmm.timeBeginPeriod(1)
            win_timer_enabled = True

    try:
        await asyncio.gather(
            tcp_server.serve_forever(),
            http_server.serve_forever(),
        )
    finally:
        await asyncio.to_thread(hub.tiktok.close_gracefully_sync)
        udp_transport.close()
        if win_timer_enabled:
            with contextlib.suppress(Exception):
                ctypes.windll.winmm.timeEndPeriod(1)


if __name__ == "__main__":
    try:
        asyncio.run(main())
    except KeyboardInterrupt:
        print("\nServer stopped.")
