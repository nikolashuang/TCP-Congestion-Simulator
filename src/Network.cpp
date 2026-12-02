#include "Network.h"
#include <algorithm>

void Network::reset(const NetworkConfig &cfg) {
    config = cfg;
    rng.seed(cfg.seed);
    queue.clear();
    forward.clear();
    reverse.clear();
    droppedOnce.clear();
    injectedLosses = 0;
    droppedPackets = 0;
    queueDrops = 0;
}

double Network::uniform() {
    // std::uniform_real_distribution is implementation-defined; dividing the
    // raw mt19937 output keeps native and WebAssembly runs bit-identical.
    return rng() / 4294967296.0;
}

bool Network::enqueue(const Packet &packet, int tick, std::vector<Event> *events) {
    if (config.queueCapacity > 0 && static_cast<int>(queue.size()) >= config.queueCapacity) {
        droppedPackets++;
        queueDrops++;
        if (events) {
            Event e;
            e.tick = tick;
            e.type = EventType::PacketDropped;
            e.sequence = packet.sequenceNumber;
            e.major = true;
            e.message = "Packet " + std::to_string(packet.sequenceNumber) +
                        " dropped: bottleneck queue full (" + std::to_string(config.queueCapacity) +
                        " packets) - congestion loss";
            events->push_back(std::move(e));
        }
        return false;
    }
    queue.push_back(packet);
    return true;
}

void Network::transmit(int tick, std::vector<Event> *events) {
    (void)events;
    int budget = config.bandwidth > 0 ? config.bandwidth : static_cast<int>(queue.size());
    while (budget-- > 0 && !queue.empty()) {
        Packet packet = queue.front();
        queue.pop_front();

        WirePacket wp;
        wp.packet = packet;
        wp.departTick = tick;
        int extra = config.jitter > 0 ? static_cast<int>(rng() % static_cast<unsigned>(config.jitter + 1)) : 0;
        wp.arriveTick = tick + std::max(1, config.latency) + extra;

        // Always draw the random number so the RNG stream does not depend on
        // which other loss mechanisms fired.
        bool randomLoss = uniform() < config.lossProbability;

        if (!packet.isRetransmission && config.scriptedDrops.count(packet.sequenceNumber) &&
            !droppedOnce.count(packet.sequenceNumber)) {
            droppedOnce.insert(packet.sequenceNumber);
            wp.dropped = true;
            wp.dropReason = "scripted loss";
        } else if (injectedLosses > 0) {
            injectedLosses--;
            wp.dropped = true;
            wp.dropReason = "manually injected loss";
        } else if (randomLoss) {
            wp.dropped = true;
            wp.dropReason = "random link loss";
        }
        if (wp.dropped) wp.dropTick = tick + std::max(1, (wp.arriveTick - tick) / 2);
        forward.push_back(wp);
    }
}

std::vector<Packet> Network::deliverPackets(int tick, std::vector<Event> *events) {
    std::vector<Packet> arrived;
    std::vector<WirePacket> remaining;
    remaining.reserve(forward.size());
    for (const WirePacket &wp : forward) {
        if (wp.dropped && wp.dropTick <= tick) {
            droppedPackets++;
            if (events) {
                Event e;
                e.tick = tick;
                e.type = EventType::PacketDropped;
                e.sequence = wp.packet.sequenceNumber;
                e.major = true;
                e.message = "Packet " + std::to_string(wp.packet.sequenceNumber) +
                            (wp.packet.isRetransmission ? " (retransmission)" : "") + " lost on the link (" +
                            wp.dropReason + ")";
                events->push_back(std::move(e));
            }
        } else if (!wp.dropped && wp.arriveTick <= tick) {
            arrived.push_back(wp.packet);
        } else {
            remaining.push_back(wp);
        }
    }
    forward.swap(remaining);
    return arrived;
}

void Network::sendAck(const Ack &ack, int tick) {
    WireAck wa;
    wa.ack = ack;
    wa.departTick = tick;
    wa.arriveTick = tick + std::max(1, config.latency);
    reverse.push_back(wa);
}

std::vector<Ack> Network::deliverAcks(int tick) {
    std::vector<Ack> arrived;
    std::vector<WireAck> remaining;
    for (const WireAck &wa : reverse) {
        if (wa.arriveTick <= tick) arrived.push_back(wa.ack);
        else remaining.push_back(wa);
    }
    reverse.swap(remaining);
    return arrived;
}
