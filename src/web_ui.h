#pragma once
#include <Arduino.h>

// ============================================================================
// Giao dien Web Dashboard Google Maps + Bam gio Vong dua + Cai dat Wi-Fi
// Nhung truc tiep trong Flash (PROGMEM) - Chi can nap code 1 lan duy nhat!
// Truy cap qua Wi-Fi IP tren man hinh ESP32 hoac AP: 192.168.4.1
// ============================================================================

static const char WEB_DASHBOARD_HTML[] PROGMEM = R"rawliteral(<!DOCTYPE html>
<html lang="vi">
<head>
<meta charset="UTF-8">
<meta name="viewport" content="width=device-width,initial-scale=1,maximum-scale=1">
<title>ESP32-S3 GPS Speed & Lap Timer</title>
<link rel="stylesheet" href="https://unpkg.com/leaflet@1.9.4/dist/leaflet.css"/>
<style>
:root{--bg:#090d16;--card:#121927;--card2:#192336;--bd:#26344d;--txt:#f1f5f9;--mut:#8b9bb4;--cyan:#00e5ff;--grn:#00e676;--amb:#ffab00;--red:#ff5252}
*{box-sizing:border-box;margin:0;padding:0;font-family:system-ui,-apple-system,Segoe UI,Roboto,sans-serif}
body{background:var(--bg);color:var(--txt);padding:12px;max-width:1180px;margin:0 auto}
header{display:flex;flex-wrap:wrap;gap:10px;align-items:center;justify-content:space-between;background:var(--card);border:1px solid var(--bd);border-radius:14px;padding:12px 16px;margin-bottom:12px}
.brand{display:flex;align-items:center;gap:10px;font-weight:800;font-size:1.1rem;letter-spacing:.3px}
.badge{padding:5px 10px;border-radius:999px;font-size:.78rem;font-weight:700;border:1px solid var(--bd);background:var(--card2)}
.badge.ok{color:var(--grn);border-color:rgba(0,230,118,.35)}
.badge.wait{color:var(--amb);border-color:rgba(255,171,0,.35)}
.grid{display:grid;grid-template-columns:360px 1fr;gap:12px}
@media(max-width:860px){.grid{grid-template-columns:1fr}}
.card{background:var(--card);border:1px solid var(--bd);border-radius:14px;padding:14px}
.spd-box{text-align:center;padding:10px 0 14px;border-bottom:1px solid var(--bd);margin-bottom:12px}
.spd-val{font-size:4.4rem;font-weight:900;line-height:1;color:var(--cyan);font-variant-numeric:tabular-nums}
.spd-unit{font-size:.9rem;color:var(--mut);font-weight:700;margin-top:4px;letter-spacing:1.5px}
.kpis{display:grid;grid-template-columns:repeat(3,1fr);gap:8px;margin-bottom:12px}
.kpi{background:var(--card2);border-radius:10px;padding:8px 10px;text-align:center}
.kpi .lbl{font-size:.7rem;color:var(--mut);text-transform:uppercase}
.kpi .val{font-size:1.05rem;font-weight:800;margin-top:2px;font-variant-numeric:tabular-nums}
.lap-clock{background:#060a12;border:1px solid var(--bd);border-radius:12px;padding:12px;text-align:center;margin-bottom:10px}
.lap-clock .t{font-size:2.35rem;font-weight:900;color:#fff;font-variant-numeric:tabular-nums;letter-spacing:1px}
.lap-clock .sub{font-size:.8rem;color:var(--mut);margin-top:4px}
.btns{display:grid;grid-template-columns:repeat(2,1fr);gap:8px;margin-bottom:10px}
button,.btn-link{cursor:pointer;border:none;border-radius:10px;padding:11px 12px;font-weight:700;font-size:.88rem;color:#061018;transition:.15s;text-align:center;text-decoration:none;display:inline-block}
button:active{transform:scale(.97)}
.b-grn{background:var(--grn)}.b-cyan{background:var(--cyan)}.b-amb{background:var(--amb)}.b-red{background:var(--red);color:#fff}
.b-dark{background:var(--card2);color:var(--txt);border:1px solid var(--bd)}
#map{width:100%;height:430px;border-radius:12px;border:1px solid var(--bd);background:#0f172a}
.map-bar{display:flex;flex-wrap:wrap;gap:8px;justify-content:space-between;align-items:center;margin-bottom:10px}
table{width:100%;border-collapse:collapse;font-size:.85rem;margin-top:8px}
th,td{padding:8px 6px;border-bottom:1px solid var(--bd);text-align:left;font-variant-numeric:tabular-nums}
th{color:var(--mut);font-size:.75rem;text-transform:uppercase}
tr.best td{color:var(--grn);font-weight:800}
.wifi-box{margin-top:12px;display:flex;flex-wrap:wrap;gap:8px;align-items:center}
.wifi-box input{flex:1;min-width:140px;background:#090d16;border:1px solid var(--bd);color:#fff;padding:9px 12px;border-radius:9px}
</style>
</head>
<body>
<header>
  <div class="brand">🏁 ESP32-S3 GPS RACER & GOOGLE MAPS</div>
  <div style="display:flex;gap:8px;flex-wrap:wrap;align-items:center">
    <span id="gpsBadge" class="badge wait">Đang dò vệ tinh...</span>
    <span id="satBadge" class="badge">SAT: 0</span>
    <a id="gmapBtn" class="btn-link b-dark" style="padding:6px 12px;font-size:.8rem" target="_blank" href="https://maps.google.com">📍 Mở Google Maps App</a>
  </div>
</header>

<div class="grid">
  <div>
    <div class="card">
      <div class="spd-box">
        <div id="spd" class="spd-val">0.0</div>
        <div class="spd-unit">KM / H</div>
      </div>
      <div class="kpis">
        <div class="kpi"><div class="lbl">Tốc độ Max</div><div id="maxSpd" class="val">0.0</div></div>
        <div class="kpi"><div class="lbl">Quãng đường</div><div id="dist" class="val">0 m</div></div>
        <div class="kpi"><div class="lbl">Độ chính xác</div><div id="hdop" class="val">--</div></div>
      </div>

      <div class="lap-clock">
        <div style="font-size:.72rem;color:var(--cyan);font-weight:700;margin-bottom:2px" id="modeTxt">CHẾ ĐỘ: BẤM TAY</div>
        <div id="curLap" class="t">00:00.00</div>
        <div id="curLapSub" class="sub">Vòng hiện tại: 0 m</div>
      </div>

      <div class="btns">
        <button class="b-grn" onclick="cmd('start')">▶ BẮT ĐẦU</button>
        <button class="b-cyan" onclick="cmd('lap')">🏁 CHỐT 1 VÒNG</button>
        <button class="b-amb" onclick="cmd('pause')">⏸ TẠM DỪNG</button>
        <button class="b-dark" onclick="cmd('mode')">🔄 ĐỔI BẤM TAY / TỰ ĐỘNG</button>
        <button class="b-dark" onclick="cmd('gate')">📍 ĐẶT VẠCH ĐÍCH GPS</button>
        <button class="b-red" onclick="cmd('reset')">🗑 XOÁ VÒNG</button>
      </div>

      <div style="display:flex;justify-content:space-between;align-items:center;margin-top:8px">
        <strong style="font-size:.88rem">Lịch sử thời gian từng vòng</strong>
        <button class="b-dark" style="padding:5px 10px;font-size:.76rem" onclick="exportCsv()">⬇ Tải CSV</button>
      </div>
      <div style="max-height:210px;overflow-y:auto">
        <table>
          <thead><tr><th>Vòng</th><th>Thời gian</th><th>Quãng đường</th><th>Max</th></tr></thead>
          <tbody id="lapBody"><tr><td colspan="4" style="color:var(--mut);text-align:center">Chưa có vòng chạy nào</td></tr></tbody>
        </table>
      </div>
    </div>
  </div>

  <div>
    <div class="card">
      <div class="map-bar">
        <div>
          <strong style="font-size:.95rem">Bản đồ trực tiếp (Google Maps Đường phố / Vệ tinh)</strong>
          <div id="coordTxt" style="font-size:.78rem;color:var(--mut)">Toạ độ: --, --</div>
        </div>
        <div style="display:flex;gap:6px">
          <button class="b-dark" style="padding:6px 10px;font-size:.78rem" onclick="centerNow()">🎯 Bám theo xe</button>
          <button class="b-dark" style="padding:6px 10px;font-size:.78rem" onclick="cmd('cleartrail')">🧹 Xoá vết đường</button>
        </div>
      </div>
      <div id="map"></div>

      <div class="wifi-box">
        <strong style="font-size:.84rem;width:100%;color:var(--mut)">📶 Đổi Wi-Fi / Hotspot 4G điện thoại (Lưu vào bộ nhớ ESP32):</strong>
        <input id="ssid" placeholder="Tên Wi-Fi (SSID)">
        <input id="pass" type="password" placeholder="Mật khẩu Wi-Fi">
        <button class="b-cyan" onclick="saveWifi()">Lưu & Kết nối</button>
      </div>
    </div>
  </div>
</div>

<script src="https://unpkg.com/leaflet@1.9.4/dist/leaflet.js"></script>
<script>
let follow = true, lastState = null, map = null, marker = null, gateMarker = null, gateCircle = null, poly = null;

function initMap(){
  if(typeof L === 'undefined') return;
  const gRoad = L.tileLayer('https://mt1.google.com/vt/lyrs=m&x={x}&y={y}&z={z}&hl=vi',{maxZoom:21,attribution:'Google Maps'});
  const gHybrid = L.tileLayer('https://mt1.google.com/vt/lyrs=y&x={x}&y={y}&z={z}&hl=vi',{maxZoom:21,attribution:'Google Satellite'});
  const osm = L.tileLayer('https://{s}.tile.openstreetmap.org/{z}/{x}/{y}.png',{maxZoom:19,attribution:'OSM'});
  map = L.map('map',{center:[10.776889,106.700806],zoom:17,layers:[gRoad]});
  L.control.layers({'Google Đường phố':gRoad,'Google Vệ tinh':gHybrid,'OpenStreetMap':osm}).addTo(map);
  map.on('dragstart', ()=>{ follow = false; });
  marker = L.circleMarker([10.776889,106.700806],{radius:8,color:'#fff',weight:3,fillColor:'#00e5ff',fillOpacity:1}).addTo(map);
  poly = L.polyline([],{color:'#00e5ff',weight:4}).addTo(map);
}
window.addEventListener('load', initMap);

function fmtMs(ms){
  const cs = Math.floor((ms+5)/10)%100;
  const s = Math.floor((ms+5)/1000)%60;
  const m = Math.floor((ms+5)/60000);
  return String(m).padStart(2,'0')+':'+String(s).padStart(2,'0')+'.'+String(cs).padStart(2,'0');
}
function centerNow(){ follow = true; if(map && lastState) map.setView([lastState.lat,lastState.lon], Math.max(map.getZoom(),17)); }
async function cmd(c){ await fetch('/api/cmd?c='+c,{method:'POST'}); poll(); }
async function saveWifi(){
  const s = document.getElementById('ssid').value.trim();
  const p = document.getElementById('pass').value;
  if(!s){ alert('Nhập tên Wi-Fi!'); return; }
  await fetch('/api/wifi?ssid='+encodeURIComponent(s)+'&pass='+encodeURIComponent(p),{method:'POST'});
  alert('Đã lưu Wi-Fi "' + s + '"! ESP32 đang kết nối lại, hãy xem địa chỉ IP mới trên màn hình 3.5 inch.');
}
function exportCsv(){
  if(!lastState || !lastState.laps || !lastState.laps.length){ alert('Chưa có dữ liệu vòng chạy!'); return; }
  let csv = 'Lap,Time_Formatted,Time_ms,Distance_m,Max_kmh,Avg_kmh\n';
  lastState.laps.forEach((l,i)=>{ csv += `${i+1},${fmtMs(l.ms)},${l.ms},${l.dist.toFixed(1)},${l.max.toFixed(1)},${l.avg.toFixed(1)}\n`; });
  const a = document.createElement('a');
  a.href = URL.createObjectURL(new Blob([csv],{type:'text/csv'}));
  a.download = 'esp32_gps_laps.csv'; a.click();
}

async function poll(){
  try{
    const r = await fetch('/api/state');
    const d = await r.json();
    lastState = d;
    document.getElementById('spd').textContent = d.spd.toFixed(1);
    document.getElementById('maxSpd').textContent = d.maxSpd.toFixed(1)+' km/h';
    document.getElementById('dist').textContent = d.dist >= 1000 ? (d.dist/1000).toFixed(2)+' km' : Math.round(d.dist)+' m';
    document.getElementById('hdop').textContent = d.hdop < 50 ? d.hdop.toFixed(1) : '--';
    document.getElementById('satBadge').textContent = 'SAT: ' + d.sat;
    const gb = document.getElementById('gpsBadge');
    gb.textContent = d.fix ? 'ĐÃ BẮT GPS 5Hz' : (d.rx > 0 ? 'Đang dò vệ tinh ngoài trời...' : 'Chưa nhận dây TX GPS!');
    gb.className = 'badge ' + (d.fix ? 'ok' : 'wait');
    document.getElementById('curLap').textContent = fmtMs(d.curMs);
    document.getElementById('curLapSub').textContent = `Vòng hiện tại: ${Math.round(d.curDist)} m | ${d.run ? 'ĐANG CHẠY' : 'ĐANG DỪNG'}`;
    document.getElementById('modeTxt').textContent = d.autoGate ? 'CHẾ ĐỘ: TỰ ĐỘNG QUA VẠCH ĐÍCH GPS' : 'CHẾ ĐỘ: BẤM TAY';
    document.getElementById('coordTxt').textContent = `Toạ độ: ${d.lat.toFixed(6)}, ${d.lon.toFixed(6)} | Giờ GPS: ${d.time}`;
    document.getElementById('gmapBtn').href = `https://www.google.com/maps?q=${d.lat.toFixed(6)},${d.lon.toFixed(6)}`;

    const tb = document.getElementById('lapBody');
    if(d.laps && d.laps.length){
      tb.innerHTML = d.laps.map((l,i)=>`<tr class="${i===d.best?'best':''}"><td>Vòng ${i+1}${i===d.best?' ★':''}</td><td>${fmtMs(l.ms)}</td><td>${Math.round(l.dist)} m</td><td>${l.max.toFixed(1)}</td></tr>`).reverse().join('');
    } else {
      tb.innerHTML = '<tr><td colspan="4" style="color:var(--mut);text-align:center">Chưa có vòng chạy nào</td></tr>';
    }

    if(map && marker){
      marker.setLatLng([d.lat, d.lon]);
      if(follow && d.fix) map.panTo([d.lat, d.lon]);
      if(d.gateSet){
        if(!gateMarker){
          gateMarker = L.marker([d.gLat, d.gLon]).bindPopup('🏁 Vạch Đích GPS').addTo(map);
          gateCircle = L.circle([d.gLat, d.gLon],{radius:18,color:'#00e676',fillOpacity:.15}).addTo(map);
        } else {
          gateMarker.setLatLng([d.gLat, d.gLon]);
          gateCircle.setLatLng([d.gLat, d.gLon]);
        }
      }
    }
  }catch(e){}
}
async function pollTrail(){
  if(!map || !poly) return;
  try{
    const r = await fetch('/api/trail');
    const pts = await r.json();
    if(Array.isArray(pts)) poly.setLatLngs(pts);
  }catch(e){}
}
setInterval(poll, 300);
setInterval(pollTrail, 2000);
poll(); pollTrail();
</script>
</body>
</html>)rawliteral";
