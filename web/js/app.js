import { loadEngine, historyRow, STATE_NAMES } from './engine.js';
import { NetworkView } from './viz.js';
import { Chart, escapeHtml } from './charts.js';
import { TOPICS, explain, pickNotable, isPauseWorthy, categoryOf, kindClass } from './education.js';

const $ = (id) => document.getElementById(id);
const MAX_LOG_ROWS = 600;

const app = {
  engine: null,
  scenarios: [],
  state: null,
  running: false,
  lastStepAt: 0,
  interval: 125,
  events: [],
  history: [],
  plot: null,
  chartsDirty: true,
  lastChartRender: 0,
};

// ------------------------------------------------------------------ setup

async function init() {
  try {
    app.engine = await loadEngine();
  } catch (err) {
    $('engine-badge').textContent = 'Engine not loaded';
    $('engine-badge').classList.add('err');
    const banner = $('engine-error');
    banner.hidden = false;
    banner.innerHTML = `<b>The C++ simulation engine could not be loaded.</b> ${escapeHtml(err.message)}<br>
      From the project folder run <code>./build_wasm.sh</code> (or <code>build_wasm.bat</code> on Windows) with Emscripten installed, then serve the
      <code>web/</code> folder over HTTP (for example <code>node tools/dev_server.js</code>). Opening index.html directly from disk will not load WebAssembly.`;
    disableControls(true);
    return;
  }
  $('engine-badge').textContent = `C++ engine · ${app.engine.kind}`;
  $('engine-badge').classList.add('ok');

  app.view = new NetworkView($('network'));
  app.charts = {
    cwnd: new Chart($('chart-cwnd'), { yLabel: 'packets', minYMax: 4 }),
    throughput: new Chart($('chart-throughput'), { yLabel: 'pkts/tick', minYMax: 0.5 }),
    seq: new Chart($('chart-seq'), { yLabel: 'sequence #', minYMax: 10 }),
  };

  app.scenarios = app.engine.scenarios();
  const select = $('scenario');
  for (const s of app.scenarios) select.add(new Option(s.name, s.id));
  select.add(new Option('Custom (no scripted losses)', 'custom'));
  select.addEventListener('change', () => selectScenario(select.value));

  buildMetrics();
  buildLearn();
  bindControls();
  selectScenario('slow_start');
  requestAnimationFrame(frame);
}

function disableControls(disabled) {
  document.querySelectorAll('.controls button, .controls input, .controls select').forEach((el) => { el.disabled = disabled; });
}

function bindControls() {
  $('btn-play').addEventListener('click', togglePlay);
  $('btn-step').addEventListener('click', () => { pause(); stepOnce(); });
  $('btn-reset').addEventListener('click', () => { app.engine.reset(); resetView(); });
  $('btn-end').addEventListener('click', runToEnd);
  $('btn-inject').addEventListener('click', () => {
    app.engine.injectLoss();
    showExplanation({ tone: 'loss', title: 'Loss injected',
      body: 'The next packet to leave the sender will be lost on the link. Watch how the sender detects it: duplicate ACKs if enough later packets get through, otherwise a timeout.' },
    'sim_inject_loss(): next transmitted packet will be dropped');
    refreshState();
  });
  const speed = $('speed');
  const applySpeed = () => { app.interval = 1000 / Number(speed.value); $('speed-out').textContent = speed.value; };
  speed.addEventListener('input', applySpeed);
  applySpeed();

  document.querySelectorAll('.controls [data-key]').forEach((el) => el.addEventListener('change', applyParams));
  document.querySelectorAll('#log-filters input').forEach((el) => el.addEventListener('change', rebuildLog));

  document.addEventListener('keydown', (e) => {
    if (e.target.matches('input, select, textarea')) return;
    if (e.code === 'Space') { e.preventDefault(); togglePlay(); }
    if (e.code === 'ArrowRight') { e.preventDefault(); pause(); stepOnce(); }
  });
}

// ----------------------------------------------------------- configuration

function selectScenario(id) {
  pause();
  $('scenario').value = id;
  if (id === 'custom') {
    app.engine.clearScriptedDrops();
    $('scenario-desc').textContent = 'Set your own parameters. Use "Inject loss" to drop a packet on demand.';
  } else {
    app.engine.loadScenario(id);
    $('scenario-desc').textContent = app.scenarios.find((s) => s.id === id).description;
  }
  fillParams(app.engine.config());
  resetView();
}

function fillParams(cfg) {
  document.querySelectorAll('.controls [data-key]').forEach((el) => {
    const k = el.dataset.key;
    if (k === 'lossPercent') el.value = +(cfg.lossProbability * 100).toFixed(3);
    else if (el.type === 'checkbox') el.checked = !!cfg[k];
    else el.value = cfg[k];
  });
  const drops = cfg.scriptedDrops || [];
  $('drops-note').textContent = drops.length
    ? `Scripted: packet${drops.length > 1 ? 's' : ''} ${drops.join(', ')} ${drops.length > 1 ? 'are' : 'is'} lost on first transmission.`
    : '';
}

function readParams() {
  const cfg = {};
  document.querySelectorAll('.controls [data-key]').forEach((el) => {
    const k = el.dataset.key;
    if (k === 'lossPercent') cfg.lossProbability = Math.max(0, Math.min(100, Number(el.value) || 0)) / 100;
    else if (el.type === 'checkbox') cfg[k] = el.checked;
    else cfg[k] = Number(el.value) || 0;
  });
  return cfg;
}

function applyParams() {
  pause();
  app.engine.setConfig(readParams());
  fillParams(app.engine.config()); // show the values the engine actually accepted (clamped)
  resetView();
}

// --------------------------------------------------------------- playback

function togglePlay() { app.running ? pause() : play(); }

function play() {
  if (app.engine.isFinished()) return;
  app.running = true;
  app.lastStepAt = performance.now() - app.interval; // step immediately
  $('btn-play').textContent = 'Pause';
}

function pause() {
  app.running = false;
  $('btn-play').textContent = app.state && app.state.tick > 0 && !app.engine.isFinished() ? 'Resume' : 'Start';
}

function stepOnce() {
  const stepped = app.engine.step(1);
  app.lastStepAt = performance.now();
  if (stepped) pullFromEngine();
  if (app.engine.isFinished()) finish();
  return stepped;
}

function runToEnd() {
  pause();
  app.engine.step(10_000_000);
  pullFromEngine(true);
  app.lastStepAt = 0;
  finish();
}

function finish() {
  app.running = false;
  $('btn-play').textContent = 'Start';
  $('btn-play').disabled = true;
  $('btn-step').disabled = true;
  $('btn-end').disabled = true;
  $('btn-inject').disabled = true;
  if (app.state && app.state.tickLimit && !app.state.complete) {
    showExplanation({ tone: 'loss', title: 'Stopped at the tick limit',
      body: 'The transfer did not finish within the safety limit, which usually means the loss rate is so high that the RTO has backed off to its maximum.' }, '');
  }
}

function frame(now) {
  if (app.running) {
    let budget = Math.min(30, Math.floor((now - app.lastStepAt) / app.interval));
    while (budget-- > 0 && app.running) {
      const stepped = app.engine.step(1);
      app.lastStepAt += app.interval;
      if (!stepped) { finish(); break; }
      const pauseHit = pullFromEngine();
      if (pauseHit && $('pause-on-event').checked) { pause(); app.lastStepAt = now; }
      if (app.engine.isFinished()) { finish(); break; }
    }
  }
  const progress = app.lastStepAt ? Math.min(1, (now - app.lastStepAt) / app.interval) : 1;
  app.view.draw(app.state, progress);
  if (app.chartsDirty && now - app.lastChartRender > 120) {
    renderCharts();
    app.lastChartRender = now;
    app.chartsDirty = false;
  }
  requestAnimationFrame(frame);
}

// --------------------------------------------------------- engine -> view

function resetView() {
  pause();
  ['btn-play', 'btn-step', 'btn-end', 'btn-inject'].forEach((id) => { $(id).disabled = false; });
  $('btn-play').textContent = 'Start';
  app.events = [];
  app.history = [];
  app.plot = { cwnd: [], ssthresh: [], eff: [], thr: [], ack: [], sent: [], retx: [], lost: [], markers: [] };
  app.lastStepAt = 0;
  app.view.clearMarks();
  $('log').innerHTML = '';
  showExplanation({ tone: '', title: 'Ready', body: 'Press Start, or use Step (→ key) to advance one tick at a time. Space toggles play/pause.' },
    $('scenario-desc').textContent);
  refreshState();
  app.chartsDirty = true;
}

function refreshState() {
  app.state = app.engine.state();
  renderMetrics();
}

// Fetches new state, events and history from the engine. Returns true if a
// pause-worthy event happened.
function pullFromEngine(bulk = false) {
  refreshState();
  const fresh = app.engine.events(app.events.length);
  const rows = app.engine.history(app.history.length).map(historyRow);
  for (const r of rows) {
    app.history.push(r);
    app.plot.cwnd.push([r.tick, r.cwnd]);
    app.plot.ssthresh.push([r.tick, r.ssthresh]);
    app.plot.eff.push([r.tick, r.effectiveWindow]);
    app.plot.thr.push([r.tick, r.throughput]);
    app.plot.ack.push([r.tick, r.lastAcked]);
  }
  let pauseHit = false;
  for (const e of fresh) {
    app.events.push(e);
    switch (e.type) {
      case 'PACKET_SENT': app.plot.sent.push([e.tick, e.seq]); break;
      case 'PACKET_RETRANSMITTED': app.plot.retx.push([e.tick, e.seq]); break;
      case 'PACKET_DROPPED':
        app.plot.lost.push([e.tick, e.seq]);
        if (!bulk) app.view.addDropMark(e);
        break;
      case 'FAST_RETRANSMIT': app.plot.markers.push({ x: e.tick, label: 'FR', color: '#f59e0b', text: e.message }); break;
      case 'TIMEOUT': app.plot.markers.push({ x: e.tick, label: 'RTO', color: '#ef4444', text: e.message }); break;
      case 'STATE_CHANGE':
        if (e.after === 1) app.plot.markers.push({ x: e.tick, label: 'CA', color: '#22c55e', text: e.message });
        break;
      default: break;
    }
    if (isPauseWorthy(e)) pauseHit = true;
  }
  appendLog(fresh);
  const notable = pickNotable(bulk ? fresh.slice(-50) : fresh);
  if (notable) {
    const info = explain(notable);
    if (info) showExplanation(info, `[tick ${notable.tick}] ${notable.message}`);
  }
  app.chartsDirty = true;
  return pauseHit;
}

function showExplanation(info, engineText) {
  const box = $('explain');
  box.className = 'explain' + (info.tone ? ' ' + info.tone : '');
  $('explain-title').textContent = info.title;
  $('explain-engine').textContent = engineText || '';
  $('explain-body').textContent = info.body || '';
}

// ---------------------------------------------------------------- metrics

const METRICS = [
  ['cwnd', 'Congestion window', 'v-blue', (s) => s.sender.cwnd.toFixed(2), () => 'packets'],
  ['ssthresh', 'Slow start threshold', 'v-violet', (s) => s.sender.ssthresh.toFixed(2), () => 'packets'],
  ['rwnd', 'Configured window', '', (s) => s.sender.windowSize, () => 'rwnd limit'],
  ['eff', 'Effective window', 'v-blue', (s) => s.sender.effectiveWindow, () => 'min(⌊cwnd⌋, rwnd)'],
  ['rtt', 'Current RTT', '', (s) => (s.sender.lastRtt >= 0 ? s.sender.lastRtt : '—'),
    (s) => (s.sender.srtt > 0 ? `SRTT ${s.sender.srtt.toFixed(2)} ticks` : 'no sample yet')],
  ['rto', 'RTO', '', (s) => s.sender.rto,
    (s) => (s.sender.timerRunning ? `timer expires t=${s.sender.timerExpiresAt}` : 'timer idle')],
  ['outstanding', 'Outstanding packets', 'v-blue', (s) => s.sender.outstanding,
    (s) => (s.sender.goBack ? `go-back: ${s.sender.flight} presumed in pipe` : `next seq ${s.sender.nextSequence}`)],
  ['sent', 'Packets transmitted', '', (s) => s.sender.packetsSent, () => 'incl. retransmissions'],
  ['acked', 'Packets acknowledged', 'v-green', (s) => s.sender.lastAcked, (s) => `of ${s.totalPackets}`],
  ['dropped', 'Dropped packets', 'v-red', (s) => s.network.dropped,
    (s) => (s.network.queueDrops ? `${s.network.queueDrops} queue overflow` : 'on the link')],
  ['retx', 'Retransmitted', 'v-orange', (s) => s.sender.retransmissions,
    (s) => `${s.sender.fastRetransmits} fast · ${s.sender.timeouts} timeout`],
  ['dup', 'Duplicate ACKs', 'v-orange', (s) => s.sender.dupAcks, (s) => `${s.sender.duplicateAcksTotal} total`],
  ['state', 'Congestion state', '', (s) => s.sender.state, (s) => (s.complete ? 'transfer complete' : '')],
  ['thr', 'Throughput', 'v-teal', (s) => s.throughput.toFixed(2),
    (s) => `pkts/tick · ${(s.throughput * 1024 / 1000).toFixed(2)} KB/tick`],
];

function buildMetrics() {
  $('metric-grid').innerHTML = METRICS.map(([id, label, cls]) =>
    `<div class="metric${id === 'state' ? ' state' : ''}"><div class="label">${label}</div><div class="value ${cls}" id="m-${id}">—</div><div class="sub" id="m-${id}-sub"></div></div>`).join('');
}

function renderMetrics() {
  const s = app.state;
  if (!s) return;
  for (const [id, , , value, sub] of METRICS) {
    $('m-' + id).textContent = value(s);
    $('m-' + id + '-sub').textContent = sub(s);
  }
  const stateEl = $('m-state');
  stateEl.className = 'value ' + ({ 'Slow Start': 'v-blue', 'Congestion Avoidance': 'v-green', 'Fast Recovery': 'v-orange' }[s.sender.state] || '');
  $('tick-label').textContent = `tick ${Math.max(0, s.tick - 1)}`;
}

// ----------------------------------------------------------------- charts

function renderCharts() {
  const p = app.plot;
  if (!p) return;
  const total = app.state ? app.state.totalPackets : 10;
  app.charts.cwnd.setData({
    series: [
      { name: 'effective window', color: '#64748b', points: p.eff, step: true, width: 1.2 },
      { name: 'ssthresh', color: '#a78bfa', points: p.ssthresh, step: true, dashed: true },
      { name: 'cwnd', color: '#3b82f6', points: p.cwnd, width: 2 },
    ],
    markers: p.markers,
  });
  app.charts.throughput.setData({ series: [{ name: 'throughput', color: '#2dd4bf', points: p.thr }] });
  app.charts.seq.opts.yMax = total;
  app.charts.seq.setData({
    series: [{ name: 'cumulative ACK', color: '#22c55e', points: p.ack, step: true, width: 1.5 }],
    dots: [
      { name: 'sent', color: '#3b82f6', points: p.sent, radius: 2.5 },
      { name: 'retransmitted', color: '#f59e0b', points: p.retx, radius: 4 },
      { name: 'lost', color: '#ef4444', points: p.lost, shape: 'x' },
    ],
    markers: p.markers.filter((m) => m.label !== 'CA'),
  });
}

// -------------------------------------------------------------------- log

function enabledCategories() {
  const set = new Set();
  document.querySelectorAll('#log-filters input').forEach((el) => { if (el.checked) set.add(el.dataset.cat); });
  return set;
}

function logRow(e) {
  const div = document.createElement('div');
  div.className = 'log-row';
  div.innerHTML = `<span class="t">t=${e.tick}</span><span class="k ${kindClass(e.type)}">${e.type}</span><span class="m">${escapeHtml(e.message)}</span>`;
  return div;
}

function appendLog(events) {
  const log = $('log');
  const cats = enabledCategories();
  const atBottom = log.scrollTop + log.clientHeight >= log.scrollHeight - 30;
  const frag = document.createDocumentFragment();
  const matching = events.filter((e) => cats.has(categoryOf(e)));
  for (const e of matching.slice(-MAX_LOG_ROWS)) frag.appendChild(logRow(e));
  log.appendChild(frag);
  while (log.childElementCount > MAX_LOG_ROWS) log.removeChild(log.firstChild);
  if (atBottom) log.scrollTop = log.scrollHeight;
  updateLogCount();
}

function rebuildLog() {
  $('log').innerHTML = '';
  appendLog(app.events);
  $('log').scrollTop = $('log').scrollHeight;
}

function updateLogCount() {
  const shown = $('log').childElementCount;
  $('log-count').textContent = `${app.events.length} events from the engine` +
    (shown >= MAX_LOG_ROWS ? ` · showing the latest ${MAX_LOG_ROWS} that match the filters` : '');
}

// ---------------------------------------------------------------- learn

function buildLearn() {
  const grid = $('learn-grid');
  grid.innerHTML = TOPICS.map((t, i) => {
    const sc = t.scenario && app.scenarios.find((s) => s.id === t.scenario);
    return `<article class="card"><h3>${t.title}</h3>${t.body}${sc ? `<p class="try">See it:<button data-try="${sc.id}">${sc.name}</button></p>` : ''}</article>`;
  }).join('');
  grid.querySelectorAll('[data-try]').forEach((b) => b.addEventListener('click', () => {
    selectScenario(b.dataset.try);
    window.scrollTo({ top: 0, behavior: 'smooth' });
  }));
}

void STATE_NAMES;
init();
