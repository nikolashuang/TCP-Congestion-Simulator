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