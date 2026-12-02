#pragma once
#include "Sender.h"
#include "Receiver.h"
#include "Network.h"
#include "Event.h"
#include <deque>
#include <string>
#include <vector>

using namespace std;

struct SimulationConfig {
    SenderConfig sender;
    NetworkConfig network;
    int maxTicks = 20000;        // safety stop
    int throughputWindow = 20;   // ticks averaged for the throughput metric
};

// One row of time-series data, recorded at the end of every tick.
struct Sample {
    int tick = 0;
    double cwnd = 0;
    double ssthresh = 0;
    int effectiveWindow = 0;
    int flight = 0;
    double throughput = 0;       // packets delivered in order per tick (moving average)
    int rto = 0;
    int lastAcked = 0;           // sender's cumulative ACK point
    int delivered = 0;           // packets delivered in order at the receiver
    int queueLength = 0;         // packets waiting in the bottleneck queue
    CongestionState state = CongestionState::SlowStart;
};

// Owns a Sender, Receiver and Network and advances them one tick at a time.
// step() is the only thing that moves time forward, which lets the CLI run
// to completion and the browser animate tick by tick with the same code.
class Simulation {
    private:
        SimulationConfig config;
        Sender sender;
        Receiver receiver;
        Network network;
        vector<Event> events;
        vector<Sample> history;
        deque<int> deliveredPerTick;
        int tick = 0;
        bool completeEventEmitted = false;

        void sendPacket(const Packet &packet);

    public:
        explicit Simulation(const SimulationConfig &cfg = SimulationConfig{});
        void reset(const SimulationConfig &cfg);
        void reset() { reset(config); }

        // Advances one tick. Returns false if the run is already finished.
        bool step();
        // Runs until complete or maxTicks. Returns ticks executed.
        int run();

        void injectLoss() { network.injectLoss(); }

        bool isComplete() const { return sender.isComplete(); }
        bool hitTickLimit() const { return tick >= config.maxTicks; }
        int currentTick() const { return tick; }
        double currentThroughput() const;

        const SimulationConfig &getConfig() const { return config; }
        const Sender &getSender() const { return sender; }
        const Receiver &getReceiver() const { return receiver; }
        const Network &getNetwork() const { return network; }
        const vector<Event> &getEvents() const { return events; }
        const vector<Sample> &getHistory() const { return history; }
};
