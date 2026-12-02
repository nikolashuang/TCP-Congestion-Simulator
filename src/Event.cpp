#include "Event.h"

using namespace std;

const char *eventTypeName(EventType type) {
    switch (type) {
        case EventType::PacketSent: return "PACKET_SENT";
        case EventType::PacketRetransmitted: return "PACKET_RETRANSMITTED";
        case EventType::PacketDropped: return "PACKET_DROPPED";
        case EventType::PacketDelivered: return "PACKET_DELIVERED";
        case EventType::PacketBuffered: return "PACKET_BUFFERED";
        case EventType::PacketDuplicate: return "PACKET_DUPLICATE";
        case EventType::AckSent: return "ACK_SENT";
        case EventType::AckReceived: return "ACK_RECEIVED";
        case EventType::DuplicateAck: return "DUPLICATE_ACK";
        case EventType::FastRetransmit: return "FAST_RETRANSMIT";
        case EventType::Timeout: return "TIMEOUT";
        case EventType::CwndChange: return "CWND_CHANGE";
        case EventType::StateChange: return "STATE_CHANGE";
        case EventType::RttSample: return "RTT_SAMPLE";
        case EventType::TransferComplete: return "TRANSFER_COMPLETE";
    }

    return "UNKNOWN";
};
