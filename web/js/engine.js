// Thin adapters over the C++ engine's C API. The frontend never simulates
// anything itself: every packet, ACK, metric and event comes from C++.
//
//  - WasmEngine:   the deployed path; web/sim.js + web/sim.wasm built by Emscripten.
//  - BridgeEngine: development only (?engine=native); the same C API compiled
//                  natively and reached through tools/dev_server.js.

const CONFIG_ORDER = ['totalPackets', 'lossProbability', 'latency', 'jitter', 'bandwidth', 'queueCapacity',
  'initialCwnd', 'initialSsthresh', 'windowSize', 'initialRto', 'adaptiveRto', 'seed'];

class WasmEngine {
  constructor(module) {
    const m = module;
    this.kind = 'WebAssembly';
    this.f = {
      setConfig: m.cwrap('sim_set_config', null,
        ['number', 'number', 'number', 'number', 'number', 'number', 'number', 'number', 'number', 'number', 'number', 'number']),
      clearDrops: m.cwrap('sim_clear_scripted_drops', null, []),
      loadScenario: m.cwrap('sim_load_scenario', 'number', ['string']),
      reset: m.cwrap('sim_reset', null, []),
      step: m.cwrap('sim_step', 'number', ['number']),
      isFinished: m.cwrap('sim_is_finished', 'number', []),
      injectLoss: m.cwrap('sim_inject_loss', null, []),
      eventCount: m.cwrap('sim_event_count', 'number', []),
      events: m.cwrap('sim_events_json', 'string', ['number']),
      history: m.cwrap('sim_history_json', 'string', ['number']),
      state: m.cwrap('sim_state_json', 'string', []),
      config: m.cwrap('sim_config_json', 'string', []),
      scenarios: m.cwrap('sim_scenarios_json', 'string', []),
    };
  }
  setConfig(c) { this.f.setConfig(...CONFIG_ORDER.map((k) => (k === 'adaptiveRto' ? (c[k] ? 1 : 0) : Number(c[k])))); }
  clearScriptedDrops() { this.f.clearDrops(); }
  loadScenario(id) { return this.f.loadScenario(id) === 1; }
  reset() { this.f.reset(); }
  step(n = 1) { return this.f.step(n); }
  isFinished() { return this.f.isFinished() === 1; }
  injectLoss() { this.f.injectLoss(); }
  eventCount() { return this.f.eventCount(); }
  events(from) { return JSON.parse(this.f.events(from)); }
  history(from) { return JSON.parse(this.f.history(from)); }
  state() { return JSON.parse(this.f.state()); }
  config() { return JSON.parse(this.f.config()); }
  scenarios() { return JSON.parse(this.f.scenarios()); }
}

class BridgeEngine {
  constructor() { this.kind = 'native C++ (dev bridge)'; }
  call(command) {
    const xhr = new XMLHttpRequest();
    xhr.open('POST', '/api', false); // synchronous on purpose: mirrors the synchronous WASM calls
    xhr.send(command);
    if (xhr.status !== 200) throw new Error('bridge error ' + xhr.status);
    return xhr.responseText;
  }
  setConfig(c) {
    this.call('set_config ' + CONFIG_ORDER.map((k) => (k === 'adaptiveRto' ? (c[k] ? 1 : 0) : Number(c[k]))).join(' '));
  }
  clearScriptedDrops() { this.call('clear_drops'); }
  loadScenario(id) { return this.call('load_scenario ' + id) === '1'; }
  reset() { this.call('reset'); }
  step(n = 1) { return Number(this.call('step ' + n)); }
  isFinished() { return this.call('is_finished') === '1'; }
  injectLoss() { this.call('inject_loss'); }
  eventCount() { return Number(this.call('event_count')); }
  events(from) { return JSON.parse(this.call('events ' + from)); }
  history(from) { return JSON.parse(this.call('history ' + from)); }
  state() { return JSON.parse(this.call('state')); }
  config() { return JSON.parse(this.call('config')); }
  scenarios() { return JSON.parse(this.call('scenarios')); }
}

export async function loadEngine() {
  const params = new URLSearchParams(location.search);
  if (params.get('engine') === 'native') return new BridgeEngine();
  if (typeof window.createSimModule !== 'function') {
    throw new Error('web/sim.js was not found. Build the WebAssembly engine first (build_wasm.sh / build_wasm.bat).');
  }
  const module = await window.createSimModule();
  return new WasmEngine(module);
}

// History rows from sim_history_json, as objects.
export function historyRow(r) {
  return {
    tick: r[0], cwnd: r[1], ssthresh: r[2], effectiveWindow: r[3], flight: r[4], throughput: r[5],
    rto: r[6], lastAcked: r[7], delivered: r[8], queue: r[9], state: r[10],
  };
}

export const STATE_NAMES = ['Slow Start', 'Congestion Avoidance', 'Fast Recovery'];
