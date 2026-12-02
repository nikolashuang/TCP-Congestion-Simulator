#pragma once

// A data segment. Sequence numbers count packets (not bytes) in this simulator.
struct Packet {
    int sequenceNumber = 0;
    int size = 1024;               // bytes; used only for throughput reporting
    bool isRetransmission = false; // true if this is a resend of an earlier segment
};

// A cumulative acknowledgement travelling from receiver back to sender.
// ackNumber is the next sequence number the receiver expects
// (every packet with sequenceNumber < ackNumber has been delivered in order).
struct Ack {
    int ackNumber = 0;
    int triggeringSequence = 0;    // the data packet whose arrival generated this ACK
};
