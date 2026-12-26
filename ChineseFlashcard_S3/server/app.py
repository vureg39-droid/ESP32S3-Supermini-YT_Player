#!/usr/bin/env python3
"""
app.py - Server dong bo LAN (Flask) cho ChineseFlashcard_S3 (ho tro cap do / danh muc).

Cung cap:
  - GET  /                     Giao dien web quan ly tu vung theo cap do & xem tien do
  - GET  /api/vocab            Tra ve file vocab.txt (UTF-8 khong BOM) cho ESP32
  - POST /api/backup           Nhan file progress.bin tu ESP32 (11 bytes / the)
  - GET  /api/backup/latest    Tai xuong ban sao luu progress_latest.bin
  - GET  /api/progress-summary Giai ma progress_latest.bin va thong ke tien do
  - GET/POST/PUT/DELETE /api/words  CRUD tung tu vung kem cap do
  - POST /api/import           Import & gop nguon .txt / .csv / .json vao cap do
"""

from __future__ import annotations

import shutil
import socket
import struct
import sys
import tempfile
import time
from collections import Counter
from datetime import datetime
from pathlib import Path
from typing import List, Optional

from flask import Flask, Response, jsonify, render_template_string, request, send_file

BASE_DIR = Path(__file__).resolve().parent
PROJECT_ROOT = BASE_DIR.parent
TOOLS_DIR = PROJECT_ROOT / "tools"
if str(TOOLS_DIR) not in sys.path:
    sys.path.insert(0, str(TOOLS_DIR))

from prepare_vocab import (  # noqa: E402
    VocabEntry,
    clean_category,
    clean_example_vi,
    clean_example_zh,
    clean_hanzi,
    clean_pinyin,
    clean_vietnamese_meaning,
    load_source_file,
    normalize_and_merge,
    write_utf8_no_bom,
)

RECORD_STRUCT = struct.Struct("<HBHHI")  # CardProgress: id(H), reps(B), interval(H), ease_x100(H), dueDay(I) = 11 bytes

HTML_TEMPLATE = """<!DOCTYPE html>
<html lang="vi">
<head>
  <meta charset="UTF-8">
  <meta name="viewport" content="width=device-width, initial-scale=1.0">
  <title>ChineseFlashcard S3 - Quản lý & Đồng bộ LAN</title>
  <style>
    :root {
      --bg: #0b1120; --card: #131c31; --border: #24324d;
      --text: #f1f5f9; --muted: #94a3b8; --accent: #38bdf8;
      --green: #22c55e; --red: #ef4444; --amber: #f59e0b;
    }
    * { box-sizing: border-box; }
    body { margin: 0; font-family: system-ui, -apple-system, sans-serif; background: var(--bg); color: var(--text); padding: 20px; }
    .container { max-width: 1120px; margin: 0 auto; }
    h1 { margin: 0 0 6px; font-size: 24px; color: var(--accent); }
    .sub { color: var(--muted); font-size: 14px; margin-bottom: 18px; }
    .grid { display: grid; grid-template-columns: repeat(auto-fit, minmax(180px, 1fr)); gap: 12px; margin-bottom: 18px; }
    .stat { background: var(--card); border: 1px solid var(--border); border-radius: 10px; padding: 14px; }
    .stat .val { font-size: 26px; font-weight: 700; color: var(--text); }
    .stat .lbl { font-size: 13px; color: var(--muted); margin-top: 4px; }
    .panels { display: grid; grid-template-columns: 1fr 1fr; gap: 16px; margin-bottom: 18px; }
    @media (max-width: 780px) { .panels { grid-template-columns: 1fr; } }
    .panel { background: var(--card); border: 1px solid var(--border); border-radius: 10px; padding: 16px; }
    .panel h2 { margin: 0 0 12px; font-size: 17px; color: var(--accent); }
    label { display: block; font-size: 13px; color: var(--muted); margin: 8px 0 4px; }
    input[type="text"], input[type="search"], input[type="file"] {
      width: 100%; padding: 9px 11px; border-radius: 7px; border: 1px solid var(--border);
      background: #090e1a; color: var(--text); font-size: 14px;
    }
    .row-2 { display: grid; grid-template-columns: 1fr 1fr; gap: 10px; }
    .row-actions { display: flex; gap: 8px; flex-wrap: wrap; margin-top: 12px; align-items: center; }
    button, .btn {
      border: none; border-radius: 7px; padding: 9px 14px; font-size: 14px; font-weight: 600;
      cursor: pointer; background: #0284c7; color: #fff; text-decoration: none; display: inline-block;
    }
    .btn-green { background: #16a34a; }
    .btn-gray { background: #334155; }
    .btn-red { background: #dc2626; padding: 5px 10px; font-size: 12px; }
    .btn-edit { background: #0369a1; padding: 5px 10px; font-size: 12px; }
    .counter { font-size: 12px; color: var(--muted); float: right; }
    .counter.warn { color: var(--amber); }
    .tabs { display: flex; flex-wrap: wrap; gap: 8px; margin-bottom: 12px; }
    .tab-btn {
      background: #0f172a; border: 1px solid var(--border); color: var(--muted);
      padding: 6px 12px; border-radius: 999px; font-size: 13px; font-weight: 600; cursor: pointer;
    }
    .tab-btn.active { background: #0284c7; border-color: #38bdf8; color: #fff; }
    .toolbar { display: flex; justify-content: space-between; gap: 10px; flex-wrap: wrap; margin-bottom: 10px; align-items: center; }
    .toolbar input { max-width: 320px; }
    table { width: 100%; border-collapse: collapse; font-size: 14px; }
    th, td { padding: 10px 8px; border-bottom: 1px solid var(--border); text-align: left; }
    th { color: var(--muted); font-weight: 600; font-size: 12px; text-transform: uppercase; }
    .hanzi { font-size: 20px; font-weight: 600; color: #fff; }
    .pinyin { color: var(--accent); }
    .badge { display: inline-block; padding: 2px 8px; border-radius: 999px; font-size: 12px; background: #1e293b; color: var(--muted); }
    .badge.cat { background: #172554; color: #93c5fd; }
    .badge.learned { background: #064e3b; color: #6ee7b7; }
    .badge.due { background: #78350f; color: #fcd34d; }
    #toast { position: fixed; bottom: 20px; right: 20px; background: #0f766e; color: #fff; padding: 10px 16px; border-radius: 8px; display: none; font-size: 14px; box-shadow: 0 8px 24px rgba(0,0,0,0.4); }
  </style>
</head>
<body>
<div class="container">
  <h1>ChineseFlashcard S3 — Quản Lý Từ Vựng Theo Cấp Độ</h1>
  <div class="sub">
    URL cấu hình trên ESP32: <code id="lanUrl">{{ lan_url }}</code>
    &nbsp;|&nbsp; Endpoint: <code>GET /api/vocab</code> &amp; <code>POST /api/backup</code>
  </div>

  <div class="grid">
    <div class="stat"><div class="val" id="stTotal">0</div><div class="lbl">Tổng số từ vựng</div></div>
    <div class="stat"><div class="val" id="stLearned">0</div><div class="lbl">Đã từng học</div></div>
    <div class="stat"><div class="val" id="stMastered">0</div><div class="lbl">Thuộc lâu (&ge;21 ngày)</div></div>
    <div class="stat"><div class="val" id="stDue">0</div><div class="lbl">Đến hạn hôm nay</div></div>
  </div>

  <div class="panels">
    <div class="panel">
      <h2 id="formTitle">Thêm từ vựng mới</h2>
      <form id="wordForm">
        <input type="hidden" id="editId" value="">
        <div class="row-2">
          <div>
            <label>Chữ Hán (Hanzi)</label>
            <input type="text" id="inHanzi" required placeholder="Ví dụ: 学习">
          </div>
          <div>
            <label>Cấp độ / Danh mục</label>
            <input type="text" id="inCategory" list="catOptions" maxlength="24" placeholder="HSK 1" value="HSK 1">
            <datalist id="catOptions"></datalist>
          </div>
        </div>
        <label>Pinyin (có dấu thanh điệu)</label>
        <input type="text" id="inPinyin" placeholder="Ví dụ: xuéxí">
        <label>Nghĩa tiếng Việt <span class="counter" id="lenCounter">0 / 45</span></label>
        <input type="text" id="inMeaning" required maxlength="60" placeholder="Ví dụ: Học tập">
        <label>Câu ví dụ (Tiếng Trung)</label>
        <input type="text" id="inExZh" maxlength="72" placeholder="Ví dụ: 我每天学习中文。">
        <label>Dịch ví dụ (Tiếng Việt)</label>
        <input type="text" id="inExVi" maxlength="80" placeholder="Ví dụ: Mỗi ngày tôi đều học tiếng Trung.">
        <div class="row-actions">
          <button type="submit" class="btn-green" id="btnSaveWord">Thêm từ</button>
          <button type="button" class="btn-gray" id="btnCancelEdit" style="display:none">Hủy sửa</button>
        </div>
      </form>
    </div>

    <div class="panel">
      <h2>Import nguồn từ vựng &amp; Sao lưu</h2>
      <form id="importForm">
        <label>Cấp độ mặc định (nếu file chưa có cột category/level)</label>
        <input type="text" id="inImportCat" list="catOptions" maxlength="24" placeholder="Ví dụ: HSK 4" value="Chung">
        <label>Chọn file Anki (.apkg / .txt), .csv hoặc HSK .json</label>
        <input type="file" id="inImportFile" accept=".apkg,.txt,.csv,.json" required>
        <label style="display:flex;align-items:center;gap:8px;margin-top:10px;cursor:pointer;color:var(--text)">
          <input type="checkbox" id="inReplaceMode" style="width:auto">
          Thay thế toàn bộ từ điển hiện tại (nếu bỏ chọn sẽ gộp nối tiếp)
        </label>
        <div class="row-actions">
          <button type="submit">Import vào Server</button>
        </div>
      </form>
      <hr style="border:none;border-top:1px solid var(--border);margin:14px 0">
      <div class="row-actions">
        <a class="btn btn-gray" href="/api/vocab" download="vocab.txt">Tải vocab.txt</a>
        <a class="btn btn-gray" href="/api/backup/latest">Tải progress_latest.bin</a>
      </div>
      <div style="font-size:12px;color:var(--muted);margin-top:8px" id="backupInfo">Chưa có bản sao lưu từ ESP32.</div>
    </div>
  </div>

  <div class="panel">
    <div class="toolbar">
      <h2 style="margin:0">Danh sách từ vựng</h2>
      <input type="search" id="searchBox" placeholder="Tìm chữ Hán, Pinyin, nghĩa, cấp độ...">
    </div>
    <div class="tabs" id="catTabs"></div>
    <div style="overflow-x:auto">
      <table>
        <thead>
          <tr>
            <th>ID</th><th>Chữ Hán</th><th>Pinyin</th><th>Nghĩa &amp; Ví dụ</th><th>Cấp độ</th><th>Trạng thái SRS</th><th>Thao tác</th>
          </tr>
        </thead>
        <tbody id="vocabBody"></tbody>
      </table>
    </div>
    <div class="toolbar" style="margin-top:12px;margin-bottom:0">
      <div id="pageInfo" style="font-size:13px;color:var(--muted)"></div>
      <div class="row-actions" style="margin-top:0">
        <button type="button" class="btn-gray" id="btnPrevPage">&laquo; Trước</button>
        <button type="button" class="btn-gray" id="btnNextPage">Sau &raquo;</button>
      </div>
    </div>
  </div>
</div>

<div id="toast"></div>

<script>
let allWords = [];
let categories = [];
let activeCategory = '';
let progressMap = {};
let currentPage = 1;
const PAGE_SIZE = 100;

function showToast(msg, isErr = false) {
  const t = document.getElementById('toast');
  t.textContent = msg;
  t.style.background = isErr ? '#b91c1c' : '#0f766e';
  t.style.display = 'block';
  setTimeout(() => { t.style.display = 'none'; }, 2600);
}

function updateCounter() {
  const val = document.getElementById('inMeaning').value;
  const el = document.getElementById('lenCounter');
  el.textContent = `${val.length} / 45`;
  el.classList.toggle('warn', val.length > 45);
}
document.getElementById('inMeaning').addEventListener('input', updateCounter);

async function refreshAll() {
  const [wRes, pRes] = await Promise.all([
    fetch('/api/words'),
    fetch('/api/progress-summary')
  ]);
  const wData = await wRes.json();
  const pData = await pRes.json();
  allWords = wData.words || [];
  categories = wData.categories || [];
  progressMap = {};
  (pData.records || []).forEach(r => { progressMap[r.id] = r; });

  if (activeCategory && !categories.some(c => c.name === activeCategory)) {
    activeCategory = '';
  }

  document.getElementById('stTotal').textContent = allWords.length;
  document.getElementById('stLearned').textContent = pData.learned || 0;
  document.getElementById('stMastered').textContent = pData.mastered || 0;
  document.getElementById('stDue').textContent = pData.due_today || 0;
  document.getElementById('backupInfo').textContent = pData.last_backup
    ? `Sao lưu gần nhất: ${pData.last_backup} (${pData.record_count} thẻ)`
    : 'Chưa có bản sao lưu từ ESP32.';

  renderCategoryUI();
  renderTable();
}

function renderCategoryUI() {
  const tabsEl = document.getElementById('catTabs');
  const dl = document.getElementById('catOptions');
  tabsEl.innerHTML = '';
  dl.innerHTML = '';

  const makeTab = (name, label) => {
    const btn = document.createElement('button');
    btn.type = 'button';
    btn.className = 'tab-btn' + (activeCategory === name ? ' active' : '');
    btn.textContent = label;
    btn.addEventListener('click', () => {
      activeCategory = name;
      currentPage = 1;
      if (name && !document.getElementById('editId').value) {
        document.getElementById('inCategory').value = name;
        document.getElementById('inImportCat').value = name;
      }
      renderCategoryUI();
      renderTable();
    });
    return btn;
  };

  tabsEl.appendChild(makeTab('', `Tất cả (${allWords.length})`));
  const presetCats = ['HSK 1','HSK 2','HSK 3','HSK 4','HSK 5','HSK 6','HSK 7','HSK 8','HSK 9'];
  const dlSeen = new Set();
  for (const c of categories) {
    tabsEl.appendChild(makeTab(c.name, `${c.name} (${c.count})`));
    dlSeen.add(c.name);
  }
  for (const p of presetCats) {
    dlSeen.add(p);
  }
  for (const name of Array.from(dlSeen).sort()) {
    const opt = document.createElement('option');
    opt.value = name;
    dl.appendChild(opt);
  }
}

function renderTable() {
  const q = document.getElementById('searchBox').value.trim().toLowerCase();
  const tbody = document.getElementById('vocabBody');
  tbody.innerHTML = '';

  const filtered = allWords.filter(w => {
    if (activeCategory && w.category !== activeCategory) return false;
    if (!q) return true;
    return (
      w.hanzi.toLowerCase().includes(q) ||
      w.pinyin.toLowerCase().includes(q) ||
      w.meaning.toLowerCase().includes(q) ||
      (w.example_zh && w.example_zh.toLowerCase().includes(q)) ||
      (w.example_vi && w.example_vi.toLowerCase().includes(q)) ||
      w.category.toLowerCase().includes(q) ||
      String(w.id) === q
    );
  });

  const totalFiltered = filtered.length;
  const totalPages = Math.max(1, Math.ceil(totalFiltered / PAGE_SIZE));
  if (currentPage > totalPages) currentPage = totalPages;
  const startIdx = (currentPage - 1) * PAGE_SIZE;
  const pageItems = filtered.slice(startIdx, startIdx + PAGE_SIZE);

  for (const w of pageItems) {
    const tr = document.createElement('tr');
    const prog = progressMap[w.id];
    let badgeHtml = '<span class="badge">Mới</span>';
    if (prog && prog.reps > 0) {
      if (prog.is_due) {
        badgeHtml = `<span class="badge due">Đến hạn (${prog.interval}d)</span>`;
      } else {
        badgeHtml = `<span class="badge learned">${prog.interval}d · E=${(prog.ease_x100/100).toFixed(2)}</span>`;
      }
    }

    tr.innerHTML = `
      <td>${w.id}</td>
      <td class="hanzi"></td>
      <td class="pinyin"></td>
      <td><div class="mn-txt"></div><div class="ex-txt" style="font-size:12px;color:#fde68a;margin-top:3px"></div></td>
      <td><span class="badge cat"></span></td>
      <td>${badgeHtml}</td>
      <td>
        <button class="btn-edit" onclick="startEdit(${w.id})">Sửa</button>
        <button class="btn-red" onclick="deleteWord(${w.id})">Xóa</button>
      </td>
    `;
    tr.children[1].textContent = w.hanzi;
    tr.children[2].textContent = w.pinyin;
    tr.children[3].children[0].textContent = w.meaning;
    tr.children[3].children[1].textContent = w.example_zh
      ? (w.example_vi ? `VD: ${w.example_zh} — ${w.example_vi}` : `VD: ${w.example_zh}`)
      : '';
    tr.children[4].firstChild.textContent = w.category;
    tbody.appendChild(tr);
  }

  document.getElementById('pageInfo').textContent = totalFiltered
    ? `Hiển thị ${startIdx + 1}–${Math.min(startIdx + PAGE_SIZE, totalFiltered)} / ${totalFiltered} từ (Trang ${currentPage}/${totalPages})`
    : 'Không tìm thấy từ phù hợp';
  document.getElementById('btnPrevPage').disabled = currentPage <= 1;
  document.getElementById('btnNextPage').disabled = currentPage >= totalPages;
}

document.getElementById('searchBox').addEventListener('input', () => { currentPage = 1; renderTable(); });
document.getElementById('btnPrevPage').addEventListener('click', () => { if (currentPage > 1) { currentPage--; renderTable(); } });
document.getElementById('btnNextPage').addEventListener('click', () => { currentPage++; renderTable(); });

function startEdit(id) {
  const w = allWords.find(x => x.id === id);
  if (!w) return;
  document.getElementById('editId').value = w.id;
  document.getElementById('inHanzi').value = w.hanzi;
  document.getElementById('inPinyin').value = w.pinyin;
  document.getElementById('inMeaning').value = w.meaning;
  document.getElementById('inExZh').value = w.example_zh || '';
  document.getElementById('inExVi').value = w.example_vi || '';
  document.getElementById('inCategory').value = w.category;
  document.getElementById('formTitle').textContent = `Chỉnh sửa thẻ #${w.id}`;
  document.getElementById('btnSaveWord').textContent = 'Lưu thay đổi';
  document.getElementById('btnCancelEdit').style.display = 'inline-block';
  updateCounter();
}

function resetForm() {
  document.getElementById('editId').value = '';
  document.getElementById('wordForm').reset();
  document.getElementById('inCategory').value = activeCategory || 'HSK 1';
  document.getElementById('formTitle').textContent = 'Thêm từ vựng mới';
  document.getElementById('btnSaveWord').textContent = 'Thêm từ';
  document.getElementById('btnCancelEdit').style.display = 'none';
  updateCounter();
}
document.getElementById('btnCancelEdit').addEventListener('click', resetForm);

document.getElementById('wordForm').addEventListener('submit', async (e) => {
  e.preventDefault();
  const editId = document.getElementById('editId').value;
  const payload = {
    hanzi: document.getElementById('inHanzi').value,
    pinyin: document.getElementById('inPinyin').value,
    meaning: document.getElementById('inMeaning').value,
    category: document.getElementById('inCategory').value,
    example_zh: document.getElementById('inExZh').value,
    example_vi: document.getElementById('inExVi').value
  };
  const url = editId ? `/api/words/${editId}` : '/api/words';
  const method = editId ? 'PUT' : 'POST';
  const res = await fetch(url, {
    method,
    headers: { 'Content-Type': 'application/json' },
    body: JSON.stringify(payload)
  });
  const data = await res.json();
  if (!res.ok) {
    showToast(data.error || 'Có lỗi xảy ra', true);
    return;
  }
  showToast(editId ? 'Đã cập nhật từ!' : 'Đã thêm từ mới!');
  resetForm();
  await refreshAll();
});

async function deleteWord(id) {
  if (!confirm(`Xóa thẻ #${id}?`)) return;
  const res = await fetch(`/api/words/${id}`, { method: 'DELETE' });
  const data = await res.json();
  if (!res.ok) {
    showToast(data.error || 'Không thể xóa', true);
    return;
  }
  showToast(`Đã xóa thẻ #${id}`);
  await refreshAll();
}

document.getElementById('importForm').addEventListener('submit', async (e) => {
  e.preventDefault();
  const fileInput = document.getElementById('inImportFile');
  if (!fileInput.files.length) return;
  const fd = new FormData();
  fd.append('file', fileInput.files[0]);
  fd.append('category', document.getElementById('inImportCat').value || 'Chung');
  if (document.getElementById('inReplaceMode').checked) {
    fd.append('mode', 'replace');
  }
  showToast('Đang xử lý file, vui lòng chờ...');
  const res = await fetch('/api/import', { method: 'POST', body: fd });
  const data = await res.json();
  if (!res.ok) {
    showToast(data.error || 'Import thất bại', true);
    return;
  }
  showToast(`Đã thêm ${data.added} từ mới (bỏ qua ${data.duplicates_skipped} từ trùng)`);
  fileInput.value = '';
  await refreshAll();
});

refreshAll();
</script>
</body>
</html>
"""


def get_lan_ip() -> str:
    try:
        with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as s:
            s.connect(("8.8.8.8", 80))
            return s.getsockname()[0]
    except OSError:
        return "127.0.0.1"


def read_vocab_entries(vocab_path: Path) -> List[VocabEntry]:
    if not vocab_path.exists():
        return []
    entries, _ = normalize_and_merge([], existing_vocab_path=vocab_path, max_len=45)
    return entries


def write_vocab_entries(vocab_path: Path, entries: List[VocabEntry]) -> None:
    entries.sort(key=lambda e: e.card_id)
    lines = [
        f"{e.card_id}|{e.hanzi}|{e.pinyin}|{e.meaning}|{e.category}|{e.example_zh}|{e.example_vi}"
        for e in entries
    ]
    write_utf8_no_bom(vocab_path, "\n".join(lines) + ("\n" if lines else ""))


def decode_progress_bytes(raw: bytes, today_day: Optional[int] = None) -> List[dict]:
    if today_day is None:
        today_day = int((time.time() + 7 * 3600) // 86400)
    records: List[dict] = []
    count = len(raw) // RECORD_STRUCT.size
    for i in range(count):
        offset = i * RECORD_STRUCT.size
        card_id, reps, interval, ease_x100, due_day = RECORD_STRUCT.unpack_from(raw, offset)
        records.append({
            "id": card_id,
            "reps": reps,
            "interval": interval,
            "ease_x100": ease_x100,
            "due_day": due_day,
            "is_due": reps > 0 and due_day <= today_day,
        })
    return records


def create_app(data_dir: Optional[Path] = None, backups_dir: Optional[Path] = None) -> Flask:
    app = Flask(__name__)
    resolved_data_dir = Path(data_dir) if data_dir else (BASE_DIR / "data")
    resolved_backups_dir = Path(backups_dir) if backups_dir else (BASE_DIR / "backups")
    resolved_data_dir.mkdir(parents=True, exist_ok=True)
    resolved_backups_dir.mkdir(parents=True, exist_ok=True)

    vocab_path = resolved_data_dir / "vocab.txt"
    latest_backup_path = resolved_backups_dir / "progress_latest.bin"

    sample_path = TOOLS_DIR / "vocab_sample.txt"
    if not vocab_path.exists() and sample_path.exists():
        shutil.copyfile(sample_path, vocab_path)

    @app.get("/")
    def index() -> str:
        lan_url = f"http://{get_lan_ip()}:5000"
        return render_template_string(HTML_TEMPLATE, lan_url=lan_url)

    @app.get("/api/vocab")
    def api_get_vocab() -> Response:
        if not vocab_path.exists():
            return Response("", status=200, mimetype="text/plain; charset=utf-8")
        content = vocab_path.read_text(encoding="utf-8")
        return Response(content, status=200, mimetype="text/plain; charset=utf-8")

    @app.post("/api/backup")
    def api_post_backup():
        if "file" in request.files:
            raw = request.files["file"].read()
        else:
            raw = request.get_data()

        if not raw:
            return jsonify({"error": "Du lieu backup rong"}), 400
        if len(raw) % RECORD_STRUCT.size != 0:
            return jsonify({
                "error": f"Kich thuoc progress.bin khong hop le ({len(raw)} bytes, phai chia het cho {RECORD_STRUCT.size})"
            }), 400

        stamp = datetime.now().strftime("%Y%m%d_%H%M%S")
        stamped_path = resolved_backups_dir / f"progress_{stamp}.bin"
        latest_backup_path.write_bytes(raw)
        stamped_path.write_bytes(raw)

        records = decode_progress_bytes(raw)
        return jsonify({
            "status": "ok",
            "bytes": len(raw),
            "record_count": len(records),
            "saved_as": stamped_path.name,
        }), 200

    @app.get("/api/backup/latest")
    def api_get_latest_backup():
        if not latest_backup_path.exists():
            return jsonify({"error": "Chua co ban sao luu nao"}), 404
        return send_file(
            latest_backup_path,
            mimetype="application/octet-stream",
            as_attachment=True,
            download_name="progress_latest.bin",
        )

    @app.get("/api/progress-summary")
    def api_progress_summary():
        if not latest_backup_path.exists():
            return jsonify({
                "record_count": 0,
                "learned": 0,
                "mastered": 0,
                "due_today": 0,
                "last_backup": None,
                "records": [],
            })

        raw = latest_backup_path.read_bytes()
        records = decode_progress_bytes(raw)
        mtime = datetime.fromtimestamp(latest_backup_path.stat().st_mtime).strftime("%Y-%m-%d %H:%M:%S")
        learned = sum(1 for r in records if r["reps"] > 0)
        mastered = sum(1 for r in records if r["interval"] >= 21)
        due_today = sum(1 for r in records if r["is_due"])

        return jsonify({
            "record_count": len(records),
            "learned": learned,
            "mastered": mastered,
            "due_today": due_today,
            "last_backup": mtime,
            "records": records,
        })

    @app.get("/api/words")
    def api_list_words():
        entries = read_vocab_entries(vocab_path)
        cat_counts = Counter(e.category for e in entries)
        categories = [{"name": name, "count": cat_counts[name]} for name in sorted(cat_counts)]
        return jsonify({
            "words": [
                {
                    "id": e.card_id,
                    "hanzi": e.hanzi,
                    "pinyin": e.pinyin,
                    "meaning": e.meaning,
                    "category": e.category,
                    "example_zh": e.example_zh,
                    "example_vi": e.example_vi,
                }
                for e in entries
            ],
            "categories": categories,
        })

    @app.post("/api/words")
    def api_add_word():
        data = request.get_json(silent=True) or {}
        hz = clean_hanzi(str(data.get("hanzi", "")))
        py = clean_pinyin(str(data.get("pinyin", "")))
        mn, _ = clean_vietnamese_meaning(str(data.get("meaning", "")), max_len=45)
        cat = clean_category(data.get("category"), fallback="Chung")
        ez = clean_example_zh(data.get("example_zh"))
        ev = clean_example_vi(data.get("example_vi"))

        if not hz or not mn:
            return jsonify({"error": "Chữ Hán và Nghĩa tiếng Việt không được để trống"}), 400

        entries = read_vocab_entries(vocab_path)
        if any(e.hanzi == hz for e in entries):
            return jsonify({"error": f"Từ '{hz}' đã tồn tại trong từ điển"}), 409

        next_id = max((e.card_id for e in entries), default=0) + 1
        new_entry = VocabEntry(next_id, hz, py, mn, cat, ez, ev)
        entries.append(new_entry)
        write_vocab_entries(vocab_path, entries)

        return jsonify({
            "word": {
                "id": new_entry.card_id,
                "hanzi": new_entry.hanzi,
                "pinyin": new_entry.pinyin,
                "meaning": new_entry.meaning,
                "category": new_entry.category,
                "example_zh": new_entry.example_zh,
                "example_vi": new_entry.example_vi,
            }
        }), 201

    @app.put("/api/words/<int:card_id>")
    def api_update_word(card_id: int):
        data = request.get_json(silent=True) or {}
        hz = clean_hanzi(str(data.get("hanzi", "")))
        py = clean_pinyin(str(data.get("pinyin", "")))
        mn, _ = clean_vietnamese_meaning(str(data.get("meaning", "")), max_len=45)
        cat = clean_category(data.get("category"), fallback="Chung")
        ez = clean_example_zh(data.get("example_zh"))
        ev = clean_example_vi(data.get("example_vi"))

        if not hz or not mn:
            return jsonify({"error": "Chữ Hán và Nghĩa tiếng Việt không được để trống"}), 400

        entries = read_vocab_entries(vocab_path)
        target: Optional[VocabEntry] = next((e for e in entries if e.card_id == card_id), None)
        if target is None:
            return jsonify({"error": f"Không tìm thấy thẻ #{card_id}"}), 404

        if any(e.hanzi == hz and e.card_id != card_id for e in entries):
            return jsonify({"error": f"Chữ Hán '{hz}' đã trùng với thẻ khác"}), 409

        target.hanzi = hz
        target.pinyin = py
        target.meaning = mn
        target.category = cat
        target.example_zh = ez
        target.example_vi = ev
        write_vocab_entries(vocab_path, entries)

        return jsonify({
            "word": {
                "id": target.card_id,
                "hanzi": target.hanzi,
                "pinyin": target.pinyin,
                "meaning": target.meaning,
                "category": target.category,
                "example_zh": target.example_zh,
                "example_vi": target.example_vi,
            }
        })

    @app.delete("/api/words/<int:card_id>")
    def api_delete_word(card_id: int):
        entries = read_vocab_entries(vocab_path)
        filtered = [e for e in entries if e.card_id != card_id]
        if len(filtered) == len(entries):
            return jsonify({"error": f"Không tìm thấy thẻ #{card_id}"}), 404
        write_vocab_entries(vocab_path, filtered)
        return jsonify({"deleted": card_id})

    @app.post("/api/import")
    def api_import_vocab():
        if "file" not in request.files:
            return jsonify({"error": "Thiếu file upload"}), 400
        up = request.files["file"]
        filename = up.filename or "upload.txt"
        suffix = Path(filename).suffix.lower()
        if suffix not in (".apkg", ".txt", ".csv", ".json"):
            return jsonify({"error": "Chỉ hỗ trợ định dạng .apkg, .txt, .csv, .json"}), 400

        default_cat = clean_category(request.form.get("category"), fallback="Chung")
        replace_mode = request.form.get("mode") == "replace"

        with tempfile.NamedTemporaryFile(suffix=suffix, delete=False) as tmp:
            tmp_path = Path(tmp.name)
            up.save(tmp_path)

        try:
            raw_records = load_source_file(tmp_path)
        finally:
            tmp_path.unlink(missing_ok=True)

        entries, stats = normalize_and_merge(
            raw_records,
            existing_vocab_path=None if replace_mode else vocab_path,
            max_len=45,
            default_category=default_cat,
        )
        write_vocab_entries(vocab_path, entries)

        return jsonify({
            "total": len(entries),
            "existing_kept": stats["existing_kept"],
            "added": stats["added"],
            "duplicates_skipped": stats["duplicates_skipped"],
            "invalid_skipped": stats["invalid_skipped"],
            "truncated_meanings": stats["truncated_meanings"],
        })

    return app


app = create_app()

if __name__ == "__main__":
    lan_ip = get_lan_ip()
    print("=== ChineseFlashcard_S3 LAN Sync Server ===")
    print("Mo trinh duyet tai : http://127.0.0.1:5000")
    print(f"URL nhap tren ESP32: http://{lan_ip}:5000")
    app.run(host="0.0.0.0", port=5000, debug=False)
