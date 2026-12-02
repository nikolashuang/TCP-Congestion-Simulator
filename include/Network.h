#pragma once
#include "Packet.h"
#include "Event.h"
#include <deque>
#include <random>
#include <set>
#include <string>
#include <vector>

struct NetworkConfig {
    int latency = 5;               // one-way propagation delay, ticks
    int jitter = 0;                // extra random delay 0..jitter on data packets (causes reordering)
    double lossProbability = 0.0;  // independent random loss per data packet
    int bandwidth = 0;             // packets the bottleneck forwards per tick (0 = unlimited)
    int queueCapacity = 0;         // bottleneck buffer, packets (0 = unlimited)
    unsigned int seed = 42;        // RNG seed; same seed => identical run
    std::set<int> scriptedDrops;   // sequences dropped on their FIRST transmission (test scenarios)
};

// A data packet travelling on the forward link.
struct WirePacket {
    Packet packet;
    int departTick = 0;
    int arriveTick = 0;
    bool dropped = false;
    int dropTick = 0;              // when a dropped packet disappears (mid-link)
    std::string dropReason;
};

// An ACK travelling on the reverse link.
struct WireAck {
    Ack ack;
    int departTick = 0;
    int arriveTick = 0;
};

// Simulated path between sender and receiver:
//   sender -> [bottleneck queue] -> forward link (latency, jitter, loss) -> receiver
//   receiver -> reverse link (latency, lossless) -> sender
class Network {
    private:
        NetworkConfig config;
        std::mt19937 rng;                         // exact sequence is defined by the C++ standard
        std::deque<Packet> queue;                 // bottleneck buffer
        std::vector<WirePacket> forward;
        std::vector<WireAck> reverse;
        std::set<int> droppedOnce;                // scripted drops already applied
        int injectedLosses = 0;                   // manual "drop the next packet" requests

        double uniform();                         // [0,1), portable across compilers

    public:
        int droppedPackets = 0;
        int queueDrops = 0;

        void reset(const NetworkConfig &cfg);

        // Hands a packet to the bottleneck queue. Returns false if the queue
        // was full and the packet was dropped (drop-tail).
        bool enqueue(const Packet &packet, int tick, std::vector<Event> *events);
        // Moves up to `bandwidth` queued packets onto the link.
        void transmit(int tick, std::vector<Event> *events);
        // Removes and returns packets arriving at the receiver this tick.
        // Dropped packets disappear at their dropTick with an event.
        std::vector<Packet> deliverPackets(int tick, std::vector<Event> *events);

        void sendAck(const Ack &ack, int tick);
        std::vector<Ack> deliverAcks(int tick);

        void injectLoss() { injectedLosses++; }
        int pendingInjectedLosses() const { return injectedLosses; }

        const NetworkConfig &getConfig() const { return config; }
        const std::deque<Packet> &queued() const { return queue; }
        const std::vector<WirePacket> &packetsInFlight() const { return forward; }
        const std::vector<WireAck> &acksInFlight() const { return reverse; }
};
