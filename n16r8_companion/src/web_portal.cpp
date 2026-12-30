#include "web_portal.h"
#include "tts_synth.h"
#include <WiFi.h>
#include <ArduinoJson.h>

static const char INDEX_HTML[] PROGMEM = R"HTML(<!doctype html>
<html lang="vi"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>ESP32-S3 N16R8 Companion</title>
<style>
:root{--bg:#0b0f17;--card:#131a26;--bd:#232f44;--txt:#e8eef7;--mut:#8fa2c0;--acc:#10b981;--red:#ef4444;--blu:#3b82f6}
*{box-sizing:border-box}body{margin:0;background:var(--bg);color:var(--txt);font-family:system-ui,-apple-system,sans-serif;padding:16px}
.wrap{max-width:980px;margin:0 auto}h1{margin:0 0 6px;font-size:20px;display:flex;align-items:center;gap:10px}
.badge{font-size:11px;padding:3px 8px;border-radius:99px;background:rgba(16,185,129,.16);color:#34d399;border:1px solid rgba(16,185,129,.4)}
.grid{display:grid;grid-template-columns:repeat(auto-fit,minmax(300px,1fr));gap:14px;margin-top:14px}
.card{background:var(--card);border:1px solid var(--bd);border-radius:14px;padding:14px}
.card h2{margin:0 0 10px;font-size:15px;color:#cbd8ea}
.kv{display:flex;justify-content:space-between;padding:5px 0;border-bottom:1px solid rgba(255,255,255,.05);font-size:13px}
.kv span:first-child{color:var(--mut)}.row{display:flex;gap:8px;flex-wrap:wrap;margin-top:10px}
button,select,input[type=text],input[type=number]{background:#0e1420;color:var(--txt);border:1px solid var(--bd);border-radius:8px;padding:7px 11px;font-size:13px}
button{cursor:pointer;background:#1a2436}button:hover{border-color:#4b648a}
button.pri{background:var(--acc);color:#06281e;border-color:var(--acc);font-weight:600}
button.del{background:rgba(239,68,68,.15);color:#fca5a5;border-color:rgba(239,68,68,.35)}
.list{max-height:240px;overflow:auto;display:flex;flex-direction:column;gap:6px;margin-top:8px}
.item{display:flex;justify-content:space-between;align-items:center;gap:8px;background:#0e1420;padding:8px 10px;border-radius:8px;font-size:12px}
.mut{color:var(--mut);font-size:12px}progress{width:100%;height:8px;margin-top:8px}
</style></head><body><div class="wrap">
<h1>ESP32-S3 N16R8 Companion <span class="badge" id="bSt">Online</span></h1>
<div class="mut" id="subLine">8 MB Octal PSRAM · 16 MB Flash · TFT 1.54" 240×240 · HTTPS Offload</div>
<div class="grid">
  <div class="card">
    <h2>Hệ thống & Màn hình TFT</h2>
    <div id="sysKv"></div>
    <div class="row">
      <button onclick="setOled(0,0)">Trang 1: Đồng hồ</button>
      <button onclick="setOled(1,0)">Trang 2: PC</button>
      <button onclick="setOled(2,0)">Trang 3: Thời tiết</button>
      <button onclick="setOled(3,0)">Trang 4: Hệ thống</button>
      <button onclick="setOled(4,0)">Trang 5: HSK/Pomo</button>
      <button class="pri" onclick="setOled(0,1)">Auto 7s</button>
      <button class="del" onclick="resetWifi()">Đổi Wi-Fi</button>
    </div>
    <div class="row" style="margin-top:8px;align-items:center">
      <span class="mut" id="pomoStat">Pomodoro: Sẵn sàng</span>
      <button class="pri" onclick="pomoAct('start')">Bật 25p</button>
      <button onclick="pomoAct('stop')">Dừng</button>
    </div>
  </div>
  <div class="card">
    <h2>Thời tiết & Tin tức VNExpress (HTTPS Core 0)</h2>
    <div class="row" style="margin-top:0">
      <select id="citySel">
        <option>Hà Nội</option><option>TP. Hồ Chí Minh</option><option>Đà Nẵng</option>
        <option>Hải Phòng</option><option>Cần Thơ</option><option>Huế</option>
        <option>Nha Trang</option><option>Đà Lạt</option><option>Vũng Tàu</option>
      </select>
      <button class="pri" onclick="saveCity()">Cập nhật</button>
    </div>
    <div id="wBox" class="mut" style="margin-top:8px"></div>
    <div class="list" id="newsList"></div>
  </div>
  <div class="card">
    <h2>Kho Nhạc Lo-fi Offline (4:1 ADPCM -> S3 Mini)</h2>
    <div class="mut">Tải lên MP3/WAV/M4A — trình duyệt tự nén 22kHz ADPCM lưu vào 13MB Flash để nghe khi tắt PC.</div>
    <div class="row">
      <input type="file" id="audFile" accept="audio/*" style="flex:1">
      <button class="pri" id="upBtn" onclick="uploadAudio()">Nén & Nạp</button>
    </div>
    <div class="mut" id="upStat" style="margin-top:6px"></div>
    <progress id="upProg" value="0" max="100" hidden></progress>
    <div class="list" id="audList"></div>
  </div>
  <div class="card" style="grid-column:1/-1">
    <h2>Kho Thẻ Từ Vựng Anki HSK 1-9 & Sao lưu SRS</h2>
    <div id="hskBox" class="mut" style="margin-bottom:8px"></div>
    <div id="lvlGrid" style="display:grid;grid-template-columns:repeat(auto-fit,minmax(120px,1fr));gap:8px;margin-bottom:10px"></div>
    <div class="row" style="margin-top:0">
      <a href="/api/hsk/srs/backup" style="text-decoration:none"><button type="button">Tải sao lưu srs.bin</button></a>
      <input type="file" id="srsFile" accept=".bin" style="max-width:210px">
      <button type="button" onclick="restoreSrs()">Khôi phục SRS</button>
    </div>
    <div class="row" style="margin-top:8px;align-items:center">
      <select id="rstLvl">
        <option value="0">Tất cả HSK 1-9</option>
        <option value="1">HSK 1</option><option value="2">HSK 2</option><option value="3">HSK 3</option>
        <option value="4">HSK 4</option><option value="5">HSK 5</option><option value="6">HSK 6</option>
        <option value="7">HSK 7-9</option>
      </select>
      <button type="button" class="del" onclick="resetSrs()">Reset tiến độ</button>
    </div>
    <div class="row" style="margin-top:8px">
      <input type="number" id="fcMast" placeholder="Số từ đã thuộc" style="width:140px">
      <input type="text" id="fcNote" placeholder="Ghi chú từ vựng mới (VD: 你好 - Xin chào)..." style="flex:1">
      <button class="pri" onclick="saveFc()">Lưu ghi chú</button>
    </div>
    <div class="list" id="fcList"></div>
  </div>
</div></div>
<script>
const $=id=>document.getElementById(id);
let isUploading=false;
async function req(u,o){const r=await fetch(u,o);return r.json()}
async function setOled(p,a){await req('/api/oled',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({page:p,auto:!!a})});loadAll()}
async function pomoAct(a){await req('/api/pomodoro',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({action:a,work:25,break:5})});loadAll()}
async function restoreSrs(){
  const f=$('srsFile').files[0];if(!f)return alert('Chọn file srs.bin trước');
  const fd=new FormData();fd.append('file',f,'srs.bin');
  const r=await fetch('/api/hsk/srs/restore',{method:'POST',body:fd});const j=await r.json();
  alert(j.ok?'Khôi phục tiến độ SRS thành công!':'File srs.bin không khớp kích thước thẻ!');loadAll();
}
async function resetSrs(){
  const sel=$('rstLvl'),lvl=Number(sel.value||0),nm=sel.options[sel.selectedIndex].text;
  if(!confirm(`Bạn chắc chắn muốn reset tiến độ học (${nm}) về 0? Hãy tải sao lưu srs.bin trước nếu cần.`))return;
  const j=await req('/api/hsk/srs/reset',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({level:lvl})});
  alert(j.ok?`Đã reset tiến độ ${nm}! (Đã thuộc còn: ${j.mastered})`:'Lỗi reset tiến độ!');loadAll();
}
async function saveCity(){await req('/api/weather/city',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({city:$('citySel').value})});setTimeout(loadAll,1500)}
function kv(k,v){return `<div class="kv"><span>${k}</span><b>${v}</b></div>`}
async function loadAll(){
  if(isUploading)return;
  const [st,w,nw,au,fc,hs,lv,pm]=await Promise.all([req('/api/status'),req('/api/weather'),req('/api/news'),req('/api/offline/tracks'),req('/api/flashcard'),req('/api/hsk/stats'),req('/api/hsk/levels'),req('/api/pomodoro')]);
  $('hskBox').textContent=hs&&hs.ready?`Anki HSK 1-9 trên N16R8: ${hs.cards} thẻ · ${hs.glyphs} chữ Hán 48x48 · Đã thuộc ${hs.mastered} từ (Cổng LilyLink TCP 8899)`:'Kho HSK 1-9 chưa được nạp lên N16R8.';
  $('lvlGrid').innerHTML=(lv&&lv.levels||[]).map(x=>{const p=x.total?Math.round(x.mastered*100/x.total):0;return `<div class="item" style="flex-direction:column;align-items:stretch;gap:4px"><div style="display:flex;justify-content:space-between"><b>${x.name}</b><span>${x.mastered}/${x.total}</span></div><div style="height:4px;background:#1e293b;border-radius:4px;overflow:hidden"><div style="height:100%;width:${p}%;background:var(--acc)"></div></div></div>`}).join('');
  if(pm&&pm.active){const m=Math.floor(pm.remaining_sec/60),s=pm.remaining_sec%60; $('pomoStat').textContent=`Pomodoro [${pm.is_break?'Nghỉ':'Tập trung'}]: ${String(m).padStart(2,'0')}:${String(s).padStart(2,'0')} (${pm.cycles} vòng)`}
  else{$('pomoStat').textContent=`Pomodoro: Tắt (${pm?pm.cycles:0} vòng)`}
  $('sysKv').innerHTML=kv('IP LAN',st.ip)+kv('PSRAM Trống',(st.psram_free/1024).toFixed(0)+' / '+(st.psram_total/1024).toFixed(0)+' KB')
    +kv('LittleFS Flash',(st.fs_used/1048576).toFixed(2)+' / '+(st.fs_total/1048576).toFixed(2)+' MB')
    +kv('Đèn nền TFT',Math.round((st.brightness||155)*100/255)+'%'+(st.idle_dim?' (Chế độ nghỉ)':' (Hoạt động)'))
    +kv('Nhiệt độ Chip',st.temp_c.toFixed(1)+' °C')+kv('PC Telemetry',st.pc_online?'Đang nối ('+st.pc_host+')':'Tắt (Offline)');
  if(w&&w.city)$('citySel').value=w.city;
  $('wBox').textContent=w&&w.ok?`${w.city}: ${w.temp_c}°C · ${w.condition} · Độ ẩm ${w.humidity}%`:'Đang đồng bộ thời tiết...';
  $('newsList').innerHTML=(nw.headlines||[]).map(h=>`<div class="item"><span>${h}</span></div>`).join('')||'<div class="mut">Chưa có tin</div>';
  $('audList').innerHTML=(au.tracks||[]).map(t=>`<div class="item"><span><b>${t.name}</b> (${(t.bytes/1024).toFixed(0)}KB · ${t.dur}s)</span><button class="del" onclick="delAud('${t.file}')">Xóa</button></div>`).join('')||'<div class="mut">Chưa có nhạc offline</div>';
  $('fcMast').value=fc.mastered||0;
  $('fcList').innerHTML=(fc.notes||[]).map((n,i)=>`<div class="item"><span>${n}</span><button class="del" onclick="delFc(${i})">Xóa</button></div>`).join('');
}
async function delAud(f){await req('/api/audio?file='+encodeURIComponent(f),{method:'DELETE'});loadAll()}
function encodeImaAdpcm(f32){
  const idxT=[-1,-1,-1,-1,2,4,6,8,-1,-1,-1,-1,2,4,6,8];
  const stpT=[7,8,9,10,11,12,13,14,16,17,19,21,23,25,28,31,34,37,41,45,50,55,60,66,73,80,88,97,107,118,130,143,157,173,190,209,230,253,279,307,337,371,408,449,494,544,598,658,724,796,876,963,1060,1166,1282,1411,1552,1707,1878,2066,2272,2499,2749,3024,3327,3660,4026,4428,4871,5358,5894,6484,7132,7845,8630,9493,10442,11487,12635,13899,15289,16818,18500,20350,22385,24623,27086,29794,32767];
  const blocks=Math.ceil(f32.length/256),out=new Uint8Array(blocks*132);let pred=0,idx=0;
  for(let b=0;b<blocks;b++){
    const o=b*132;out[o]=pred&255;out[o+1]=(pred>>8)&255;out[o+2]=idx;out[o+3]=0;
    for(let i=0;i<256;i++){
      const si=b*256+i,smp=si<f32.length?Math.max(-32768,Math.min(32767,Math.round(f32[si]*32767))):0;
      let diff=smp-pred,code=0,stp=stpT[idx];if(diff<0){code=8;diff=-diff}
      let vp=stp>>3;if(diff>=stp){code|=4;diff-=stp;vp+=stp}if(diff>=(stp>>1)){code|=2;diff-=stp>>1;vp+=stp>>1}if(diff>=(stp>>2)){code|=1;vp+=stp>>2}
      pred+=(code&8)?-vp:vp;pred=Math.max(-32768,Math.min(32767,pred));idx=Math.max(0,Math.min(88,idx+idxT[code]));
      if((i&1)===0)out[o+4+(i>>1)]=code;else out[o+4+(i>>1)]|=(code<<4);
    }
  }return out;
}
async function uploadAudio(){
  const f=$('audFile').files[0];if(!f)return;
  isUploading=true;$('upBtn').disabled=true;$('upProg').hidden=false;$('upProg').value=5;
  $('upStat').textContent='Đang giải mã & resample 22050Hz...';
  try{
    const buf=await f.arrayBuffer(),ac=new AudioContext(),dec=await ac.decodeAudioData(buf);
    const oac=new OfflineAudioContext(1,Math.ceil(dec.duration*22050),22050),src=oac.createBufferSource();
    src.buffer=dec;src.connect(oac.destination);src.start();
    const res=await oac.startRendering();
    $('upStat').textContent='Đang nén IMA-ADPCM 4:1...';$('upProg').value=25;
    await new Promise(r=>setTimeout(r,20));
    const adp=encodeImaAdpcm(res.getChannelData(0)),nm=f.name.replace(/\.[^.]+$/,'');
    const fd=new FormData();fd.append('file',new Blob([adp]),nm+'.adp');
    const url='/api/audio/upload?name='+encodeURIComponent(nm)+'&dur='+Math.round(dec.duration);
    await new Promise((resolve,reject)=>{
      const xhr=new XMLHttpRequest(),t0=performance.now();
      xhr.open('POST',url);xhr.timeout=120000;
      xhr.upload.onprogress=ev=>{
        if(ev.lengthComputable){
          const pct=Math.round((ev.loaded*100)/ev.total),el=Math.max(0.1,(performance.now()-t0)/1000);
          const kbps=(ev.loaded/1024/el).toFixed(0);
          $('upProg').value=25+Math.round(pct*0.75);
          $('upStat').textContent=`Đang nạp ${(ev.loaded/1024).toFixed(0)}/${(ev.total/1024).toFixed(0)} KB (${pct}% · ${kbps} KB/s)...`;
        }
      };
      xhr.onload=()=>xhr.status===200?resolve():reject(new Error('HTTP '+xhr.status));
      xhr.onerror=()=>reject(new Error('Mất kết nối tới N16R8'));
      xhr.ontimeout=()=>reject(new Error('Hết thời gian nạp'));
      xhr.send(fd);
    });
    $('upProg').value=100;$('upStat').textContent=`Nạp thành công (${(adp.length/1024).toFixed(0)} KB)!`;
  }catch(e){$('upStat').textContent='Lỗi: '+e.message}
  isUploading=false;$('upBtn').disabled=false;setTimeout(()=>{$('upProg').hidden=true},1500);loadAll();
}
let curFc={mastered:0,streak:0,notes:[]};
async function loadFc(){curFc=await req('/api/flashcard')}
async function saveFc(){
  await loadFc();curFc.mastered=Number($('fcMast').value||0);
  const t=$('fcNote').value.trim();if(t){curFc.notes=curFc.notes||[];curFc.notes.unshift(t);$('fcNote').value=''}
  await req('/api/flashcard',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify(curFc)});loadAll();
}
async function delFc(i){await loadFc();curFc.notes.splice(i,1);await req('/api/flashcard',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify(curFc)});loadAll()}
async function resetWifi(){
  if(!confirm("Mở cổng đổi Wi-Fi? Hãy kết nối điện thoại vào Wi-Fi 'N16R8-Companion-Setup' (192.168.4.1)."))return;
  $('bSt').textContent='Setup AP...';$('subLine').textContent='Đang mở cổng đổi Wi-Fi: N16R8-Companion-Setup (192.168.4.1)';
  try{await req('/api/wifi/reset',{method:'POST'})}catch(e){}
}
loadAll();setInterval(()=>{if(!isUploading)loadAll()},8000);
</script></body></html>)HTML";

void WebPortal::begin(CompanionStore* store, HttpsWorker* https, OledDashboard* oled, HskEngine* hsk, AirPlayReceiver* airplay, void (*onWifiReset)()) {
    _store   = store;
    _https   = https;
    _oled    = oled;
    _hsk     = hsk;
    _airplay = airplay;
    _onWifiReset = onWifiReset;
    if (!_upBuf) {
        _upBuf = (uint8_t*)ps_malloc(UP_BUF_SZ);
        if (!_upBuf) _upBuf = (uint8_t*)malloc(UP_BUF_SZ);
    }

    _srv.on("/", HTTP_GET, [this]() { handleRoot(); });
    _srv.on("/api/status", HTTP_GET, [this]() { handleStatus(); });
    _srv.on("/api/airplay/debug", HTTP_GET, [this]() { handleAirPlayDebug(); });
    _srv.on("/api/oled", HTTP_POST, [this]() { handleOledSet(); });
    _srv.on("/api/weather", HTTP_GET, [this]() { handleWeatherGet(); });
    _srv.on("/api/weather/city", HTTP_POST, [this]() { handleWeatherCity(); });
    _srv.on("/api/news", HTTP_GET, [this]() { handleNewsGet(); });
    _srv.on("/api/tts", HTTP_GET, [this]() { handleTtsStream(); });
    _srv.on("/api/offline/tracks", HTTP_GET, [this]() { handleOfflineTracks(); });
    _srv.on("/api/offline/stream", HTTP_GET, [this]() { handleOfflineStream(); });
    _srv.on("/api/audio/upload", HTTP_POST,
            [this]() { handleAudioUploadDone(); },
            [this]() { handleAudioUploadChunk(); });
    _srv.on("/api/audio", HTTP_DELETE, [this]() { handleAudioDelete(); });
    _srv.on("/api/flashcard", HTTP_GET, [this]() { handleFlashcardGet(); });
    _srv.on("/api/flashcard", HTTP_POST, [this]() { handleFlashcardPost(); });
    _srv.on("/api/wifi/reset", HTTP_POST, [this]() { handleWifiReset(); });
    _srv.on("/api/pomodoro", HTTP_GET, [this]() { handlePomodoroGet(); });
    _srv.on("/api/pomodoro", HTTP_POST, [this]() { handlePomodoroPost(); });
    _srv.on("/api/hsk/stats", HTTP_GET, [this]() { handleHskStats(); });
    _srv.on("/api/hsk/levels", HTTP_GET, [this]() { handleHskLevels(); });
    _srv.on("/api/hsk/srs/backup", HTTP_GET, [this]() { handleHskSrsBackup(); });
    _srv.on("/api/hsk/srs/restore", HTTP_POST,
            [this]() { handleHskSrsRestoreDone(); },
            [this]() { handleHskSrsRestoreChunk(); });
    _srv.on("/api/hsk/srs/reset", HTTP_POST, [this]() { handleHskSrsReset(); });
    _srv.on("/api/hsk/reload", HTTP_POST, [this]() { handleHskReload(); });
    _srv.on("/api/hsk/upload", HTTP_POST,
            [this]() { handleHskUploadDone(); },
            [this]() { handleHskUploadChunk(); });

    _srv.begin();
    Serial.printf("[HTTP] Companion Web Portal ready at http://%s/\n", WiFi.localIP().toString().c_str());
}

void WebPortal::handleClient() {
    _srv.handleClient();
}

void WebPortal::handleRoot() {
    _srv.send_P(200, "text/html; charset=utf-8", INDEX_HTML);
}

void WebPortal::handleStatus() {
    PcLiveTelemetry t = _oled->getTelemetryCopy();
    bool pcOn = _oled->isPcOnline();
    bool hskLinked = (_hsk && _hsk->isClientConnected());
    bool apActive  = (_airplay && _airplay->isActive());
    bool apConn    = (_airplay && (_airplay->isClientConnected() || apActive));
    bool apLinked  = (_airplay && _airplay->isBridgeLinked());
    JsonDocument doc;
    doc["online"]      = true;
    doc["ip"]          = (WiFi.getMode() == WIFI_AP) ? WiFi.softAPIP().toString() : WiFi.localIP().toString();
    doc["psram_total"] = ESP.getPsramSize();
    doc["psram_free"]  = ESP.getFreePsram();
    doc["heap_free"]   = ESP.getFreeHeap();
    doc["min_heap"]    = ESP.getMinFreeHeap();
    doc["uptime_s"]    = millis() / 1000UL;
    doc["fs_total"]    = (uint32_t)_store->totalBytes();
    doc["fs_used"]     = (uint32_t)_store->usedBytes();
    doc["temp_c"]      = temperatureRead();
    doc["audio_count"] = _store->audioCount();
    doc["oled_ok"]     = _oled->isOledOk();
    doc["oled_page"]   = _oled->getPage();
    doc["oled_auto"]   = _oled->isAutoCycle();
    doc["brightness"]  = _oled->getBrightness();
    doc["idle_dim"]    = _oled->isIdleDim();
    doc["pc_online"]   = pcOn;
    doc["pc_host"]     = t.host;
    doc["hsk_linked"]  = hskLinked;
    doc["airplay_connected"] = apConn;
    doc["airplay_active"]    = apActive;
    doc["airplay_linked"]    = apLinked;
    doc["airplay_name"]      = AIRPLAY_DEVICE_NAME;
    doc["airplay_title"]     = _airplay ? _airplay->getTitle() : String("");
    doc["airplay_artist"]    = _airplay ? _airplay->getArtist() : String("");
    doc["airplay_vol"]       = _airplay ? _airplay->getVolume() : 0;
    doc["airplay_rx_pkts"]   = _airplay ? _airplay->getRxPkts() : 0;
    doc["airplay_drop_pkts"] = _airplay ? _airplay->getDropPkts() : 0;
    doc["airplay_resend_req"]   = _airplay ? _airplay->getResendReqCount() : 0;
    doc["airplay_resend_rx"]    = _airplay ? _airplay->getResendRxCount() : 0;
    doc["airplay_pcm_ms"]       = _airplay ? _airplay->getPcmBufferMs() : 0;
    doc["airplay_s3_buf_pct"]   = _airplay ? _airplay->getS3BufPct() : 0;
    doc["airplay_s3_underruns"] = _airplay ? _airplay->getS3Underruns() : 0;
    doc["esp_online"]  = (pcOn && t.espOnline) || hskLinked || apLinked;
    String out;
    serializeJson(doc, out);
    _srv.send(200, "application/json; charset=utf-8", out);
}

void WebPortal::handleAirPlayDebug() {
    if (!_airplay) {
        _srv.send(200, "text/plain; charset=utf-8", "AirPlay disabled\n");
        return;
    }
    String out;
    out.reserve(1280);
    out += "name="; out += AIRPLAY_DEVICE_NAME;
    out += " client_connected="; out += (_airplay->isClientConnected() ? "1" : "0");
    out += " streaming="; out += (_airplay->isActive() ? "1" : "0");
    out += " s3_linked="; out += (_airplay->isBridgeLinked() ? "1" : "0");
    out += " rx_pkts="; out += String(_airplay->getRxPkts());
    out += " drop_pkts="; out += String(_airplay->getDropPkts());
    out += " resend_req="; out += String(_airplay->getResendReqCount());
    out += " resend_rx="; out += String(_airplay->getResendRxCount());
    out += " pcm_ms="; out += String(_airplay->getPcmBufferMs());
    out += " s3_buf_pct="; out += String(_airplay->getS3BufPct());
    out += " s3_underruns="; out += String(_airplay->getS3Underruns());
    out += "\n---\n";
    out += _airplay->getDebugLog();
    _srv.send(200, "text/plain; charset=utf-8", out);
}

void WebPortal::handleOledSet() {
    JsonDocument doc;
    if (!deserializeJson(doc, _srv.arg("plain"))) {
        int page = doc["page"] | 0;
        bool autoC = doc["auto"] | false;
        _oled->setPage(page, autoC);
    }
    _srv.send(200, "application/json", "{\"ok\":true}");
}

void WebPortal::handleWeatherGet() {
    String w = _store->getWeatherJson();
    if (w.length() < 10) {
        _srv.send(200, "application/json; charset=utf-8", "{\"ok\":false,\"city\":\"" + _store->getCity() + "\"}");
        return;
    }
    _srv.send(200, "application/json; charset=utf-8", w);
}

void WebPortal::handleWeatherCity() {
    JsonDocument doc;
    if (!deserializeJson(doc, _srv.arg("plain"))) {
        String city = String((const char*)(doc["city"] | ""));
        city.trim();
        if (city.length() > 0) {
            _store->setCity(city);
            _https->triggerRefresh();
        }
    }
    _srv.send(200, "application/json", "{\"ok\":true}");
}

void WebPortal::handleNewsGet() {
    _srv.send(200, "application/json; charset=utf-8", _https->getNewsJson());
}

void WebPortal::handleTtsStream() {
    String lang = _srv.arg("lang");
    if (lang.isEmpty()) lang = "zh-CN";
    String text = _srv.arg("text");
    streamGoogleTts(_srv, lang, text);
}

void WebPortal::handleOfflineTracks() {
    if (_srv.arg("fmt") == "radio") {
        _srv.send(200, "application/json; charset=utf-8", _store->listRadioStationsJson());
    } else {
        _srv.send(200, "application/json; charset=utf-8", _store->listAudioJson());
    }
}

void WebPortal::handleAudioUploadChunk() {
    HTTPUpload& up = _srv.upload();
    if (up.status == UPLOAD_FILE_START) {
        _upTitle = _srv.arg("name");
        if (_upTitle.isEmpty()) _upTitle = up.filename;
        _upDurSec = (uint32_t)_srv.arg("dur").toInt();
        _upSavedName = _store->nextAudioFilename(_upTitle);
        _upBytes = 0;
        _upBufUsed = 0;
        size_t tot = LittleFS.totalBytes();
        size_t used = LittleFS.usedBytes();
        _upMaxBytes = (tot > used + 65536UL) ? (tot - used - 65536UL) : 0;
        _upFile = LittleFS.open("/audio/" + _upSavedName, "w");
        _upActive = (bool)_upFile && (_upMaxBytes >= 132);
    } else if (up.status == UPLOAD_FILE_WRITE) {
        if (!_upActive || !_upFile || (_upBytes + up.currentSize > _upMaxBytes)) {
            _upActive = false;
            return;
        }
        if (_upBuf) {
            size_t off = 0;
            while (off < up.currentSize) {
                size_t take = min(UP_BUF_SZ - _upBufUsed, up.currentSize - off);
                memcpy(_upBuf + _upBufUsed, up.buf + off, take);
                _upBufUsed += take;
                off += take;
                if (_upBufUsed == UP_BUF_SZ) {
                    size_t w = _upFile.write(_upBuf, UP_BUF_SZ);
                    _upBufUsed = 0;
                    if (w != UP_BUF_SZ) {
                        _upActive = false;
                        break;
                    }
                    if (((_upBytes + off) & 0xFFFFU) < UP_BUF_SZ && _oled) {
                        _oled->tick(millis());
                    }
                    yield();
                }
            }
            if (_upActive) _upBytes += up.currentSize;
        } else {
            size_t w = _upFile.write(up.buf, up.currentSize);
            if (w == up.currentSize) _upBytes += up.currentSize;
            else _upActive = false;
        }
    } else if (up.status == UPLOAD_FILE_END) {
        if (_upActive && _upFile && _upBufUsed > 0) {
            if (_upFile.write(_upBuf, _upBufUsed) != _upBufUsed) {
                _upActive = false;
            }
            _upBufUsed = 0;
        }
        if (_upFile) _upFile.close();
        if (_upActive && _upBytes >= 132) {
            _store->registerAudio(_upSavedName, _upTitle, _upBytes, _upDurSec);
        } else if (!_upSavedName.isEmpty()) {
            LittleFS.remove("/audio/" + _upSavedName);
        }
        _upActive = false;
    } else if (up.status == UPLOAD_FILE_ABORTED) {
        if (_upFile) _upFile.close();
        if (!_upSavedName.isEmpty()) LittleFS.remove("/audio/" + _upSavedName);
        _upBufUsed = 0;
        _upActive = false;
    }
}

void WebPortal::handleAudioUploadDone() {
    _srv.send(200, "application/json", (_upBytes >= 132) ? "{\"ok\":true}" : "{\"ok\":false}");
}

void WebPortal::handleAudioDelete() {
    String file = _srv.arg("file");
    _store->deleteAudio(file);
    _srv.send(200, "application/json", "{\"ok\":true}");
}

void WebPortal::handleOfflineStream() {
    String file = _srv.arg("file");
    if (file.indexOf("..") >= 0 || file.indexOf('/') >= 0 || file.isEmpty()) {
        _srv.send(400, "text/plain", "Bad file");
        return;
    }
    File f = LittleFS.open("/audio/" + file, "r");
    if (!f) {
        _srv.send(404, "text/plain", "Not found");
        return;
    }
    uint32_t blocks = (uint32_t)(f.size() / 132);
    if (blocks == 0) {
        f.close();
        _srv.send(404, "text/plain", "Empty");
        return;
    }
    size_t totalPcmBytes = (size_t)blocks * 512UL;
    _srv.setContentLength(totalPcmBytes);
    _srv.send(200, "application/octet-stream", "");
    WiFiClient client = _srv.client();
    client.setNoDelay(true);
    client.setTimeout(2);

    uint8_t adp[132];
    int16_t pcm[256];
    uint32_t lastWriteMs = millis();
    uint32_t lastTickMs = lastWriteMs;
    uint32_t lastBgMs = lastWriteMs;
    while (f.available() >= 132 && client.connected()) {
        if (_airplay && _airplay->isActive()) break;
        uint32_t now = millis();
        if (_bgTick && (now - lastBgMs >= 20UL)) {
            lastBgMs = now;
            _bgTick(now);
        }
        if (_oled && (now - lastTickMs >= 1000UL)) {
            lastTickMs = now;
            _oled->tick(now);
        }
        if (f.read(adp, 132) != 132) break;
        CompanionStore::decodeAdpcmBlock(adp, pcm);
        size_t sent = 0;
        const uint8_t* ptr = (const uint8_t*)pcm;
        while (sent < 512 && client.connected()) {
            size_t w = client.write(ptr + sent, 512 - sent);
            if (w > 0) {
                sent += w;
                lastWriteMs = millis();
            } else {
                if (millis() - lastWriteMs > 3000UL) break;
                delay(2);
            }
        }
        if (sent < 512) break;
        yield();
    }
    f.close();
}

void WebPortal::handleFlashcardGet() {
    _srv.send(200, "application/json; charset=utf-8", _store->getFlashcardJson());
}

void WebPortal::handleFlashcardPost() {
    String body = _srv.arg("plain");
    if (body.length() > 2 && body.length() < 32768) {
        _store->saveFlashcardJson(body);
        _srv.send(200, "application/json", "{\"ok\":true}");
    } else {
        _srv.send(400, "application/json", "{\"ok\":false}");
    }
}

void WebPortal::handleWifiReset() {
    _srv.send(200, "application/json", "{\"ok\":true}");
    delay(250);
    if (_onWifiReset) _onWifiReset();
}

void WebPortal::handleHskStats() {
    if (_hsk) _srv.send(200, "application/json; charset=utf-8", _hsk->statsJson());
    else      _srv.send(200, "application/json", "{\"ready\":false}");
}

void WebPortal::handleHskLevels() {
    if (_hsk) _srv.send(200, "application/json; charset=utf-8", _hsk->levelStatsJson());
    else      _srv.send(200, "application/json", "{\"ready\":false,\"levels\":[]}");
}

void WebPortal::handleHskSrsBackup() {
    if (!_hsk || !_hsk->ensureSrsSaved()) {
        _srv.send(404, "text/plain", "SRS unavailable");
        return;
    }
    File f = LittleFS.open("/hsk/srs.bin", "r");
    if (!f) {
        _srv.send(404, "text/plain", "Open failed");
        return;
    }
    _srv.sendHeader("Content-Disposition", "attachment; filename=\"hsk_srs_backup.bin\"");
    _srv.streamFile(f, "application/octet-stream");
    f.close();
}

void WebPortal::handleHskSrsRestoreChunk() {
    HTTPUpload& up = _srv.upload();
    if (up.status == UPLOAD_FILE_START) {
        _upBytes = 0;
        _upActive = false;
        if (!LittleFS.exists("/hsk")) LittleFS.mkdir("/hsk");
        LittleFS.remove("/hsk/srs.tmp");
        size_t expected = _hsk ? ((size_t)_hsk->cardCount() * sizeof(HskSrsRec)) : 0;
        if (expected >= 4 && expected <= 262144UL) {
            _upMaxBytes = expected;
            _upFile = LittleFS.open("/hsk/srs.tmp", "w");
            _upActive = (bool)_upFile;
        }
    } else if (up.status == UPLOAD_FILE_WRITE) {
        if (!_upActive || !_upFile || (_upBytes + up.currentSize > _upMaxBytes)) {
            _upActive = false;
            return;
        }
        size_t w = _upFile.write(up.buf, up.currentSize);
        if (w == up.currentSize) _upBytes += up.currentSize;
        else _upActive = false;
    } else if (up.status == UPLOAD_FILE_END) {
        if (_upFile) _upFile.close();
        _upActive = false;
    } else if (up.status == UPLOAD_FILE_ABORTED) {
        if (_upFile) _upFile.close();
        LittleFS.remove("/hsk/srs.tmp");
        _upBytes = 0;
        _upActive = false;
    }
}

void WebPortal::handleHskSrsRestoreDone() {
    size_t expected = _hsk ? ((size_t)_hsk->cardCount() * sizeof(HskSrsRec)) : 0;
    bool ok = false;
    if (expected > 0 && _upBytes == expected && LittleFS.exists("/hsk/srs.tmp")) {
        LittleFS.remove("/hsk/srs.bin");
        if (LittleFS.rename("/hsk/srs.tmp", "/hsk/srs.bin")) {
            ok = _hsk->reloadSrsFromFlash();
            if (_store) _store->refreshFsStats();
        }
    } else {
        LittleFS.remove("/hsk/srs.tmp");
    }
    _srv.send(ok ? 200 : 400, "application/json", ok ? "{\"ok\":true}" : "{\"ok\":false}");
}

void WebPortal::handleHskSrsReset() {
    uint8_t lvl = 0;
    if (_srv.hasArg("plain")) {
        JsonDocument doc;
        if (!deserializeJson(doc, _srv.arg("plain"))) {
            int raw = doc["level"] | 0;
            if (raw >= 0 && raw <= 7) lvl = (uint8_t)raw;
        }
    }
    bool ok = _hsk ? _hsk->resetSrs(lvl, true) : false;
    if (ok && _store) _store->refreshFsStats();
    JsonDocument res;
    res["ok"]       = ok;
    res["level"]    = lvl;
    res["mastered"] = _hsk ? _hsk->masteredCount() : 0;
    String out;
    serializeJson(res, out);
    _srv.send(ok ? 200 : 400, "application/json; charset=utf-8", out);
}

void WebPortal::handlePomodoroGet() {
    if (_oled) _srv.send(200, "application/json; charset=utf-8", _oled->pomodoroJson());
    else       _srv.send(200, "application/json", "{\"active\":false}");
}

void WebPortal::handlePomodoroPost() {
    if (!_oled) {
        _srv.send(500, "application/json", "{\"ok\":false}");
        return;
    }
    JsonDocument doc;
    if (!deserializeJson(doc, _srv.arg("plain"))) {
        String act = doc["action"] | "";
        if (act == "start") {
            int w = doc["work"] | 25;
            int b = doc["break"] | 5;
            _oled->startPomodoro(w, b);
        } else if (act == "stop") {
            _oled->stopPomodoro();
        }
    }
    _srv.send(200, "application/json; charset=utf-8", _oled->pomodoroJson());
}

void WebPortal::handleHskReload() {
    bool ok = _hsk ? _hsk->reload() : false;
    _srv.send(200, "application/json", ok ? "{\"ok\":true}" : "{\"ok\":false}");
}

void WebPortal::handleHskUploadChunk() {
    HTTPUpload& up = _srv.upload();
    if (up.status == UPLOAD_FILE_START) {
        String fname = _srv.arg("file");
        if (fname != "cards.tsv" && fname != "font48.bin") {
            _upActive = false;
            return;
        }
        _upSavedName = fname;
        _upBytes = 0;
        _upBufUsed = 0;
        if (!LittleFS.exists("/hsk")) LittleFS.mkdir("/hsk");
        LittleFS.remove("/hsk/" + fname);
        size_t tot = LittleFS.totalBytes();
        size_t used = LittleFS.usedBytes();
        _upMaxBytes = (tot > used + 65536UL) ? (tot - used - 65536UL) : 0;
        _upFile = LittleFS.open("/hsk/" + fname, "w");
        _upActive = (bool)_upFile && (_upMaxBytes >= 64);
    } else if (up.status == UPLOAD_FILE_WRITE) {
        if (!_upActive || !_upFile || (_upBytes + up.currentSize > _upMaxBytes)) {
            _upActive = false;
            return;
        }
        if (_upBuf) {
            size_t off = 0;
            while (off < up.currentSize) {
                size_t take = min(UP_BUF_SZ - _upBufUsed, up.currentSize - off);
                memcpy(_upBuf + _upBufUsed, up.buf + off, take);
                _upBufUsed += take;
                off += take;
                if (_upBufUsed == UP_BUF_SZ) {
                    size_t w = _upFile.write(_upBuf, UP_BUF_SZ);
                    _upBufUsed = 0;
                    if (w != UP_BUF_SZ) { _upActive = false; break; }
                    if (((_upBytes + off) & 0xFFFFU) < UP_BUF_SZ && _oled) _oled->tick(millis());
                    yield();
                }
            }
            if (_upActive) _upBytes += up.currentSize;
        } else {
            size_t w = _upFile.write(up.buf, up.currentSize);
            if (w == up.currentSize) _upBytes += up.currentSize;
            else _upActive = false;
        }
    } else if (up.status == UPLOAD_FILE_END) {
        if (_upActive && _upFile && _upBufUsed > 0) {
            if (_upFile.write(_upBuf, _upBufUsed) != _upBufUsed) _upActive = false;
            _upBufUsed = 0;
        }
        if (_upFile) _upFile.close();
        _upActive = false;
    } else if (up.status == UPLOAD_FILE_ABORTED) {
        if (_upFile) _upFile.close();
        if (!_upSavedName.isEmpty()) LittleFS.remove("/hsk/" + _upSavedName);
        _upBufUsed = 0;
        _upActive = false;
    }
}

void WebPortal::handleHskUploadDone() {
    if (_store) _store->refreshFsStats();
    _srv.send(200, "application/json", (_upBytes > 0) ? "{\"ok\":true}" : "{\"ok\":false}");
}
