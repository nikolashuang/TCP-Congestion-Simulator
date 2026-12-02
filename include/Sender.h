#pragma once
#include "Packet.h"
#include "Event.h"
#include <map>
#include <vector>

// Bookkeeping for a packet that has been sent but not yet cumulatively ACKed.
struct OutstandingPacket {
    Packet packet;
    int sentTime = 0;           // tick of the most recent (re)transmission
    bool retransmitted = false; // Karn's algorithm: never take RTT samples from these
};

enum class CongestionState {
    SlowStart,
    CongestionAvoidance,
    FastRecovery
};

const char *congestionStateName(CongestionState state);

struct SenderConfig {
    int totalPackets = 200;
    double initialCwnd = 1.0;     // packets
    double initialSsthresh = 32.0;
    int windowSize = 64;          // receiver / configured window limit (packets)
    int initialRto = 30;          // ticks, used until the first RTT sample
    int minRto = 15;              // ticks
    int maxRto = 240;             // ticks
    bool adaptiveRto = true;      // RFC 6298 estimator; if false, RTO stays at initialRto (plus backoff)
};

// The sending endpoint: a sliding-window sender with TCP Reno congestion
// control (Slow Start, Congestion Avoidance, Fast Retransmit, Fast Recovery)
// and an RFC 6298-style retransmission timer.
class Sender {
    private:
        std::map<int, OutstandingPacket> outstandingPacks;
        Packet getPacket(int sequenceNumber);

        double congestionWindow = 1.0;
        double slowStartThreshold = 32.0;
        CongestionState state = CongestionState::SlowStart;
        int duplicateAckCount = 0;

        // Fast retransmit is queued here and sent ahead of new data.
        bool fastRetransmitPending = false;

        // Go-back-N after a timeout: everything in [retransmitNext, goBackEnd)
        // is treated as lost and is resent as the window allows.
        int retransmitNext = 0;
        int goBackEnd = 0;
        // Highest sequence sent when the last timeout fired; duplicate ACKs
        // below this point are not allowed to trigger another fast retransmit
        // (avoids a spurious second window reduction, cf. RFC 6582 s.4.1).
        int timeoutRecoverPoint = 0;
        int consecutiveTimeouts = 0;

        // RFC 6298 state
        bool hasRttSample = false;
        double smoothedRtt = 0;
        double rttVariance = 0;
        int lastRttSample = -1;

        // Single retransmission timer covering the oldest outstanding packet.
        bool timerRunning = false;
        int timerStart = 0;

        std::vector<Event> *events = nullptr;
        int currentTick = 0;

        void emit(EventType type, int seq, double before, double after, bool major, const std::string &msg);
        void setCwnd(double value, bool major, const std::string &reason);
        void setState(CongestionState next, const std::string &reason);
        void updateRto(int sample);
        void restartTimer(int now);
        double lossWindowBase() const;

    public:
        SenderConfig config;

        int retransmissionTimeout = 30; // current RTO in ticks

        int nextSequence = 0;    // next new sequence number to send (snd_nxt)
        int windowSize = 64;     // receiver / configured window (rwnd)
        int lastAcked = 0;       // oldest unacknowledged sequence (snd_una)

        // Statistics
        int packetsSent = 0;       // every transmission, including retransmissions
        int retransmissions = 0;
        int fastRetransmits = 0;
        int timeouts = 0;
        int acksReceived = 0;
        int duplicateAcksReceived = 0;

        Sender();
        explicit Sender(const SenderConfig &cfg);
        void reset(const SenderConfig &cfg);
        void setEventSink(std::vector<Event> *sink) { events = sink; }

        Packet createPacket();
        Packet retransmitPacket(int sequenceNumber, int currentTime);

        void receiveAck(int ack) { receiveAck(ack, currentTick); }
        void receiveAck(int ack, int currentTime);

        // True if the window allows another transmission (new data, or a
        // go-back retransmission after a timeout).
        bool canSend() const;
        // Produces the next packet allowed by canSend() and tracks it.
        Packet sendNext(int currentTime);

        bool hasFastRetransmit() const { return fastRetransmitPending; }
        Packet takeFastRetransmit(int currentTime);

        void trackPacket(const Packet &packet, int currentTime);
        // Checks the retransmission timer. On expiry applies the timeout
        // reaction and returns the sequence number that will be resent;
        // otherwise returns -1.
        int checkTimeout(int currentTime);

        bool isComplete() const { return lastAcked >= config.totalPackets; }

        double getCongestionWindow() const { return congestionWindow; }
        double getSlowStartThreshold() const { return slowStartThreshold; }
        CongestionState getState() const { return state; }
        int getDuplicateAckCount() const { return duplicateAckCount; }
        int flightSize() const;          // packets considered in the network
        int outstandingCount() const { return nextSequence - lastAcked; }
        int effectiveWindow() const;     // min(floor(cwnd), rwnd)
        double getSmoothedRtt() const { return smoothedRtt; }
        double getRttVariance() const { return rttVariance; }
        int getLastRttSample() const { return lastRttSample; }
        bool timerIsRunning() const { return timerRunning; }
        int timerExpiresAt() const { return timerStart + retransmissionTimeout; }
        bool inGoBack() const { return retransmitNext < goBackEnd; }
        const std::map<int, OutstandingPacket> &outstanding() const { return outstandingPacks; }
};
