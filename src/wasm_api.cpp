// C interface between the simulation engine and the browser.
//
// Compiled with Emscripten these functions are exported to JavaScript
// (see wasm_exports.txt and build_wasm.sh). They also compile natively, which
// is how the test suite and the local native bridge exercise exactly the same
// code paths the website uses.
//
// Data crosses the boundary as JSON strings. Returned `const char *` pointers
// stay valid until the next call of the same function.

#include <cstdio>
#include <string>
#include "Simulation.h"
#include "Scenarios.h"

#ifdef __EMSCRIPTEN__
#include <emscripten/emscripten.h>
#define API extern "C" EMSCRIPTEN_KEEPALIVE
#else
#define API extern "C"
#endif

using namespace std;

namespace {

Simulation &sim() {
    static Simulation instance;

    return instance;
};

SimulationConfig &currentConfig() {
    static SimulationConfig config = findScenario("slow_start")->config;

    return config;
};

// Minimal JSON writer: enough for flat objects/arrays of numbers and strings.
class Json {
    public:
        string out;
        bool needComma = false;

        void sep() { if (needComma) out += ','; needComma = false; }
        void key(const char *k) { sep(); out += '"'; out += k; out += "\":"; }
        void beginObj() { sep(); out += '{'; }
        void endObj() { out += '}'; needComma = true; }
        void beginArr() { sep(); out += '['; }
        void endArr() { out += ']'; needComma = true; }
        void num(double v) {
            sep();
            char buf[40];
            snprintf(buf, sizeof(buf), "%.6g", v);
            out += buf;
            needComma = true;
        }
        void integer(long long v) { sep(); out += to_string(v); needComma = true; }
        void boolean(bool v) { sep(); out += v ? "true" : "false"; needComma = true; }
        void str(const string &s) {
            sep();
            out += '"';

            for (char c : s) {
                switch (c) {
                    case '"': out += "\\\""; break;
                    case '\\': out += "\\\\"; break;
                    case '\n': out += "\\n"; break;
                    case '\t': out += "\\t"; break;
                    default:
                        if (static_cast<unsigned char>(c) < 0x20) {
                            char buf[8];
                            snprintf(buf, sizeof(buf), "\\u%04x", c);
                            out += buf;
                        } else {
                            out += c;
                        };
                }
            };

            out += '"';
            needComma = true;
        }
        void kNum(const char *k, double v) { key(k); num(v); }
        void kInt(const char *k, long long v) { key(k); integer(v); }
        void kBool(const char *k, bool v) { key(k); boolean(v); }
        void kStr(const char *k, const string &v) { key(k); str(v); }
};

void writeConfig(Json &j, const SimulationConfig &c) {
    j.beginObj();
    j.kInt("totalPackets", c.sender.totalPackets);
    j.kNum("lossProbability", c.network.lossProbability);
    j.kInt("latency", c.network.latency);
    j.kInt("jitter", c.network.jitter);
    j.kInt("bandwidth", c.network.bandwidth);
    j.kInt("queueCapacity", c.network.queueCapacity);
    j.kNum("initialCwnd", c.sender.initialCwnd);
    j.kNum("initialSsthresh", c.sender.initialSsthresh);
    j.kInt("windowSize", c.sender.windowSize);
    j.kInt("initialRto", c.sender.initialRto);
    j.kInt("minRto", c.sender.minRto);
    j.kInt("maxRto", c.sender.maxRto);
    j.kBool("adaptiveRto", c.sender.adaptiveRto);
    j.kInt("seed", c.network.seed);
    j.key("scriptedDrops");
    j.beginArr();

    for (int s : c.network.scriptedDrops) j.integer(s);
    j.endArr();
    j.endObj();
};

} // namespace

API void sim_set_config(int totalPackets, double lossProbability, int latency, int jitter, int bandwidth,
                        int queueCapacity, double initialCwnd, double initialSsthresh, int windowSize,
                        int initialRto, int adaptiveRto, unsigned int seed) {
    SimulationConfig c = currentConfig();

    c.sender.totalPackets = totalPackets > 0 ? totalPackets : 1;
    c.network.lossProbability = lossProbability < 0 ? 0 : (lossProbability > 1 ? 1 : lossProbability);
    c.network.latency = latency > 0 ? latency : 1;
    c.network.jitter = jitter > 0 ? jitter : 0;
    c.network.bandwidth = bandwidth > 0 ? bandwidth : 0;
    c.network.queueCapacity = queueCapacity > 0 ? queueCapacity : 0;
    c.sender.initialCwnd = initialCwnd >= 1 ? initialCwnd : 1;
    c.sender.initialSsthresh = initialSsthresh >= 2 ? initialSsthresh : 2;
    c.sender.windowSize = windowSize > 0 ? windowSize : 1;
    c.sender.initialRto = initialRto > 0 ? initialRto : 1;
    c.sender.adaptiveRto = adaptiveRto != 0;
    c.network.seed = seed;
    // Scripted drops from a loaded scenario are kept so its parameters can
    // be tweaked; sim_clear_scripted_drops() removes them.
    currentConfig() = c;
    sim().reset(c);
}

API void sim_clear_scripted_drops() {
    currentConfig().network.scriptedDrops.clear();
    sim().reset(currentConfig());
};

API int sim_load_scenario(const char *id) {
    const Scenario *s = findScenario(id ? id : "");

    if (!s) return 0;

    currentConfig() = s->config;
    sim().reset(s->config);

    return 1;
};

API void sim_reset() { sim().reset(currentConfig()); }

API int sim_step(int count) {
    int done = 0;

    for (int i = 0; i < count; i++) {
        if (!sim().step()) break;

        done++;
    };

    return done;
};

API int sim_is_complete() { return sim().isComplete() ? 1 : 0; }

API int sim_is_finished() { return (sim().isComplete() || sim().hitTickLimit()) ? 1 : 0; }

API void sim_inject_loss() { sim().injectLoss(); }

API int sim_event_count() { return static_cast<int>(sim().getEvents().size()); }

API const char *sim_events_json(int fromIndex) {
    static string buffer;

    Json j;

    j.beginArr();

    const auto &events = sim().getEvents();

    for (size_t i = fromIndex > 0 ? static_cast<size_t>(fromIndex) : 0; i < events.size(); i++) {
        const Event &e = events[i];

        j.beginObj();
        j.kInt("i", static_cast<long long>(i));
        j.kInt("tick", e.tick);
        j.kStr("type", eventTypeName(e.type));
        j.kInt("seq", e.sequence);
        j.kNum("before", e.before);
        j.kNum("after", e.after);
        j.kBool("major", e.major);
        j.kStr("message", e.message);
        j.endObj();
    };

    j.endArr();
    buffer = move(j.out);

    return buffer.c_str();
};

API const char *sim_state_json() {
    static string buffer;

    const Simulation &s = sim();
    const Sender &snd = s.getSender();
    const Receiver &rcv = s.getReceiver();
    const Network &net = s.getNetwork();

    Json j;

    j.beginObj();
    j.kInt("tick", s.currentTick());
    j.kBool("complete", s.isComplete());
    j.kBool("tickLimit", s.hitTickLimit());
    j.kInt("totalPackets", s.getConfig().sender.totalPackets);
    j.kNum("throughput", s.currentThroughput());

    j.key("sender");
    j.beginObj();
    j.kNum("cwnd", snd.getCongestionWindow());
    j.kNum("ssthresh", snd.getSlowStartThreshold());
    j.kStr("state", congestionStateName(snd.getState()));
    j.kInt("windowSize", snd.windowSize);
    j.kInt("effectiveWindow", snd.effectiveWindow());
    j.kInt("flight", snd.flightSize());
    j.kInt("outstanding", snd.outstandingCount());
    j.kInt("nextSequence", snd.nextSequence);
    j.kInt("lastAcked", snd.lastAcked);
    j.kInt("rto", snd.retransmissionTimeout);
    j.kNum("srtt", snd.getSmoothedRtt());
    j.kNum("rttvar", snd.getRttVariance());
    j.kInt("lastRtt", snd.getLastRttSample());
    j.kInt("dupAcks", snd.getDuplicateAckCount());
    j.kBool("timerRunning", snd.timerIsRunning());
    j.kInt("timerExpiresAt", snd.timerExpiresAt());
    j.kBool("goBack", snd.inGoBack());
    j.kInt("packetsSent", snd.packetsSent);
    j.kInt("retransmissions", snd.retransmissions);
    j.kInt("fastRetransmits", snd.fastRetransmits);
    j.kInt("timeouts", snd.timeouts);
    j.kInt("acksReceived", snd.acksReceived);
    j.kInt("duplicateAcksTotal", snd.duplicateAcksReceived);
    j.key("outstandingPackets");
    j.beginArr();

    for (const auto &kv : snd.outstanding()) {
        j.beginObj();
        j.kInt("seq", kv.first);
        j.kInt("sentTime", kv.second.sentTime);
        j.kBool("retx", kv.second.retransmitted);
        j.endObj();
    };

    j.endArr();
    j.endObj();

    j.key("receiver");
    j.beginObj();
    j.kInt("expected", rcv.expectedSequence);
    j.kInt("delivered", rcv.deliveredCount);
    j.kInt("duplicates", rcv.duplicateCount);
    j.key("buffer");
    j.beginArr();

    for (const auto &kv : rcv.buffer) j.integer(kv.first);
    j.endArr();
    j.endObj();

    j.key("network");
    j.beginObj();
    j.kInt("latency", net.getConfig().latency);
    j.kInt("dropped", net.droppedPackets);
    j.kInt("queueDrops", net.queueDrops);
    j.kInt("pendingInjectedLosses", net.pendingInjectedLosses());
    j.key("queue");
    j.beginArr();

    for (const Packet &p : net.queued()) {
        j.beginObj();
        j.kInt("seq", p.sequenceNumber);
        j.kBool("retx", p.isRetransmission);
        j.endObj();
    };

    j.endArr();
    j.key("packets");
    j.beginArr();

    for (const WirePacket &wp : net.packetsInFlight()) {
        j.beginObj();
        j.kInt("seq", wp.packet.sequenceNumber);
        j.kBool("retx", wp.packet.isRetransmission);
        j.kInt("depart", wp.departTick);
        j.kInt("arrive", wp.arriveTick);
        j.kBool("dropped", wp.dropped);
        j.kInt("dropTick", wp.dropTick);
        j.endObj();
    };

    j.endArr();
    j.key("acks");
    j.beginArr();

    for (const WireAck &wa : net.acksInFlight()) {
        j.beginObj();
        j.kInt("ack", wa.ack.ackNumber);
        j.kInt("trigger", wa.ack.triggeringSequence);
        j.kInt("depart", wa.departTick);
        j.kInt("arrive", wa.arriveTick);
        j.endObj();
    };

    j.endArr();
    j.endObj();

    j.endObj();
    buffer = move(j.out);

    return buffer.c_str();
};

// Per-tick samples recorded by the engine, starting at `fromTick`.
API const char *sim_history_json(int fromTick) {
    static string buffer;

    Json j;

    j.beginArr();

    const auto &history = sim().getHistory();

    for (size_t i = fromTick > 0 ? static_cast<size_t>(fromTick) : 0; i < history.size(); i++) {
        const Sample &h = history[i];

        j.beginArr();
        j.integer(h.tick);
        j.num(h.cwnd);
        j.num(h.ssthresh);
        j.integer(h.effectiveWindow);
        j.integer(h.flight);
        j.num(h.throughput);
        j.integer(h.rto);
        j.integer(h.lastAcked);
        j.integer(h.delivered);
        j.integer(h.queueLength);
        j.integer(static_cast<int>(h.state));
        j.endArr();
    };

    j.endArr();
    buffer = move(j.out);

    return buffer.c_str();
};

API const char *sim_config_json() {
    static string buffer;

    Json j;

    writeConfig(j, currentConfig());
    buffer = move(j.out);

    return buffer.c_str();
};

API const char *sim_scenarios_json() {
    static string buffer;

    Json j;

    j.beginArr();

    for (const Scenario &s : allScenarios()) {
        j.beginObj();
        j.kStr("id", s.id);
        j.kStr("name", s.name);
        j.kStr("description", s.description);
        j.key("config");
        writeConfig(j, s.config);
        j.endObj();
    };

    j.endArr();
    buffer = move(j.out);

    return buffer.c_str();
};
