#include "Receiver.h"
#include <iostream>

using namespace std;

int Receiver::receivePacket(const Packet &packet) {
    if (packet.sequenceNumber == expectedSequence) {
        cout << "Received Packet: " << packet.sequenceNumber << endl;
        expectedSequence++;

        while (buffer.count(expectedSequence)) {
            buffer.erase(expectedSequence);
            expectedSequence++;
        }
    } else if (packet.sequenceNumber > expectedSequence) {
        cout << "Received Packet: " << packet.sequenceNumber << endl;
        cout << "Looking for: " << expectedSequence << endl;
        cout << "Buffering: " << packet.sequenceNumber << endl;
        buffer[packet.sequenceNumber] = packet;
    } else if (packet.sequenceNumber < expectedSequence) {
        cout << "Recieved Packet: " << packet.sequenceNumber << endl;
        cout << "Dismissing Packet: " << packet.sequenceNumber << endl;
    };

    return expectedSequence;
};