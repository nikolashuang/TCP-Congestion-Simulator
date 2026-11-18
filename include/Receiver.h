#pragma once
#include "Packet.h"
#include <map>

using namespace std;

class Receiver {
    public:
        int expectedSequence = 0;
        map<int, Packet> buffer;

        int receivePacket(const Packet &packet);
};