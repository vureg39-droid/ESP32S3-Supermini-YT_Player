import hashlib
import json
import secrets
import time
from pathlib import Path
from typing import Any, Dict, List, Tuple

DATA_DIR = Path(__file__).parent / "data"
SETTINGS_FILE = DATA_DIR / "settings.json"
HISTORY_FILE = DATA_DIR / "history.json"
FAVORITES_FILE = DATA_DIR / "favorites.json"

DEFAULT_SETTINGS: Dict[str, Any] = {
    "scale_mode": "fit",     # "fit" | "stretch" | "crop"
    "target_fps": 16,        # 15..18 FPS
    "jpeg_quality": 12,      # ffmpeg -q:v
    "volume": 75,            # 0..100
    "brightness": 220,       # 10..255
    "rotation": 3,           # 1 or 3 (landscape)
    "play_mode": "video",    # "video" | "music"
    "seek_step": 10,         # 10 | 15 | 30
    "auto_next": True,       # auto-play related video when current ends
    "norm": True,            # dynaudnorm loudness leveling
    "sponsor_block": True,   # skip sponsor segments automatically
    "city": "Tự động",       # weather city ("Tự động" or preset name)
    "tiktok_rotation": 0,    # 0 or 2 (portrait 0 deg / 180 deg)
    "tiktok_auto_next": True, # auto-advance to next TikTok clip when finished
    "tiktok_browser": "none", # "none" | "edge" | "chrome" | "firefox" | "brave"
    "web_pass_on": True,     # require password/PIN for Web Dashboard
    "web_password": "1510",  # displayed on ESP32 hardware TFT only (never sent in HTTP JSON)
    "web_pass_salt": "",     # per-install random salt for PBKDF2-HMAC-SHA256
    "web_pass_hash": "",     # PBKDF2-HMAC-SHA256 hash of web_password
    "web_token": "",         # random HttpOnly session cookie token
    "web_csrf": "",          # random per-session CSRF token required on POST/DELETE
}


def _hash_password(password: str, salt_hex: str) -> str:
    return hashlib.pbkdf2_hmac(
        "sha256",
        password.encode("utf-8"),
        bytes.fromhex(salt_hex),
        120_000,
    ).hex()


class Storage:
    def __init__(self) -> None:
        DATA_DIR.mkdir(parents=True, exist_ok=True)
        self.auth_epoch: int = 1
        self.settings: Dict[str, Any] = self._load_settings()
        self.history: List[Dict[str, Any]] = self._load_json_list(HISTORY_FILE)
        self.favorites: List[Dict[str, Any]] = self._load_json_list(FAVORITES_FILE)

    def _load_settings(self) -> Dict[str, Any]:
        merged = dict(DEFAULT_SETTINGS)
        if SETTINGS_FILE.exists():
            try:
                raw = json.loads(SETTINGS_FILE.read_text(encoding="utf-8"))
                if isinstance(raw, dict):
                    merged.update(raw)
            except Exception:
                pass
        dirty = False
        pw = str(merged.get("web_password") or "").strip()
        if len(pw) < 4:
            pw = "1510"
            merged["web_password"] = pw
            dirty = True
        salt = str(merged.get("web_pass_salt") or "").strip()
        if len(salt) != 32:
            salt = secrets.token_hex(16)
            merged["web_pass_salt"] = salt
            merged["web_pass_hash"] = _hash_password(pw, salt)
            dirty = True
        elif not str(merged.get("web_pass_hash") or "").strip():
            merged["web_pass_hash"] = _hash_password(pw, salt)
            dirty = True
        if not str(merged.get("web_token") or "").strip():
            merged["web_token"] = secrets.token_hex(16)
            dirty = True
        if not str(merged.get("web_csrf") or "").strip():
            merged["web_csrf"] = secrets.token_hex(16)
            dirty = True
        if dirty:
            try:
                SETTINGS_FILE.write_text(json.dumps(merged, indent=2, ensure_ascii=False), encoding="utf-8")
            except Exception:
                pass
        return merged

    def verify_password(self, candidate: str) -> bool:
        salt = str(self.settings.get("web_pass_salt") or "")
        stored_hash = str(self.settings.get("web_pass_hash") or "")
        if len(salt) == 32 and stored_hash:
            cand_hash = _hash_password(candidate, salt)
            return secrets.compare_digest(cand_hash.encode("ascii"), stored_hash.encode("ascii"))
        real_pw = str(self.settings.get("web_password", "1510"))
        return secrets.compare_digest(candidate.encode("utf-8"), real_pw.encode("utf-8"))

    def public_settings(self) -> Dict[str, Any]:
        # Never expose plaintext password, hash, salt, session token, or CSRF token over HTTP JSON
        cfg = dict(self.settings)
        for secret_key in ("web_token", "web_csrf", "web_pass_hash", "web_pass_salt", "web_password"):
            cfg.pop(secret_key, None)
        return cfg

    def esp_settings(self) -> Dict[str, Any]:
        # Sent over private LAN TCP to physical ESP32 TFT screen (includes web_password for display)
        cfg = dict(self.settings)
        for secret_key in ("web_token", "web_csrf", "web_pass_hash", "web_pass_salt"):
            cfg.pop(secret_key, None)
        return cfg

    def save_settings(self, patch: Dict[str, Any], allow_auth: bool = False) -> Dict[str, Any]:
        prev_pass = str(self.settings.get("web_password", "1510"))
        prev_on = bool(self.settings.get("web_pass_on", True))

        for key in DEFAULT_SETTINGS:
            if key in ("web_token", "web_csrf", "web_pass_hash", "web_pass_salt"):
                continue
            if not allow_auth and key in ("web_password", "web_pass_on"):
                continue
            if key in patch:
                self.settings[key] = patch[key]

        if self.settings["scale_mode"] not in ("fit", "stretch", "crop"):
            self.settings["scale_mode"] = "fit"
        self.settings["target_fps"] = max(15, min(18, int(self.settings["target_fps"])))
        self.settings["jpeg_quality"] = max(4, min(24, int(self.settings["jpeg_quality"])))
        self.settings["volume"] = max(0, min(100, int(self.settings["volume"])))
        self.settings["brightness"] = max(10, min(255, int(self.settings["brightness"])))
        self.settings["rotation"] = 3 if int(self.settings["rotation"]) == 3 else 1
        if self.settings["play_mode"] not in ("video", "music"):
            self.settings["play_mode"] = "video"
        step = int(self.settings.get("seek_step", 10))
        self.settings["seek_step"] = step if step in (10, 15, 30) else 10
        self.settings["auto_next"] = bool(self.settings.get("auto_next", True))
        self.settings["norm"] = bool(self.settings.get("norm", True))
        self.settings["sponsor_block"] = bool(self.settings.get("sponsor_block", True))
        city = str(self.settings.get("city") or "Tự động").strip()
        self.settings["city"] = city or "Tự động"
        self.settings["tiktok_rotation"] = int(self.settings.get("tiktok_rotation", 0)) & 3
        self.settings["tiktok_auto_next"] = bool(self.settings.get("tiktok_auto_next", True))
        tk_br = str(self.settings.get("tiktok_browser") or "none").strip().lower()
        self.settings["tiktok_browser"] = tk_br if tk_br in ("none", "edge", "chrome", "firefox", "brave") else "none"
        self.settings["web_pass_on"] = bool(self.settings.get("web_pass_on", True))
        pw = str(self.settings.get("web_password") or "").strip()
        if len(pw) < 4 or len(pw) > 24:
            pw = prev_pass
        self.settings["web_password"] = pw

        if pw != prev_pass or self.settings["web_pass_on"] != prev_on or not self.settings.get("web_token"):
            salt = secrets.token_hex(16)
            self.settings["web_pass_salt"] = salt
            self.settings["web_pass_hash"] = _hash_password(pw, salt)
            self.settings["web_token"] = secrets.token_hex(16)
            self.settings["web_csrf"] = secrets.token_hex(16)
            self.auth_epoch += 1

        SETTINGS_FILE.write_text(json.dumps(self.settings, indent=2, ensure_ascii=False), encoding="utf-8")
        return self.public_settings()

    def _load_json_list(self, path: Path) -> List[Dict[str, Any]]:
        if path.exists():
            try:
                raw = json.loads(path.read_text(encoding="utf-8"))
                if isinstance(raw, list):
                    return raw
            except Exception:
                pass
        return []

    def _persist_history(self) -> None:
        HISTORY_FILE.write_text(json.dumps(self.history, indent=2, ensure_ascii=False), encoding="utf-8")

    def _persist_favorites(self) -> None:
        FAVORITES_FILE.write_text(json.dumps(self.favorites, indent=2, ensure_ascii=False), encoding="utf-8")

    def add_history(self, item: Dict[str, Any]) -> List[Dict[str, Any]]:
        vid = item.get("id") or item.get("url")
        if str(vid).startswith("radio:"):
            return list(self.history)
        prev_count = 0
        for h in self.history:
            if (h.get("id") or h.get("url")) == vid:
                prev_count = max(prev_count, int(h.get("play_count") or 1))
        self.history = [h for h in self.history if (h.get("id") or h.get("url")) != vid]
        entry = {
            "id": item.get("id", ""),
            "title": item.get("title", "YouTube Video"),
            "channel": item.get("channel", ""),
            "duration": int(item.get("duration") or 0),
            "duration_str": item.get("duration_str", ""),
            "url": item.get("url", ""),
            "thumbnail": item.get("thumbnail", ""),
            "played_at": int(time.time()),
            "play_count": prev_count + 1,
        }
        self.history.insert(0, entry)
        self.history = self.history[:50]
        self._persist_history()
        return list(self.history)

    def is_favorite(self, vid: str) -> bool:
        if not vid:
            return False
        return any((f.get("id") or f.get("url")) == vid for f in self.favorites)

    def toggle_favorite(self, item: Dict[str, Any]) -> Tuple[bool, List[Dict[str, Any]]]:
        vid = item.get("id") or item.get("url")
        if not vid:
            return False, list(self.favorites)
        exists = any((f.get("id") or f.get("url")) == vid for f in self.favorites)
        if exists:
            self.favorites = [f for f in self.favorites if (f.get("id") or f.get("url")) != vid]
            self._persist_favorites()
            return False, list(self.favorites)
        entry = {
            "id": item.get("id", ""),
            "title": item.get("title", "YouTube Video"),
            "channel": item.get("channel", ""),
            "duration": int(item.get("duration") or 0),
            "duration_str": item.get("duration_str", ""),
            "url": item.get("url", ""),
            "thumbnail": item.get("thumbnail", ""),
            "saved_at": int(time.time()),
        }
        self.favorites.insert(0, entry)
        self.favorites = self.favorites[:40]
        self._persist_favorites()
        return True, list(self.favorites)

    def get_top_seeds(self, limit: int = 3) -> List[Dict[str, Any]]:
        if not self.history:
            return []
        scored: List[tuple] = []
        n = len(self.history)
        for idx, h in enumerate(self.history):
            cnt = int(h.get("play_count") or 1)
            recency = max(0, n - idx) / float(max(1, n))
            score = cnt * 3.0 + recency * 2.0
            scored.append((score, h))
        scored.sort(key=lambda pair: pair[0], reverse=True)
        return [dict(pair[1]) for pair in scored[:limit]]

    def delete_history_item(self, vid_id: str) -> List[Dict[str, Any]]:
        self.history = [h for h in self.history if h.get("id") != vid_id]
        self._persist_history()
        return list(self.history)

    def clear_history(self) -> List[Dict[str, Any]]:
        self.history = []
        self._persist_history()
        return []
