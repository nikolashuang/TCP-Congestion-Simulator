#include "Sender.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>

using namespace std;

namespace {
string fmt(double v) {
    char buf[32];
    snprintf(buf, sizeof(buf), "%.2f", v);

    return buf;
};
string num(int v) { return to_string(v); }
}

const char *congestionStateName(CongestionState state) {
    switch (state) {
        case CongestionState::SlowStart: return "Slow Start";
        case CongestionState::CongestionAvoidance: return "Congestion Avoidance";
        case CongestionState::FastRecovery: return "Fast Recovery";
    }

    return "Unknown";
};

Sender::Sender() { reset(SenderConfig{}); }

Sender::Sender(const SenderConfig &cfg) { reset(cfg); }

void Sender::reset(const SenderConfig &cfg) {
    config = cfg;
    outstandingPacks.clear();
    congestionWindow = max(1.0, cfg.initialCwnd);
    slowStartThreshold = max(2.0, cfg.initialSsthresh);
    state = congestionWindow < slowStartThreshold ? CongestionState::SlowStart
                                                  : CongestionState::CongestionAvoidance;
    duplicateAckCount = 0;
    fastRetransmitPending = false;
    retransmitNext = goBackEnd = timeoutRecoverPoint = 0;
    consecutiveTimeouts = 0;
    hasRttSample = false;
    smoothedRtt = rttVariance = 0;
    lastRttSample = -1;
    timerRunning = false;
    timerStart = 0;
    currentTick = 0;

    retransmissionTimeout = cfg.initialRto;
    nextSequence = 0;
    windowSize = max(1, cfg.windowSize);
    lastAcked = 0;

    packetsSent = retransmissions = fastRetransmits = timeouts = 0;
    acksReceived = duplicateAcksReceived = 0;
};

void Sender::emit(EventType type, int seq, double before, double after, bool major, const string &msg) {
    if (!events) return;

    Event e;

    e.tick = currentTick;
    e.type = type;
    e.sequence = seq;
    e.before = before;
    e.after = after;
    e.major = major;
    e.message = msg;
    events->push_back(move(e));
};

void Sender::setCwnd(double value, bool major, const string &reason) {
    if (value == congestionWindow) return;

    double before = congestionWindow;

    congestionWindow = value;
    emit(EventType::CwndChange, -1, before, value, major,
         "cwnd " + fmt(before) + " -> " + fmt(value) + ": " + reason);
};

void Sender::setState(CongestionState next, const string &reason) {
    if (next == state) return;

    CongestionState before = state;
    state = next;
    emit(EventType::StateChange, -1, static_cast<int>(before), static_cast<int>(next), true,
         string(congestionStateName(before)) + " -> " + congestionStateName(next) + ": " + reason);
};

void Sender::restartTimer(int now) {
    timerRunning = true;
    timerStart = now;
};

// RFC 6298 section 2, with clock granularity G = 1 tick.
void Sender::updateRto(int sample) {
    lastRttSample = sample;

    int before = retransmissionTimeout;

    if (!hasRttSample) {
        smoothedRtt = sample;
        rttVariance = sample / 2.0;
        hasRttSample = true;
    } else {
        rttVariance = 0.75 * rttVariance + 0.25 * fabs(smoothedRtt - sample);
        smoothedRtt = 0.875 * smoothedRtt + 0.125 * sample;
    };

    if (config.adaptiveRto) {
        double rto = smoothedRtt + max(1.0, 4.0 * rttVariance);

        retransmissionTimeout = clamp(static_cast<int>(ceil(rto)), config.minRto, config.maxRto);
    } else {
        retransmissionTimeout = config.initialRto;
    };

    emit(EventType::RttSample, -1, before, retransmissionTimeout, false,
         "RTT sample " + num(sample) + " ticks; SRTT " + fmt(smoothedRtt) + ", RTTVAR " + fmt(rttVariance) +
         ", RTO " + num(before) + " -> " + num(retransmissionTimeout));
};

Packet Sender::createPacket() {
    Packet packet;

    packet.sequenceNumber = nextSequence;
    packet.size = 1024;

    nextSequence++;

    return packet;
};

Packet Sender::getPacket(int sequenceNumber) {
    return outstandingPacks.at(sequenceNumber).packet;
};

Packet Sender::retransmitPacket(int sequenceNumber, int currentTime) {
    currentTick = currentTime;

    Packet packet = getPacket(sequenceNumber);

    packet.isRetransmission = true;
    trackPacket(packet, currentTime);
    retransmissions++;
    packetsSent++;
    emit(EventType::PacketRetransmitted, sequenceNumber, 0, 0, false,
         "Sender retransmits packet " + num(sequenceNumber));

    return packet;
};

void Sender::trackPacket(const Packet &packet, int currentTime) {
    auto it = outstandingPacks.find(packet.sequenceNumber);

    if (it == outstandingPacks.end()) {
        outstandingPacks[packet.sequenceNumber] = {packet, currentTime, packet.isRetransmission};
    } else {
        it->second.sentTime = currentTime;
        it->second.retransmitted = it->second.retransmitted || packet.isRetransmission;
    };

    if (!timerRunning) restartTimer(currentTime);
};

// Amount of data the multiplicative decrease is applied to. RFC 5681 uses
// FlightSize; bounding it by cwnd keeps a second loss detected right after
// Fast Recovery (when flight was temporarily inflated) from *raising* ssthresh.
double Sender::lossWindowBase() const {
    return min(congestionWindow, static_cast<double>(outstandingCount()));
};

int Sender::flightSize() const {
    // After a timeout the packets in [retransmitNext, nextSequence) are
    // presumed lost, so only [lastAcked, retransmitNext) is in the pipe.
    if (inGoBack()) return retransmitNext - lastAcked;

    return nextSequence - lastAcked;
};

int Sender::effectiveWindow() const {
    int cwnd = static_cast<int>(floor(congestionWindow));

    return max(1, min(cwnd, windowSize));
};

bool Sender::canSend() const {
    if (flightSize() >= effectiveWindow()) return false;

    if (inGoBack()) return true;

    return nextSequence < config.totalPackets;
};

Packet Sender::sendNext(int currentTime) {
    currentTick = currentTime;

    if (inGoBack()) {
        int seq = retransmitNext++;

        return retransmitPacket(seq, currentTime);
    };

    Packet packet = createPacket();

    trackPacket(packet, currentTime);
    packetsSent++;
    emit(EventType::PacketSent, packet.sequenceNumber, 0, 0, false,
         "Sender transmits packet " + num(packet.sequenceNumber) + " (in flight " + num(flightSize()) +
         "/" + num(effectiveWindow()) + ")");

    return packet;
};

Packet Sender::takeFastRetransmit(int currentTime) {
    fastRetransmitPending = false;

    Packet packet = retransmitPacket(lastAcked, currentTime);

    restartTimer(currentTime);

    return packet;
};

void Sender::receiveAck(int ack, int currentTime) {
    currentTick = currentTime;
    acksReceived++;

    if (ack > nextSequence || ack < lastAcked) return; // invalid or stale

    if (ack == lastAcked) {
        if (outstandingCount() == 0) return; // nothing outstanding: not a duplicate

        duplicateAckCount++;
        duplicateAcksReceived++;
        emit(EventType::DuplicateAck, ack, duplicateAckCount - 1, duplicateAckCount, false,
             "Duplicate ACK " + num(ack) + " (#" + num(duplicateAckCount) +
             "): receiver is still missing packet " + num(ack));

        if (state == CongestionState::FastRecovery) {
            // Each further duplicate ACK means another packet left the
            // network, so Reno inflates cwnd by one to keep data flowing.
            setCwnd(congestionWindow + 1.0, false,
                    "Fast Recovery inflation (another packet has left the network)");
        } else if (duplicateAckCount == 3) {
            if (lastAcked < timeoutRecoverPoint) {
                emit(EventType::DuplicateAck, ack, 3, 3, false,
                     "Third duplicate ACK ignored: it refers to data sent before the last timeout");

                return;
            };

            double base = lossWindowBase();
            double oldSsthresh = slowStartThreshold;

            slowStartThreshold = max(base / 2.0, 2.0);
            fastRetransmits++;
            emit(EventType::FastRetransmit, ack, oldSsthresh, slowStartThreshold, true,
                 "3 duplicate ACKs: packet " + num(ack) + " is presumed lost. Fast retransmit; ssthresh = max(min(cwnd, flight) " +
                 fmt(base) + " / 2, 2) = " + fmt(slowStartThreshold));
            setCwnd(slowStartThreshold + 3.0, true,
                    "multiplicative decrease: ssthresh + 3 (three packets already reached the receiver)");
            setState(CongestionState::FastRecovery, "triple duplicate ACK");
            fastRetransmitPending = true;
        };

        return;
    };

    // New data acknowledged. RTT is sampled from the newest packet covered by
    // this ACK, but (Karn's algorithm) not if any packet it covers was ever
    // retransmitted: the ACK is then ambiguous, and the newest packet's
    // apparent RTT would include the time spent waiting for the repair.
    int sample = -1;
    bool coversRetransmission = false;
    int newestSentTime = -1;
    int newlyAcked = ack - lastAcked;

    lastAcked = ack;

    auto iter = outstandingPacks.begin();

    while (iter != outstandingPacks.end() && iter->first < ack) {
        if (iter->second.retransmitted) coversRetransmission = true;
        if (iter->first == ack - 1) newestSentTime = iter->second.sentTime;

        iter = outstandingPacks.erase(iter);
    };

    if (!coversRetransmission && newestSentTime >= 0) sample = currentTime - newestSentTime;
    if (retransmitNext < ack) retransmitNext = ack; // no need to resend what is now ACKed

    duplicateAckCount = 0;
    consecutiveTimeouts = 0;
    fastRetransmitPending = false;

    emit(EventType::AckReceived, ack, 0, newlyAcked, false,
         "ACK " + num(ack) + " acknowledges " + num(newlyAcked) + " new packet(s)");

    if (sample >= 0) updateRto(sample);
    else if (!config.adaptiveRto) retransmissionTimeout = config.initialRto; // undo backoff

    if (state == CongestionState::FastRecovery) {
        // Reno: the first new ACK ends recovery and deflates the window.
        setCwnd(slowStartThreshold, true, "Fast Recovery ends; window deflates to ssthresh");
        setState(CongestionState::CongestionAvoidance, "new ACK received after retransmission");
    } else if (congestionWindow < windowSize) {
        // Only grow while the congestion window is the limiting factor.
        if (state == CongestionState::SlowStart) {
            setCwnd(congestionWindow + 1.0, false, "Slow Start: +1 per ACK (doubles every RTT)");

            if (congestionWindow >= slowStartThreshold)
                setState(CongestionState::CongestionAvoidance,
                         "cwnd reached ssthresh " + fmt(slowStartThreshold));
        } else {
            setCwnd(congestionWindow + 1.0 / congestionWindow, false,
                    "Congestion Avoidance: +1/cwnd per ACK (about +1 per RTT, additive increase)");
        };
    };

    if (outstandingCount() > 0) restartTimer(currentTime);
    else timerRunning = false;
};

int Sender::checkTimeout(int currentTime) {
    currentTick = currentTime;

    if (!timerRunning || outstandingCount() == 0) return -1;

    if (currentTime - timerStart < retransmissionTimeout) return -1;

    timeouts++;
    consecutiveTimeouts++;

    double base = lossWindowBase();
    int oldRto = retransmissionTimeout;

    retransmissionTimeout = min(retransmissionTimeout * 2, config.maxRto);

    double oldSsthresh = slowStartThreshold;

    // ssthresh is only reduced once per loss event:
    //  - RFC 5681: if the retransmission itself times out, ssthresh is held;
    //  - a timeout during Fast Recovery belongs to the loss that already
    //    halved ssthresh (and cwnd is artificially inflated there), so it is
    //    kept as-is, as Linux does.
    if (consecutiveTimeouts == 1 && state != CongestionState::FastRecovery)
        slowStartThreshold = max(base / 2.0, 2.0);

    emit(EventType::Timeout, lastAcked, oldSsthresh, slowStartThreshold, true,
         "Retransmission timer expired for packet " + num(lastAcked) + " after " + num(oldRto) +
         " ticks. ssthresh " + fmt(oldSsthresh) + " -> " + fmt(slowStartThreshold) + ", RTO backs off " +
         num(oldRto) + " -> " + num(retransmissionTimeout));

    setCwnd(1.0, true, "timeout: window collapses to 1 packet");
    setState(CongestionState::SlowStart, "retransmission timeout");
    duplicateAckCount = 0;
    fastRetransmitPending = false;

    // Go back N: everything outstanding is presumed lost and resent from snd_una.
    retransmitNext = lastAcked;
    goBackEnd = nextSequence;
    timeoutRecoverPoint = nextSequence;
    restartTimer(currentTime);

    return lastAcked;
};
