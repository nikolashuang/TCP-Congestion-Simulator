#pragma once
#include "Packet.h"

class Sender {
    public:
        int nextSequence = 0;

        int windowSize = 4;
        int lastAcked = 0;

        Packet createPacket();
        void receiveAck(int ack);
        bool canSend();
};