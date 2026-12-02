// Test suite for the TCP congestion control simulator.
// Build and run: make test
//
// Expected values are derived from the algorithms (RFC 5681 / RFC 6298 as
// implemented here), not copied from simulator output.

#include <cmath>
#include <cstdio>
#include <cstring>
#include <functional>
#include <string>
#include <vector>
#include "Simulation.h"
#include "Scenarios.h"

using namespace std;

// wasm_api.cpp, compiled natively
extern "C" {
int sim_load_scenario(const char *id);
int sim_step(int count);
int sim_is_complete();
int sim_event_count();
void sim_inject_loss();
void sim_set_config(int, double, int, int, int, int, double, double, int, int, int, unsigned int);
const char *sim_state_json();
const char *sim_events_json(int);
const char *sim_config_json();
const char *sim_scenarios_json();
const char *sim_history_json(int);
void sim_clear_scripted_drops();
}

namespace {

int checksRun = 0;
int checksFailed = 0;
string currentTest;

#define CHECK(cond)                                                                          \
    do {                                                                                     \
        checksRun++;                                                                         \
        if (!(cond)) {                                                                       \
            checksFailed++;                                                                  \
            printf("    FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond);                  \
        }                                                                                    \
    } while (0)

#define CHECK_NEAR(a, b, tol)                                                                \
    do {                                                                                     \
        checksRun++;                                                                         \
        double _a = (a), _b = (b);                                                           \
        if (fabs(_a - _b) > (tol)) {                                                    \
            checksFailed++;                                                                  \
            printf("    FAIL %s:%d  %s = %g, expected %g\n", __FILE__, __LINE__, #a, _a, _b); \
        }                                                                                    \
    } while (0)

SimulationConfig scenario(const char *id) { return findScenario(id)->config; }

vector<Event> eventsOf(const Simulation &s, EventType type) {
    vector<Event> out;

    for (const Event &e : s.getEvents())
        if (e.type == type) out.push_back(e);

    return out;
};

const Sample &sampleAt(const Simulation &s, int tick) { return s.getHistory().at(tick); }

// ---------------------------------------------------------------- Receiver

void testReceiverInOrder() {
    Receiver r;

    for (int i = 0; i < 5; i++) CHECK(r.receivePacket(Packet{i, 1024, false}) == i + 1);
    CHECK(r.deliveredCount == 5);
    CHECK(r.buffer.empty());
};

void testReceiverOutOfOrderBufferAndDrain() {
    Receiver r;
    CHECK(r.receivePacket(Packet{0}) == 1);
    CHECK(r.receivePacket(Packet{2}) == 1); // gap at 1: duplicate ACK 1
    CHECK(r.receivePacket(Packet{3}) == 1);
    CHECK(r.buffer.size() == 2);
    CHECK(r.receivePacket(Packet{1}) == 4); // fills gap, drains 2 and 3
    CHECK(r.buffer.empty());
    CHECK(r.deliveredCount == 4);
};

void testReceiverDuplicates() {
    Receiver r;

    r.receivePacket(Packet{0});
    CHECK(r.receivePacket(Packet{0}) == 1);
    CHECK(r.duplicateCount == 1);
    CHECK(r.deliveredCount == 1);
};

// ------------------------------------------------------------------ Sender

void testSenderWindowLimits() {
    SenderConfig cfg;

    cfg.initialCwnd = 1;
    cfg.windowSize = 4;

    Sender s(cfg);
    CHECK(s.canSend());
    s.sendNext(0);
    CHECK(!s.canSend()); // cwnd 1

    cfg.initialCwnd = 10;
    s.reset(cfg);

    int sent = 0;

    while (s.canSend()) { s.sendNext(0); sent++; }
    CHECK(sent == 4); // limited by receiver window
    CHECK(s.effectiveWindow() == 4);
};

void testSenderTripleDupAck() {
    SenderConfig cfg;

    cfg.initialCwnd = 8;
    cfg.initialSsthresh = 64;

    Sender s(cfg);

    for (int i = 0; i < 8; i++) s.sendNext(0);
    s.receiveAck(1, 10);                     // new ACK, cwnd 8 -> 9 (slow start)
    CHECK_NEAR(s.getCongestionWindow(), 9, 1e-9);
    s.receiveAck(1, 11);
    s.receiveAck(1, 11);
    CHECK(!s.hasFastRetransmit());           // only 2 duplicates
    CHECK(s.getState() == CongestionState::SlowStart);
    s.receiveAck(1, 11);                     // third duplicate
    CHECK(s.hasFastRetransmit());
    CHECK(s.getState() == CongestionState::FastRecovery);
    // flight = 7 (packets 1..7), cwnd 9 -> base 7, ssthresh 3.5, cwnd 6.5
    CHECK_NEAR(s.getSlowStartThreshold(), 3.5, 1e-9);
    CHECK_NEAR(s.getCongestionWindow(), 6.5, 1e-9);
    Packet p = s.takeFastRetransmit(11);
    CHECK(p.sequenceNumber == 1 && p.isRetransmission);
    s.receiveAck(1, 12);                     // 4th duplicate inflates
    CHECK_NEAR(s.getCongestionWindow(), 7.5, 1e-9);
    s.receiveAck(8, 20);                     // new ACK ends recovery
    CHECK(s.getState() == CongestionState::CongestionAvoidance);
    CHECK_NEAR(s.getCongestionWindow(), 3.5, 1e-9);
};

void testSenderTimeoutReaction() {
    SenderConfig cfg;

    cfg.initialCwnd = 4;
    cfg.initialRto = 20;
    cfg.adaptiveRto = false;

    Sender s(cfg);

    for (int i = 0; i < 4; i++) s.sendNext(0);
    CHECK(s.checkTimeout(19) == -1);
    CHECK(s.checkTimeout(20) == 0);          // expires after RTO ticks
    CHECK_NEAR(s.getCongestionWindow(), 1, 1e-9);
    CHECK_NEAR(s.getSlowStartThreshold(), 2, 1e-9); // max(4/2, 2)
    CHECK(s.retransmissionTimeout == 40);    // exponential backoff
    CHECK(s.getState() == CongestionState::SlowStart);
    CHECK(s.inGoBack());
    CHECK(s.canSend());
    Packet p = s.sendNext(20);
    CHECK(p.sequenceNumber == 0 && p.isRetransmission);
    CHECK(!s.canSend());                     // cwnd 1
    CHECK(s.checkTimeout(59) == -1);
    CHECK(s.checkTimeout(60) == 0);          // second timeout after backed-off RTO
    CHECK(s.retransmissionTimeout == 80);
    CHECK_NEAR(s.getSlowStartThreshold(), 2, 1e-9); // held on repeated timeout
};

// -------------------------------------------------------------- Scenarios

void testNormalTransmissionSlowStart() {
    Simulation sim(scenario("slow_start"));

    sim.run();

    const int rtt = 2 * sim.getConfig().network.latency;
    CHECK(sim.isComplete());
    CHECK(sim.getSender().retransmissions == 0);
    CHECK(sim.getNetwork().droppedPackets == 0);
    CHECK(sim.getReceiver().deliveredCount == 64);

    // cwnd doubles once per RTT: 1, 2, 4, 8, 16, 32, then 64 (= rwnd).
    for (int k = 0; k <= 6; k++) CHECK_NEAR(sampleAt(sim, k * rtt).cwnd, pow(2.0, k), 1e-9);
    // Measured RTT equals two one-way latencies with no queueing.
    CHECK_NEAR(sim.getSender().getSmoothedRtt(), rtt, 1e-9);
};

void testCongestionAvoidanceAdditiveIncrease() {
    Simulation sim(scenario("congestion_avoidance"));

    sim.run();
    CHECK(sim.isComplete());
    const int rtt = 2 * sim.getConfig().network.latency;
    // Slow start reaches ssthresh 8 after 3 RTTs.
    CHECK_NEAR(sampleAt(sim, 3 * rtt).cwnd, 8, 1e-9);
    CHECK(sampleAt(sim, 3 * rtt).state == CongestionState::CongestionAvoidance);

    // Then roughly +1 packet per RTT (sum of 1/cwnd over cwnd ACKs).
    for (int k = 3; k < 10; k++) {
        double delta = sampleAt(sim, (k + 1) * rtt).cwnd - sampleAt(sim, k * rtt).cwnd;
        CHECK(delta > 0.85 && delta <= 1.0 + 1e-9);
    };
};

void testFastRetransmitScenario() {
    Simulation sim(scenario("fast_retransmit"));

    sim.run();

    const Sender &s = sim.getSender();
    CHECK(sim.isComplete());
    CHECK(s.fastRetransmits == 1);
    CHECK(s.timeouts == 0);
    CHECK(s.retransmissions == 1);
    auto fr = eventsOf(sim, EventType::FastRetransmit);
    CHECK(fr.size() == 1);
    CHECK(fr[0].sequence == 20);
    // Retransmission happens in the same tick as the third duplicate ACK.
    auto retx = eventsOf(sim, EventType::PacketRetransmitted);
    CHECK(retx.size() == 1 && retx[0].sequence == 20 && retx[0].tick == fr[0].tick);
    // Packets 15..30 were sent at tick 40 (cwnd 16). At tick 50 ACKs for
    // 15..19 arrive, then duplicates of ACK 20: 11 packets (20..30) remain
    // outstanding and cwnd > 11, so ssthresh = 11 / 2 = 5.5.
    CHECK(fr[0].tick == 50);
    CHECK_NEAR(fr[0].after, 5.5, 1e-9);
    // Window after fast retransmit is ssthresh + 3.
    bool sawDecrease = false;

    for (const Event &e : eventsOf(sim, EventType::CwndChange))
        if (e.major && e.tick == fr[0].tick) { CHECK_NEAR(e.after, fr[0].after + 3, 1e-9); sawDecrease = true; }

    CHECK(sawDecrease);
};

// Karn's algorithm: ACK 31 covers the retransmitted packet 20, so it must not
// produce an RTT sample (packet 30's apparent RTT would include the repair
// wait). With no queueing every valid sample equals 2 x latency.
void testKarnSkipsAmbiguousAcks() {
    Simulation sim(scenario("fast_retransmit"));
    const int rtt = 2 * sim.getConfig().network.latency;
    bool allExact = true;

    while (sim.step()) {
        int sample = sim.getSender().getLastRttSample();

        if (sample != -1 && sample != rtt) allExact = false;
    };

    CHECK(sim.isComplete());
    CHECK(allExact);
    CHECK_NEAR(sim.getSender().getSmoothedRtt(), rtt, 1e-9);
};

void testFastRecoveryInflationAndDeflation() {
    Simulation sim(scenario("fast_recovery"));

    sim.run();
    CHECK(sim.isComplete());
    CHECK(sim.getSender().timeouts == 0);
    auto fr = eventsOf(sim, EventType::FastRetransmit);
    CHECK(fr.size() == 1);
    double ssthresh = fr[0].after;
    int enter = fr[0].tick, exit = -1;

    for (const Event &e : eventsOf(sim, EventType::StateChange))
        if (e.tick >= enter && e.before == (int)CongestionState::FastRecovery) { exit = e.tick; break; }

    CHECK(exit > enter);
    // Every CwndChange strictly inside recovery is a +1 inflation.
    int inflations = 0;
    bool deflated = false;
    bool afterEntry = false;

    for (const Event &e : eventsOf(sim, EventType::CwndChange)) {
        if (e.tick < enter || e.tick > exit) continue;

        if (!afterEntry) { if (e.major) afterEntry = true; continue; } // skip the ssthresh+3 step
        if (!e.major) { CHECK_NEAR(e.after - e.before, 1.0, 1e-9); inflations++; }
        else { CHECK_NEAR(e.after, ssthresh, 1e-9); deflated = true; break; }
    };

    CHECK(inflations > 0);
    CHECK(deflated);
    // Inflation lets new data leave during recovery.
    // (Compared by position in the event log: several things happen per tick.)
    int newDuringRecovery = 0;
    bool inRecovery = false;

    for (const Event &e : sim.getEvents()) {
        if (e.type == EventType::FastRetransmit) inRecovery = true;
        if (e.type == EventType::StateChange && e.before == (int)CongestionState::FastRecovery) break;

        if (inRecovery && e.type == EventType::PacketSent) newDuringRecovery++;
    };

    CHECK(newDuringRecovery > 0);
};

void testTimeoutRecovery() {
    Simulation sim(scenario("timeout"));

    sim.run();

    const Sender &s = sim.getSender();
    CHECK(sim.isComplete());
    CHECK(s.timeouts == 1);
    CHECK(s.fastRetransmits == 0);           // only one duplicate ACK was available
    auto to = eventsOf(sim, EventType::Timeout);
    CHECK(to.size() == 1 && to[0].sequence == 20);
    CHECK_NEAR(to[0].after, 2.0, 1e-9);      // ssthresh = max(4 / 2, 2)
    CHECK_NEAR(sampleAt(sim, to[0].tick).cwnd, 1.0, 1e-9);
    CHECK(sampleAt(sim, to[0].tick).rto == 2 * sampleAt(sim, to[0].tick - 1).rto);
    // Lost packets 20-22 are resent; 23 was buffered and is never resent.
    auto retx = eventsOf(sim, EventType::PacketRetransmitted);
    CHECK(retx.size() == 3);

    for (const Event &e : retx) CHECK(e.sequence >= 20 && e.sequence <= 22);
    // Karn's algorithm: the ACK that covers retransmitted packet 20 yields no RTT sample.
    int ackTick = to[0].tick + 2 * sim.getConfig().network.latency;

    for (const Event &e : eventsOf(sim, EventType::RttSample)) CHECK(e.tick != ackTick);
};

void testConsecutiveLoss() {
    Simulation sim(scenario("consecutive_loss"));

    sim.run();
    CHECK(sim.isComplete());
    CHECK(sim.getReceiver().deliveredCount == 100);
    auto fr = eventsOf(sim, EventType::FastRetransmit);
    CHECK(fr.size() == 2);
    // Reno halves twice for two losses in one window.
    CHECK(fr.size() == 2 && fr[1].after < fr[0].after);
};

void testOutOfOrderDelivery() {
    Simulation sim(scenario("reordering"));

    sim.run();
    CHECK(sim.isComplete());
    CHECK(sim.getNetwork().droppedPackets == 0);
    CHECK(!eventsOf(sim, EventType::PacketBuffered).empty());
    CHECK(sim.getReceiver().deliveredCount == 120);
    CHECK(sim.getReceiver().buffer.empty());
};

void testAimdSawtooth() {
    Simulation sim(scenario("aimd_sawtooth"));

    sim.run();
    CHECK(sim.isComplete());
    const Network &n = sim.getNetwork();
    CHECK(n.droppedPackets > 0);
    CHECK(n.queueDrops == n.droppedPackets); // every loss is congestion loss
    int decreases = 0;

    for (const Event &e : eventsOf(sim, EventType::CwndChange))
        if (e.major && e.after < e.before) decreases++;

    CHECK(decreases >= 3);

    // Additive increase between losses never exceeds +1 per ACK.
    for (const Event &e : eventsOf(sim, EventType::CwndChange))
        if (!e.major) CHECK(e.after - e.before <= 1.0 + 1e-9);
};

void testManualLossInjection() {
    SimulationConfig cfg = scenario("slow_start");
    Simulation sim(cfg);

    for (int i = 0; i < 25; i++) sim.step();
    sim.injectLoss();
    sim.run();
    CHECK(sim.isComplete());
    CHECK(sim.getNetwork().droppedPackets == 1);
    CHECK(sim.getSender().retransmissions >= 1);
};

void testRtoEstimator() {
    Simulation sim(scenario("slow_start"));

    sim.run();

    auto samples = eventsOf(sim, EventType::RttSample);
    CHECK(!samples.empty());
    // First sample R=10: SRTT=10, RTTVAR=5, RTO = 10 + 4*5 = 30.
    CHECK(samples[0].after == 30);
    // Constant RTT: RTTVAR decays, RTO falls to the configured minimum 15.
    CHECK(sim.getSender().retransmissionTimeout == 15);

    SimulationConfig cfg = scenario("slow_start");

    cfg.sender.minRto = 1;

    Simulation sim2(cfg);

    sim2.run();
    // With no floor RTO approaches SRTT + G = 11.
    CHECK(sim2.getSender().retransmissionTimeout <= 13);
    CHECK(sim2.getSender().retransmissionTimeout >= 11);
};

void testFixedRto() {
    SimulationConfig cfg = scenario("timeout");

    cfg.sender.adaptiveRto = false;
    cfg.sender.initialRto = 25;

    Simulation sim(cfg);

    sim.run();
    CHECK(sim.isComplete());

    for (const Sample &s : sim.getHistory()) CHECK(s.rto == 25 || s.rto == 50);
    CHECK(sim.getSender().retransmissionTimeout == 25); // backoff undone after recovery
};

void testDeterminism() {
    SimulationConfig cfg = scenario("random_loss");
    Simulation a(cfg), b(cfg);

    a.run();
    b.run();
    CHECK(a.getEvents().size() == b.getEvents().size());
    bool same = a.getEvents().size() == b.getEvents().size();

    for (size_t i = 0; same && i < a.getEvents().size(); i++)
        same = a.getEvents()[i].message == b.getEvents()[i].message && a.getEvents()[i].tick == b.getEvents()[i].tick;

    CHECK(same);
    cfg.network.seed = 8;

    Simulation c(cfg);

    c.run();
    CHECK(c.getSender().packetsSent != a.getSender().packetsSent ||
          c.currentTick() != a.currentTick());
};

void testTotalLossHitsTickLimit() {
    SimulationConfig cfg = scenario("slow_start");

    cfg.network.lossProbability = 1.0;
    cfg.maxTicks = 3000;

    Simulation sim(cfg);

    sim.run();
    CHECK(!sim.isComplete());
    CHECK(sim.hitTickLimit());
    CHECK(sim.getSender().retransmissionTimeout == cfg.sender.maxRto); // backed off to the cap
    CHECK(sim.getReceiver().deliveredCount == 0);
};

// Randomised stress test: many seeds and loss rates, checking invariants
// every tick and correct, complete, in-order delivery at the end.
void testRandomisedInvariants() {
    int runs = 0, completed = 0;

    const double losses[] = {0.0, 0.01, 0.05, 0.1, 0.2};

    for (unsigned seed = 1; seed <= 60; seed++) {
        for (double loss : losses) {
            SimulationConfig cfg;

            cfg.sender.totalPackets = 150;
            cfg.sender.initialSsthresh = 2 + seed % 40;
            cfg.sender.windowSize = 4 + seed % 50;
            cfg.network.lossProbability = loss;
            cfg.network.jitter = seed % 4;
            cfg.network.bandwidth = seed % 3;
            cfg.network.queueCapacity = (seed % 3) ? 5 + seed % 10 : 0;
            cfg.network.seed = seed;
            cfg.maxTicks = 60000;

            Simulation sim(cfg);
            bool ok = true;

            while (sim.step()) {
                const Sender &s = sim.getSender();
                const Receiver &r = sim.getReceiver();

                ok = ok && s.lastAcked <= s.nextSequence;
                ok = ok && s.nextSequence <= cfg.sender.totalPackets;
                ok = ok && r.expectedSequence >= s.lastAcked;
                ok = ok && r.expectedSequence <= cfg.sender.totalPackets;
                ok = ok && s.getCongestionWindow() >= 1.0;
                ok = ok && s.getSlowStartThreshold() >= 2.0;
                ok = ok && (int)s.outstanding().size() == s.outstandingCount();
                ok = ok && s.retransmissionTimeout >= 1 && s.retransmissionTimeout <= cfg.sender.maxRto;
            };

            runs++;

            const Sender &s = sim.getSender();

            ok = ok && sim.isComplete();
            ok = ok && sim.getReceiver().deliveredCount == cfg.sender.totalPackets;
            ok = ok && s.packetsSent == cfg.sender.totalPackets + s.retransmissions;

            if (!ok)
                printf("    invariant failure: seed %u loss %.2f (tick %d)\n", seed, loss, sim.currentTick());

            CHECK(ok);

            if (sim.isComplete()) completed++;
        };
    };

    printf("    %d/%d randomised runs completed with correct delivery\n", completed, runs);
};

// ----------------------------------------------------------------- C API

void testWasmApi() {
    CHECK(sim_load_scenario("fast_retransmit") == 1);
    CHECK(sim_load_scenario("does_not_exist") == 0);
    CHECK(sim_load_scenario("fast_retransmit") == 1);
    int steps = sim_step(100000);
    CHECK(steps > 0);
    CHECK(sim_is_complete() == 1);
    CHECK(sim_step(1) == 0);                 // finished runs do not advance

    // Same result as running the Simulation class directly.
    Simulation direct(scenario("fast_retransmit"));

    direct.run();
    CHECK(sim_event_count() == (int)direct.getEvents().size());

    string state = sim_state_json();
    CHECK(state.front() == '{' && state.back() == '}');
    CHECK(state.find("\"complete\":true") != string::npos);
    string events = sim_events_json(sim_event_count() - 1);
    CHECK(events.find("TRANSFER_COMPLETE") != string::npos);
    CHECK(string(sim_events_json(sim_event_count())) == "[]");

    sim_clear_scripted_drops();
    sim_set_config(50, 2.0, 0, -1, 0, 0, 0.5, 1, 0, 0, 1, 9); // out-of-range values are clamped
    string cfg = sim_config_json();
    CHECK(cfg.find("\"lossProbability\":1") != string::npos);
    CHECK(cfg.find("\"latency\":1") != string::npos);
    CHECK(cfg.find("\"initialSsthresh\":2") != string::npos);

    sim_set_config(30, 0, 5, 0, 0, 0, 1, 32, 64, 30, 1, 1);
    sim_step(15);
    sim_inject_loss();
    sim_step(100000);
    CHECK(sim_is_complete() == 1);
    CHECK(string(sim_state_json()).find("\"dropped\":1") != string::npos);

    // History rows: [tick, cwnd, ssthresh, effWnd, flight, throughput, rto, lastAcked, delivered, queue, state]
    string history = sim_history_json(0);
    CHECK(history.rfind("[[0,", 0) == 0);
    CHECK(string(sim_history_json(1000000)) == "[]");

    // Scripted drops survive parameter changes until explicitly cleared.
    sim_load_scenario("fast_retransmit");
    sim_set_config(60, 0, 5, 0, 0, 0, 1, 16, 64, 30, 1, 42);
    CHECK(string(sim_config_json()).find("\"scriptedDrops\":[20]") != string::npos);
    sim_clear_scripted_drops();
    CHECK(string(sim_config_json()).find("\"scriptedDrops\":[]") != string::npos);
    sim_step(100000);
    CHECK(string(sim_state_json()).find("\"retransmissions\":0") != string::npos);

    string scenarios = sim_scenarios_json();

    for (const Scenario &s : allScenarios()) CHECK(scenarios.find("\"" + s.id + "\"") != string::npos);
};

struct TestCase { const char *name; function<void()> fn; };

} // namespace

int main() {
    vector<TestCase> tests = {
        {"receiver: in-order delivery", testReceiverInOrder},
        {"receiver: out-of-order buffering and drain", testReceiverOutOfOrderBufferAndDrain},
        {"receiver: duplicate packets", testReceiverDuplicates},
        {"sender: cwnd and receiver window limits", testSenderWindowLimits},
        {"sender: triple duplicate ACK, inflation, deflation", testSenderTripleDupAck},
        {"sender: timeout reaction and backoff", testSenderTimeoutReaction},
        {"normal transmission / slow start doubling", testNormalTransmissionSlowStart},
        {"congestion avoidance additive increase", testCongestionAvoidanceAdditiveIncrease},
        {"isolated loss: fast retransmit", testFastRetransmitScenario},
        {"Karn's algorithm skips ACKs covering retransmissions", testKarnSkipsAmbiguousAcks},
        {"fast recovery inflation and deflation", testFastRecoveryInflationAndDeflation},
        {"timeout recovery, go-back-N, Karn", testTimeoutRecovery},
        {"consecutive packet loss", testConsecutiveLoss},
        {"out-of-order delivery", testOutOfOrderDelivery},
        {"AIMD sawtooth at a bottleneck", testAimdSawtooth},
        {"manual loss injection", testManualLossInjection},
        {"RFC 6298 RTO estimator", testRtoEstimator},
        {"fixed RTO mode", testFixedRto},
        {"determinism by seed", testDeterminism},
        {"100% loss stops at tick limit", testTotalLossHitsTickLimit},
        {"randomised invariants (300 runs)", testRandomisedInvariants},
        {"WebAssembly C API (native build)", testWasmApi},
    };

    int failedTests = 0;

    for (const TestCase &t : tests) {
        int before = checksFailed;

        t.fn();

        bool pass = checksFailed == before;

        if (!pass) failedTests++;

        printf("[%s] %s\n", pass ? "PASS" : "FAIL", t.name);
    };

    printf("\n%zu tests, %d failed; %d checks, %d failed\n", tests.size(), failedTests, checksRun, checksFailed);

    return failedTests == 0 ? 0 : 1;
};
