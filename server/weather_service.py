import asyncio
import datetime
import json
import threading
import time
import urllib.request
from typing import Any, Dict, List, Optional, Tuple

_WEATHER_LOCK = threading.Lock()
_GEO_CACHE: Tuple[float, str, float, float] = (0.0, "Hà Nội", 21.0285, 105.8542)
_WEATHER_CACHE: Dict[str, Tuple[float, Dict[str, Any]]] = {}
_GEO_TTL_SEC = 3600.0
_WEATHER_TTL_SEC = 600.0

PRESET_CITIES: Dict[str, Tuple[float, float]] = {
    "Hà Nội": (21.0285, 105.8542),
    "TP. Hồ Chí Minh": (10.8231, 106.6297),
    "Đà Nẵng": (16.0544, 108.2022),
    "Hải Phòng": (20.8449, 106.6881),
    "Cần Thơ": (10.0452, 105.7469),
    "Huế": (16.4637, 107.5909),
    "Nha Trang": (12.2388, 109.1967),
    "Đà Lạt": (11.9404, 108.4583),
    "Vũng Tàu": (10.4114, 107.1362),
    "Nghệ An": (18.6796, 105.6813),
    "Thanh Hóa": (19.8067, 105.7852),
    "Quảng Ninh": (20.9510, 107.0748),
    "Bắc Ninh": (21.1861, 106.0763),
    "Đồng Nai": (10.9574, 106.8427),
}

_CITY_VN_MAP = {
    "Hanoi": "Hà Nội",
    "Ha Noi": "Hà Nội",
    "Ho Chi Minh City": "TP. Hồ Chí Minh",
    "Ho Chi Minh": "TP. Hồ Chí Minh",
    "Da Nang": "Đà Nẵng",
    "Hai Phong": "Hải Phòng",
    "Can Tho": "Cần Thơ",
    "Bien Hoa": "Biên Hòa",
    "Nha Trang": "Nha Trang",
    "Hue": "Huế",
    "Vung Tau": "Vũng Tàu",
    "Da Lat": "Đà Lạt",
}

_DOW_SHORT = ["T2", "T3", "T4", "T5", "T6", "T7", "CN"]


def _map_wmo_weather(code: int, is_day: int) -> Tuple[str, str]:
    if code == 0:
        return ("Trời quang", "sun") if is_day else ("Đêm quang", "moon")
    if code in (1, 2):
        return ("Ít mây", "partly" if is_day else "moon")
    if code == 3:
        return ("Nhiều mây", "cloud")
    if code in (45, 48):
        return ("Sương mù", "fog")
    if code in (51, 53, 55, 56, 57):
        return ("Mưa phùn", "rain")
    if code in (61, 63, 65, 66, 67, 80, 81, 82):
        return ("Trời mưa", "rain")
    if code in (71, 73, 75, 77, 85, 86):
        return ("Tuyết rơi", "cloud")
    if code in (95, 96, 99):
        return ("Mưa dông", "storm")
    return ("Nhiều mây", "cloud")


def _get_geo_sync() -> Tuple[str, float, float]:
    global _GEO_CACHE
    now = time.monotonic()
    with _WEATHER_LOCK:
        ts, city, lat, lon = _GEO_CACHE
        if ts > 0 and (now - ts) <= _GEO_TTL_SEC:
            return city, lat, lon

    city, lat, lon = "Hà Nội", 21.0285, 105.8542
    try:
        req = urllib.request.Request(
            "http://ip-api.com/json/?fields=status,city,lat,lon",
            headers={"User-Agent": "ESP32YouTubeServer/1.0"},
        )
        with urllib.request.urlopen(req, timeout=3.0) as resp:
            data = json.loads(resp.read().decode("utf-8", errors="ignore"))
            if data.get("status") == "success":
                raw_city = str(data.get("city") or "Hà Nội").strip()
                city = _CITY_VN_MAP.get(raw_city, raw_city)
                lat = float(data.get("lat") or lat)
                lon = float(data.get("lon") or lon)
    except Exception:
        pass

    with _WEATHER_LOCK:
        _GEO_CACHE = (now, city, lat, lon)
    return city, lat, lon


def _resolve_city_coords(city_pref: Optional[str]) -> Tuple[str, float, float]:
    pref = (city_pref or "").strip()
    if pref and pref != "Tự động" and pref in PRESET_CITIES:
        lat, lon = PRESET_CITIES[pref]
        return pref, lat, lon
    return _get_geo_sync()


def _get_weather_sync(city_pref: Optional[str] = None, force: bool = False) -> Dict[str, Any]:
    now = time.monotonic()
    city, lat, lon = _resolve_city_coords(city_pref)
    cache_key = city

    if not force:
        with _WEATHER_LOCK:
            hit = _WEATHER_CACHE.get(cache_key)
            if hit and (now - hit[0]) <= _WEATHER_TTL_SEC:
                out = dict(hit[1])
                out["epoch"] = int(time.time())
                return out

    url = (
        f"https://api.open-meteo.com/v1/forecast?latitude={lat:.4f}&longitude={lon:.4f}"
        "&current=temperature_2m,relative_humidity_2m,weather_code,is_day,wind_speed_10m"
        "&daily=weather_code,temperature_2m_max,temperature_2m_min,precipitation_probability_max"
        "&timezone=auto&forecast_days=6"
    )
    try:
        req = urllib.request.Request(url, headers={"User-Agent": "ESP32YouTubeServer/1.0"})
        with urllib.request.urlopen(req, timeout=4.5) as resp:
            raw = json.loads(resp.read().decode("utf-8", errors="ignore"))
            cur = raw.get("current") or {}
            daily = raw.get("daily") or {}
            temp = round(float(cur.get("temperature_2m", 0.0)), 1)
            hum = int(round(float(cur.get("relative_humidity_2m", 0))))
            wmo = int(cur.get("weather_code", 3))
            is_day = int(cur.get("is_day", 1))
            wind = round(float(cur.get("wind_speed_10m", 0.0)), 1)
            cond_text, icon = _map_wmo_weather(wmo, is_day)

            days_out: List[Dict[str, Any]] = []
            times = daily.get("time") or []
            codes = daily.get("weather_code") or []
            his = daily.get("temperature_2m_max") or []
            los = daily.get("temperature_2m_min") or []
            rains = daily.get("precipitation_probability_max") or []
            for d_str, c_val, hi_v, lo_v, r_v in zip(times, codes, his, los, rains):
                try:
                    yy, mm, dd = map(int, str(d_str).split("-"))
                    dow = _DOW_SHORT[datetime.date(yy, mm, dd).weekday()]
                except Exception:
                    dow = "--"
                days_out.append(
                    {
                        "dow": dow,
                        "code": int(c_val or 0),
                        "hi": int(round(float(hi_v or 0))),
                        "lo": int(round(float(lo_v or 0))),
                        "rain": int(round(float(r_v or 0))),
                    }
                )

            payload = {
                "ok": True,
                "city": city,
                "temp_c": temp,
                "humidity": hum,
                "wind_kmh": wind,
                "code": wmo,
                "is_day": is_day,
                "condition": cond_text,
                "icon": icon,
                "lo": days_out[0]["lo"] if days_out else int(round(temp - 3)),
                "hi": days_out[0]["hi"] if days_out else int(round(temp + 3)),
                "rain": days_out[0]["rain"] if days_out else 0,
                "days": days_out[1:6],  # Next 5 days
                "epoch": int(time.time()),
            }
            with _WEATHER_LOCK:
                _WEATHER_CACHE[cache_key] = (time.monotonic(), dict(payload))
            return payload
    except Exception:
        with _WEATHER_LOCK:
            prev = _WEATHER_CACHE.get(cache_key)
            if prev:
                out = dict(prev[1])
                out["epoch"] = int(time.time())
                return out
        return {
            "ok": False,
            "city": city,
            "temp_c": 0.0,
            "humidity": 0,
            "wind_kmh": 0.0,
            "code": 3,
            "is_day": 1,
            "condition": "Chưa có dữ liệu",
            "icon": "cloud",
            "lo": 0,
            "hi": 0,
            "rain": 0,
            "days": [],
            "epoch": int(time.time()),
        }


async def get_weather(city_pref: Optional[str] = None, force: bool = False) -> Dict[str, Any]:
    return await asyncio.to_thread(_get_weather_sync, city_pref, force)
