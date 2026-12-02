#include "Receiver.h"
#include <string>

using namespace std;

namespace {
void emit(vector<Event> *events, int tick, EventType type, int seq, string message) {
    if (!events) return;

    Event e;

    e.tick = tick;
    e.type = type;
    e.sequence = seq;
    e.message = move(message);
    events->push_back(move(e));
};
}

int Receiver::receivePacket(const Packet &packet, int tick, vector<Event> *events) {
    const int seq = packet.sequenceNumber;

    if (seq == expectedSequence) {
        expectedSequence++;
        deliveredCount++;

        // The new packet may have filled a gap: drain any buffered packets
        // that are now in order.
        int drained = 0;

        while (buffer.count(expectedSequence)) {
            buffer.erase(expectedSequence);
            expectedSequence++;
            deliveredCount++;
            drained++;
        };

        string msg = "Receiver got packet " + to_string(seq) + " in order";

        if (drained > 0)
            msg += "; it filled a gap, so " + to_string(drained) +
                   " buffered packet(s) were also delivered";

        emit(events, tick, EventType::PacketDelivered, seq, msg);
    } else if (seq > expectedSequence) {
        const bool alreadyBuffered = buffer.count(seq) > 0;

        buffer[seq] = packet;
        emit(events, tick, alreadyBuffered ? EventType::PacketDuplicate : EventType::PacketBuffered, seq,
             "Receiver got packet " + to_string(seq) + " out of order (still missing " +
             to_string(expectedSequence) + ")" + (alreadyBuffered ? "; already buffered" : "; buffering it"));

        if (alreadyBuffered) duplicateCount++;
    } else {
        duplicateCount++;
        emit(events, tick, EventType::PacketDuplicate, seq,
             "Receiver got packet " + to_string(seq) + " again; it was already delivered, discarding");
    };

    emit(events, tick, EventType::AckSent, expectedSequence,
         "Receiver sends cumulative ACK " + to_string(expectedSequence) +
         " (\"I have everything before " + to_string(expectedSequence) + "\")");

    return expectedSequence;
};

void Receiver::reset() {
    expectedSequence = 0;
    buffer.clear();
    deliveredCount = 0;
    duplicateCount = 0;
};
