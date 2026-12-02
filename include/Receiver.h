#pragma once
#include "Packet.h"
#include "Event.h"
#include <map>
#include <vector>

using namespace std;

// The receiving endpoint. It delivers data strictly in order, buffers packets
// that arrive ahead of a gap, and answers every arrival with a cumulative ACK.
class Receiver {
    public:
        int expectedSequence = 0;         // next in-order sequence number wanted
        map<int, Packet> buffer;     // out-of-order packets waiting for a gap to fill

        int deliveredCount = 0;           // packets delivered to the application in order
        int duplicateCount = 0;           // packets that arrived after already being delivered

        // Processes one arriving packet and returns the cumulative ACK number
        // (== expectedSequence after processing). Events are appended to
        // `events` when it is non-null.
        int receivePacket(const Packet &packet, int tick = 0, vector<Event> *events = nullptr);

        void reset();
};
