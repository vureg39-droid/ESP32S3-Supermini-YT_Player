import html
import os
import re
import sqlite3
import struct
import tempfile
import zipfile
import zstandard as zstd
from PIL import Image, ImageDraw, ImageFont

APKG_PATH = r"c:\Users\Admin\Downloads\Bộ thẻ từ vựng Anki HSK1-9 17.12.26.apkg"
OUT_DIR = r"C:\Users\Admin\.gemini\antigravity\scratch\esp32s3supermini-youtube-player\n16r8_companion\hsk_data"
FONT_PATH = r"C:\Windows\Fonts\msyhbd.ttc"

COMMENT_RE = re.compile(r"<!--.*?-->", re.S)
BR_RE = re.compile(r"<br\s*/?>", re.I)
TAG_RE = re.compile(r"<[^>]+>")
WS_RE = re.compile(r"\s+")
HSK_RE = re.compile(r"HSK(\d+)", re.I)


def clean_field(s: str, max_len: int) -> str:
    if not s:
        return ""
    s = COMMENT_RE.sub("", s)
    s = BR_RE.sub("; ", s)
    s = TAG_RE.sub("", s)
    s = html.unescape(s)
    s = WS_RE.sub(" ", s).strip()
    if len(s) > max_len:
        s = s[:max_len].rstrip()
    return s


def main() -> None:
    os.makedirs(OUT_DIR, exist_ok=True)
    with zipfile.ZipFile(APKG_PATH, "r") as z:
        raw_zst = z.read("collection.anki21b")

    dctx = zstd.ZstdDecompressor()
    td = tempfile.mkdtemp()
    db_path = os.path.join(td, "col.db")
    try:
        with open(db_path, "wb") as f:
            with dctx.stream_reader(raw_zst) as r:
                while True:
                    chunk = r.read(65536)
                    if not chunk:
                        break
                    f.write(chunk)

        con = sqlite3.connect(db_path)
        cur = con.cursor()
        rows = []
        for idx, (tags, flds) in enumerate(cur.execute("SELECT tags, flds FROM notes ORDER BY id")):
            parts = flds.split("\x1f")
            hz = clean_field(parts[0] if len(parts) > 0 else "", 48)
            if not hz:
                continue
            py = clean_field(parts[3] if len(parts) > 3 else "", 72)
            mn = clean_field(parts[6] if len(parts) > 6 else "", 140)
            ex_zh = clean_field(parts[8] if len(parts) > 8 else "", 120)
            ex_vi = clean_field(parts[9] if len(parts) > 9 else "", 160)
            m = HSK_RE.search(tags or "")
            lvl = int(m.group(1)) if m else 7
            if lvl < 1:
                lvl = 1
            elif lvl >= 7:
                lvl = 7
            rows.append((lvl, idx, hz, py, mn, ex_zh, ex_vi))
        con.close()
    finally:
        if os.path.exists(db_path):
            os.remove(db_path)
        if os.path.exists(td):
            os.rmdir(td)

    rows.sort(key=lambda r: (r[0], r[1]))

    tsv_path = os.path.join(OUT_DIR, "cards.tsv")
    chars = set()
    with open(tsv_path, "w", encoding="utf-8", newline="\n") as f:
        for lvl, _idx, hz, py, mn, ex_zh, ex_vi in rows:
            for ch in hz:
                if ord(ch) >= 0x20 and not ch.isspace():
                    chars.add(ord(ch))
            f.write(f"{lvl}\t{hz}\t{py}\t{mn}\t{ex_zh}\t{ex_vi}\n")

    codepoints = sorted(chars)
    font = ImageFont.truetype(FONT_PATH, 40)
    font_path = os.path.join(OUT_DIR, "font48.bin")
    w, h = 48, 48
    stride = 24  # 48 px * 4-bit = 24 bytes/row

    with open(font_path, "wb") as f:
        f.write(struct.pack("<4sIHHI", b"HF48", len(codepoints), w, h, 0))
        for cp in codepoints:
            f.write(struct.pack("<I", cp))

        for cp in codepoints:
            ch = chr(cp)
            img = Image.new("L", (w, h), 0)
            draw = ImageDraw.Draw(img)
            bbox = draw.textbbox((0, 0), ch, font=font)
            if bbox:
                tw = bbox[2] - bbox[0]
                th = bbox[3] - bbox[1]
                x = (w - tw) // 2 - bbox[0]
                y = (h - th) // 2 - bbox[1]
                draw.text((x, y), ch, fill=255, font=font)

            px = img.tobytes()
            glyph = bytearray(h * stride)
            for py_i in range(h):
                src_off = py_i * w
                dst_off = py_i * stride
                for px_i in range(0, w, 2):
                    n0 = min(15, (px[src_off + px_i] + 8) >> 4)
                    n1 = min(15, (px[src_off + px_i + 1] + 8) >> 4)
                    glyph[dst_off + (px_i >> 1)] = (n0 << 4) | n1
            f.write(glyph)

    print(f"BUILT {len(rows)} cards -> {tsv_path} ({os.path.getsize(tsv_path)/1048576:.2f} MB)")
    print(f"BUILT {len(codepoints)} glyphs -> {font_path} ({os.path.getsize(font_path)/1048576:.2f} MB)")


if __name__ == "__main__":
    main()
