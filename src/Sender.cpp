#include "Sender.h"


Packet Sender::createPacket() {
    Packet packet;

    packet.sequenceNumber = nextSequence;
    packet.size = 1024;

    nextSequence++;

    return packet;
};

Packet Sender::getPacket(int sequenceNumber) {
    return outstandingPacks.at(sequenceNumber).packet;
};

Packet Sender::retransmitPacket(int sequenceNumber, int currentTime) {
    Packet packet = getPacket(sequenceNumber);
    trackPacket(packet, currentTime);
    
    return packet;
};

void Sender::receiveAck(int ack) {
    if (ack <= lastAcked || ack > nextSequence) return;

    lastAcked = ack;

    auto iter = outstandingPacks.begin();

    while (iter != outstandingPacks.end() && iter->first < ack) {
        iter = outstandingPacks.erase(iter);
    };
};

bool Sender::canSend() {
    return nextSequence - lastAcked < windowSize;
};

void Sender::trackPacket(const Packet &packet, int currentTime) {
    outstandingPacks[packet.sequenceNumber] = {packet, currentTime};
};

int Sender::checkTimeout(int currentTime) {
    if (outstandingPacks.empty()) return -1;

    auto oldestAckPacket = outstandingPacks.begin();

    Packet packet = oldestAckPacket->second.packet;
    int sentTime = oldestAckPacket->second.sentTime;


    if (currentTime - sentTime > retransmissionTimeout)
        return packet.sequenceNumber;


    return -1;
};