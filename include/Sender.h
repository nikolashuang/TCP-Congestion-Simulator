#pragma once
#include "Packet.h"
#include <map>

using namespace std;

struct outstandingPackets {
    Packet packet;
    int sentTime;
};

class Sender {
    private:
        map<int, outstandingPackets> outstandingPacks;
        Packet getPacket(int sequenceNumber);

        double congestionWindow = 1.0;
        double slowStartThreshold = 8.0;



    public:
        int retransmissionTimeout = 5;

        int nextSequence = 0;

        int windowSize = 4;
        int lastAcked = 0;

        Packet createPacket();
        Packet retransmitPacket(int sequenceNumber, int currentTime);

        void receiveAck(int ack);
        bool canSend();
        double getCongestionWindow() const {
            return congestionWindow;
        }
        
        void trackPacket(const Packet &packet, int currentTime);
        int checkTimeout(int currentTime);
};