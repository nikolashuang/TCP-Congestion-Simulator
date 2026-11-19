#include "Sender.h"


Packet Sender::createPacket() {
    Packet packet;

    packet.sequenceNumber = nextSequence;
    packet.size = 1024;

    nextSequence++;

    return packet;
};


void Sender::receiveAck(int ack) {
    if (ack <= lastAcked || ack > nextSequence) return;

    lastAcked = ack;
}

bool Sender::canSend() {
    return nextSequence - lastAcked < windowSize;
}

void Sender::trackPacket(const Packet &packet, int currentTime) {
    outstandingPackets[packet.sequenceNumber] = currentTime;
}

int Sender::checkTimeout(int currentTime) {
    if (outstandingPackets.empty()) return -1;

    auto oldestAck = outstandingPackets.begin();

    int sequence = oldestAck->first;
    int sentTime = oldestAck->second;

    if (currentTime - sentTime > retransmissionTimeout)
        return sequence;


    return -1;
}