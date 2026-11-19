#pragma once
#include "Packet.h"
#include <map>

using namespace std;

struct oustandingPackets {
    Packet packet;
    int sentTime;
}

class Sender {
    public:
        int retransmissionTimeout = 5;

        int nextSequence = 0;

        int windowSize = 4;
        int lastAcked = 0;

        Packet createPacket();
        void receiveAck(int ack);
        bool canSend();
        void trackPacket(const Packet &packet, int currentTime);
        int checkTimeout(int currentTime);
};