#include <iostream>
#include <queue>
#include "Packet.h"
#include "Sender.h"
#include "Receiver.h"


using namespace std;


int main() {
    Sender sender;
    Receiver receiver;

    queue<Packet> inFlight;

    const int totalPackets = 10;

    while (sender.lastAcked < totalPackets) {

        while(sender.canSend() && sender.nextSequence < totalPackets) {

            Packet packet = sender.createPacket();
            cout << "Sending Packet: " << packet.sequenceNumber << endl;

            inFlight.push(packet);
        };

        if (!inFlight.empty()) {

            Packet packet = inFlight.front();
            inFlight.pop();

            int ack = receiver.receivePacket(packet);

            cout << "Expecting next Packet: " << ack << endl;

            sender.receiveAck(ack);
        }


    };

    cout << "All Packets Acknowledged!" << endl;

    return 0;
}