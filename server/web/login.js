(() => {
  "use strict";

  const $ = (id) => document.getElementById(id);
  let tampered = false;
  let prevOuterW = window.outerWidth;
  let prevOuterH = window.outerHeight;
  let prevInnerW = window.innerWidth;
  let prevInnerH = window.innerHeight;
  let prevDpr = window.devicePixelRatio || 1;

  function blockKey(e) {
    const k = (e.key || "").toUpperCase();
    if (
      k === "F12" ||
      (e.ctrlKey && e.shiftKey && (k === "I" || k === "J" || k === "C" || k === "K")) ||
      (e.ctrlKey && (k === "U" || k === "S"))
    ) {
      e.preventDefault();
      e.stopPropagation();
    }
  }
  document.addEventListener("keydown", blockKey, true);
  document.addEventListener("contextmenu", (e) => {
    const tag = e.target && e.target.tagName;
    if (tag !== "INPUT" && tag !== "TEXTAREA") e.preventDefault();
  });

  function lockDown(reason) {
    if (tampered) return;
    tampered = true;
    try { navigator.sendBeacon("/api/security/tamper"); } catch (_) {}
    document.body.innerHTML =
      '<div class="lock-screen" role="alertdialog" aria-modal="true">' +
        '<div class="lock-card">' +
          '<div class="lock-icon" aria-hidden="true">' +
            '<svg viewBox="0 0 24 24" width="26" height="26" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round">' +
              '<path d="M12 22s8-4 8-10V5l-8-3-8 3v7c0 6 8 10 8 10z"/>' +
              '<line x1="12" y1="8" x2="12" y2="12"/><line x1="12" y1="16" x2="12.01" y2="16"/>' +
            '</svg>' +
          '</div>' +
          '<h1>Truy cập bị chặn</h1>' +
          '<p class="muted-text">' + reason + '</p>' +
          '<button type="button" class="btn btn-primary btn-block" id="btnReloadSec">Tải lại trang</button>' +
        '</div>' +
      '</div>';
    const b = $("btnReloadSec");
    if (b) b.onclick = () => window.location.replace("/");
  }

  // Detect Edge/Chrome DevTools opened via browser menu ("More tools -> Developer tools")
  window.addEventListener("resize", () => {
    const ow = window.outerWidth, oh = window.outerHeight;
    const iw = window.innerWidth, ih = window.innerHeight;
    const dpr = window.devicePixelRatio || 1;
    const sameWin = Math.abs(ow - prevOuterW) < 12 && Math.abs(oh - prevOuterH) < 12;
    const sameZoom = Math.abs(dpr - prevDpr) < 0.02;
    if (sameWin && sameZoom && ((prevInnerW - iw) >= 200 || (prevInnerH - ih) >= 180)) {
      lockDown("Phát hiện mở Công cụ nhà phát triển (DevTools). Vui lòng đóng DevTools và tải lại trang.");
    }
    prevOuterW = ow; prevOuterH = oh; prevInnerW = iw; prevInnerH = ih; prevDpr = dpr;
  });

  // Console getter + debugger timing trap (detects both docked & undocked Edge DevTools)
  function probeDevTools() {
    let hit = false;
    try {
      const bait = new Image();
      Object.defineProperty(bait, "id", {
        get() {
          hit = true;
          return "";
        },
      });
      console.debug(bait);
      console.clear();
    } catch (_) {}
    if (hit) {
      lockDown("Phát hiện mở Công cụ nhà phát triển (DevTools). Vui lòng đóng DevTools và tải lại trang.");
      return;
    }
    const t0 = performance.now();
    // eslint-disable-next-line no-debugger
    debugger;
    if (performance.now() - t0 > 90) {
      lockDown("Phát hiện mở Công cụ nhà phát triển (DevTools). Vui lòng đóng DevTools và tải lại trang.");
    }
  }
  setInterval(probeDevTools, 900);

  const form = $("lockForm");
  if (form) {
    form.onsubmit = async (e) => {
      e.preventDefault();
      if (tampered) return;
      const inp = $("lockInput");
      const msg = $("lockMsg");
      const btn = $("btnUnlock");
      const pw = inp ? inp.value : "";
      if (msg) msg.textContent = "";
      if (btn) btn.disabled = true;
      try {
        const res = await fetch("/api/login", {
          method: "POST",
          headers: { "Content-Type": "application/json" },
          credentials: "same-origin",
          cache: "no-store",
          body: JSON.stringify({ password: pw }),
        });
        const data = await res.json();
        if (!res.ok) {
          if (msg) msg.textContent = data.error || "Sai mật khẩu";
          if (inp) { inp.value = ""; inp.focus(); }
          return;
        }
        window.location.replace("/");
      } catch (_) {
        if (msg) msg.textContent = "Không kết nối được server";
      } finally {
        if (btn) btn.disabled = false;
      }
    };
  }
})();
