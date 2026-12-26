#!/usr/bin/env python3
"""
prepare_vocab.py - Chuan hoa tu vung tieng Trung (ho tro cap do & cau vi du) cho ChineseFlashcard_S3.

Ho tro:
  - Goi Anki .apkg (ca collection.anki21b nen zstd & collection.anki2/anki21)
  - Anki Plain Text (.txt phan tach Tab, loc HTML & [sound:...])
  - File pipe-separated (.txt dinh dang 4/5/7 cot)
  - File .csv & .json HSK
  - Gop tiep vao vocab.txt hien tai (--merge) de giu nguyen ID, cap do & vi du cu

Xuat ra:
  - vocab.txt         (UTF-8 khong BOM: id|hanzi|pinyin|meaning|category|example_zh|example_vi)
  - charset.txt       (toan bo ky tu duy nhat gom chu Han + vi du + Pinyin + Tieng Viet + UI)
  - charset_hanzi.txt (ky tu Han cua tu vung cho font_hanzi_48.c)
  - charset_ui.txt    (ky tu non-CJK cho font_ui_18.c)
"""

from __future__ import annotations

import argparse
import csv
import html
import json
import re
import sqlite3
import sys
import tempfile
import unicodedata
import zipfile
from dataclasses import dataclass
from pathlib import Path
from typing import Iterable, List, Optional, Sequence, Tuple

# Toan bo chuoi giao dien tieng Viet xuat hien tren man hinh LVGL cua firmware
FIRMWARE_UI_STRINGS = (
    "Ôn: Mới: Thẻ # USB Đang nạp từ vựng... Flashcard Tiếng Trung "
    "LILYGO T-Display-S3 Không có dữ liệu Nạp vocab.txt vào LittleFS "
    "[Bấm Trái để xem Pinyin] [L] Gợi ý [R] Lật thẻ [L] Ẩn gợi ý "
    "[L] Quên | 2x: Khó [R] Nhớ 2x: Dễ "
    "Hoàn thành hôm nay! Hoàn thành: Đã ôn: Từ mới: Thuộc lâu: [L] Cài đặt [L 2x] Đổi cấp độ [R] Học +10 từ "
    "ĐỒNG BỘ & CẤU HÌNH Chế độ: Wi-Fi STA Phát Wi-Fi (AP) Đang kết nối Wi-Fi... "
    "Mạng: Truy cập: Bấm [R] để đồng bộ LAN Đang đồng bộ NTP... "
    "Đang tải từ vựng... Đang sao lưu tiến độ... Đồng bộ thành công! "
    "Lỗi: Chưa đặt URL Server Lỗi: Chưa kết nối Wi-Fi STA "
    "Lỗi đồng bộ từ vựng Lỗi sao lưu tiến độ Đã tải từ vựng mới! "
    "Đã upload từ vựng! [L] Thoát [R] Sync LAN "
    "CÀI ĐẶT HỆ THỐNG Cấp độ: Độ sáng Từ mới/ngày Tự ngủ Đồng bộ Wi-Fi "
    "Ngủ sâu ngay Xóa tiến độ học Tắt phút Bấm [R] lần nữa để xóa! "
    "Đã xóa toàn bộ tiến độ! [L] Chọn mục [R] Thay đổi Đang lưu & ngủ... "
    "CHỌN CẤP ĐỘ Tất cả Chọn cấp độ Vào học Hủy từ [L] Chọn | Giữ: Hủy [R] Vào học "
    "VD: VÍ DỤ Chi tiết ví dụ [R giữ] Xem ví dụ [L/R] Quay lại thẻ [R giữ] Đóng ví dụ "
    "aáàảãạăắằẳẵặâấầẩẫậeéèẻẽẹêếềểễệiíìỉĩịoóòỏõọôốồổỗộơớờởỡợ"
    "uúùủũụưứừửữựyýỳỷỹỵđ"
    "AÁÀẢÃẠĂẮẰẲẴẶÂẤẦẨẪẬEÉÈẺẼẸÊẾỀỂỄỆIÍÌỈĨỊOÓÒỎÕỌÔỐỒỔỖỘƠỚỜỞỠỢ"
    "UÚÙỦŨỤƯỨỪỬỮỰYÝỲỶỸỴĐ"
    "āáǎàēéěèīíǐìōóǒòūúǔùǖǘǚǜĀÁǍÀĒÉĚÈĪÍǏÌŌÓǑÒŪÚǓÙǕǗǙǛüÜ"
    "，。？！；：、“”‘’（）《》、"
    "…•°%×✓·<>+-*/:|[]()"
)

CJK_RE = re.compile(r"[\u3400-\u4dbf\u4e00-\u9fff\uf900-\ufaff]")
CJK_ADJ_SPACE_RE = re.compile(r"(?<=[\u3000-\u9fff\uff00-\uffef])\s+(?=[\u3000-\u9fff\uff00-\uffef])")
HTML_COMMENT_RE = re.compile(r"<!--[\s\S]*?-->")
HTML_TAG_RE = re.compile(r"<[^>]+>")
SOUND_TAG_RE = re.compile(r"\[sound:[^\]]*\]", re.IGNORECASE)
BRACKET_NOTE_RE = re.compile(r"(\([^)]*\)|\[[^\]]*\]|【[^】]*】)")
WHITESPACE_RE = re.compile(r"\s+")
LINE_BREAK_TAG_RE = re.compile(r"<\s*(?:br|div|p|li)\b[^>]*>", re.IGNORECASE)
HSK_DECK_RE = re.compile(r"HSK\s*(\d+(?:\s*-\s*\d+)?)", re.IGNORECASE)


@dataclass
class VocabEntry:
    card_id: int
    hanzi: str
    pinyin: str
    meaning: str
    category: str = "Chung"
    example_zh: str = ""
    example_vi: str = ""


RawVocabTuple = Tuple[
    Optional[int],
    str,
    str,
    str,
    Optional[str],
    Optional[str],
    Optional[str],
]


def is_cjk_char(ch: str) -> bool:
    code = ord(ch)
    return (
        0x3400 <= code <= 0x4DBF
        or 0x4E00 <= code <= 0x9FFF
        or 0xF900 <= code <= 0xFAFF
        or 0x20000 <= code <= 0x2A6DF
    )


def strip_markup(text: str, join_tags_with_space: bool = True) -> str:
    if not text:
        return ""
    sep = " " if join_tags_with_space else ""
    text = LINE_BREAK_TAG_RE.sub("; " if join_tags_with_space else " ", text)
    text = SOUND_TAG_RE.sub(" ", text)
    text = HTML_COMMENT_RE.sub(" ", text)
    text = HTML_TAG_RE.sub(sep, text)
    text = html.unescape(text)
    text = text.replace("|", "/").replace("\r", " ").replace("\n", " ").replace("\t", " ")
    return unicodedata.normalize("NFC", WHITESPACE_RE.sub(" ", text).strip())


def clean_hanzi(raw: str) -> str:
    cleaned = strip_markup(raw, join_tags_with_space=False)
    cleaned = BRACKET_NOTE_RE.sub("", cleaned).strip()
    return WHITESPACE_RE.sub("", cleaned) if CJK_RE.search(cleaned) else cleaned


def clean_pinyin(raw: str) -> str:
    cleaned = strip_markup(raw, join_tags_with_space=True)
    cleaned = cleaned.strip("[]() ")
    return WHITESPACE_RE.sub(" ", cleaned).strip()


def clean_category(raw: Optional[str], fallback: str = "Chung", max_len: int = 24) -> str:
    if not raw:
        return fallback
    cleaned = strip_markup(str(raw), join_tags_with_space=True).strip(" ,;:-/")
    if not cleaned:
        return fallback
    if len(cleaned) > max_len:
        cleaned = cleaned[:max_len].strip()
    return cleaned or fallback


def clean_example_zh(raw: Optional[str], max_len: int = 72) -> str:
    if not raw:
        return ""
    # Thay the HTML tag bang chuoi rong de khong tach roi cac chu Han (<span class="tone1">老</span>...)
    text = strip_markup(str(raw), join_tags_with_space=False)
    if not text:
        return ""
    text = CJK_ADJ_SPACE_RE.sub("", text)
    text = WHITESPACE_RE.sub(" ", text).strip()
    if len(text) <= max_len:
        return text
    return f"{text[: max(1, max_len - 1)].rstrip()}…"


def clean_example_vi(raw: Optional[str], max_len: int = 80) -> str:
    if not raw:
        return ""
    text = strip_markup(str(raw), join_tags_with_space=True)
    if not text:
        return ""
    if len(text) <= max_len:
        return text
    limit = max(1, max_len - 1)
    cut = text[:limit].rstrip()
    last_space = cut.rfind(" ")
    if last_space >= max(8, limit // 2):
        cut = cut[:last_space].rstrip(" ,;:-/")
    return f"{cut}…"


def clean_vietnamese_meaning(raw: str, max_len: int = 45) -> Tuple[str, bool]:
    """
    Lam sach nghia tieng Viet va rut gon ve toi da max_len ky tu.
    Tra ve (meaning_sach, da_bi_cat_ngan).
    """
    cleaned = strip_markup(raw, join_tags_with_space=True)
    if not cleaned:
        return "", False

    without_notes = BRACKET_NOTE_RE.sub(" ", cleaned)
    without_notes = WHITESPACE_RE.sub(" ", without_notes).strip(" ,;:-/")
    text = without_notes if without_notes else cleaned.strip(" ,;:-/")

    text = re.sub(r"\s*([;,/])\s*", r"\1 ", text)
    text = WHITESPACE_RE.sub(" ", text).strip(" ,;:-/")

    if len(text) <= max_len:
        return text, False

    clauses = [c.strip(" ,;:-/") for c in re.split(r"[;/]+", text) if c.strip(" ,;:-/")]
    selected: List[str] = []
    for clause in clauses:
        candidate = ", ".join(selected + [clause]) if selected else clause
        if len(candidate) <= max_len:
            selected.append(clause)
        else:
            break

    if selected:
        joined = ", ".join(selected)
        if len(joined) <= max_len:
            return joined, True

    sub_clauses = [c.strip(" ,;:-/") for c in text.split(",") if c.strip(" ,;:-/")]
    selected = []
    for clause in sub_clauses:
        candidate = ", ".join(selected + [clause]) if selected else clause
        if len(candidate) <= max_len:
            selected.append(clause)
        else:
            break

    if selected:
        joined = ", ".join(selected)
        if len(joined) <= max_len:
            return joined, True

    limit = max(1, max_len - 1)
    cut = text[:limit].rstrip()
    if " " in text[: limit + 1] and len(text) > limit:
        last_space = cut.rfind(" ")
        if last_space >= max(6, limit // 2):
            cut = cut[:last_space].rstrip(" ,;:-/")
    return f"{cut}…", True


def _pick_columns_from_row(cols: Sequence[str]) -> Optional[RawVocabTuple]:
    cols = [c.strip() for c in cols]
    if len(cols) < 3:
        return None

    # Dinh dang id|hanzi|pinyin|meaning[|category[|example_zh[|example_vi]]]
    if len(cols) >= 4 and cols[0].isdigit():
        cat = cols[4] if len(cols) >= 5 and cols[4] else None
        ex_zh = cols[5] if len(cols) >= 6 and cols[5] else None
        ex_vi = cols[6] if len(cols) >= 7 and cols[6] else None
        return int(cols[0]), cols[1], cols[2], cols[3], cat, ex_zh, ex_vi

    # Tu nhan dien cot chu Han
    cjk_indices = [i for i, val in enumerate(cols) if CJK_RE.search(strip_markup(val))]
    if cjk_indices:
        h_idx = cjk_indices[0]
        others = [cols[i] for i in range(len(cols)) if i != h_idx]
        if len(others) >= 2:
            cat = others[2] if len(others) >= 3 and others[2] else None
            ex_zh = others[3] if len(others) >= 4 and others[3] else None
            ex_vi = others[4] if len(others) >= 5 and others[4] else None
            return None, cols[h_idx], others[0], others[1], cat, ex_zh, ex_vi

    cat = cols[3] if len(cols) >= 4 and cols[3] else None
    ex_zh = cols[4] if len(cols) >= 5 and cols[4] else None
    ex_vi = cols[5] if len(cols) >= 6 and cols[5] else None
    return None, cols[0], cols[1], cols[2], cat, ex_zh, ex_vi


def parse_txt_file(path: Path) -> List[RawVocabTuple]:
    entries: List[RawVocabTuple] = []
    raw_lines = path.read_text(encoding="utf-8-sig").splitlines()

    for line in raw_lines:
        stripped = line.strip()
        if not stripped or stripped.startswith("#"):
            continue

        if "|" in stripped and "\t" not in stripped:
            parts = stripped.split("|")
            picked = _pick_columns_from_row(parts)
            if picked:
                entries.append(picked)
            continue

        if "\t" in line:
            parts = line.split("\t")
            picked = _pick_columns_from_row(parts)
            if picked:
                entries.append(picked)
            continue

        if "," in stripped:
            row = next(csv.reader([stripped]))
            picked = _pick_columns_from_row(row)
            if picked:
                entries.append(picked)

    return entries


def parse_csv_file(path: Path) -> List[RawVocabTuple]:
    entries: List[RawVocabTuple] = []
    with path.open("r", encoding="utf-8-sig", newline="") as f:
        sample = f.read(4096)
        f.seek(0)
        try:
            dialect = csv.Sniffer().sniff(sample, delimiters=",;\t|")
        except csv.Error:
            dialect = csv.excel

        rows = list(csv.reader(f, dialect))
        if not rows:
            return entries

        header_lower = [c.strip().lower() for c in rows[0]]
        hanzi_keys = {"hanzi", "simplified", "chinese", "word", "front", "char", "han_tu"}
        pinyin_keys = {"pinyin", "pronunciation", "reading", "py"}
        meaning_keys = {"meaning", "vietnamese", "definition", "back", "translation", "nghia", "vi"}
        cat_keys = {"category", "level", "deck", "hsk", "cap_do", "tag", "group"}
        ex_zh_keys = {"example_zh", "example", "sentence", "vi_du", "vidu"}
        ex_vi_keys = {"example_vi", "example_vn", "example_translation", "dich_vi_du"}
        id_keys = {"id", "no", "index"}

        h_idx = next((i for i, k in enumerate(header_lower) if k in hanzi_keys), None)
        p_idx = next((i for i, k in enumerate(header_lower) if k in pinyin_keys), None)
        m_idx = next((i for i, k in enumerate(header_lower) if k in meaning_keys), None)
        c_idx = next((i for i, k in enumerate(header_lower) if k in cat_keys), None)
        ez_idx = next((i for i, k in enumerate(header_lower) if k in ex_zh_keys), None)
        ev_idx = next((i for i, k in enumerate(header_lower) if k in ex_vi_keys), None)
        id_idx = next((i for i, k in enumerate(header_lower) if k in id_keys), None)

        has_header = h_idx is not None and (p_idx is not None or m_idx is not None)
        data_rows = rows[1:] if has_header else rows

        for row in data_rows:
            if not any(cell.strip() for cell in row):
                continue
            if has_header:
                cid = int(row[id_idx].strip()) if (id_idx is not None and id_idx < len(row) and row[id_idx].strip().isdigit()) else None
                hz = row[h_idx] if h_idx is not None and h_idx < len(row) else ""
                py = row[p_idx] if p_idx is not None and p_idx < len(row) else ""
                mn = row[m_idx] if m_idx is not None and m_idx < len(row) else ""
                cat = row[c_idx].strip() if (c_idx is not None and c_idx < len(row) and row[c_idx].strip()) else None
                ez = row[ez_idx].strip() if (ez_idx is not None and ez_idx < len(row) and row[ez_idx].strip()) else None
                ev = row[ev_idx].strip() if (ev_idx is not None and ev_idx < len(row) and row[ev_idx].strip()) else None
                entries.append((cid, hz, py, mn, cat, ez, ev))
            else:
                picked = _pick_columns_from_row(row)
                if picked:
                    entries.append(picked)

    return entries


def _extract_json_item(item: object) -> Optional[RawVocabTuple]:
    if isinstance(item, (list, tuple)):
        return _pick_columns_from_row([str(x) for x in item])

    if not isinstance(item, dict):
        return None

    cid_raw = item.get("id")
    cid = int(cid_raw) if isinstance(cid_raw, int) or (isinstance(cid_raw, str) and cid_raw.isdigit()) else None

    hz = ""
    for key in ("hanzi", "simplified", "chinese", "word", "front", "character"):
        val = item.get(key)
        if isinstance(val, str) and val.strip():
            hz = val
            break

    py = ""
    for key in ("pinyin", "pronunciation", "reading", "py"):
        val = item.get(key)
        if isinstance(val, str) and val.strip():
            py = val
            break

    mn = ""
    for key in ("meaning", "vietnamese", "vi", "nghia", "definition", "translation", "back", "meanings"):
        val = item.get(key)
        if isinstance(val, list):
            mn = "; ".join(str(x) for x in val if x)
            break
        if isinstance(val, str) and val.strip():
            mn = val
            break

    cat: Optional[str] = None
    for key in ("category", "level", "deck", "hsk", "cap_do", "tag"):
        val = item.get(key)
        if isinstance(val, list) and val:
            cat = str(val[0]).strip()
            break
        if isinstance(val, (str, int)) and str(val).strip():
            s = str(val).strip()
            cat = f"HSK {s}" if (key == "hsk" and s.isdigit()) else s
            break

    ez: Optional[str] = None
    for key in ("example_zh", "example", "sentence", "vi_du"):
        val = item.get(key)
        if isinstance(val, str) and val.strip():
            ez = val
            break

    ev: Optional[str] = None
    for key in ("example_vi", "example_vn", "example_translation", "dich_vi_du"):
        val = item.get(key)
        if isinstance(val, str) and val.strip():
            ev = val
            break

    if isinstance(item.get("forms"), list) and item["forms"]:
        first_form = item["forms"][0]
        if isinstance(first_form, dict):
            if not py:
                trans = first_form.get("transcriptions")
                if isinstance(trans, dict):
                    py = str(trans.get("pinyin") or "")
            if not mn:
                meanings = first_form.get("meanings")
                if isinstance(meanings, list):
                    mn = "; ".join(str(x) for x in meanings if x)

    if not hz:
        return None
    return cid, hz, py, mn, cat, ez, ev


def parse_json_file(path: Path) -> List[RawVocabTuple]:
    data = json.loads(path.read_text(encoding="utf-8-sig"))
    items: Sequence[object]
    if isinstance(data, list):
        items = data
    elif isinstance(data, dict):
        for key in ("words", "items", "data", "vocab", "cards"):
            if isinstance(data.get(key), list):
                items = data[key]
                break
        else:
            items = [data]
    else:
        return []

    entries: List[RawVocabTuple] = []
    for item in items:
        parsed = _extract_json_item(item)
        if parsed:
            entries.append(parsed)
    return entries


def _normalize_deck_category(raw_deck: str, raw_tags: str = "") -> Optional[str]:
    candidates = []
    if raw_deck:
        leaf = raw_deck.replace("\x1f", "::").split("::")[-1].strip()
        if leaf and leaf.lower() != "default":
            candidates.append(leaf)
    if raw_tags:
        candidates.append(raw_tags)

    for cand in candidates:
        m = HSK_DECK_RE.search(cand)
        if m:
            num = re.sub(r"\s+", "", m.group(1))
            return f"HSK {num}"

    if candidates:
        return candidates[0]
    return None


def _pick_anki_field_indices(field_names: Sequence[str]) -> Tuple[int, Optional[int], Optional[int], Optional[int], Optional[int], Optional[int], Optional[int]]:
    lowered = [f.strip().lower() for f in field_names]

    def find_first(patterns: Sequence[str]) -> Optional[int]:
        for pat in patterns:
            for idx, name in enumerate(lowered):
                if pat in name:
                    return idx
        return None

    h_idx = find_first(("hanzi", "simplified", "chinese", "word", "front", "từ vựng", "chữ hán", "expression", "kanji"))
    if h_idx is None:
        h_idx = 0
    p_idx = find_first(("pinyin", "phiên âm", "pronunciation", "reading"))
    vn_idx = find_first(("nghĩa (vn)", "vietnamese", "tiếng việt", "nghĩa", "meaning", "back", "definition", "translation"))
    en_idx = find_first(("nghĩa (en)", "english", "meaning", "definition"))
    c_idx = find_first(("category", "level", "deck", "hsk", "cấp độ"))
    ez_idx = find_first(("ví dụ 1", "example 1", "example_zh", "example", "sentence", "ví dụ"))
    # Uu tien ban dich cua vi du 1
    ev_idx = None
    for pat in ("ví dụ 1 (bản dịch", "ví dụ 1 (vn", "example 1 (vn", "example_vi", "dịch ví dụ", "bản dịch vn"):
        for idx, name in enumerate(lowered):
            if pat in name:
                ev_idx = idx
                break
        if ev_idx is not None:
            break
    return h_idx, p_idx, vn_idx, en_idx, c_idx, ez_idx, ev_idx


def parse_apkg_file(path: Path) -> List[RawVocabTuple]:
    entries: List[RawVocabTuple] = []
    with zipfile.ZipFile(path, "r") as zf:
        names = set(zf.namelist())
        with tempfile.TemporaryDirectory() as td:
            db_path = Path(td) / "anki_col.sqlite"
            if "collection.anki21b" in names:
                try:
                    import zstandard
                except ImportError as exc:
                    raise RuntimeError(
                        "File .apkg dung dinh dang moi (collection.anki21b). Hay cai dat: pip install zstandard"
                    ) from exc
                dctx = zstandard.ZstdDecompressor()
                with zf.open("collection.anki21b") as src, open(db_path, "wb") as dst:
                    dctx.copy_stream(src, dst)
            elif "collection.anki21" in names:
                db_path.write_bytes(zf.read("collection.anki21"))
            elif "collection.anki2" in names:
                db_path.write_bytes(zf.read("collection.anki2"))
            else:
                return entries

            con = sqlite3.connect(db_path)
            try:
                con.create_collation(
                    "unicase",
                    lambda a, b: ((a or "").lower() > (b or "").lower()) - ((a or "").lower() < (b or "").lower()),
                )
                cur = con.cursor()
                tables = {r[0] for r in cur.execute("SELECT name FROM sqlite_master WHERE type='table'")}

                model_fields: dict[int, List[str]] = {}
                deck_names: dict[int, str] = {}

                if "notetypes" in tables and "fields" in tables:
                    for ntid, in cur.execute("SELECT id FROM notetypes"):
                        flds = [r[0] for r in cur.execute("SELECT name FROM fields WHERE ntid = ? ORDER BY ord", (ntid,))]
                        model_fields[int(ntid)] = flds
                if "decks" in tables:
                    for did, dname in cur.execute("SELECT id, name FROM decks"):
                        deck_names[int(did)] = str(dname)

                if (not model_fields or not deck_names) and "col" in tables:
                    row = cur.execute("SELECT models, decks FROM col").fetchone()
                    if row:
                        models_json = json.loads(row[0] or "{}")
                        decks_json = json.loads(row[1] or "{}")
                        if not model_fields:
                            for mid_s, mobj in models_json.items():
                                model_fields[int(mid_s)] = [f.get("name", "") for f in mobj.get("flds", [])]
                        if not deck_names:
                            for did_s, dobj in decks_json.items():
                                deck_names[int(did_s)] = str(dobj.get("name", ""))

                model_map = {mid: _pick_anki_field_indices(flds) for mid, flds in model_fields.items()}

                note_rows = cur.execute("""
                    SELECT n.id, n.mid, n.tags, n.flds, MIN(c.did)
                    FROM notes n
                    LEFT JOIN cards c ON c.nid = n.id
                    GROUP BY n.id
                    ORDER BY n.id
                """).fetchall()

                for _nid, mid, tags, flds_raw, did in note_rows:
                    parts = (flds_raw or "").split("\x1f")
                    if not parts:
                        continue
                    h_idx, p_idx, vn_idx, en_idx, c_idx, ez_idx, ev_idx = model_map.get(
                        int(mid), (0, 1, 2, None, None, None, None)
                    )
                    hz = parts[h_idx] if h_idx < len(parts) else ""
                    py = parts[p_idx] if (p_idx is not None and p_idx < len(parts)) else ""
                    mn = ""
                    if vn_idx is not None and vn_idx < len(parts) and strip_markup(parts[vn_idx]):
                        mn = parts[vn_idx]
                    elif en_idx is not None and en_idx < len(parts):
                        mn = parts[en_idx]
                    elif len(parts) >= 3:
                        mn = parts[2]

                    raw_deck = deck_names.get(int(did), "") if did is not None else ""
                    cat = None
                    if c_idx is not None and c_idx < len(parts) and strip_markup(parts[c_idx]):
                        cat = strip_markup(parts[c_idx])
                    if not cat:
                        cat = _normalize_deck_category(raw_deck, tags or "")

                    ez = parts[ez_idx] if (ez_idx is not None and ez_idx < len(parts)) else None
                    ev = parts[ev_idx] if (ev_idx is not None and ev_idx < len(parts)) else None

                    entries.append((None, hz, py, mn, cat, ez, ev))
            finally:
                con.close()
    return entries


def load_source_file(path: Path) -> List[RawVocabTuple]:
    suffix = path.suffix.lower()
    if suffix == ".apkg":
        return parse_apkg_file(path)
    if suffix == ".json":
        return parse_json_file(path)
    if suffix == ".csv":
        return parse_csv_file(path)
    return parse_txt_file(path)


def normalize_and_merge(
    raw_records: Iterable[RawVocabTuple],
    existing_vocab_path: Optional[Path] = None,
    max_len: int = 45,
    default_category: str = "Chung",
) -> Tuple[List[VocabEntry], dict]:
    entries: List[VocabEntry] = []
    seen_hanzi: set[str] = set()
    used_ids: set[int] = set()
    max_id = 0
    fallback_cat = clean_category(default_category, fallback="Chung")

    if existing_vocab_path and existing_vocab_path.exists():
        for cid, hz, py, mn, raw_cat, raw_ez, raw_ev in parse_txt_file(existing_vocab_path):
            hz_c = clean_hanzi(hz)
            py_c = clean_pinyin(py)
            mn_c, _ = clean_vietnamese_meaning(mn, max_len=max_len)
            cat_c = clean_category(raw_cat, fallback="Chung")
            ez_c = clean_example_zh(raw_ez)
            ev_c = clean_example_vi(raw_ev)
            if not hz_c or not mn_c:
                continue
            assigned_id = cid if (cid is not None and cid > 0 and cid not in used_ids) else (max_id + 1)
            used_ids.add(assigned_id)
            max_id = max(max_id, assigned_id)
            seen_hanzi.add(hz_c)
            entries.append(VocabEntry(assigned_id, hz_c, py_c, mn_c, cat_c, ez_c, ev_c))

    stats = {
        "existing_kept": len(entries),
        "added": 0,
        "duplicates_skipped": 0,
        "invalid_skipped": 0,
        "truncated_meanings": 0,
        "with_example": sum(1 for e in entries if e.example_zh),
    }

    preserve_input_ids = len(entries) == 0

    for cid, raw_hz, raw_py, raw_mn, raw_cat, raw_ez, raw_ev in raw_records:
        hz_c = clean_hanzi(raw_hz)
        py_c = clean_pinyin(raw_py)
        mn_c, truncated = clean_vietnamese_meaning(raw_mn, max_len=max_len)
        cat_c = clean_category(raw_cat, fallback=fallback_cat)
        ez_c = clean_example_zh(raw_ez)
        ev_c = clean_example_vi(raw_ev)

        if not hz_c or not mn_c:
            stats["invalid_skipped"] += 1
            continue
        if hz_c in seen_hanzi:
            stats["duplicates_skipped"] += 1
            continue

        if preserve_input_ids and cid is not None and cid > 0 and cid not in used_ids:
            new_id = cid
        else:
            new_id = max_id + 1
            while new_id in used_ids:
                new_id += 1

        used_ids.add(new_id)
        max_id = max(max_id, new_id)
        seen_hanzi.add(hz_c)
        entries.append(VocabEntry(new_id, hz_c, py_c, mn_c, cat_c, ez_c, ev_c))
        stats["added"] += 1
        if ez_c:
            stats["with_example"] += 1
        if truncated:
            stats["truncated_meanings"] += 1

    entries.sort(key=lambda e: e.card_id)
    return entries, stats


def build_charsets(entries: Sequence[VocabEntry], extra_chars_text: str = "") -> Tuple[str, str, str]:
    ascii_printable = "".join(chr(c) for c in range(0x20, 0x7F))
    all_chars: set[str] = set(ascii_printable) | set(FIRMWARE_UI_STRINGS)
    hanzi_chars: set[str] = {" ", "?"}
    ui_chars: set[str] = set(ascii_printable) | set(FIRMWARE_UI_STRINGS)

    for entry in entries:
        for ch in entry.hanzi + entry.pinyin + entry.meaning + entry.category + entry.example_zh + entry.example_vi:
            if ch in ("\r", "\n", "\t"):
                continue
            all_chars.add(ch)
            if is_cjk_char(ch):
                # font_hanzi_48 chi can chu Han o mat truoc/sau (entry.hanzi);
                # con example_zh nam trong font_ui_18 (build tu charset.txt)
                if ch in entry.hanzi:
                    hanzi_chars.add(ch)
            else:
                ui_chars.add(ch)

    for ch in unicodedata.normalize("NFC", extra_chars_text):
        if ch in ("\r", "\n", "\t"):
            continue
        all_chars.add(ch)
        if is_cjk_char(ch):
            hanzi_chars.add(ch)
        else:
            ui_chars.add(ch)

    charset_all = "".join(sorted(all_chars, key=ord))
    charset_hanzi = "".join(sorted(hanzi_chars, key=ord))
    charset_ui = "".join(sorted(ui_chars, key=ord))
    return charset_all, charset_hanzi, charset_ui


def write_utf8_no_bom(path: Path, content: str) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    with path.open("w", encoding="utf-8", newline="\n") as f:
        f.write(content)


def build_lv_font_conv_commands(
    out_dir: Path,
    hanzi_font: str,
    ui_font: str,
    firmware_fonts_dir: Path,
) -> Tuple[str, str]:
    hanzi_symbols_file = (out_dir / "charset_hanzi.txt").as_posix()
    ui_symbols_file = (out_dir / "charset.txt").as_posix()
    hanzi_out = (firmware_fonts_dir / "font_hanzi_48.c").as_posix()
    ui_out = (firmware_fonts_dir / "font_ui_18.c").as_posix()

    ps_cmd = (
        f'$HANZI_SYMS = Get-Content -Raw -Encoding UTF8 "{hanzi_symbols_file}"\n'
        f'npx lv_font_conv --font "{hanzi_font}" --size 48 --bpp 4 --format lvgl --no-compress '
        f'--lv-font-name font_hanzi_48 --symbols $HANZI_SYMS -o "{hanzi_out}"\n\n'
        f'$UI_SYMS = Get-Content -Raw -Encoding UTF8 "{ui_symbols_file}"\n'
        f'npx lv_font_conv --font "{ui_font}" --size 18 --bpp 4 --format lvgl --no-compress '
        f'--lv-font-name font_ui_18 --symbols $UI_SYMS -o "{ui_out}"'
    )

    bash_cmd = (
        f'npx lv_font_conv --font "{hanzi_font}" --size 48 --bpp 4 --format lvgl --no-compress '
        f'--lv-font-name font_hanzi_48 --symbols "$(cat "{hanzi_symbols_file}")" -o "{hanzi_out}"\n'
        f'npx lv_font_conv --font "{ui_font}" --size 18 --bpp 4 --format lvgl --no-compress '
        f'--lv-font-name font_ui_18 --symbols "$(cat "{ui_symbols_file}")" -o "{ui_out}"'
    )
    return ps_cmd, bash_cmd


def main(argv: Optional[Sequence[str]] = None) -> int:
    parser = argparse.ArgumentParser(
        description="Chuan hoa tu vung theo cap do & vi du (.apkg / .txt / .csv / .json)."
    )
    parser.add_argument("inputs", nargs="+", help="Duong dan file nguon (.apkg, .txt, .csv, .json)")
    parser.add_argument("--out-dir", default=".", help="Thu muc xuat vocab.txt va charset*.txt")
    parser.add_argument("--merge", default=None, help="File vocab.txt hien co de noi them tu moi ma khong doi ID cu")
    parser.add_argument("--category", default="Chung", help="Cap do/danh muc mac dinh cho nguon chua co cot category")
    parser.add_argument("--extra-chars", default=None, help="File UTF-8 chua ky tu bo sung cho font")
    parser.add_argument("--max-len", type=int, default=45, help="Do dai toi da cua nghia tieng Viet (mac dinh: 45)")
    parser.add_argument("--hanzi-font", default="NotoSansSC-Regular.ttf", help="Ten/duong dan file TTF chu Han")
    parser.add_argument("--ui-font", default="NotoSansSC-Regular.ttf", help="Ten/duong dan file TTF cho UI + vi du")
    args = parser.parse_args(argv)

    raw_records: List[RawVocabTuple] = []
    for input_str in args.inputs:
        p = Path(input_str)
        if not p.exists():
            print(f"[LOI] Khong tim thay file nguon: {p}", file=sys.stderr)
            return 1
        raw_records.extend(load_source_file(p))

    merge_path = Path(args.merge) if args.merge else None
    entries, stats = normalize_and_merge(
        raw_records,
        existing_vocab_path=merge_path,
        max_len=args.max_len,
        default_category=args.category,
    )

    extra_chars_text = ""
    if args.extra_chars:
        ep = Path(args.extra_chars)
        if not ep.exists():
            print(f"[LOI] Khong tim thay file extra-chars: {ep}", file=sys.stderr)
            return 1
        extra_chars_text = ep.read_text(encoding="utf-8-sig")

    out_dir = Path(args.out_dir)
    vocab_lines = [
        f"{e.card_id}|{e.hanzi}|{e.pinyin}|{e.meaning}|{e.category}|{e.example_zh}|{e.example_vi}"
        for e in entries
    ]
    vocab_content = "\n".join(vocab_lines) + ("\n" if vocab_lines else "")

    charset_all, charset_hanzi, charset_ui = build_charsets(entries, extra_chars_text=extra_chars_text)

    write_utf8_no_bom(out_dir / "vocab.txt", vocab_content)
    write_utf8_no_bom(out_dir / "charset.txt", charset_all)
    write_utf8_no_bom(out_dir / "charset_hanzi.txt", charset_hanzi)
    write_utf8_no_bom(out_dir / "charset_ui.txt", charset_ui)

    repo_root = Path(__file__).resolve().parent.parent
    firmware_fonts_dir = repo_root / "firmware" / "ChineseFlashcard_S3" / "src" / "fonts"
    ps_cmd, bash_cmd = build_lv_font_conv_commands(out_dir, args.hanzi_font, args.ui_font, firmware_fonts_dir)

    categories = sorted({e.category for e in entries})
    print("=== KET QUA CHUAN HOA TU VUNG ===")
    print(f"Tong so the dau ra : {len(entries)} (giu cu: {stats['existing_kept']}, them moi: {stats['added']})")
    print(f"The co cau vi du   : {stats['with_example']} / {len(entries)}")
    print(f"Cac cap do ({len(categories)})     : {', '.join(categories)}")
    print(f"Bo qua trung lap   : {stats['duplicates_skipped']}")
    print(f"Bo qua khong hop le: {stats['invalid_skipped']}")
    print(f"Nghia bi rut gon   : {stats['truncated_meanings']} (gioi han <= {args.max_len} ky tu)")
    print(f"Tong ky tu duy nhat: {len(charset_all)} (Hanzi the: {len(charset_hanzi)}, Non-CJK UI: {len(charset_ui)})")
    print(f"Da xuat file tai   : {out_dir.resolve()}")
    print("\n--- Lenh lv_font_conv (Windows PowerShell) ---")
    print(ps_cmd)
    print("\n--- Lenh lv_font_conv (Linux / macOS Bash) ---")
    print(bash_cmd)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
