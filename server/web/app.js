(() => {
  "use strict";

  const $ = (id) => document.getElementById(id);

  // Closure-private state (zero globals exposed to window / DevTools Console)
  let csrfToken = "";
  let sseConn = null;
  let isLocked = false;
  let activeTab = "results";
  let searchCache = [];
  let pcQuickCache = [];
  let draggingQuickCmd = null;
  let quickJustDragged = false;
  let currentSettings = {};
  let lastState = null;
  let dragProg = false;
  let dragVol = false;
  let dragBr = false;
  let flashTimer = null;

  const chartHistory = {
    kbps: new Array(60).fill(0),
    fps: new Array(60).fill(0),
  };

  // Inline SVG icons (UI/UX Pro Max: zero emojis as icons)
  const ICO_PLAY = '<svg viewBox="0 0 24 24" width="14" height="14" fill="currentColor" aria-hidden="true"><path d="M8 5v14l11-7z"/></svg>';
  const ICO_STAR_ON = '<svg viewBox="0 0 24 24" width="14" height="14" fill="currentColor" stroke="currentColor" stroke-width="1.5" aria-hidden="true"><polygon points="12 2 15.09 8.26 22 9.27 17 14.14 18.18 21.02 12 17.77 5.82 21.02 7 14.14 2 9.27 8.91 8.26 12 2"/></svg>';
  const ICO_STAR_OFF = '<svg viewBox="0 0 24 24" width="14" height="14" fill="none" stroke="currentColor" stroke-width="2" aria-hidden="true"><polygon points="12 2 15.09 8.26 22 9.27 17 14.14 18.18 21.02 12 17.77 5.82 21.02 7 14.14 2 9.27 8.91 8.26 12 2"/></svg>';
  const ICO_RADIO = '<svg viewBox="0 0 24 24" width="24" height="24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true"><path d="M4.9 19.1C1 15.2 1 8.8 4.9 4.9"/><path d="M7.8 16.2c-2.3-2.3-2.3-6.1 0-8.5"/><circle cx="12" cy="12" r="2"/><path d="M16.2 7.8c2.3 2.3 2.3 6.1 0 8.5"/><path d="M19.1 4.9C23 8.8 23 15.1 19.1 19"/></svg>';
  const ICO_TRASH = '<svg viewBox="0 0 24 24" width="14" height="14" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true"><polyline points="3 6 5 6 21 6"/><path d="M19 6l-1 14a2 2 0 0 1-2 2H8a2 2 0 0 1-2-2L5 6"/><path d="M10 11v6"/><path d="M14 11v6"/></svg>';
  const ICO_GRIP = '<svg viewBox="0 0 24 24" width="14" height="14" fill="currentColor" aria-hidden="true"><circle cx="9" cy="6" r="1.5"/><circle cx="15" cy="6" r="1.5"/><circle cx="9" cy="12" r="1.5"/><circle cx="15" cy="12" r="1.5"/><circle cx="9" cy="18" r="1.5"/><circle cx="15" cy="18" r="1.5"/></svg>';

  // ---------------------------------------------------------------------------
  // Active Microsoft Edge / Chromium DevTools Detector + Instant Session Revocation
  // (Defense-in-depth alongside zero-exposure server auth gate, HttpOnly sessions & CSRF)
  // ---------------------------------------------------------------------------
  let devToolsTripped = false;
  let prevOuterW = window.outerWidth;
  let prevOuterH = window.outerHeight;
  let prevInnerW = window.innerWidth;
  let prevInnerH = window.innerHeight;
  let prevDpr = window.devicePixelRatio || 1;

  document.addEventListener("contextmenu", (e) => {
    const tag = e.target && e.target.tagName;
    if (tag !== "INPUT" && tag !== "TEXTAREA") {
      e.preventDefault();
    }
  });

  document.addEventListener("keydown", (e) => {
    const k = (e.key || "").toUpperCase();
    if (
      k === "F12" ||
      (e.ctrlKey && e.shiftKey && (k === "I" || k === "J" || k === "C" || k === "K")) ||
      (e.ctrlKey && (k === "U" || k === "S"))
    ) {
      e.preventDefault();
      e.stopPropagation();
    }
  }, true);

  function triggerSecurityLockdown(reason) {
    if (devToolsTripped) return;
    devToolsTripped = true;
    isLocked = true;
    csrfToken = "";
    lastState = null;
    searchCache = [];
    currentSettings = {};
    if (sseConn) {
      sseConn.close();
      sseConn = null;
    }
    // Immediately revoke HttpOnly session on Python server (even via sendBeacon)
    try { navigator.sendBeacon("/api/security/tamper"); } catch (_) {}
    try {
      fetch("/api/security/tamper", {
        method: "POST",
        credentials: "same-origin",
        cache: "no-store",
        keepalive: true,
      }).catch(() => {});
    } catch (_) {}

    // Wipe entire dashboard DOM immediately so Elements/Inspector shows nothing
    document.body.innerHTML =
      '<div class="lock-screen" role="alertdialog" aria-modal="true">' +
        '<div class="lock-card">' +
          '<div class="lock-icon" aria-hidden="true">' +
            '<svg viewBox="0 0 24 24" width="26" height="26" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round">' +
              '<path d="M12 22s8-4 8-10V5l-8-3-8 3v7c0 6 8 10 8 10z"/>' +
              '<line x1="12" y1="8" x2="12" y2="12"/><line x1="12" y1="16" x2="12.01" y2="16"/>' +
            '</svg>' +
          '</div>' +
          '<h1>Phiên đã bị khóa</h1>' +
          '<p class="muted-text">' + esc(reason) + '</p>' +
          '<button type="button" class="btn btn-primary btn-block" id="btnSecRelogin">Quay về đăng nhập</button>' +
        '</div>' +
      '</div>';
    const btn = $("btnSecRelogin");
    if (btn) btn.onclick = () => window.location.replace("/");
  }

  // Signal 1: Detect docked Edge DevTools opened from "... -> More tools -> Developer tools"
  // (outer window size & DPI zoom unchanged, inner viewport suddenly shrinks >= 180-200px)
  window.addEventListener("resize", () => {
    const ow = window.outerWidth, oh = window.outerHeight;
    const iw = window.innerWidth, ih = window.innerHeight;
    const dpr = window.devicePixelRatio || 1;
    const sameWin = Math.abs(ow - prevOuterW) < 12 && Math.abs(oh - prevOuterH) < 12;
    const sameZoom = Math.abs(dpr - prevDpr) < 0.02;
    if (sameWin && sameZoom && ((prevInnerW - iw) >= 200 || (prevInnerH - ih) >= 180)) {
      triggerSecurityLockdown("Phát hiện mở Công cụ nhà phát triển (DevTools). Phiên đã bị hủy để bảo vệ hệ thống — hãy đóng DevTools và đăng nhập lại.");
    }
    prevOuterW = ow; prevOuterH = oh; prevInnerW = iw; prevInnerH = ih; prevDpr = dpr;
  });

  // Signal 2 & 3: Console getter probe + debugger timing trap (catches both docked & undocked Edge DevTools)
  function probeDevTools() {
    let getterHit = false;
    try {
      const bait = new Image();
      Object.defineProperty(bait, "id", {
        get() {
          getterHit = true;
          return "";
        },
      });
      console.debug(bait);
      console.clear();
    } catch (_) {}
    if (getterHit) {
      triggerSecurityLockdown("Phát hiện mở Công cụ nhà phát triển (DevTools). Phiên đã bị hủy để bảo vệ hệ thống — hãy đóng DevTools và đăng nhập lại.");
      return;
    }
    const t0 = performance.now();
    // eslint-disable-next-line no-debugger
    debugger;
    if (performance.now() - t0 > 90) {
      triggerSecurityLockdown("Phát hiện mở Công cụ nhà phát triển (DevTools). Phiên đã bị hủy để bảo vệ hệ thống — hãy đóng DevTools và đăng nhập lại.");
    }
  }
  setInterval(probeDevTools, 850);

  // ---------------------------------------------------------------------------
  // Utilities
  // ---------------------------------------------------------------------------
  function esc(s) {
    return String(s ?? "").replace(/[&<>"']/g, (c) => ({
      "&": "&amp;", "<": "&lt;", ">": "&gt;", '"': "&quot;", "'": "&#39;",
    }[c]));
  }

  function fmt(sec) {
    sec = Math.max(0, Math.floor(sec || 0));
    const h = Math.floor(sec / 3600);
    const m = Math.floor((sec % 3600) / 60);
    const s = sec % 60;
    return (h ? `${h}:${String(m).padStart(2, "0")}` : String(m)) + ":" + String(s).padStart(2, "0");
  }

  function flash(msg) {
    const box = $("flash");
    if (!box) return;
    box.textContent = msg;
    box.hidden = false;
    clearTimeout(flashTimer);
    flashTimer = setTimeout(() => { box.hidden = true; }, 2400);
  }

  function showLockScreen() {
    isLocked = true;
    csrfToken = "";
    if (sseConn) {
      sseConn.close();
      sseConn = null;
    }
    // Redirect to root so server enforces Zero-Exposure Login Gate (drops index.html & app.js)
    window.location.replace("/");
  }

  async function apiJson(url, opts = {}) {
    const method = (opts.method || "GET").toUpperCase();
    const headers = { "Content-Type": "application/json", ...(opts.headers || {}) };
    if (method !== "GET" && csrfToken) {
      headers["X-CSRF-Token"] = csrfToken;
    }
    const res = await fetch(url, {
      ...opts,
      method,
      headers,
      credentials: "same-origin",
      cache: "no-store",
    });
    const data = await res.json();
    if (res.status === 401 && data.error === "auth_required") {
      showLockScreen();
      throw new Error("Cần đăng nhập");
    }
    if (res.status === 403 && data.error === "csrf_invalid") {
      showLockScreen("Phiên hết hạn, vui lòng đăng nhập lại");
      throw new Error("Phiên hết hạn");
    }
    if (!res.ok) throw new Error(data.error || `HTTP ${res.status}`);
    return data;
  }

  function isYoutubeUrl(str) {
    return /^https?:\/\/(www\.|m\.|vt\.|vm\.)?(youtube\.com|youtu\.be|tiktok\.com)\//i.test(str);
  }

  // ---------------------------------------------------------------------------
  // Media Actions
  // ---------------------------------------------------------------------------
  async function playItem(url, title = "") {
    flash(`Đang phát: ${title || url}`);
    try {
      const res = await apiJson("/api/play", {
        method: "POST",
        body: JSON.stringify({ url }),
      });
      if (res.video && res.video.title) flash(`Đang phát: ${res.video.title}`);
      if (activeTab === "history") loadTab();
    } catch (err) {
      flash(`Lỗi: ${err.message}`);
    }
  }

  async function toggleFav(item) {
    try {
      const res = await apiJson("/api/favorites/toggle", {
        method: "POST",
        body: JSON.stringify(item || {}),
      });
      if (res.msg) flash(res.msg);
      if (activeTab === "favorites" || activeTab === "results" || activeTab === "recommend") {
        if (item && item.id) {
          for (const v of searchCache) {
            if (v.id === item.id) v.is_fav = !!res.added;
          }
        }
        loadTab();
      }
    } catch (err) {
      flash(`Lỗi: ${err.message}`);
    }
  }

  // ---------------------------------------------------------------------------
  // Rendering Cards & Tabs
  // ---------------------------------------------------------------------------
  function renderVideoCards(items, mode) {
    const box = $("tabList");
    if (!items || !items.length) {
      const emptyMap = {
        results: "Nhập từ khóa hoặc dán link YouTube ở thanh tìm kiếm phía trên để phát ngay lên ESP32.",
        recommend: "Chưa có video đề xuất. Hãy xem vài video để hệ thống gợi ý theo sở thích.",
        favorites: "Chưa có video yêu thích nào. Bấm nút Lưu trên video để thêm vào đây.",
        history: "Chưa có lịch sử xem.",
      };
      box.innerHTML = `<div class="empty-msg">${emptyMap[mode] || "Danh sách trống."}</div>`;
      return;
    }

    let html = "";
    if (mode === "history") {
      html += `<div class="list-toolbar"><span class="muted-text">${items.length} video đã xem</span><button type="button" class="btn btn-danger btn-sm" id="btnClearHist">${ICO_TRASH}<span>Xóa toàn bộ</span></button></div>`;
    } else if (mode === "recommend") {
      html += `<div class="list-toolbar"><span class="muted-text">Đề xuất dựa trên lịch sử xem</span><button type="button" class="btn btn-secondary btn-sm" id="btnRefreshRec">Làm mới</button></div>`;
    }

    html += '<div class="video-grid">';
    html += items.map((v, idx) => {
      const thumb = v.thumbnail || (v.id && !v.id.startsWith("radio:") ? `https://i.ytimg.com/vi/${esc(v.id)}/mqdefault.jpg` : "");
      const dur = v.duration_str || (v.duration ? fmt(v.duration) : "");
      const sub = [v.channel, dur].filter(Boolean).join(" · ");
      const favIco = v.is_fav ? ICO_STAR_ON : ICO_STAR_OFF;
      const favTxt = v.is_fav ? "Bỏ lưu" : "Lưu";
      const delBtn = mode === "history"
        ? `<button type="button" class="btn btn-danger btn-sm" data-del="${esc(v.id)}" aria-label="Xóa khỏi lịch sử">${ICO_TRASH}</button>`
        : "";
      return `
        <article class="card">
          <img class="card-thumb" src="${thumb}" alt="" loading="lazy" />
          <div class="meta">
            <b>${esc(v.title)}</b>
            <span class="meta-sub">${esc(sub)}</span>
            <div class="acts">
              <button type="button" class="btn btn-primary btn-sm" data-play="${idx}">${ICO_PLAY}<span>Phát</span></button>
              <button type="button" class="btn btn-ghost btn-sm" data-fav="${idx}">${favIco}<span>${favTxt}</span></button>
              ${delBtn}
            </div>
          </div>
        </article>`;
    }).join("");
    html += "</div>";
    box.innerHTML = html;

    box.querySelectorAll("[data-play]").forEach((b) => {
      b.onclick = () => {
        const it = items[Number(b.dataset.play)];
        if (it) playItem(it.url || `https://www.youtube.com/watch?v=${it.id}`, it.title);
      };
    });
    box.querySelectorAll("[data-fav]").forEach((b) => {
      b.onclick = () => {
        const it = items[Number(b.dataset.fav)];
        if (it) toggleFav(it);
      };
    });
    box.querySelectorAll("[data-del]").forEach((b) => {
      b.onclick = async () => {
        try {
          await apiJson(`/api/history/${encodeURIComponent(b.dataset.del)}`, { method: "DELETE" });
          loadTab();
        } catch (err) {
          flash(`Lỗi: ${err.message}`);
        }
      };
    });

    const btnClear = $("btnClearHist");
    if (btnClear) {
      btnClear.onclick = async () => {
        try {
          await apiJson("/api/history", { method: "DELETE" });
          flash("Đã xóa toàn bộ lịch sử");
          loadTab();
        } catch (err) {
          flash(`Lỗi: ${err.message}`);
        }
      };
    }
    const btnRef = $("btnRefreshRec");
    if (btnRef) btnRef.onclick = () => loadTab();
  }

  function renderRadioCards(stations) {
    const box = $("tabList");
    if (!stations || !stations.length) {
      box.innerHTML = '<div class="empty-msg">Không có đài Radio nào.</div>';
      return;
    }
    box.innerHTML = '<div class="video-grid">' + stations.map((st, idx) => `
      <article class="card">
        <div class="card-radio-ico">${ICO_RADIO}</div>
        <div class="meta">
          <b>${esc(st.title)}</b>
          <span class="meta-sub">${esc(st.channel || "Trực tuyến 24/7")}</span>
          <div class="acts">
            <button type="button" class="btn btn-primary btn-sm" data-rplay="${idx}">${ICO_PLAY}<span>Nghe trực tuyến</span></button>
          </div>
        </div>
      </article>`).join("") + "</div>";

    box.querySelectorAll("[data-rplay]").forEach((b) => {
      b.onclick = () => {
        const st = stations[Number(b.dataset.rplay)];
        if (st) playItem(st.id || st.url, st.title);
      };
    });
  }

  function renderPcQuickGrid(quick) {
    const box = $("pcQuickGrid");
    if (!box) return;
    pcQuickCache = Array.isArray(quick) ? quick.slice() : [];
    if (!pcQuickCache.length) {
      box.innerHTML = '<div class="empty-msg">Không có lệnh nhanh.</div>';
      return;
    }
    box.innerHTML = pcQuickCache.map((q) => `
      <button type="button" class="pc-quick-btn" draggable="true" data-pcq="${esc(q.cmd)}">
        <div class="pc-quick-top">
          <span class="pc-quick-badge mono">${esc(q.badge)}</span>
          <span class="pc-drag-grip" aria-hidden="true">${ICO_GRIP}</span>
        </div>
        <b>${esc(q.name)}</b>
      </button>`).join("");

    const buttons = box.querySelectorAll("[data-pcq]");
    buttons.forEach((b) => {
      const cmd = b.dataset.pcq;

      b.ondragstart = (e) => {
        draggingQuickCmd = cmd;
        if (e.dataTransfer) {
          e.dataTransfer.effectAllowed = "move";
          try { e.dataTransfer.setData("text/plain", cmd); } catch (_) {}
        }
        b.classList.add("dragging");
      };

      b.ondragover = (e) => {
        e.preventDefault();
        if (e.dataTransfer) e.dataTransfer.dropEffect = "move";
        if (draggingQuickCmd && draggingQuickCmd !== cmd) {
          b.classList.add("drag-over");
        }
      };

      b.ondragleave = () => {
        b.classList.remove("drag-over");
      };

      b.ondrop = async (e) => {
        e.preventDefault();
        b.classList.remove("drag-over");
        const fromCmd = draggingQuickCmd || (e.dataTransfer ? e.dataTransfer.getData("text/plain") : "");
        if (!fromCmd || fromCmd === cmd) return;

        const fromIdx = pcQuickCache.findIndex((x) => x.cmd === fromCmd);
        const toIdx = pcQuickCache.findIndex((x) => x.cmd === cmd);
        if (fromIdx < 0 || toIdx < 0) return;

        const nextOrder = pcQuickCache.slice();
        const [moved] = nextOrder.splice(fromIdx, 1);
        nextOrder.splice(toIdx, 0, moved);

        quickJustDragged = true;
        setTimeout(() => { quickJustDragged = false; }, 160);
        draggingQuickCmd = null;
        renderPcQuickGrid(nextOrder);

        try {
          const res = await apiJson("/api/pc/quick/order", {
            method: "POST",
            body: JSON.stringify({ order: nextOrder.map((x) => x.cmd) }),
          });
          if (res.quick) renderPcQuickGrid(res.quick);
          flash(res.msg || "Đã lưu thứ tự phím nhanh");
        } catch (err) {
          flash(`Lỗi: ${err.message}`);
          loadTab();
        }
      };

      b.ondragend = () => {
        draggingQuickCmd = null;
        box.querySelectorAll(".pc-quick-btn").forEach((el) => {
          el.classList.remove("dragging", "drag-over");
        });
      };

      b.onclick = async () => {
        if (quickJustDragged) return;
        try {
          const res = await apiJson("/api/pc/quick", {
            method: "POST",
            body: JSON.stringify({ cmd }),
          });
          flash(res.msg || "Đã thực thi");
        } catch (err) {
          flash(`Lỗi: ${err.message}`);
        }
      };
    });
  }

  function renderPcAppsGrid(apps) {
    const box = $("pcAppsGrid");
    if (!box) return;
    if (!apps || !apps.length) {
      box.innerHTML = '<div class="empty-msg">Chưa có ứng dụng nào. Hãy thêm ở mục bên dưới.</div>';
      return;
    }
    box.innerHTML = apps.map((a) => {
      const isUrl = a.kind === "url";
      const cls = a.running ? " running" : "";
      let badge = '<span class="pc-state-pill off">Đã đóng</span>';
      let subLine = `${a.sub || "Ứng dụng PC"} · Đã đóng`;
      if (isUrl) {
        badge = '<span class="pc-state-pill">Web</span>';
        subLine = a.sub || "Trang web";
      } else if (a.running) {
        badge = '<span class="pc-state-pill on">Đang mở</span>';
        subLine = `${a.sub || "Ứng dụng PC"} · Đang mở`;
      } else if (a.available === false) {
        badge = '<span class="pc-state-pill miss">Chưa cài</span>';
        subLine = `${a.sub || "Ứng dụng PC"} · Đã đóng`;
      }

      const closeBtn = (!isUrl && a.running)
        ? `<button type="button" class="btn btn-ghost btn-sm" data-pcclose="${esc(a.id)}">Đóng</button>`
        : "";
      return `
        <article class="pc-app-card${cls}">
          <div class="pc-app-top">
            <div class="pc-app-title">
              <b>${esc(a.name)}</b>
              <small>${esc(subLine)}</small>
            </div>
            ${badge}
          </div>
          <div class="acts">
            <button type="button" class="btn btn-primary btn-sm" data-pcopen="${esc(a.id)}">${ICO_PLAY}<span>${a.running ? "Hiện lên" : "Mở"}</span></button>
            ${closeBtn}
            <button type="button" class="btn btn-danger btn-sm" data-pcdel="${esc(a.id)}" aria-label="Xóa khỏi danh sách">${ICO_TRASH}</button>
          </div>
        </article>`;
    }).join("");

    box.querySelectorAll("[data-pcopen]").forEach((b) => {
      b.onclick = async () => {
        try {
          const res = await apiJson("/api/pc/apps/exec", {
            method: "POST",
            body: JSON.stringify({ id: b.dataset.pcopen, action: "open" }),
          });
          flash(res.msg || "Đã mở");
          if (res.apps) renderPcAppsGrid(res.apps);
        } catch (err) {
          flash(`Lỗi: ${err.message}`);
        }
      };
    });
    box.querySelectorAll("[data-pcclose]").forEach((b) => {
      b.onclick = async () => {
        try {
          const res = await apiJson("/api/pc/apps/exec", {
            method: "POST",
            body: JSON.stringify({ id: b.dataset.pcclose, action: "close" }),
          });
          flash(res.msg || "Đã đóng");
          if (res.apps) renderPcAppsGrid(res.apps);
        } catch (err) {
          flash(`Lỗi: ${err.message}`);
        }
      };
    });
    box.querySelectorAll("[data-pcdel]").forEach((b) => {
      b.onclick = async () => {
        try {
          const res = await apiJson(`/api/pc/apps/${encodeURIComponent(b.dataset.pcdel)}`, { method: "DELETE" });
          flash(res.msg || "Đã xóa");
          if (res.apps) renderPcAppsGrid(res.apps);
        } catch (err) {
          flash(`Lỗi: ${err.message}`);
        }
      };
    });
  }

  function renderTikTokTab(tk) {
    const stEl = $("tkStatusText");
    if (stEl && tk.status) stEl.textContent = tk.status;

    const acctBadge = $("tkAccountBadge");
    const btnLogin = $("btnTkLogin");
    const btnLogout = $("btnTkLogout");
    const feedSel = $("tkFeedModeSel");
    const loggedIn = !!tk.logged_in;
    const relogin = !!tk.needs_relogin;
    const pending = !!tk.login_pending;

    if (acctBadge) {
      if (pending) {
        acctBadge.textContent = "Đang chờ quét QR...";
        acctBadge.classList.add("off");
      } else if (loggedIn && relogin) {
        acctBadge.textContent = `${tk.account_name || "Tài khoản"} · Cần xác minh lại`;
        acctBadge.classList.add("off");
      } else if (loggedIn) {
        acctBadge.textContent = `Đã đăng nhập ${tk.account_name || "TikTok"}`;
        acctBadge.classList.remove("off");
      } else {
        acctBadge.textContent = "Chưa đăng nhập";
        acctBadge.classList.add("off");
      }
    }
    if (btnLogin) {
      btnLogin.hidden = loggedIn && !relogin;
      btnLogin.textContent = pending ? "Đang chờ quét QR..." : (relogin ? "Đăng nhập lại" : "Đăng nhập QR");
    }
    if (btnLogout) btnLogout.hidden = !loggedIn;
    if (feedSel) {
      feedSel.hidden = !loggedIn;
      if (tk.feed_mode && document.activeElement !== feedSel) feedSel.value = tk.feed_mode;
    }

    const cdpBadge = $("tkCdpBadge");
    if (cdpBadge) {
      cdpBadge.textContent = `Sẵn sàng ${tk.cached_count || 0} clip`;
      cdpBadge.classList.remove("off");
    }
    const cntEl = $("tkCountBadge");
    if (cntEl) cntEl.textContent = `#${tk.clip_seq || 1} · ${tk.total || 0} clip`;
    const regSel = $("tkRegionSel");
    if (regSel && tk.region && document.activeElement !== regSel) {
      regSel.value = tk.region;
    }
    const rotBtn = $("btnTkRotToggle");
    if (rotBtn && tk.rotation !== undefined) {
      const degs = [0, 90, 180, 270];
      rotBtn.textContent = `Xoay: ${degs[Number(tk.rotation) & 3]}°`;
    }

    const grid = $("tkQueueGrid");
    if (!grid) return;
    const items = Array.isArray(tk.items) ? tk.items : [];
    if (!items.length) {
      grid.innerHTML = '<div class="empty-msg">Đang tự động nạp video TikTok từ server...</div>';
      return;
    }
    const curIdx = Number(tk.index || 0);
    grid.innerHTML = items.map((it, idx) => {
      const active = idx === curIdx;
      const pill = active
        ? '<span class="pc-state-pill on">Đang phát</span>'
        : (it.cached ? '<span class="pc-state-pill on">Sẵn sàng</span>' : `<span class="pc-state-pill">#${idx + 1}</span>`);
      return `
        <article class="pc-app-card${active ? " running" : ""}">
          <div class="pc-app-top">
            <div class="pc-app-title">
              <b>${esc(it.title || "TikTok Video")}</b>
              <small>${esc(it.channel || "@tiktok")}${it.duration_str ? " · " + esc(it.duration_str) : ""}</small>
            </div>
            ${pill}
          </div>
          <div class="acts">
            <button type="button" class="btn btn-primary btn-sm" data-tkplay="${idx}">${ICO_PLAY}<span>Phát</span></button>
            <button type="button" class="btn btn-danger btn-sm" data-tkdel="${idx}" aria-label="Xóa khỏi hàng đợi">${ICO_TRASH}</button>
          </div>
        </article>`;
    }).join("");

    grid.querySelectorAll("[data-tkplay]").forEach((b) => {
      b.onclick = async () => {
        try {
          await apiJson("/api/tiktok", { method: "POST", body: JSON.stringify({ action: "play", index: Number(b.dataset.tkplay) }) });
          flash("Đang phát clip TikTok (xoay dọc)...");
        } catch (err) {
          flash(`Lỗi: ${err.message}`);
        }
      };
    });
    grid.querySelectorAll("[data-tkdel]").forEach((b) => {
      b.onclick = async () => {
        try {
          const res = await apiJson("/api/tiktok", { method: "POST", body: JSON.stringify({ action: "remove", index: Number(b.dataset.tkdel) }) });
          renderTikTokTab(res);
        } catch (err) {
          flash(`Lỗi: ${err.message}`);
        }
      };
    });
  }

  function updateTabUI() {
    document.querySelectorAll("#tabBar .nav-btn").forEach((b) => {
      b.classList.toggle("active", b.dataset.t === activeTab);
    });
    const isList = ["results", "recommend", "radio", "favorites", "history"].includes(activeTab);
    $("tabList").hidden = !isList;
    const tabTk = $("tabTiktok");
    if (tabTk) tabTk.hidden = activeTab !== "tiktok";
    const tabPc = $("tabPc");
    if (tabPc) tabPc.hidden = activeTab !== "pc";
    $("tabSettings").hidden = activeTab !== "settings";
    $("tabStats").hidden = activeTab !== "stats";
    if (activeTab === "stats") drawChart();
  }

  async function loadTab() {
    if (isLocked) return;
    const box = $("tabList");
    if (activeTab === "results") {
      renderVideoCards(searchCache, "results");
      return;
    }
    if (activeTab === "settings" || activeTab === "stats") return;

    if (activeTab === "tiktok") {
      try {
        const d = await apiJson("/api/tiktok");
        renderTikTokTab(d);
      } catch (err) {
        if (!isLocked) flash(`Lỗi tải TikTok: ${err.message}`);
      }
      return;
    }

    if (activeTab === "pc") {
      try {
        const d = await apiJson("/api/pc/apps");
        renderPcQuickGrid(d.quick || []);
        renderPcAppsGrid(d.apps || []);
      } catch (err) {
        if (!isLocked) flash(`Lỗi tải điều khiển PC: ${err.message}`);
      }
      return;
    }

    box.innerHTML = '<div class="empty-msg">Đang tải dữ liệu...</div>';
    try {
      if (activeTab === "recommend") {
        const d = await apiJson("/api/recommend");
        renderVideoCards(d.videos || [], "recommend");
      } else if (activeTab === "radio") {
        const d = await apiJson("/api/radio");
        renderRadioCards(d.stations || []);
      } else if (activeTab === "favorites") {
        const d = await apiJson("/api/favorites");
        renderVideoCards((d.favorites || []).map((x) => ({ ...x, is_fav: true })), "favorites");
      } else if (activeTab === "history") {
        const d = await apiJson("/api/history");
        renderVideoCards(d.history || [], "history");
      }
    } catch (err) {
      if (!isLocked) box.innerHTML = `<div class="empty-msg">Lỗi tải: ${esc(err.message)}</div>`;
    }
  }

  async function doSearchOrPlay(forceDirect = false) {
    const val = $("q").value.trim();
    if (!val) {
      flash("Hãy nhập từ khóa hoặc dán link YouTube");
      return;
    }
    if (forceDirect || isYoutubeUrl(val)) {
      await playItem(val);
      return;
    }
    activeTab = "results";
    updateTabUI();
    $("tabList").innerHTML = `<div class="empty-msg">Đang tìm "${esc(val)}"...</div>`;
    try {
      const d = await apiJson(`/api/search?q=${encodeURIComponent(val)}`);
      searchCache = d.results || [];
      renderVideoCards(searchCache, "results");
    } catch (err) {
      if (!isLocked) $("tabList").innerHTML = `<div class="empty-msg">Lỗi tìm kiếm: ${esc(err.message)}</div>`;
    }
  }

  // ---------------------------------------------------------------------------
  // Settings & Telemetry Sync
  // ---------------------------------------------------------------------------
  async function pushSettings(patch) {
    try {
      const updated = await apiJson("/api/settings", {
        method: "POST",
        body: JSON.stringify(patch),
      });
      applySettingsUI(updated);
    } catch (err) {
      flash(`Lỗi lưu cài đặt: ${err.message}`);
    }
  }

  function applySettingsUI(cfg) {
    if (!cfg) return;
    currentSettings = { ...currentSettings, ...cfg };

    document.querySelectorAll("#scaleModeGroup .seg-btn").forEach((b) => {
      b.classList.toggle("active", b.dataset.scale === cfg.scale_mode);
    });

    if (document.activeElement !== $("setPlayMode")) $("setPlayMode").value = cfg.play_mode || "video";
    if (document.activeElement !== $("dockMode")) $("dockMode").value = cfg.play_mode || "video";
    if (document.activeElement !== $("setSeekStep")) $("setSeekStep").value = String(cfg.seek_step || 10);
    $("setAutoNext").checked = cfg.auto_next !== false;
    $("setNorm").checked = cfg.norm !== false;
    $("setSponsor").checked = cfg.sponsor_block !== false;
    if (document.activeElement !== $("setCity") && cfg.city) $("setCity").value = cfg.city;
    const tkAuto = $("setTkAutoNext");
    if (tkAuto && cfg.tiktok_auto_next !== undefined) tkAuto.checked = !!cfg.tiktok_auto_next;
    const tkBr = $("tkBrowserSel");
    if (tkBr && cfg.tiktok_browser && document.activeElement !== tkBr) tkBr.value = cfg.tiktok_browser;
    const tkRotBtn = $("btnTkRotToggle");
    if (tkRotBtn && cfg.tiktok_rotation !== undefined) {
      tkRotBtn.textContent = `Xoay dọc: ${Number(cfg.tiktok_rotation) === 2 ? "180°" : "0°"}`;
    }

    const step = cfg.seek_step || 10;
    $("btnSeekBack").textContent = `-${step}s`;
    $("btnSeekFwd").textContent = `+${step}s`;

    if (document.activeElement !== $("rngFps")) {
      $("rngFps").value = cfg.target_fps || 16;
      $("valFps").textContent = `${cfg.target_fps || 16} FPS`;
    }
    if (document.activeElement !== $("rngQual")) {
      $("rngQual").value = cfg.jpeg_quality || 12;
      $("valQual").textContent = String(cfg.jpeg_quality || 12);
    }
    if (!dragVol && cfg.volume !== undefined) {
      $("vol").value = cfg.volume;
      $("vl").textContent = `${cfg.volume}%`;
    }
    if (!dragBr && cfg.brightness !== undefined) {
      $("br").value = cfg.brightness;
      $("bl").textContent = `${Math.round((cfg.brightness * 100) / 255)}%`;
    }
    if (cfg.web_pass_on !== undefined) {
      const on = !!cfg.web_pass_on;
      $("setWebPassOn").checked = on;
      const st = $("curWebPassStatus");
      if (st) st.textContent = on ? "Đang bật (PBKDF2)" : "Đang tắt";
      const badge = $("secBadge");
      if (badge) {
        badge.textContent = on ? "Đang bật" : "Đang tắt";
        badge.classList.toggle("off", !on);
      }
    }
  }

  function applyState(st) {
    lastState = st;
    const online = !!st.esp_connected;
    $("espDot").className = `dot ${online ? "online" : "offline"}`;
    $("espStatusText").textContent = online ? `ESP32 (${st.esp_addr || "LAN"})` : "Chờ ESP32...";
    $("offBanner").hidden = online;
    $("now").classList.toggle("off", !online);

    if (st.fav_count !== undefined) $("cntFav").textContent = st.fav_count;
    if (st.hist_count !== undefined) $("cntHist").textContent = st.hist_count;

    const t = st.telemetry || {};
    const fps = Number(t.fps || 0);
    const kbps = Number(t.tx_kbps || t.rx_kbps || 0);
    const txFps = Number(t.tx_fps || 0);

    $("chipStats").textContent = online
      ? `${fps.toFixed(1)} FPS · ${kbps.toFixed(0)} KB/s · ${t.rssi || "--"} dBm`
      : "Ngoại tuyến";

    // Now-Playing Dock
    const cv = st.current_video;
    const pb = st.playback_state || "idle";
    const active = cv && pb !== "idle";

    if (active) {
      $("nt").textContent = cv.title || "Đang phát...";
      $("nc").textContent = cv.channel || (cv.is_live ? "Radio trực tuyến" : "");
      const thumb = cv.thumbnail || (cv.id && !cv.id.startsWith("radio:") ? `https://i.ytimg.com/vi/${cv.id}/mqdefault.jpg` : "");
      if (thumb) {
        $("npThumb").src = thumb;
        $("npThumb").hidden = false;
      } else {
        $("npThumb").hidden = true;
      }
      const badge = $("modeBadge");
      badge.hidden = false;
      const isMusic = cv.is_live || (st.settings && st.settings.play_mode === "music");
      badge.textContent = cv.is_live ? "LIVE" : (isMusic ? "NHẠC" : "VIDEO");
      badge.className = `mode-pill${isMusic ? " music" : ""}`;

      $("btnPause").textContent = pb === "paused" ? "Tiếp tục" : "Tạm dừng";
      $("btnFavNow").textContent = cv.is_fav ? "Đã lưu" : "Lưu";

      const dur = Number(cv.duration || 0);
      const el = Number(st.elapsed_sec || 0);
      if (!dragProg) {
        if (dur > 0 && !cv.is_live) {
          $("prog").max = dur;
          $("prog").value = Math.min(dur, el);
          $("prog").disabled = false;
          $("tp").textContent = fmt(el);
          $("td").textContent = fmt(dur);
        } else {
          $("prog").max = 1;
          $("prog").value = 0;
          $("prog").disabled = true;
          $("tp").textContent = cv.is_live ? "LIVE" : fmt(el);
          $("td").textContent = "--:--";
        }
      }
    } else {
      $("nt").textContent = "Chưa phát gì";
      $("nc").textContent = "Chọn video hoặc dán link ở trên để phát lên ESP32";
      $("npThumb").hidden = true;
      $("modeBadge").hidden = true;
      $("btnPause").textContent = "Tạm dừng";
      $("btnFavNow").textContent = "Lưu";
      if (!dragProg) {
        $("prog").max = 1;
        $("prog").value = 0;
        $("prog").disabled = true;
        $("tp").textContent = "0:00";
        $("td").textContent = "0:00";
      }
    }

    if (st.settings) applySettingsUI(st.settings);

    // Telemetry Tab
    $("stScreen").textContent = `Màn hình ESP32: ${t.state || "--"}`;
    $("mEspFps").textContent = fps.toFixed(1);
    $("mTxFps").textContent = txFps.toFixed(1);
    $("mKbps").textContent = `${kbps.toFixed(1)} KB/s`;
    $("mMbps").textContent = `${((kbps * 8) / 1024).toFixed(2)} Mbps`;
    $("mSync").textContent = `${t.av_sync_ms || 0} ms`;
    $("mAbuf").textContent = `${t.audio_buf_pct || 0}%`;
    $("mRssi").textContent = t.rssi ? `${t.rssi} dBm` : "-- dBm";
    $("mPsram").textContent = t.free_psram ? `${Math.round(t.free_psram / 1024)} KB` : "-- KB";

    chartHistory.kbps.push(kbps);
    chartHistory.kbps.shift();
    chartHistory.fps.push(fps);
    chartHistory.fps.shift();
    if (activeTab === "stats") drawChart();
  }

  function drawChart() {
    const canvas = $("telemetryChart");
    if (!canvas) return;
    const ctx = canvas.getContext("2d");
    const w = canvas.clientWidth || 640;
    const h = canvas.height;
    if (canvas.width !== w) canvas.width = w;

    ctx.clearRect(0, 0, w, h);
    ctx.strokeStyle = "rgba(148, 163, 184, 0.14)";
    ctx.lineWidth = 1;
    for (let i = 1; i <= 3; i++) {
      const y = (h / 4) * i;
      ctx.beginPath();
      ctx.moveTo(0, y);
      ctx.lineTo(w, y);
      ctx.stroke();
    }

    const maxKbps = Math.max(120, ...chartHistory.kbps);
    const plot = (arr, maxVal, color) => {
      ctx.strokeStyle = color;
      ctx.lineWidth = 2;
      ctx.beginPath();
      arr.forEach((v, i) => {
        const x = (i / (arr.length - 1)) * w;
        const y = h - 12 - (Math.min(v, maxVal) / maxVal) * (h - 28);
        if (i === 0) ctx.moveTo(x, y);
        else ctx.lineTo(x, y);
      });
      ctx.stroke();
    };

    plot(chartHistory.kbps, maxKbps, "#38BDF8");
    plot(chartHistory.fps, 20, "#22C55E");

    ctx.font = "11px ui-monospace, monospace";
    ctx.fillStyle = "#38BDF8";
    ctx.fillText("Băng thông (KB/s)", 8, 15);
    ctx.fillStyle = "#22C55E";
    ctx.fillText("ESP32 FPS", 148, 15);
  }

  // ---------------------------------------------------------------------------
  // Event Bindings
  // ---------------------------------------------------------------------------
  $("searchForm").onsubmit = (e) => { e.preventDefault(); doSearchOrPlay(false); };
  $("btnDirect").onclick = () => doSearchOrPlay(true);

  document.querySelectorAll("#tabBar .nav-btn").forEach((b) => {
    b.onclick = () => {
      activeTab = b.dataset.t;
      updateTabUI();
      loadTab();
    };
  });

  $("btnPause").onclick = async () => {
    const action = lastState && lastState.playback_state === "paused" ? "resume" : "pause";
    try { await apiJson("/api/control", { method: "POST", body: JSON.stringify({ action }) }); } catch (e) { flash(e.message); }
  };
  $("btnStop").onclick = async () => {
    try { await apiJson("/api/control", { method: "POST", body: JSON.stringify({ action: "stop" }) }); } catch (e) { flash(e.message); }
  };
  $("btnOsd").onclick = async () => {
    try { await apiJson("/api/control", { method: "POST", body: JSON.stringify({ action: "osd" }) }); } catch (e) { flash(e.message); }
  };
  $("btnFavNow").onclick = () => toggleFav(null);
  $("btnSeekBack").onclick = async () => {
    const step = currentSettings.seek_step || 10;
    try { await apiJson("/api/seek", { method: "POST", body: JSON.stringify({ delta: -step }) }); } catch (e) { flash(e.message); }
  };
  $("btnSeekFwd").onclick = async () => {
    const step = currentSettings.seek_step || 10;
    try { await apiJson("/api/seek", { method: "POST", body: JSON.stringify({ delta: step }) }); } catch (e) { flash(e.message); }
  };

  $("prog").onpointerdown = () => { dragProg = true; };
  $("prog").oninput = (e) => { $("tp").textContent = fmt(e.target.value); };
  $("prog").onchange = async (e) => {
    dragProg = false;
    try { await apiJson("/api/seek", { method: "POST", body: JSON.stringify({ seek_sec: Number(e.target.value) }) }); } catch (err) { flash(err.message); }
  };

  $("vol").onpointerdown = () => { dragVol = true; };
  $("vol").oninput = (e) => { $("vl").textContent = `${e.target.value}%`; };
  $("vol").onchange = (e) => { dragVol = false; pushSettings({ volume: Number(e.target.value) }); };

  $("br").onpointerdown = () => { dragBr = true; };
  $("br").oninput = (e) => { $("bl").textContent = `${Math.round((Number(e.target.value) * 100) / 255)}%`; };
  $("br").onchange = (e) => { dragBr = false; pushSettings({ brightness: Number(e.target.value) }); };

  $("dockMode").onchange = (e) => pushSettings({ play_mode: e.target.value });

  document.querySelectorAll("#scaleModeGroup .seg-btn").forEach((b) => {
    b.onclick = () => pushSettings({ scale_mode: b.dataset.scale });
  });
  $("setPlayMode").onchange = (e) => pushSettings({ play_mode: e.target.value });
  $("setSeekStep").onchange = (e) => pushSettings({ seek_step: Number(e.target.value) });
  $("setAutoNext").onchange = (e) => pushSettings({ auto_next: e.target.checked });
  $("setNorm").onchange = (e) => pushSettings({ norm: e.target.checked });
  $("setSponsor").onchange = (e) => pushSettings({ sponsor_block: e.target.checked });
  $("setCity").onchange = (e) => pushSettings({ city: e.target.value });
  $("rngFps").oninput = (e) => { $("valFps").textContent = `${e.target.value} FPS`; };
  $("rngFps").onchange = (e) => pushSettings({ target_fps: Number(e.target.value) });
  $("rngQual").oninput = (e) => { $("valQual").textContent = String(e.target.value); };
  $("rngQual").onchange = (e) => pushSettings({ jpeg_quality: Number(e.target.value) });
  $("btnRotate").onclick = () => {
    const nextRot = (currentSettings.rotation === 3) ? 1 : 3;
    pushSettings({ rotation: nextRot });
  };

  // TikTok Feed tab bindings
  const tkAddForm = $("tkAddForm");
  if (tkAddForm) {
    tkAddForm.onsubmit = async (e) => {
      e.preventDefault();
      const src = $("tkSourceInp").value.trim();
      if (!src) return;
      try {
        const res = await apiJson("/api/tiktok", {
          method: "POST",
          body: JSON.stringify({ action: "add", source: src, play: true }),
        });
        $("tkSourceInp").value = "";
        renderTikTokTab(res);
        flash(res.msg || "Đã thêm vào TikTok");
      } catch (err) {
        flash(`Lỗi: ${err.message}`);
      }
    };
  }
  const btnTkLogin = $("btnTkLogin");
  if (btnTkLogin) {
    btnTkLogin.onclick = async () => {
      try {
        const res = await apiJson("/api/tiktok", { method: "POST", body: JSON.stringify({ action: "login_start" }) });
        renderTikTokTab(res);
        flash(res.msg || "Hãy quét mã QR trên cửa sổ TikTok");
      } catch (err) {
        flash(`Lỗi: ${err.message}`);
      }
    };
  }
  const btnTkLogout = $("btnTkLogout");
  if (btnTkLogout) {
    btnTkLogout.onclick = async () => {
      try {
        const res = await apiJson("/api/tiktok", { method: "POST", body: JSON.stringify({ action: "logout" }) });
        renderTikTokTab(res);
        flash(res.msg || "Đã đăng xuất tài khoản TikTok");
      } catch (err) {
        flash(`Lỗi: ${err.message}`);
      }
    };
  }
  const tkFeedModeSel = $("tkFeedModeSel");
  if (tkFeedModeSel) {
    tkFeedModeSel.onchange = async (e) => {
      try {
        const res = await apiJson("/api/tiktok", { method: "POST", body: JSON.stringify({ action: "set_feed_mode", mode: e.target.value }) });
        renderTikTokTab(res);
        flash(res.msg || "Đã đổi nguồn đề xuất");
      } catch (err) {
        flash(`Lỗi: ${err.message}`);
      }
    };
  }
  const tkRegionSel = $("tkRegionSel");
  if (tkRegionSel) {
    tkRegionSel.onchange = async (e) => {
      try {
        const res = await apiJson("/api/tiktok", { method: "POST", body: JSON.stringify({ action: "set_region", region: e.target.value }) });
        renderTikTokTab(res);
        flash(res.msg || `Đã chuyển vùng ${e.target.value}`);
      } catch (err) {
        flash(`Lỗi: ${err.message}`);
      }
    };
  }
  const setTkAutoNext = $("setTkAutoNext");
  if (setTkAutoNext) {
    setTkAutoNext.onchange = (e) => pushSettings({ tiktok_auto_next: e.target.checked });
  }
  const btnTkRotToggle = $("btnTkRotToggle");
  if (btnTkRotToggle) {
    btnTkRotToggle.onclick = () => {
      const degs = [0, 90, 180, 270];
      const nextRot = (Number(currentSettings.tiktok_rotation || 0) + 1) & 3;
      btnTkRotToggle.textContent = `Xoay: ${degs[nextRot]}°`;
      pushSettings({ tiktok_rotation: nextRot });
    };
  }
  const btnTkMore = $("btnTkMore");
  if (btnTkMore) {
    btnTkMore.onclick = async () => {
      if ($("tkStatusText")) $("tkStatusText").textContent = "Đang nạp thêm clip từ server...";
      try {
        const res = await apiJson("/api/tiktok", { method: "POST", body: JSON.stringify({ action: "fetch_more" }) });
        renderTikTokTab(res);
        flash(res.msg || "Đã nạp thêm clip TikTok");
      } catch (err) {
        flash(`Lỗi: ${err.message}`);
      }
    };
  }
  const btnTkPrev = $("btnTkPrev");
  if (btnTkPrev) btnTkPrev.onclick = () => apiJson("/api/tiktok", { method: "POST", body: JSON.stringify({ action: "prev" }) }).catch((err) => flash(err.message));
  const btnTkNext = $("btnTkNext");
  if (btnTkNext) btnTkNext.onclick = () => apiJson("/api/tiktok", { method: "POST", body: JSON.stringify({ action: "next" }) }).catch((err) => flash(err.message));

  // PC Control tab bindings
  const btnPcRefresh = $("btnPcRefresh");
  if (btnPcRefresh) btnPcRefresh.onclick = () => loadTab();
  const pcAddForm = $("pcAddForm");
  if (pcAddForm) {
    const looksLikeUrl = (raw) => {
      const s = String(raw || "").trim();
      if (!s || s.includes("\\") || /^[a-zA-Z]:/.test(s)) return false;
      if (/\.(exe|lnk)$/i.test(s)) return false;
      if (/^https?:\/\//i.test(s) || /^www\./i.test(s)) return true;
      return /^[a-z0-9-]+(\.[a-z0-9-]+)+(\/.*)?$/i.test(s);
    };
    const suggestNameFromUrl = (raw) => {
      try {
        const s = /^https?:\/\//i.test(raw) ? raw : `https://${raw}`;
        const host = new URL(s).hostname.replace(/^www\./i, "");
        if (!host) return "";
        if (/^\d{1,3}(\.\d{1,3}){3}$/.test(host) || host === "localhost") return host;
        const first = host.split(".")[0];
        return first ? first.charAt(0).toUpperCase() + first.slice(1) : host;
      } catch (_) {
        return "";
      }
    };
    const pcAddTarget = $("pcAddTarget");
    if (pcAddTarget) {
      pcAddTarget.addEventListener("input", () => {
        const val = pcAddTarget.value.trim();
        if (looksLikeUrl(val)) {
          $("pcAddKind").value = "url";
          const nameInp = $("pcAddName");
          if (nameInp && !nameInp.value.trim()) {
            const guessed = suggestNameFromUrl(val);
            if (guessed) nameInp.value = guessed.slice(0, 36);
          }
        }
      });
    }
    pcAddForm.onsubmit = async (e) => {
      e.preventDefault();
      let name = $("pcAddName").value.trim();
      let kind = $("pcAddKind").value;
      let target = $("pcAddTarget").value.trim().replace(/^["']|["']$/g, "");
      if (looksLikeUrl(target)) {
        kind = "url";
        if (!/^https?:\/\//i.test(target)) {
          target = `https://${target}`;
        }
        if (!name) name = suggestNameFromUrl(target);
      }
      try {
        const res = await apiJson("/api/pc/apps/add", {
          method: "POST",
          body: JSON.stringify({ name, kind, target }),
        });
        $("pcAddName").value = "";
        $("pcAddTarget").value = "";
        if (res.apps) renderPcAppsGrid(res.apps);
        flash(res.msg || "Đã thêm ứng dụng");
      } catch (err) {
        flash(`Lỗi: ${err.message}`);
      }
    };
  }

  // Security Settings Bindings (requires current password verification when lock is active)
  $("setWebPassOn").onchange = async (e) => {
    const wantOn = e.target.checked;
    const curInp = $("curWebPass");
    const curPw = curInp ? curInp.value : "";
    if (currentSettings.web_pass_on && !curPw) {
      e.target.checked = true;
      flash("Vui lòng nhập mật khẩu hiện tại để tắt khóa bảo mật");
      if (curInp) curInp.focus();
      return;
    }
    try {
      const res = await apiJson("/api/password", {
        method: "POST",
        body: JSON.stringify({ web_pass_on: wantOn, current_password: curPw }),
      });
      if (curInp) curInp.value = "";
      if (res.csrf) csrfToken = String(res.csrf);
      if (res.settings) applySettingsUI(res.settings);
      flash(wantOn ? "Đã bật khóa mật khẩu Web" : "Đã tắt khóa mật khẩu Web");
    } catch (err) {
      e.target.checked = !wantOn;
      flash(`Lỗi: ${err.message}`);
    }
  };

  $("btnSavePass").onclick = async () => {
    const curInp = $("curWebPass");
    const newInp = $("newWebPass");
    const curPw = curInp ? curInp.value : "";
    const npw = newInp ? newInp.value.trim() : "";
    if (currentSettings.web_pass_on && !curPw) {
      flash("Vui lòng nhập mật khẩu hiện tại trước khi đổi");
      if (curInp) curInp.focus();
      return;
    }
    if (npw.length < 4 || npw.length > 24) {
      flash("Mật khẩu mới phải từ 4 đến 24 ký tự");
      return;
    }
    try {
      const res = await apiJson("/api/password", {
        method: "POST",
        body: JSON.stringify({ current_password: curPw, new_password: npw, web_pass_on: true }),
      });
      if (curInp) curInp.value = "";
      if (newInp) newInp.value = "";
      if (res.csrf) csrfToken = String(res.csrf);
      if (res.settings) applySettingsUI(res.settings);
      flash("Đã đổi mật khẩu & đăng xuất tất cả thiết bị khác");
    } catch (err) {
      flash(`Lỗi: ${err.message}`);
    }
  };

  $("btnLogout").onclick = async () => {
    try {
      await apiJson("/api/logout", { method: "POST" });
    } catch (_) {}
    showLockScreen();
  };

  // SSE Real-time Stream
  function connectSSE() {
    if (isLocked) return;
    if (sseConn) sseConn.close();
    sseConn = new EventSource("/api/events");
    sseConn.addEventListener("state", (ev) => {
      try { applyState(JSON.parse(ev.data)); } catch (_) {}
    });
    sseConn.addEventListener("tiktok", (ev) => {
      try {
        const d = JSON.parse(ev.data);
        if (d && activeTab === "tiktok") renderTikTokTab(d);
      } catch (_) {}
    });
    sseConn.addEventListener("pc_apps", (ev) => {
      try {
        const d = JSON.parse(ev.data);
        if (d && Array.isArray(d.apps) && activeTab === "pc") {
          renderPcAppsGrid(d.apps);
        }
      } catch (_) {}
    });
    sseConn.addEventListener("pc_quick", (ev) => {
      try {
        const d = JSON.parse(ev.data);
        if (d && Array.isArray(d.quick) && activeTab === "pc" && !draggingQuickCmd) {
          renderPcQuickGrid(d.quick);
        }
      } catch (_) {}
    });
    sseConn.onerror = () => {
      if (sseConn) {
        sseConn.close();
        sseConn = null;
      }
      if (!isLocked) setTimeout(connectSSE, 2000);
    };
  }

  async function bootDashboard() {
    try {
      const st = await apiJson("/api/state");
      applyState(st);
      loadTab();
      connectSSE();
    } catch (_) {}
  }

  // Initial Boot
  (async () => {
    try {
      const res = await fetch("/api/auth/status", { credentials: "same-origin", cache: "no-store" });
      const auth = await res.json();
      if (auth.pin_on && !auth.authorized) {
        showLockScreen();
        return;
      }
      csrfToken = String(auth.csrf || "");
    } catch (_) {}
    await bootDashboard();
  })();
})();
