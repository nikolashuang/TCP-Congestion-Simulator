#include "Simulation.h"
#include <string>

using namespace std;

Simulation::Simulation(const SimulationConfig &cfg) { reset(cfg); }

void Simulation::reset(const SimulationConfig &cfg) {
    config = cfg;
    sender.reset(cfg.sender);
    sender.setEventSink(&events);
    receiver.reset();
    network.reset(cfg.network);
    events.clear();
    history.clear();
    deliveredPerTick.clear();
    tick = 0;
    completeEventEmitted = false;
};

void Simulation::sendPacket(const Packet &packet) {
    network.enqueue(packet, tick, &events);
};

double Simulation::currentThroughput() const {
    if (deliveredPerTick.empty()) return 0;

    int sum = 0;

    for (int d : deliveredPerTick) sum += d;

    return static_cast<double>(sum) / deliveredPerTick.size();
};

bool Simulation::step() {
    if (isComplete() || hitTickLimit()) return false;

    // 1. Data packets reach the receiver (or are lost mid-link); each arrival
    //    produces a cumulative ACK on the reverse link.
    int deliveredBefore = receiver.deliveredCount;

    for (const Packet &packet : network.deliverPackets(tick, &events)) {
        int ackNumber = receiver.receivePacket(packet, tick, &events);

        network.sendAck(Ack{ackNumber, packet.sequenceNumber}, tick);
    };

    deliveredPerTick.push_back(receiver.deliveredCount - deliveredBefore);

    while (static_cast<int>(deliveredPerTick.size()) > config.throughputWindow) deliveredPerTick.pop_front();

    // 2. ACKs reach the sender.
    for (const Ack &ack : network.deliverAcks(tick)) {
        sender.receiveAck(ack.ackNumber, tick);
    };

    // 3. Retransmission timer.
    sender.checkTimeout(tick);

    // 4. Fast retransmit goes out ahead of new data, regardless of window.
    if (sender.hasFastRetransmit()) sendPacket(sender.takeFastRetransmit(tick));

    // 5. Fill the window.
    while (sender.canSend()) sendPacket(sender.sendNext(tick));

    // 6. Bottleneck forwards queued packets onto the link.
    network.transmit(tick, &events);

    // 7. Record metrics.
    Sample s;

    s.tick = tick;
    s.cwnd = sender.getCongestionWindow();
    s.ssthresh = sender.getSlowStartThreshold();
    s.effectiveWindow = sender.effectiveWindow();
    s.flight = sender.outstandingCount();
    s.throughput = currentThroughput();
    s.rto = sender.retransmissionTimeout;
    s.lastAcked = sender.lastAcked;
    s.delivered = receiver.deliveredCount;
    s.queueLength = static_cast<int>(network.queued().size());
    s.state = sender.getState();
    history.push_back(s);

    if (sender.isComplete() && !completeEventEmitted) {
        completeEventEmitted = true;

        Event e;

        e.tick = tick;
        e.type = EventType::TransferComplete;
        e.sequence = sender.lastAcked;
        e.major = true;
        e.message = "All " + to_string(config.sender.totalPackets) + " packets acknowledged at tick " +
                    to_string(tick);
        events.push_back(move(e));
    };

    tick++;

    return true;
};

int Simulation::run() {
    int start = tick;

    while (step()) {}
    return tick - start;
};
