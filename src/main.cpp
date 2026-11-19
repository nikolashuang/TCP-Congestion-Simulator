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
    int currentTime = 0;
    bool packet2Loss = false;

    while (sender.lastAcked < totalPackets) {

        int timedOutSequence = sender.checkTimeout(currentTime);

        if (timedOutSequence != -1) {
            Packet packet = sender.retransmitPacket(timedOutSequence, currentTime);

            cout << "Retransmitting Packet: " << packet.sequenceNumber << endl;

            inFlight.push(packet);
            
        };

        while(sender.canSend() && sender.nextSequence < totalPackets) {

            Packet packet = sender.createPacket();
            sender.trackPacket(packet, currentTime);
            cout << "Sending Packet: " << packet.sequenceNumber << endl;

            inFlight.push(packet);
        };

        cout << endl;

        if (!inFlight.empty()) {

            Packet packet = inFlight.front();
            inFlight.pop();

            if (packet.sequenceNumber == 2 && !packet2Loss) {
                cout << "Packet 2 Lost" << endl;
                packet2Loss = true;
                continue;
            }

            int ack = receiver.receivePacket(packet);

            cout << "Expecting next Packet: " << ack << endl;

            sender.receiveAck(ack);
        }

        currentTime++;
    };

    cout << "All Packets Acknowledged!" << endl;

    return 0;
}