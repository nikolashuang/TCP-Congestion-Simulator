# Study Guide: TCP Congestion Control Simulator

A walkthrough of this codebase, written for interview preparation. Read it alongside the code. Line-level details live in comments; this explains the *why*.

1. [Codebase walkthrough](#1-codebase-walkthrough)
2. [Responsibilities of every class and function](#2-responsibilities-of-every-class-and-function)
3. [Lifecycle of a packet](#3-lifecycle-of-a-packet)
4. [The math behind congestion control](#4-the-math-behind-congestion-control)
5. [How each loss-recovery mechanism works](#5-how-each-loss-recovery-mechanism-works)
6. [Architectural decisions](#6-architectural-decisions)
7. [How WebAssembly connects C++ to the frontend](#7-how-webassembly-connects-c-to-the-frontend)
8. [Race conditions and real-world networking issues](#8-race-conditions-and-real-world-networking-issues)
9. [This simulator vs production TCP](#9-this-simulator-vs-production-tcp)
10. [25 interview questions with answers](#10-25-interview-questions-with-answers)
11. [Summary of changes to the original implementation](#11-summary-of-changes-to-the-original-implementation)

---

## 1. Codebase walkthrough

```
include/  Packet.h  Event.h  Sender.h  Receiver.h  Network.h  Simulation.h  Scenarios.h
src/      Sender.cpp  Receiver.cpp  Network.cpp  Simulation.cpp  Scenarios.cpp  Event.cpp
          main.cpp       ← standalone CLI
          wasm_api.cpp   ← C API exported to WebAssembly
tests/    test_simulation.cpp
tools/    native_bridge.cpp, dev_server.js   ← dev-only, not deployed
web/      index.html, styles.css, js/{engine,viz,charts,education,app}.js
```

Read in this order:

1. **`Packet.h`.** A `Packet` is a sequence number plus an `isRetransmission` flag. An `Ack` carries `ackNumber`, the *next* sequence the receiver wants.
2. **`Receiver.cpp`** (~60 lines). The simplest component, and close to your original. Note that it *always* returns `expectedSequence`, whatever arrived. That is all "cumulative ACK" means.
3. **`Sender.h` / `Sender.cpp`.** The heart of the project. Start with `receiveAck()`, which has three branches: invalid, duplicate, new. Then read `checkTimeout()`, then `canSend()` / `sendNext()`.
4. **`Network.cpp`.** How packets get delayed, queued, reordered and lost.
5. **`Simulation.cpp` `step()`.** The seven-phase tick that ties everything together.
6. **`wasm_api.cpp`.** How the engine is exposed to JavaScript.
7. **`web/js/app.js`.** How the frontend pulls state and events each tick.

## 2. Responsibilities of every class and function

### `Receiver`
| Member | Responsibility |
|---|---|
| `expectedSequence` | Next in-order sequence number wanted (also the ACK number) |
| `buffer` (`map<int, Packet>`) | Out-of-order packets, kept sorted so draining is a lookup of `expectedSequence` |
| `receivePacket(packet, tick, events)` | In order: deliver, then drain the buffer. Ahead of a gap: buffer it. Old: count as duplicate. Always returns the cumulative ACK |
| `reset()` | Clears all state for a new run |

### `Sender`
| Member | Responsibility |
|---|---|
| `nextSequence` / `lastAcked` | snd_nxt / snd_una. Everything in `[lastAcked, nextSequence)` is outstanding |
| `outstandingPacks` (`map<int, outstandingPackets>`) | Copy of each unACKed packet, its last send time and whether it was ever retransmitted (for Karn) |
| `congestionWindow`, `slowStartThreshold`, `state` | Reno congestion-control state |
| `createPacket()` | Allocates the next sequence number (your original function, unchanged in purpose) |
| `trackPacket()` | Records a (re)transmission in `outstandingPacks`; starts the timer if idle |
| `retransmitPacket(seq, t)` | Re-sends a copy from `outstandingPacks`, flagging it as a retransmission |
| `canSend()` | `flightSize() < effectiveWindow()`, and there is something to send |
| `sendNext(t)` | Sends a go-back-N retransmission if one is pending after a timeout, otherwise new data |
| `receiveAck(ack, t)` | Duplicate-ACK counting, Fast Retransmit entry, Fast Recovery inflation/exit, Slow Start / Congestion Avoidance growth, RTT sampling, timer restart |
| `hasFastRetransmit()` / `takeFastRetransmit(t)` | The fast retransmission is queued by `receiveAck` and sent by the simulation ahead of new data |
| `checkTimeout(t)` | RTO expiry: backoff, ssthresh/cwnd reduction, go-back-N setup |
| `updateRto(sample)` | RFC 6298 estimator |
| `flightSize()` | Packets presumed in the network. After a timeout only `[snd_una, retransmitNext)` counts |
| `lossWindowBase()` | `min(cwnd, outstanding)`, the quantity halved on loss |
| `effectiveWindow()` | `max(1, min(⌊cwnd⌋, rwnd))` |
| `setCwnd()` / `setState()` / `emit()` | Mutate state *and* record an `Event` explaining why |

### `Network`
| Member | Responsibility |
|---|---|
| `enqueue(packet)` | Drop-tail admission to the bottleneck queue |
| `transmit(tick)` | Moves up to `bandwidth` packets onto the wire, assigns arrival time (latency + jitter), decides loss (scripted → injected → random) |
| `deliverPackets(tick)` | Returns arrivals; removes lost packets at their mid-link `dropTick` and logs them |
| `sendAck` / `deliverAcks` | Lossless reverse path with fixed latency |
| `injectLoss()` | Next packet leaving the queue is dropped (the "Inject loss" button) |
| `uniform()` | Portable `[0,1)` from `mt19937` |

### `Simulation`
| Member | Responsibility |
|---|---|
| `step()` | One tick: deliver data → deliver ACKs → check timer → fast retransmit → fill window → transmit → sample |
| `run()` | `step()` until complete or `maxTicks` |
| `events` / `history` | Event log and per-tick `Sample`s consumed by the CLI, tests and website |
| `currentThroughput()` | Moving average of in-order deliveries over `throughputWindow` ticks |

### Other
- **`Scenarios.cpp`**: `allScenarios()` and `findScenario(id)`, named configurations, each isolating one mechanism.
- **`main.cpp`**: argument parsing, runs a `Simulation`, prints a filtered event log and summary. Exit code 0 means the transfer completed, 2 means it hit the tick limit.
- **`wasm_api.cpp`**: one static `Simulation`, a tiny JSON writer, and the `sim_*` C functions.

## 3. Lifecycle of a packet

Using the `fast_retransmit` scenario (latency 5, so RTT = 10 ticks), follow packet **20**:

1. **Creation (t = 40).** cwnd reached 16 at t = 40, so `canSend()` allows 16 packets in flight. `sendNext()` calls `createPacket()` (seq 20) and `trackPacket()` (stored in `outstandingPacks` with `sentTime = 40`). A `PACKET_SENT` event is recorded.
2. **Queueing.** `Simulation::sendPacket()` → `Network::enqueue()`. No bottleneck here, so the queue never fills.
3. **Transmission (t = 40, phase 6).** `Network::transmit()` gives it `arriveTick = 45`. The scenario scripts packet 20 to be lost on its first transmission, so `dropped = true` and `dropTick = 42`.
4. **Loss (t = 42).** `deliverPackets()` removes it and logs `PACKET_DROPPED`. The sender knows nothing yet.
5. **Out-of-order arrivals (t = 45).** Packets 21–30 arrive. The receiver buffers each one and returns ACK 20 every time.
6. **Duplicate ACKs (t = 50).** ACKs for 15–19 arrive first and advance `snd_una` to 20. Then ACK 20 arrives repeatedly. `duplicateAckCount` hits 3 → `FAST_RETRANSMIT`. ssthresh = max(min(16.31, 11)/2, 2) = 5.5, cwnd = 8.5, state = Fast Recovery. Seven more duplicates each inflate cwnd by 1 (to 15.5).
7. **Retransmission (t = 50, phase 4).** `takeFastRetransmit()` → `retransmitPacket(20)`: the copy is marked `isRetransmission`, `sentTime = 50`, `retransmitted = true` (so it will never produce an RTT sample), and the timer restarts.
8. **Delivery (t = 55).** The receiver delivers 20, drains 21–30 from its buffer, and replies ACK 31.
9. **Acknowledgement (t = 60).** ACK 31 is a new ACK covering 11 packets. Their entries are erased from `outstandingPacks`. Because one of them (20) was retransmitted, **no RTT sample is taken** (Karn's algorithm). Packet 30's apparent RTT would be 20 ticks, inflated by the wait for the repair. Fast Recovery ends: cwnd = ssthresh = 5.5, state = Congestion Avoidance. The next ACK (32), in the same tick, covers only a never-retransmitted packet, so it yields a clean 10-tick sample.

> Check yourself: `./simulator fast_retransmit --verbose | grep -E "t=  *(40|42|45|50|55|60)\]"`

A packet's state can be read from the data structures: **in `outstandingPacks`** ⇔ sent but not cumulatively ACKed; **in `network.forward`** ⇔ physically on the link; **in `receiver.buffer`** ⇔ arrived but not deliverable yet.

## 4. The math behind congestion control

**Slow Start doubles per RTT.** With cwnd = W at the start of an RTT, W packets are sent and W ACKs return, each adding 1, so cwnd becomes 2W. After k RTTs cwnd = W₀·2ᵏ, and reaching a window W takes log₂(W) RTTs. The test `testNormalTransmissionSlowStart` checks cwnd = 2ᵏ at t = 10k exactly.

**Congestion Avoidance adds ~1 per RTT.** Each of the ~W ACKs in an RTT adds 1/cwnd:
Σ 1/cwnd ≈ W · (1/W) = 1. It is slightly less than 1, because cwnd grows during the RTT. The test checks 0.85 < Δ ≤ 1.

**Bandwidth-delay product.** A path with bandwidth B (packets/tick) and round-trip propagation RTT₀ holds B·RTT₀ packets "on the wire". Add a queue of Q packets and the path holds B·RTT₀ + Q before something must be dropped. In `aimd_sawtooth` that's 1·10 + 10 = 20, which is exactly where the steady-state losses occur. When cwnd > B·RTT₀, the extra packets sit in the queue: RTT rises (queueing delay) but throughput doesn't. That's why the RTT metric climbs before each loss.

**AIMD sawtooth and average window.** In steady state cwnd oscillates between W/2 and W, so the average is about 3W/4. With one loss per cycle, a cycle lasts W/2 RTTs and sends about (3/8)W² packets. Setting the loss rate p = 1/((3/8)W²) gives W = √(8/(3p)) and the classic Mathis et al. throughput model:

  throughput ≈ (MSS / RTT) · √(3 / (2p)) ≈ 1.22 · MSS / (RTT · √p)

Throughput falls with √p and with RTT, which is why long-RTT flows lose against short ones under Reno.

**Why AIMD converges to fairness (Chiu & Jain, 1989).** Picture two flows' windows as a point (x₁, x₂). Additive increase moves it along a 45° line, keeping the difference x₁ − x₂ constant. Multiplicative decrease moves it toward the origin, halving the difference. Repeated cycles shrink the difference geometrically toward the fairness line x₁ = x₂. MIMD or AIAD would not converge.

**RFC 6298 estimator.** SRTT and RTTVAR are exponentially weighted moving averages with gains 1/8 and 1/4:
SRTT ← (1−α)·SRTT + α·R, RTTVAR ← (1−β)·RTTVAR + β·|SRTT − R|, RTO = SRTT + max(G, 4·RTTVAR).
The 4·RTTVAR term puts the RTO a few deviations above the mean, so ordinary delay jitter rarely causes spurious timeouts. With a constant RTT, RTTVAR decays by ¾ per sample and RTO → SRTT + G. That's why the test with `minRto = 1` converges to about 11 ticks for a 10-tick RTT. The first sample R sets SRTT = R and RTTVAR = R/2, giving RTO = 3R (30 for R = 10, as the test checks).

**Exponential backoff.** After n consecutive timeouts the RTO is RTO₀·2ⁿ (capped at `maxRto`). This keeps a persistently failing path from being flooded. `testTotalLossHitsTickLimit` shows the RTO reaching the cap under 100% loss.

## 5. How each loss-recovery mechanism works

| Mechanism | Detects loss by | Reaction | Cost |
|---|---|---|---|
| **Retransmission timeout** | No new ACK for RTO ticks | ssthresh = base/2, cwnd = 1, RTO doubles, go back to snd_una, Slow Start | At least one RTO of silence, then a slow ramp from cwnd = 1 |
| **Fast Retransmit** | 3 duplicate ACKs | Retransmit snd_una immediately; ssthresh = base/2 | About 1 RTT; needs ≥ 3 later packets to arrive |
| **Fast Recovery (Reno)** | Follows fast retransmit | cwnd = ssthresh + 3; +1 per extra dup ACK; deflate to ssthresh on new ACK | Keeps the ACK clock running instead of collapsing to 1 |

**Why 3?** One or two duplicates are often caused by reordering. Three is the RFC's compromise between reacting quickly and avoiding spurious retransmits. The `reordering` scenario shows the threshold failing: jitter of up to 4 ticks produced 4 spurious fast retransmits with zero loss.

**Why "+3" and why inflate?** Each duplicate ACK means one packet *left* the network (it reached the receiver). Inflating cwnd by one per duplicate keeps `cwnd − flight` roughly constant, so the sender can release one new packet for each one that departs. This is "packet conservation" (Jacobson '88).

**Why does Reno struggle with multiple losses?** It exits Fast Recovery on the first new ACK. If two packets were lost, that ACK is *partial*: it covers the first hole but not the second. Reno deflates, then needs either 3 more duplicate ACKs (another halving; see `consecutive_loss`: ssthresh 15.5 → 7.75) or a timeout. NewReno stays in recovery until `recover` (the highest sequence sent at entry) is ACKed, retransmitting one hole per partial ACK. SACK tells the sender exactly which blocks arrived.

**Go-back-N after timeout.** After an RTO the sender doesn't know which outstanding packets survived, so it retransmits from snd_una as the window allows (`retransmitNext`). If the receiver had buffered later packets, the cumulative ACK jumps over them and `retransmitNext` skips ahead. In the `timeout` scenario, 20, 21 and 22 are resent but 23 isn't.

## 6. Architectural decisions

- **Step-based simulation.** Your original `main()` loop mixed time, I/O and protocol logic. `Simulation::step()` advances exactly one tick, so the CLI runs to completion, the website animates frame by frame, and tests can stop mid-run (e.g. inject loss at tick 25) using the same code.
- **Fixed phase order within a tick.** Determinism needs a defined order. ACKs are processed before sending, so the window reflects every ACK received in the tick. The fast retransmission goes before new data, so the repair isn't stuck behind it.
- **Events as the single source of truth for "what happened".** `Sender`, `Receiver` and `Network` append `Event`s with human-readable messages containing the real numbers. The CLI prints them, the website renders them, and the tests assert on them. The frontend never infers events.
- **Ordered `std::map` for outstanding packets and the receiver buffer.** Erasing everything below a cumulative ACK is a walk from `begin()`. Draining the buffer is `count(expected)`. Finding the oldest outstanding packet for the timer is `begin()`. All are O(log n) or amortized O(1) per packet.
- **One retransmission timer (RFC 6298), not one per packet.** Your original `checkTimeout` already looked only at the oldest packet; this formalizes that. Per-packet timers would fire in a cascade after one loss.
- **Deterministic randomness.** `mt19937`'s output sequence is fixed by the standard, but distribution classes aren't, so `uniform()` scales the raw output. Same seed ⇒ identical run natively and in WebAssembly. The RNG is drawn for every packet whether or not another loss rule fires, so enabling a scripted drop doesn't shift every later random decision.
- **JSON over the WASM boundary instead of Embind or shared memory.** Small, readable, dependency-free, and testable natively. The cost (serializing ~10 KB per tick) is negligible at animation rates.
- **Scenarios in C++, not JavaScript.** The CLI, tests and website load the same presets, so a test result and what users see in the browser cannot drift apart.
- **No frontend framework or chart library.** Fewer dependencies to audit or break, and the page loads instantly as static files.

## 7. How WebAssembly connects C++ to the frontend

1. `build_wasm.sh` runs `emcc` on the engine sources plus `wasm_api.cpp`, with `-sMODULARIZE=1 -sEXPORT_NAME=createSimModule`. That produces `sim.wasm` (the compiled engine) and `sim.js` (a loader that defines `createSimModule()`).
2. `-sEXPORTED_FUNCTIONS=@wasm_exports.txt` keeps the `sim_*` functions from being dead-code-eliminated. `EMSCRIPTEN_KEEPALIVE` on each function does the same in source.
3. In the browser, `engine.js` awaits `createSimModule()`, then wraps each function with `Module.cwrap(name, returnType, argTypes)`. For `'string'` arguments, Emscripten copies the JS string into WASM linear memory. For a `'string'` return, it reads the `const char*` from linear memory with `UTF8ToString`.
4. Returned strings live in `static std::string` buffers inside `wasm_api.cpp`. They stay valid until the next call of the same function, and JS parses them immediately, so no manual `free` is needed.
5. Each animation frame: `sim_step(1)` → `sim_state_json()` (snapshot) → `sim_events_json(n)` and `sim_history_json(n)` (only new items). Packet positions are interpolated between the engine-provided `depart` and `arrive` ticks, so the animation is smooth while the simulation stays discrete.
6. Because the C API is plain C, the same file compiles natively. `testWasmApi` and the native dev bridge exercise exactly the functions the browser calls.

## 8. Race conditions and real-world networking issues

The simulator is single-threaded and fully deterministic. A real TCP stack is not:

- **Timer vs ACK race.** The RTO timer can fire on one CPU while the ACK that would have cancelled it is being processed on another. Kernels serialize per-socket state with a socket lock, and the timer handler re-checks state after taking it (Linux defers to `tcp_write_timer` with the socket owned).
- **Spurious retransmission timeouts.** A delay spike (Wi-Fi retries, routing change, bufferbloat) can exceed the RTO even though nothing was lost. TCP then needlessly collapses cwnd. Remedies: F-RTO (RFC 5682) and Eifel detection (RFC 3522) detect spurious RTOs and undo the reduction. The `fast_recovery` scenario showed a version of this before tuning: a fast retransmission queued behind 40 packets in a deep buffer took longer than the RTO.
- **Retransmission ambiguity.** When an ACK follows a retransmission, it's unclear which copy it acknowledges. Karn's algorithm (implemented) skips those samples; TCP timestamps (RFC 7323) resolve it exactly.
- **Reordering vs loss.** Multipath routing and link-layer retries reorder packets, so dupthresh = 3 causes spurious fast retransmits (shown by the `reordering` scenario). Linux adapts the threshold and uses RACK (RFC 8985), which is time-based.
- **ACK compression and stretch ACKs.** Queued ACKs can arrive in bursts, or one ACK can cover many packets (GRO/LRO, delayed ACKs). This breaks the ACK clock and makes the sender bursty. Pacing (as in BBR or Linux `fq`) spreads sends out.
- **Sequence wrap-around.** 32-bit byte sequence numbers wrap after 4 GiB. Comparisons must use modular arithmetic (`(int32_t)(a - b) < 0`), and at high speed PAWS (timestamps) guards against old duplicates.
- **Receiver-side concurrency.** Interrupt and softirq processing, GRO coalescing, and the application reading the socket buffer concurrently all change rwnd while ACKs are being generated.
- **Middleboxes.** NATs, firewalls and proxies may rewrite windows, strip options, or drop unexpected packets.
- **Fairness and starvation.** Flows with shorter RTTs grab more bandwidth under Reno (throughput ∝ 1/RTT), and a loss-based controller fills every buffer it sees (bufferbloat).

## 9. This simulator vs production TCP

| Aspect | Here | Production (e.g. Linux) |
|---|---|---|
| Units | Packets | Bytes; cwnd in segments of MSS |
| Time | Discrete ticks, batched per tick | Continuous; per-ACK processing; µs timestamps |
| Congestion control | Reno | CUBIC by default; BBR available; pluggable modules |
| Loss detection | 3 dup ACKs + RTO | SACK, RACK-TLP, adaptive reordering threshold, F-RTO |
| Recovery | Reno Fast Recovery | PRR (RFC 6937) with SACK-based recovery |
| ACKs | Every packet, immediately | Delayed ACKs (every 2nd segment or 40 ms), quick-ACK heuristics, GRO stretch ACKs |
| RTO | RFC 6298, min 15 ticks | RFC 6298 with a 200 ms minimum (Linux), timestamps |
| Connection | Always established | 3-way handshake, TIME_WAIT, FIN/RST, keepalive |
| Flow control | Fixed rwnd | Dynamic advertised window, window scaling, auto-tuning |
| Extras | none | ECN, pacing, TSO/GSO, Nagle, TCP Fast Open, PMTU discovery |

## 10. 25 interview questions with answers

**1. What problem does congestion control solve, and how is it different from flow control?**
Flow control stops the sender from overrunning the *receiver's* buffer (rwnd, advertised by the receiver). Congestion control stops the sender from overrunning the *network* (cwnd, inferred by the sender from loss and delay). The sender is limited by min(cwnd, rwnd).

**2. Walk me through Slow Start. Why is it called "slow"?**
cwnd starts small (1 here) and grows by one per ACK, which doubles it every RTT. The growth is exponential; "slow" contrasts with the pre-1988 behavior of sending a full receiver window immediately, which caused congestion collapse.

**3. When does Slow Start end?**
When cwnd ≥ ssthresh (switch to Congestion Avoidance), or on loss (fast retransmit → Fast Recovery, or timeout → restart Slow Start with a lower ssthresh). In my simulator cwnd also stops growing once it reaches rwnd, because growth beyond the binding limit is meaningless.

**4. Derive why Congestion Avoidance grows cwnd by about one packet per RTT.**
Each ACK adds 1/cwnd. With cwnd = W there are about W ACKs per RTT, so the total increase is W · 1/W = 1.

**5. What is AIMD, and why multiplicative decrease rather than additive?**
Additive increase, multiplicative decrease. Chiu and Jain showed AIMD is the combination where competing flows converge to both efficiency and fairness: additive steps keep the difference between flows constant, and multiplicative cuts shrink it. Multiplicative decrease also backs off fast enough to drain a congested queue.

**6. What is a duplicate ACK, and what causes one?**
An ACK whose number equals snd_una while data is outstanding. It is generated when a packet arrives out of order: the receiver repeats the cumulative ACK for the missing packet. Causes include loss of an earlier packet, reordering, or a duplicated packet.

**7. Why does fast retransmit wait for three duplicate ACKs?**
One or two duplicates are commonly caused by reordering. Three makes loss much more likely while still recovering far faster than a timeout. My reordering scenario shows the trade-off: heavy jitter triggered four spurious fast retransmits with no loss at all.

**8. Explain Reno Fast Recovery step by step.**
On the 3rd duplicate: ssthresh = max(FlightSize/2, 2), retransmit the missing segment, cwnd = ssthresh + 3. On each additional duplicate: cwnd += 1, and send new data if the window allows. On the first new ACK: cwnd = ssthresh and enter Congestion Avoidance.

**9. Why inflate cwnd during Fast Recovery?**
Each duplicate ACK proves a packet left the network. Inflating cwnd by one keeps the number of packets in flight roughly constant (packet conservation), so the ACK clock keeps running and new data can flow while the hole is being repaired.

**10. What goes wrong with Reno when two packets in the same window are lost? How does NewReno fix it?**
Reno exits Fast Recovery on the first (partial) ACK, deflates, then needs another three duplicates (a second halving) or a timeout to repair the second loss. NewReno remembers the highest sequence sent when recovery began and stays in recovery until that is ACKed, retransmitting the next hole on each partial ACK. In my `consecutive_loss` scenario Reno halved twice: ssthresh 15.5 → 7.75.

**11. How is the RTO computed?**
RFC 6298: SRTT and RTTVAR are EWMAs of RTT samples (gains 1/8 and 1/4), and RTO = SRTT + max(G, 4·RTTVAR), clamped to a minimum and maximum. Before any sample a conservative initial RTO is used. Each timeout doubles the RTO.

**12. What is Karn's algorithm, and why is it needed?**
Don't take RTT samples from retransmitted segments. If an ACK arrives after a retransmission, you can't tell whether it acknowledges the original or the copy, so the sample could be far too small or too large. I track `retransmitted` per outstanding packet and skip the sample whenever an ACK covers *any* retransmitted packet. My first version only checked the newest packet the ACK covered, so after a fast retransmit it sampled a 20-tick "RTT" (the repair wait) on a 10-tick path and inflated the RTO from 15 to 22. A regression test now asserts every sample in that scenario is exactly 10.

**13. Why does a timeout reduce cwnd to 1 while fast retransmit only halves it?**
A timeout means the ACK clock stopped: nothing is getting through, which signals severe congestion or a path failure. Duplicate ACKs prove later packets are still being delivered, so the network is congested but working, and halving is enough.

**14. When can fast retransmit not help?**
When fewer than three packets after the lost one reach the receiver: a small window, loss at the end of a transfer, or several consecutive losses. My `timeout` scenario uses rwnd = 4 and drops 20, 21 and 22, so only one duplicate ACK comes back and the RTO has to fire.

**15. What is the bandwidth-delay product, and why does it matter?**
Bandwidth × RTT: the number of packets needed in flight to keep the link fully used. A window smaller than the BDP underuses the link; larger than BDP + buffer causes drops. In the sawtooth scenario BDP = 10 and the queue is 10, and losses recur exactly when cwnd reaches 20.

**16. What is bufferbloat?**
Oversized buffers let a loss-based controller like Reno keep the queue full. Throughput doesn't improve, but latency grows a lot for everyone sharing the link. In my bottleneck scenario the RTT rises from 10 to about 20 ticks before each loss. Fixes are AQM (CoDel, FQ-CoDel) and delay- or model-based controllers like BBR.

**17. How would you make this simulator deterministic, and why does it matter?**
Seeded `mt19937`, a fixed per-tick phase order, and no dependence on wall-clock time or hash-map iteration order. I also avoided `std::uniform_real_distribution`, which is implementation-defined, so native and WebAssembly runs match. Determinism makes tests reproducible and lets a scenario show exactly the same behavior every time.

**18. Why model the simulation as discrete steps instead of a loop that runs to completion?**
The same engine can then run to completion (CLI, tests), be single-stepped (debugging, the Step button), or be driven by an animation loop (browser) without threads. It also gives a clean place to inject actions such as manual loss between ticks.

**19. How does your frontend get data from C++?**
Emscripten compiles the engine plus a C API to WebAssembly. JavaScript calls the functions via `cwrap`; state, new events and new history samples come back as JSON strings that JS parses. The frontend only renders. Packet positions are interpolated between engine-provided depart and arrive ticks.

**20. Why use JSON across the WASM boundary instead of sharing memory directly?**
Simplicity, debuggability, and the ability to test the identical API natively. Reading structs out of linear memory would be faster but couples JS to C++ memory layout. At about 60 calls per second with small payloads, serialization cost is negligible. If profiling showed it mattered, I'd switch the hot path (packet positions) to typed arrays over a shared buffer.

**21. How did you test something whose output is a time series?**
Three layers. Unit tests on Sender and Receiver with hand-computed expectations (e.g. three dup ACKs with 7 outstanding → ssthresh 3.5, cwnd 6.5). Scenario tests asserting properties derived from theory (cwnd = 2ᵏ after k RTTs, about +1 per RTT in CA, RTO = 30 after the first sample). And a randomized test (300 runs across seeds, loss rates, jitter and bottlenecks) checking invariants every tick, such as snd_una ≤ snd_nxt, receiver.expected ≥ snd_una, and transmissions = packets + retransmissions, plus complete in-order delivery.

**22. Tell me about a bug you found.**
After a second loss detected immediately after Fast Recovery, ssthresh came out *larger* than before, because FlightSize had grown during cwnd inflation and cwnd jumped from 15.5 to 24.5 after a loss. A related bug: an RTO firing during Fast Recovery raised ssthresh from 20.5 to 26. I fixed both by computing the reduction from min(cwnd, FlightSize) and by not reducing ssthresh twice for the same loss event, which matches Linux's behavior. Tests cover both.

**23. How would you add SACK?**
The receiver would report up to 3–4 blocks of out-of-order data it holds; it already has the buffer as a sorted map, so it can emit contiguous ranges. The sender keeps a scoreboard marking SACKed packets, estimates the pipe as outstanding − SACKed − presumed lost, and retransmits only real holes during recovery (RFC 6675). Go-back-N after a timeout would also skip SACKed packets.

**24. How does CUBIC differ from Reno?**
CUBIC grows cwnd as a cubic function of *time since the last loss*, not per ACK: W(t) = C(t − K)³ + W_max. It's concave approaching the previous maximum W_max, then convex beyond it. This makes growth independent of RTT (fairer between flows with different RTTs) and much faster on high-BDP paths. It uses β = 0.7 instead of 0.5. I'd add it as an alternative class behind a congestion-control interface.

**25. What would change if this were a real network stack?**
Byte-based sequence numbers with wrap-around arithmetic, a handshake and teardown, delayed ACKs, timers driven by a real clock with per-socket locking, retransmission queues holding real buffers, SACK and RACK, pacing, window scaling, and handling of hostile or buggy peers (validating ACK numbers, guarding against optimistic ACK attacks). The congestion-control state machine itself would transfer almost directly.

## 11. Summary of changes to the original implementation

Your original code (commit `dc5c1fb`) had: `Packet{sequenceNumber, size}`; a `Receiver` with cumulative ACKs and out-of-order buffering; a `Sender` with `createPacket`, `retransmitPacket`, `trackPacket`, `checkTimeout`, an outstanding map, cwnd/ssthresh with Slow Start and Congestion Avoidance increments, and `canSend` using min(cwnd, window); and a `main` loop with one hard-coded loss of packet 2 and a fixed RTO of 5.

| File | Change |
|---|---|
| `Packet.h` | Kept fields; added default values, `isRetransmission`, and an `Ack` struct |
| `Receiver.h/.cpp` | Kept the algorithm (`expectedSequence`, `std::map` buffer, drain loop, return value). Added counters, `reset()`, and event output in place of `cout`. Fixed the "Recieved" typo. Detects already-buffered duplicates |
| `Sender.h` | Kept `nextSequence`, `windowSize`, `lastAcked`, `retransmissionTimeout`, `createPacket`, `retransmitPacket`, `trackPacket`, `checkTimeout`, `canSend`, `getCongestionWindow`, private `getPacket`, the `outstandingPackets` struct (now with a `retransmitted` flag) and the `outstandingPacks` map. Added the congestion state machine, duplicate-ACK tracking, fast retransmit/recovery, RFC 6298 estimator, single retransmission timer, go-back-N, statistics, config and accessors |
| `Sender.cpp` | `receiveAck` gained duplicate-ACK, Fast Recovery and RTT-sampling branches; growth now stops at rwnd. `checkTimeout` now applies the timeout reaction (previously it only reported the sequence number) and uses `>=` so the timer expires after exactly RTO ticks. `canSend` adds the go-back and "data remaining" checks and keeps your min(cwnd, window) rule |
| `Network.cpp` | Was empty. Now holds the `Network` class (queue, latency, jitter, loss, ACK path) |
| `main.cpp` | Your loop's logic moved into `Simulation::step()`. This also fixed a bug: the `continue` after dropping packet 2 skipped `currentTime++`, so time didn't advance on that iteration. `main` is now a CLI with scenarios and options |
| Style | All new code follows your conventions: `using namespace std;` after the includes, `};` after function bodies and if/while/for blocks, blank lines separating logical steps (after guards, around loops, before `return`), `public:` indented inside classes, camelCase names |
| New | `Event.h/.cpp`, `Simulation.h/.cpp`, `Scenarios.h/.cpp`, `wasm_api.cpp`, `tests/test_simulation.cpp`, `tools/`, `web/`, `Makefile`, `build_wasm.sh/.bat`, `wasm_exports.txt`, GitHub Actions workflow, `.gitignore`, README, this guide |
| Not changed | `.vscode/c_cpp_properties.json` and `.gitattributes`. The old binaries `simulator` / `simulator.exe` are left in place; `.gitignore` now ignores build outputs, but you may want to `git rm --cached` them |

Bugs found by testing during development (all fixed, with tests):
1. ssthresh could *increase* on a loss detected right after Fast Recovery (FlightSize inflated) → reduction based on min(cwnd, FlightSize).
2. A timeout during Fast Recovery raised ssthresh using the inflated cwnd → ssthresh is kept when the RTO belongs to the loss already being recovered.
3. Karn's algorithm only checked the newest ACKed packet, so a cumulative ACK that also covered a retransmission produced an inflated RTT sample (20 ticks on a 10-tick path) → no sample when any covered packet was retransmitted.
4. The original simulation loop didn't advance time on the iteration that dropped a packet.
