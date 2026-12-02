# TCP Congestion Control Simulator

A packet-level simulator of **TCP Reno congestion control** written in C++17, compiled to **WebAssembly**, and visualized in an interactive browser dashboard. Every packet, ACK, metric and log entry on the website is produced by the C++ engine. The JavaScript only draws what the engine reports.

![Dashboard during Fast Recovery](docs/screenshots/dashboard.png)

**Implemented:** sliding window with cumulative ACKs · out-of-order buffering · Slow Start · Congestion Avoidance · AIMD · duplicate-ACK tracking · Fast Retransmit · Reno Fast Recovery · RFC 6298 RTT/RTO estimation with Karn's algorithm and exponential backoff · go-back-N after timeout · a bottleneck link with a drop-tail queue · configurable latency, jitter (reordering) and random loss · deterministic, seeded runs.

---

## Contents
- [Architecture](#architecture)
- [Networking algorithms](#networking-algorithms)
- [Sender and receiver](#sender-and-receiver)
- [WebAssembly integration](#webassembly-integration)
- [Building and running](#building-and-running)
- [Test scenarios and results](#test-scenarios-and-results)
- [Screenshots](#screenshots)
- [Known limitations](#known-limitations)
- [Future improvements](#future-improvements)

## Architecture

```mermaid
flowchart LR
  subgraph Engine["C++ engine (src/, include/)"]
    S[Sender<br/>cwnd · ssthresh · state machine<br/>RTO timer · outstanding map]
    N[Network<br/>bottleneck queue · latency<br/>jitter · loss · ACK path]
    R[Receiver<br/>cumulative ACKs<br/>out-of-order buffer]
    SIM[Simulation<br/>step() advances one tick<br/>records Events + Samples]
    SC[Scenarios<br/>deterministic presets]
    SIM --> S & N & R
    S -- packets --> N -- packets --> R
    R -- ACKs --> N -- ACKs --> S
  end
  API[wasm_api.cpp<br/>extern &quot;C&quot; API + JSON]
  CLI[main.cpp<br/>standalone CLI]
  T[tests/<br/>22 tests]
  SIM --> API & CLI & T
  API -- Emscripten --> W[sim.wasm + sim.js]
  W --> UI[web/<br/>engine.js · viz.js · charts.js · app.js]
```

| Layer | Files | Responsibility |
|---|---|---|
| Data types | `Packet.h`, `Event.h` | `Packet`, `Ack`, and the `Event` record every observable action produces |
| Endpoints | `Sender.*`, `Receiver.*` | Congestion control and reliability (sender); in-order delivery and ACK generation (receiver) |
| Path | `Network.*` | Bottleneck queue, propagation delay, jitter, random/scripted/injected loss, ACK return path |
| Orchestration | `Simulation.*` | Fixed per-tick ordering; event log and per-tick metric samples |
| Presets | `Scenarios.*` | Named configurations shared by CLI, tests and website |
| Front ends | `main.cpp`, `wasm_api.cpp` | Command-line runner; C API exported to WebAssembly |
| Website | `web/` | Canvas visualization, charts, metrics, event log, education. No simulation logic |

**One tick of `Simulation::step()`**, always in this order:
1. Data packets due this tick reach the receiver (or are lost mid-link). Each arrival produces a cumulative ACK on the reverse link.
2. ACKs due this tick reach the sender: new-ACK handling, or duplicate-ACK counting.
3. The retransmission timer is checked.
4. A pending fast retransmission is sent ahead of new data.
5. The sender fills its window (new data, or go-back-N retransmissions after a timeout).
6. The bottleneck forwards up to `bandwidth` queued packets onto the link.
7. A metrics `Sample` is recorded.

Because time only moves inside `step()`, the CLI can run to completion while the browser animates tick by tick, using the same code.

## Networking algorithms

Sequence numbers count packets (one "segment" = one packet), so cwnd and ssthresh are in packets.

| Mechanism | Rule implemented | Where |
|---|---|---|
| Effective window | `min(⌊cwnd⌋, rwnd)`; send while `in flight < effective window` | `Sender::effectiveWindow`, `canSend` |
| Slow Start | on new ACK, `cwnd += 1` (doubles per RTT) until `cwnd ≥ ssthresh` | `Sender::receiveAck` |
| Congestion Avoidance | on new ACK, `cwnd += 1/cwnd` (≈ +1 per RTT) | `Sender::receiveAck` |
| Duplicate ACK | `ack == snd_una` with data outstanding | `Sender::receiveAck` |
| Fast Retransmit | 3rd duplicate ACK: `ssthresh = max(min(cwnd, FlightSize)/2, 2)`, retransmit `snd_una` immediately, restart the timer | `Sender::receiveAck`, `takeFastRetransmit` |
| Fast Recovery (Reno) | enter with `cwnd = ssthresh + 3`; each further dup ACK `cwnd += 1`; first new ACK `cwnd = ssthresh` → Congestion Avoidance | `Sender::receiveAck` |
| AIMD | additive increase above, multiplicative decrease on loss | combined |
| Timeout | `ssthresh = max(min(cwnd, FlightSize)/2, 2)` (held on repeated timeouts and when already in Fast Recovery), `cwnd = 1`, `RTO *= 2` (capped), go back to `snd_una` | `Sender::checkTimeout` |
| RTT/RTO | RFC 6298: `SRTT`, `RTTVAR`, `RTO = SRTT + max(G, 4·RTTVAR)`, clamped to `[minRto, maxRto]`, G = 1 tick | `Sender::updateRto` |
| Karn's algorithm | no RTT sample from an ACK that covers any retransmitted packet | `outstandingPackets::retransmitted` |
| Retransmission timer | single timer for the oldest outstanding packet; restarted when new data is ACKed | `Sender::restartTimer` |

**Documented design choices**
- *ssthresh base `min(cwnd, FlightSize)`.* RFC 5681 uses FlightSize. During Fast Recovery, inflation lets FlightSize grow beyond the real window, so a second loss detected right after recovery would *raise* ssthresh. Linux's Reno uses `cwnd/2`. Bounding by cwnd keeps the RFC behavior in the normal case and avoids that artifact. A test failure on the consecutive-loss scenario exposed it.
- *Go-back-N after a timeout.* Without SACK the sender cannot know which later packets arrived, so (as in RFC 5681 §3.1) it resends from `snd_una`. ACKs that jump over packets the receiver had buffered make it skip those.
- *Growth only while cwnd-limited.* cwnd stops growing once it reaches rwnd, similar in spirit to RFC 7661, so the chart doesn't show an unbounded cwnd that has no effect.
- *Fast retransmit suppressed below the timeout recovery point.* Duplicate ACKs for data sent before a timeout do not trigger a second reduction (cf. RFC 6582 §4.1).

## Sender and receiver

**Sender** (`include/Sender.h`) keeps `nextSequence` (snd_nxt), `lastAcked` (snd_una), `windowSize` (rwnd), `congestionWindow`, `slowStartThreshold`, the congestion state (`SlowStart`, `CongestionAvoidance`, `FastRecovery`), the duplicate-ACK counter, RFC 6298 estimator state, one retransmission timer, and an ordered map of outstanding packets (`seq → {packet, sentTime, retransmitted}`). The map drives timeouts, retransmissions and RTT sampling.

**Receiver** (`include/Receiver.h`) keeps `expectedSequence` and a `std::map` buffer of out-of-order packets. An in-order packet is delivered, then the buffer is drained while it holds the next expected sequence. A packet ahead of a gap is buffered. An old packet is discarded as a duplicate. Every arrival returns the cumulative ACK `expectedSequence`.

**Network** (`include/Network.h`) moves packets through: sender → drop-tail bottleneck queue (`queueCapacity`, `bandwidth` packets/tick) → forward link (`latency` + random `0..jitter`, loss) → receiver, and ACKs back over a lossless reverse link with `latency`. Randomness uses `std::mt19937` with raw-output scaling, because `std::uniform_real_distribution` is implementation-defined. That keeps native and WebAssembly runs identical for the same seed.

## WebAssembly integration

`src/wasm_api.cpp` exposes a plain C interface (`extern "C"`, `EMSCRIPTEN_KEEPALIVE` under Emscripten):

| Function | Purpose |
|---|---|
| `sim_load_scenario(id)` / `sim_set_config(...)` / `sim_clear_scripted_drops()` | configure (and reset) |
| `sim_reset()`, `sim_step(n)`, `sim_is_finished()`, `sim_is_complete()` | control time |
| `sim_inject_loss()` | drop the next packet the sender transmits |
| `sim_state_json()` | sender/receiver/network snapshot: windows, timers, outstanding packets, buffer, queue, packets and ACKs in flight with depart/arrive ticks |
| `sim_events_json(from)`, `sim_event_count()` | incremental event log |
| `sim_history_json(from)` | per-tick samples for the charts |
| `sim_config_json()`, `sim_scenarios_json()` | current configuration and presets |

State crosses the boundary as JSON strings. That keeps the interface small and debuggable, adds no dependencies (Embind is not needed), and lets the test suite call exactly the same functions natively (`testWasmApi`). In the browser, `web/js/engine.js` wraps these with `Module.cwrap`. The frontend fetches only new events and history rows each tick, and animates packets by interpolating between the engine's `depart`/`arrive` ticks.

A development-only bridge (`tools/native_bridge.cpp` + `tools/dev_server.js`) serves the same C API from a native build, so the site can run with `?engine=native` without Emscripten installed. The deployed site doesn't use it.

## Building and running

### Native simulator and tests (Linux / macOS / Windows MSYS2)
```bash
make            # builds ./simulator
make test       # builds and runs tests/run_tests
./simulator --list
./simulator fast_retransmit            # event log + summary
./simulator timeout --verbose          # every send/ACK/cwnd change
./simulator --packets 400 --loss 0.02 --bandwidth 1 --queue 10 --seed 7
```
Without `make`: `g++ -std=c++17 -O2 -Iinclude src/*.cpp -o simulator`

### WebAssembly
Install the [Emscripten SDK](https://emscripten.org/docs/getting_started/downloads.html), activate it (`source emsdk_env.sh`, or `emsdk_env.bat` on Windows), then:
```bash
./build_wasm.sh        # or build_wasm.bat on Windows, or: make wasm
```
This writes `web/sim.js` and `web/sim.wasm`.

### Run the website locally
WebAssembly must be served over HTTP, so opening `index.html` from disk won't work.
```bash
node tools/dev_server.js            # http://localhost:8080
# or: python3 -m http.server -d web 8080
```
No Emscripten? Use the native engine instead:
```bash
make tools/native_bridge
node tools/dev_server.js --native   # open http://localhost:8080/?engine=native
```

### Deploy to GitHub Pages
`.github/workflows/deploy.yml` builds and tests the C++ code, compiles it with Emscripten, and publishes `web/` on every push to `main`. One-time setup: **Settings → Pages → Source: GitHub Actions**. The site is fully static: no backend, database or external API. To host elsewhere, upload the contents of `web/` after running `build_wasm.sh`.

## Test scenarios and results

`make test` runs 22 tests. Their expected values are derived from the algorithms, not copied from output. For example, slow start must give cwnd = 2ᵏ after k RTTs, the first RTO after one 10-tick sample must be 10 + 4·5 = 30, and the fast-retransmit scenario must set ssthresh = 11/2 = 5.5. They also include a randomized stress test: 60 seeds × 5 loss rates, with jitter and bottleneck variations, checking invariants every tick and complete in-order delivery at the end.

Actual output (`docs/test_results.txt`, g++ 13.3; also passes with g++ 11.4):
```
[PASS] receiver: in-order delivery
[PASS] receiver: out-of-order buffering and drain
[PASS] receiver: duplicate packets
[PASS] sender: cwnd and receiver window limits
[PASS] sender: triple duplicate ACK, inflation, deflation
[PASS] sender: timeout reaction and backoff
[PASS] normal transmission / slow start doubling
[PASS] congestion avoidance additive increase
[PASS] isolated loss: fast retransmit
[PASS] Karn's algorithm skips ACKs covering retransmissions
[PASS] fast recovery inflation and deflation
[PASS] timeout recovery, go-back-N, Karn
[PASS] consecutive packet loss
[PASS] out-of-order delivery
[PASS] AIMD sawtooth at a bottleneck
[PASS] manual loss injection
[PASS] RFC 6298 RTO estimator
[PASS] fixed RTO mode
[PASS] determinism by seed
[PASS] 100% loss stops at tick limit
    300/300 randomised runs completed with correct delivery
[PASS] randomised invariants (300 runs)
[PASS] WebAssembly C API (native build)

22 tests, 0 failed; 1319 checks, 0 failed
```

Built-in scenarios (`./simulator <id> --quiet`, latency 5 ticks each way, so RTT = 10 ticks):

| Scenario | Completed at tick | Transmissions (retx) | Fast retx | Timeouts | Drops | Final cwnd / ssthresh | Avg goodput (pkts/tick) |
|---|---|---|---|---|---|---|---|
| `slow_start` | 70 | 64 (0) | 0 | 0 | 0 | 64.00 / 64.00 | 0.901 |
| `congestion_avoidance` | 160 | 160 (0) | 0 | 0 | 0 | 19.26 / 8.00 | 0.994 |
| `fast_retransmit` | 100 | 61 (1) | 1 | 0 | 1 | 9.42 / 5.50 | 0.594 |
| `fast_recovery` | 110 | 121 (1) | 1 | 0 | 1 | 18.77 / 16.00 | 1.081 |
| `timeout` | 185 | 53 (3) | 0 | 1 | 3 | 4.10 / 2.00 | 0.269 |
| `consecutive_loss` | 120 | 102 (2) | 2 | 0 | 2 | 10.60 / 7.75 | 0.826 |
| `aimd_sawtooth` | 718 | 639 (39) | 3 | 1 | 22 (all queue overflow) | 20.27 / 10.00 | 0.834 |
| `random_loss` | 390 | 305 (5) | 5 | 0 | 5 | 4.63 / 3.00 | 0.767 |
| `reordering` | 223 | 124 (4) | 4 | 0 | 0 | 6.21 / 4.50 | 0.536 |

What the numbers show:
- **Timeout:** 3 retransmissions for 3 losses. Packet 23 had been buffered, so the go-back stopped when the cumulative ACK jumped past it.
- **Consecutive loss:** two halvings (ssthresh 15.5 → 7.75). That is the textbook Reno weakness NewReno fixes.
- **AIMD sawtooth:** once the initial slow-start overshoot ends in a timeout, losses recur whenever cwnd reaches 20. That is bandwidth × RTT (1 × 10) plus the 10-packet queue, as predicted.
- **Reordering:** with zero loss, 4 retransmissions were *spurious*: jitter reordered packets enough to produce 3 duplicate ACKs.

## Screenshots

| | |
|---|---|
| ![Timeout](docs/screenshots/timeout_network.png) Timeout: cwnd collapses to 1, packet 23 waits in the receiver buffer while 20 is retransmitted | ![Sawtooth](docs/screenshots/cwnd_sawtooth.png) cwnd/ssthresh with annotated FR / RTO / CA transitions |
| ![Sequence plot](docs/screenshots/sequence_plot.png) Sequence-vs-time: sends, losses, retransmissions, cumulative ACK | ![Event log](docs/screenshots/event_log.png) Engine event log with category filters |

*Screenshots were captured with the native dev bridge (`?engine=native`), which runs the identical C API, so the engine badge reads "native C++ (dev bridge)". The deployed site reads "WebAssembly".*

## Known limitations

These are deliberate simplifications, also listed on the website:
- Sequence numbers count **packets, not bytes**; there's no MSS, no 3-way handshake, no FIN/RST, and no byte-stream semantics.
- **Discrete time:** everything due in a tick is processed in one batch (all arriving ACKs, then sending). Real ACK clocking interleaves sends between individual ACKs.
- The receiver **ACKs every packet immediately** (no delayed ACKs), and its window is a fixed configured limit. It doesn't shrink as the buffer fills.
- The **ACK path is lossless and FIFO**; only data packets are lost, delayed or reordered.
- **Reno only:** no NewReno partial-ACK handling, SACK, D-SACK, RACK/TLP, ECN, CUBIC or BBR. No limited transmit (RFC 3042) and no spurious-retransmission undo.
- Loss models are independent random loss, scripted drops, manual injection, and drop-tail queue overflow. No burst-loss or AQM model (RED/CoDel).
- A single flow; fairness between competing flows isn't modelled.

## Future improvements
- NewReno (RFC 6582) and SACK-based recovery, to compare against Reno on the consecutive-loss scenario
- CUBIC and BBR as alternative congestion controllers behind a common interface
- Multiple competing flows sharing the bottleneck, to show AIMD fairness convergence
- Delayed ACKs and ACK loss on the reverse path
- Per-ACK (sub-tick) processing for more faithful ACK clocking
- Exporting runs as CSV/JSON from the website

## Technologies
C++17 · Emscripten / WebAssembly · JavaScript (ES modules) · HTML Canvas · CSS · GitHub Actions · GitHub Pages. No runtime dependencies or frameworks.

See [STUDY_GUIDE.md](STUDY_GUIDE.md) for a code walkthrough and interview preparation.
