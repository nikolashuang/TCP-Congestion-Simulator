#include "Scenarios.h"

using namespace std;

namespace {

SimulationConfig base() {
    SimulationConfig c;

    c.sender.totalPackets = 100;
    c.sender.initialCwnd = 1;
    c.sender.initialSsthresh = 32;
    c.sender.windowSize = 64;
    c.sender.initialRto = 30;
    c.sender.minRto = 15;
    c.sender.maxRto = 240;
    c.sender.adaptiveRto = true;
    c.network.latency = 5;
    c.network.jitter = 0;
    c.network.lossProbability = 0;
    c.network.bandwidth = 0;
    c.network.queueCapacity = 0;
    c.network.seed = 42;

    return c;
};

vector<Scenario> build() {
    vector<Scenario> list;

    {
        Scenario s{"slow_start", "Slow Start",
                   "No loss and no bottleneck. cwnd starts at 1 and grows by 1 per ACK, doubling every round trip "
                   "(1, 2, 4, 8, 16, 32...) until it reaches the receiver window.",
                   base()};
        s.config.sender.totalPackets = 64;
        s.config.sender.initialSsthresh = 64;
        list.push_back(s);
    }
    {
        Scenario s{"congestion_avoidance", "Congestion Avoidance",
                   "ssthresh is 8, so exponential growth stops at cwnd 8. After that cwnd grows by 1/cwnd per ACK, "
                   "about one packet per round trip (additive increase).",
                   base()};
        s.config.sender.totalPackets = 160;
        s.config.sender.initialSsthresh = 8;
        list.push_back(s);
    }
    {
        Scenario s{"fast_retransmit", "Fast Retransmit",
                   "Packet 20 is lost once. The packets after it arrive out of order, each producing a duplicate "
                   "ACK 20. The third duplicate ACK triggers an immediate retransmission without waiting for the "
                   "timer.",
                   base()};
        s.config.sender.totalPackets = 60;
        s.config.sender.initialSsthresh = 16;
        s.config.network.scriptedDrops = {20};
        list.push_back(s);
    }
    {
        Scenario s{"fast_recovery", "Fast Recovery (Reno)",
                   "Packet 40 is lost while cwnd is large. After fast retransmit, ssthresh = flight/2 and "
                   "cwnd = ssthresh + 3. Each further duplicate ACK inflates cwnd by 1 so new packets keep flowing; "
                   "the next new ACK deflates cwnd to ssthresh and the sender continues in Congestion Avoidance.",
                   base()};
        s.config.sender.totalPackets = 120;
        s.config.sender.initialSsthresh = 32;
        s.config.network.bandwidth = 2; // spreads ACKs out so inflation is visible tick by tick
        s.config.network.scriptedDrops = {40};
        list.push_back(s);
    }
    {
        Scenario s{"timeout", "Timeout Recovery",
                   "The window is limited to 4 and packets 20, 21 and 22 are all lost, so only one duplicate ACK "
                   "comes back - not enough for fast retransmit. The retransmission timer expires: cwnd collapses "
                   "to 1, ssthresh is halved, the RTO doubles, and the sender goes back to packet 20.",
                   base()};
        s.config.sender.totalPackets = 50;
        s.config.sender.windowSize = 4;
        s.config.network.scriptedDrops = {20, 21, 22};
        list.push_back(s);
    }
    {
        Scenario s{"consecutive_loss", "Consecutive Losses",
                   "Packets 30 and 31 are both lost from the same window. Classic Reno leaves Fast Recovery on the "
                   "first new ACK (a partial ACK that still leaves 31 missing), so the second loss needs another "
                   "recovery - a known weakness that NewReno and SACK fix.",
                   base()};
        s.config.sender.totalPackets = 100;
        s.config.sender.initialSsthresh = 64;
        s.config.network.scriptedDrops = {30, 31};
        list.push_back(s);
    }
    {
        Scenario s{"aimd_sawtooth", "AIMD Sawtooth (Bottleneck)",
                   "A bottleneck forwards 1 packet per tick into a 10-packet queue. No random loss: every drop is "
                   "caused by cwnd exceeding what the path can hold. The result is the classic AIMD sawtooth.",
                   base()};
        s.config.sender.totalPackets = 600;
        s.config.sender.initialSsthresh = 64;
        s.config.network.bandwidth = 1;
        s.config.network.queueCapacity = 10;
        list.push_back(s);
    }
    {
        Scenario s{"random_loss", "Random Loss",
                   "2% independent random loss on the link with a fixed seed, mixing fast retransmits and the "
                   "occasional timeout.",
                   base()};
        s.config.sender.totalPackets = 300;
        s.config.network.lossProbability = 0.02;
        s.config.network.seed = 7;
        list.push_back(s);
    }
    {
        Scenario s{"reordering", "Out-of-Order Delivery",
                   "No loss, but each packet gets 0-4 ticks of random extra delay, so packets overtake each other. "
                   "The receiver buffers early arrivals; short reorderings produce fewer than 3 duplicate ACKs and "
                   "are absorbed, longer ones can trigger a spurious fast retransmit.",
                   base()};
        s.config.sender.totalPackets = 120;
        s.config.network.jitter = 4;
        s.config.network.seed = 3;
        list.push_back(s);
    }

    return list;
};

} // namespace

const vector<Scenario> &allScenarios() {
    static const vector<Scenario> scenarios = build();

    return scenarios;
};

const Scenario *findScenario(const string &id) {
    for (const Scenario &s : allScenarios())
        if (s.id == id) return &s;

    return nullptr;
};
