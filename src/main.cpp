#include <iostream>
#include <vector>
#include "Packet.h"
#include "Sender.h"
#include "Receiver.h"


using namespace std;


int main() {
    Sender sender;
    Receiver receiver;

    vector<Packet> inFlight;

    while(sender.canSend()) {
        Packet packet = sender.createPacket();
        cout << "Sending Packet: " << packet.sequenceNumber << endl;

        inFlight.push_back(packet);
    };

    for (const Packet &packet : inFlight) {
        int ack = receiver.receivePacket(packet);

        cout << "Received Ack: " << ack-1 << endl;
        cout << "Next Expected Packet: " << ack << endl;

        sender.receiveAck(ack);
    }

    cout << "Next Sequence: " << sender.nextSequence << endl;
    cout << "Last Acknowledged: " << sender.lastAcked << endl;

    

    return 0;
}