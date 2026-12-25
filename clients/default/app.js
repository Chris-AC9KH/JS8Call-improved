const statusEl = document.getElementById("ws-status");
const stationEl = document.getElementById("station");
const vfoInput = document.getElementById("vfo-input");
const rigModeEl = document.getElementById("rig-mode");
const pttBadge = document.getElementById("ptt-badge");
const offsetEl = document.getElementById("audio-offset");
const rfActualEl = document.getElementById("rf-actual");
const decodesEl = document.getElementById("decodes");
const heardEl = document.getElementById("heard-list");
const heardCountEl = document.getElementById("heard-count");
const txToInput = document.getElementById("tx-to");
const txSubmodeSel = document.getElementById("tx-submode");

const rulerCanvas = document.getElementById("ruler");
const specCanvas = document.getElementById("spectrum");
const wfCanvas = document.getElementById("waterfall");
const rCtx = rulerCanvas.getContext("2d");
const sCtx = specCanvas.getContext("2d");
const wCtx = wfCanvas.getContext("2d");

let ws = null;
let myCall = "N0CALL";
let myGrid = "";
let vfoHz = 7078000;
let audioFreqHz = 1500;
let lastBinHz = 5.86;
let minPassbandHz = 200;
let maxPassbandHz = 3000;
let floorDb = -60;
let smoothBins = [];
let tuning = false;
let allRigModels = [];
const heardStations = new Map();

function formatHz(hz) {
  if (!hz) return "—";
  const s = String(Math.round(hz)).padStart(7, "0");
  return `${s.slice(0, -6)}.${s.slice(-6, -3)}.${s.slice(-3)}`;
}

function updateOffsetDisplay() {
  offsetEl.textContent = `Offset: ${audioFreqHz} Hz`;
  rfActualEl.textContent = vfoHz > 0 ? `RF: ${formatHz(vfoHz + audioFreqHz)} Hz` : "RF: —";
  drawRuler();
}

function drawRuler() {
  const w = rulerCanvas.width, h = rulerCanvas.height;
  rCtx.fillStyle = "#0b1017";
  rCtx.fillRect(0, 0, w, h);
  rCtx.strokeStyle = "#30363d";
  rCtx.fillStyle = "#8b949e";
  rCtx.font = "11px ui-monospace, monospace";
  rCtx.textAlign = "center";

  const spanHz = maxPassbandHz - minPassbandHz;
  for (let hz = minPassbandHz; hz <= maxPassbandHz; hz += 100) {
    const x = Math.round(((hz - minPassbandHz) / spanHz) * w);
    const major = hz % 500 === 0;
    rCtx.beginPath();
    rCtx.moveTo(x, h);
    rCtx.lineTo(x, major ? h - 10 : h - 5);
    rCtx.stroke();
    if (major) rCtx.fillText(`${hz}`, x, 10);
  }

  const x0 = Math.round(((audioFreqHz - minPassbandHz) / spanHz) * w);
  const bw = Math.max(4, Math.round((50 / spanHz) * w));
  rCtx.fillStyle = "rgba(255, 85, 85, 0.35)";
  rCtx.fillRect(x0, 0, bw, h);
  rCtx.strokeStyle = "#ff5555";
  rCtx.lineWidth = 2;
  rCtx.strokeRect(x0, 1, bw, h - 2);
  rCtx.lineWidth = 1;
}

function colorMap(db, minDb, maxDb) {
  const t = Math.max(0, Math.min(1, (db - minDb) / Math.max(10, maxDb - minDb)));
  let r = 0, g = 0, b = 0;
  if (t < 0.25) {
    b = Math.round(40 + (t / 0.25) * 200);
  } else if (t < 0.5) {
    const u = (t - 0.25) / 0.25;
    g = Math.round(u * 230); b = Math.round(240 - u * 80);
  } else if (t < 0.78) {
    const u = (t - 0.5) / 0.28;
    r = Math.round(u * 255); g = 230 + Math.round(u * 25); b = Math.round(160 * (1 - u));
  } else {
    const u = (t - 0.78) / 0.22;
    r = 255; g = Math.round(255 * (1 - u * 0.85)); b = Math.round(u * 80);
  }
  return `rgb(${r},${g},${b})`;
}

function drawSpectrumAndWaterfall(bins, binHz) {
  if (!bins || !bins.length) return;
  lastBinHz = binHz || lastBinHz;
  const startBin = Math.max(0, Math.floor(minPassbandHz / lastBinHz));
  const endBin = Math.min(bins.length, Math.ceil(maxPassbandHz / lastBinHz));
  const count = Math.max(64, endBin - startBin);
  if (wfCanvas.width !== count) {
    wfCanvas.width = count; specCanvas.width = count; rulerCanvas.width = count;
    drawRuler();
  }

  const gain = Number(document.getElementById("wf-gain").value || 0);
  const range = Number(document.getElementById("wf-range").value || 40);
  const raw = bins.slice(startBin, endBin).map(v => v + gain);
  // Light 3-tap spatial filter + temporal smoothing to suppress noise speckle
  const filtered = raw.map((v, i) => 0.25 * (raw[i - 1] ?? v) + 0.5 * v + 0.25 * (raw[i + 1] ?? v));
  if (smoothBins.length !== count) smoothBins = [...filtered];
  else for (let i = 0; i < count; i++) smoothBins[i] = smoothBins[i] * 0.72 + filtered[i] * 0.28;
  const slice = smoothBins;
  const sorted = [...slice].sort((a, b) => a - b);
  floorDb = floorDb * 0.85 + sorted[Math.floor(sorted.length * 0.2)] * 0.15;
  const minDb = floorDb - 2, maxDb = minDb + range;

  const sh = specCanvas.height;
  sCtx.fillStyle = "#080c12";
  sCtx.fillRect(0, 0, count, sh);
  sCtx.strokeStyle = "#38bdf8";
  sCtx.beginPath();
  for (let x = 0; x < count; x++) {
    const norm = Math.max(0, Math.min(1, (slice[x] - minDb) / range));
    const y = sh - 2 - norm * (sh - 5);
    x === 0 ? sCtx.moveTo(x, y) : sCtx.lineTo(x, y);
  }
  sCtx.stroke();

  const cx = Math.round(((audioFreqHz - minPassbandHz) / (maxPassbandHz - minPassbandHz)) * count);
  sCtx.strokeStyle = "rgba(255, 85, 85, 0.7)";
  sCtx.beginPath(); sCtx.moveTo(cx, 0); sCtx.lineTo(cx, sh); sCtx.stroke();

  wCtx.drawImage(wfCanvas, 0, 0, count, wfCanvas.height - 1, 0, 1, count, wfCanvas.height - 1);
  for (let x = 0; x < count; x++) {
    wCtx.fillStyle = colorMap(slice[x], minDb, maxDb);
    wCtx.fillRect(x, 0, 1, 1);
  }
}

const NON_CALLS = new Set(["CQ", "HB", "DE", "SNR", "ACK", "NAK", "73", "RR", "RRR", "TU", "HW", "QSL", "QRZ", "QTH", "INFO", "GRID", "STATUS", "MSG", "YES", "NO"]);
function isLikelyCallsign(tok) {
  if (!tok || tok.length < 3 || tok.length > 12 || !/^[A-Z0-9/]+$/.test(tok)) return false;
  if (tok.startsWith("@") || NON_CALLS.has(tok)) return false;
  if (/^[A-R]{2}[0-9]{2}([A-X]{2})?$/.test(tok)) return false; // Maidenhead grid
  return /[A-Z]/.test(tok) && /[0-9]/.test(tok);
}
function extractSender(msg) {
  const tokens = (msg || "").toUpperCase().replace(/[:?.,!]/g, " ").trim().split(/\s+/);
  for (const tok of tokens) {
    if (isLikelyCallsign(tok)) return tok;
  }
  return "";
}

function updateHeardList() {
  const now = Date.now();
  const entries = [...heardStations.values()].sort((a, b) => b.seenAt - a.seenAt);
  heardCountEl.textContent = String(entries.length);
  heardEl.innerHTML = entries.map(st => {
    const ageSec = Math.max(0, Math.floor((now - st.seenAt) / 1000));
    const ageStr = ageSec < 60 ? `${ageSec}s` : `${Math.floor(ageSec / 60)}m`;
    return `<tr data-call="${st.call}" data-hz="${st.freq}">
      <td><strong>${st.call}</strong></td><td>${st.snr > 0 ? "+" + st.snr : st.snr}</td>
      <td>${Math.round(st.freq)}</td><td>${ageStr}</td></tr>`;
  }).join("");
}

function appendDecode(ev) {
  const text = (ev.data || "").trim(), upper = text.toUpperCase();
  const sender = extractSender(upper);
  if (sender && sender !== myCall && !sender.startsWith("@")) {
    heardStations.set(sender, { call: sender, snr: ev.snr, freq: ev.frequency, seenAt: Date.now() });
    updateHeardList();
  }
  const tr = document.createElement("tr");
  const tokens = upper.split(/\s+/);
  const isHb = upper.includes("HB") || (tokens.length === 2 && isLikelyCallsign(tokens) && /^[A-R]{2}[0-9]{2}/.test(tokens[1]));
  if (myCall !== "N0CALL" && upper.includes(myCall)) tr.className = "msg-me";
  else if (upper.includes("CQ")) tr.className = "msg-cq";
  else if (isHb) tr.className = "msg-hb";

  const utc = String(ev.utc || 0).padStart(6, "0");
  const modeMap = { 0: "N", 1: "F", 2: "40", 4: "S", 8: "60" };
  tr.innerHTML = `<td>${utc}</td><td>${ev.snr > 0 ? "+" + ev.snr : ev.snr} dB</td>
    <td>${ev.xdt}s</td><td>${Math.round(ev.frequency)} Hz</td>
    <td>${modeMap[ev.mode] ?? ev.mode}</td><td><strong>${sender || "—"}</strong></td>
    <td>${text.replace(/</g, "&lt;")}</td>`;
  tr.addEventListener("click", () => {
    audioFreqHz = Math.round(ev.frequency);
    updateOffsetDisplay();
    if (sender && sender !== myCall) txToInput.value = sender;
  });
  decodesEl.appendChild(tr);
  decodesEl.parentElement.parentElement.scrollTop = decodesEl.parentElement.parentElement.scrollHeight;
}

heardEl.addEventListener("click", (e) => {
  const row = e.target.closest("tr");
  if (!row) return;
  txToInput.value = row.dataset.call || "";
  if (row.dataset.hz) { audioFreqHz = Math.round(Number(row.dataset.hz)); updateOffsetDisplay(); }
});

[rulerCanvas, specCanvas, wfCanvas].forEach(c => {
  c.addEventListener("click", (e) => {
    const rect = c.getBoundingClientRect();
    const frac = Math.max(0, Math.min(1, (e.clientX - rect.left) / rect.width));
    audioFreqHz = Math.round(minPassbandHz + frac * (maxPassbandHz - minPassbandHz));
    updateOffsetDisplay();
  });
});

function applyRigState(rig) {
  if (!rig) return;
  if (rig.rx_frequency > 0) {
    vfoHz = rig.rx_frequency;
    if (document.activeElement !== vfoInput) vfoInput.value = formatHz(vfoHz);
    document.querySelectorAll(".band-btn").forEach(btn => {
      btn.classList.toggle("active", Math.abs(Number(btn.dataset.hz) - vfoHz) < 5000);
    });
  }
  if (rig.mode) rigModeEl.textContent = rig.mode;
  pttBadge.textContent = rig.ptt ? "TX" : "RX";
  pttBadge.className = rig.ptt ? "badge tx" : "badge off";
  updateOffsetDisplay();
}

document.getElementById("band-bar").addEventListener("click", (e) => {
  const btn = e.target.closest(".band-btn");
  if (!btn || !ws || ws.readyState !== WebSocket.OPEN) return;
  ws.send(JSON.stringify({ cmd: "set_freq", frequency_hz: Number(btn.dataset.hz) }));
});

vfoInput.addEventListener("keydown", (e) => {
  if (e.key !== "Enter" || !ws || ws.readyState !== WebSocket.OPEN) return;
  e.preventDefault();
  const raw = vfoInput.value.replace(/[^0-9.]/g, "");
  let hz = 0;
  if (raw.includes(".")) {
    const parts = raw.split(".");
    hz = parts.length === 3 ? Number(parts.join("")) : Math.round(parseFloat(raw) * 1e6);
  } else {
    const n = Number(raw);
    hz = n < 100000 ? n * 1000 : n;
  }
  if (hz > 100000) { ws.send(JSON.stringify({ cmd: "set_freq", frequency_hz: hz })); vfoInput.blur(); }
});

function sendTx(text, selectedCall = "") {
  if (!ws || ws.readyState !== WebSocket.OPEN || !text) return;
  ws.send(JSON.stringify({
    cmd: "tx", selected_call: selectedCall, text,
    submode: Number(txSubmodeSel.value || 0), audio_freq_hz: audioFreqHz,
  }));
}

function syncMacroRules() {
  const mode = Number(txSubmodeSel.value || 0);
  const isAsync = (mode === 8);
  const hbBtn = document.querySelector(".macro-btn[data-macro=\"HB\"]");
  if (hbBtn) {
    hbBtn.disabled = isAsync;
    hbBtn.style.opacity = isAsync ? "0.45" : "1";
    hbBtn.title = isAsync ? "Heartbeats are not allowed in JS8-80 / 160" : "Send @ALLCALL Heartbeat";
  }
  if (ws && ws.readyState === WebSocket.OPEN) {
    ws.send(JSON.stringify({ cmd: "set_submodes", submodes: isAsync ? 8 : 7 }));
  }
}
txSubmodeSel.addEventListener("change", syncMacroRules);
syncMacroRules();

document.querySelector(".macro-bar").addEventListener("click", (e) => {
  const btn = e.target.closest(".macro-btn");
  if (!btn || btn.disabled) return;
  const to = txToInput.value.trim().toUpperCase();
  const m = btn.dataset.macro;
  if (m === "HB") sendTx(`@ALLCALL HB ${myGrid}`.trim());
  else if (m === "CQ") sendTx(`CQ CQ CQ ${myGrid}`.trim());
  else if (m === "SNR") sendTx(to ? `${to} SNR?` : "SNR?", to);
  else if (m === "73") sendTx(to ? `${to} 73` : "73", to);
});

document.getElementById("tx-form").addEventListener("submit", (e) => {
  e.preventDefault();
  const text = (new FormData(e.target).get("text") || "").toString().trim();
  const to = txToInput.value.trim().toUpperCase();
  if (!text) return;
  sendTx(to && !text.toUpperCase().startsWith(to) ? `${to} ${text}` : text, to);
  e.target.elements.text.value = "";
});

document.getElementById("stop-tx").addEventListener("click", () => {
  if (ws && ws.readyState === WebSocket.OPEN) ws.send(JSON.stringify({ cmd: "stop_tx" }));
  tuning = false;
  document.getElementById("tune-btn").classList.remove("active");
});

document.getElementById("tune-btn").addEventListener("click", (e) => {
  if (!ws || ws.readyState !== WebSocket.OPEN) return;
  tuning = !tuning;
  e.target.classList.toggle("active", tuning);
  ws.send(JSON.stringify({ cmd: "tune", on: tuning, audio_freq_hz: audioFreqHz }));
});

const SUBMODE_PERIOD_MS = { 0: 15000, 1: 10000, 2: 6000, 4: 30000, 8: 4000 };
setInterval(() => {
  const d = new Date();
  document.getElementById("utc-clock").textContent = d.toISOString().slice(11, 19) + " UTC";
  const mode = Number(txSubmodeSel.value || 0);
  const slotBar = document.getElementById("slot-bar");
  if (mode === 8) {
    slotBar.style.transition = "none";
    slotBar.style.width = "0%";
  } else {
    const periodMs = SUBMODE_PERIOD_MS[mode] || 15000;
    const epochMs = (d.getUTCSeconds() * 1000) + d.getUTCMilliseconds();
    const slotMs = epochMs % periodMs;
    slotBar.style.transition = "width 0.2s linear";
    slotBar.style.width = `${(slotMs / periodMs) * 100}%`;
  }
  if (d.getUTCSeconds() % 5 === 0) updateHeardList();
}, 100);

const dialog = document.getElementById("settings-dialog");
const rigSelect = document.getElementById("cfg-rig-model");
const rigFilter = document.getElementById("cfg-rig-filter");
const cfgStatus = document.getElementById("cfg-status");

function renderRigOptions(filterText, selectedId) {
  const q = (filterText || "").toLowerCase().trim();
  const filtered = q ? allRigModels.filter(r => `${r.id} ${r.mfg} ${r.model}`.toLowerCase().includes(q)) : allRigModels;
  rigSelect.innerHTML = filtered
    .map(r => `<option value="${r.id}" ${r.id === selectedId ? "selected" : ""}>[${r.id}] ${r.mfg} ${r.model}</option>`)
    .join("");
}

rigFilter.addEventListener("input", () => renderRigOptions(rigFilter.value, Number(rigSelect.value)));

document.getElementById("open-settings").addEventListener("click", async () => {
  cfgStatus.textContent = "Loading devices...";
  dialog.showModal();
  const [devRes, cfgRes] = await Promise.all([fetch("/api/devices"), fetch("/api/config")]);
  const devs = await devRes.json(), cfg = await cfgRes.json();
  allRigModels = devs.rig_models || [];
  renderRigOptions("", Number(cfg.rig_model));
  document.getElementById("serial-ports-list").innerHTML = (devs.serial_ports || []).map(p => `<option value="${p}">`).join("");
  const fillAudio = (elId, list, current) => {
    document.getElementById(elId).innerHTML = `<option value="">(System Default)</option>` +
      (list || []).map(d => `<option value="${d.name}" ${d.name === current ? "selected" : ""}>${d.name}</option>`).join("");
  };
  fillAudio("cfg-audio-in", devs.audio_in, cfg.audio_in);
  fillAudio("cfg-audio-out", devs.audio_out, cfg.audio_out);
  document.getElementById("cfg-callsign").value = cfg.callsign || "";
  document.getElementById("cfg-grid").value = cfg.grid || "";
  document.getElementById("cfg-enable-rig").checked = !!cfg.enable_rig;
  document.getElementById("cfg-rig-port").value = cfg.rig_port || "";
  document.getElementById("cfg-rig-baud").value = String(cfg.rig_baud || 38400);
  document.getElementById("cfg-enable-audio").checked = !!cfg.enable_audio;
  cfgStatus.textContent = "";
});

document.getElementById("close-settings").addEventListener("click", () => dialog.close());

document.getElementById("cfg-form").addEventListener("submit", async (e) => {
  e.preventDefault();
  cfgStatus.textContent = "Applying & restarting engine...";
  const payload = {
    callsign: document.getElementById("cfg-callsign").value.trim().toUpperCase() || "N0CALL",
    grid: document.getElementById("cfg-grid").value.trim().toUpperCase(),
    enable_rig: document.getElementById("cfg-enable-rig").checked,
    rig_model: Number(rigSelect.value || 2),
    rig_port: document.getElementById("cfg-rig-port").value.trim(),
    rig_baud: Number(document.getElementById("cfg-rig-baud").value || 38400),
    enable_audio: document.getElementById("cfg-enable-audio").checked,
    audio_in: document.getElementById("cfg-audio-in").value,
    audio_out: document.getElementById("cfg-audio-out").value,
  };
  const res = await fetch("/api/config", {
    method: "POST", headers: { "Content-Type": "application/json" }, body: JSON.stringify(payload),
  });
  const out = await res.json();
  cfgStatus.textContent = out.ok ? "Saved & active!" : `Error: ${out.message}`;
  if (out.ok) {
    myCall = payload.callsign; myGrid = payload.grid;
    stationEl.textContent = `${myCall}${myGrid ? " (" + myGrid + ")" : ""}`;
  }
});

function connect() {
  const proto = location.protocol === "https:" ? "wss:" : "ws:";
  ws = new WebSocket(`${proto}//${location.host}/ws`);
  ws.onopen = () => { statusEl.textContent = "ONLINE"; statusEl.className = "badge ok"; };
  ws.onclose = () => { statusEl.textContent = "OFFLINE"; statusEl.className = "badge"; setTimeout(connect, 2000); };
  ws.onmessage = (msg) => {
    const ev = JSON.parse(msg.data);
    if (ev.type === "hello") {
      myCall = ev.callsign || "N0CALL"; myGrid = ev.grid || "";
      stationEl.textContent = `${myCall}${myGrid ? " (" + myGrid + ")" : ""}`;
      decodesEl.innerHTML = "";
      (ev.history || []).forEach(appendDecode);
      applyRigState(ev.rig);
    } else if (ev.type === "spectrum") {
      drawSpectrumAndWaterfall(ev.bins, ev.bin_hz);
    } else if (ev.type === "decoded") {
      appendDecode(ev);
    } else if (ev.type === "rig_state") {
      applyRigState(ev);
    }
  };
}

drawRuler();
connect();
