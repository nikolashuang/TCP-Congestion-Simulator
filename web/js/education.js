// Educational text. The engine supplies *what* happened (event messages with
// the actual numbers); this file supplies *why* it matters.

export const TOPICS = [
  {
    title: 'TCP fundamentals',
    body: `<p>TCP gives applications a reliable, ordered byte stream over IP, which may lose, delay, duplicate or reorder packets. It achieves this with <b>sequence numbers</b>, <b>acknowledgements</b> and <b>retransmission</b>.</p>
<p>TCP also has to decide <i>how fast</i> to send. Flow control protects the receiver; <b>congestion control</b> protects the network. This simulator focuses on the second, using TCP Reno's algorithms (RFC 5681).</p>
<p class="try">Here sequence numbers count packets, not bytes, and time advances in discrete ticks.</p>`,
  },
  {
    title: 'Sliding window protocol',
    body: `<p>Waiting for each ACK before sending the next packet would leave the link idle for a full round trip. A sliding window lets the sender keep up to <code>W</code> unacknowledged packets in flight.</p>
<span class="formula">in flight = snd_nxt − snd_una  ≤  W</span>
<p>When an ACK advances <code>snd_una</code>, the window slides forward and new packets may be sent. The strip at the bottom of the network view shows this: green = ACKed, blue = in flight, outlined = allowed but not yet sent.</p>`,
    scenario: 'slow_start',
  },
  {
    title: 'Cumulative acknowledgements',
    body: `<p>An ACK carries the <b>next sequence number the receiver expects</b>, meaning "I have everything before this". If packet 20 is lost, packets 21, 22 and 23 still arrive and are buffered, but each one produces the same <code>ACK 20</code>. These repeats are <b>duplicate ACKs</b>.</p>
<p>When 20 is finally retransmitted and arrives, the receiver drains its buffer and the ACK jumps straight to 24, so one ACK can acknowledge many packets.</p>`,
    scenario: 'fast_retransmit',
  },
  {
    title: 'RTT versus RTO',
    body: `<p><b>RTT</b> (round-trip time) is measured: the time from sending a packet to receiving its ACK. <b>RTO</b> (retransmission timeout) is how long the sender waits before assuming loss. It is derived from RTT samples (RFC 6298):</p>
<span class="formula">SRTT   ← 7/8·SRTT + 1/8·R
RTTVAR ← 3/4·RTTVAR + 1/4·|SRTT − R|
RTO    = SRTT + max(G, 4·RTTVAR)</span>
<p>If the RTO is too short, TCP retransmits packets that were only delayed; if it is too long, recovery stalls. Each timeout doubles the RTO (exponential backoff), and <b>Karn's algorithm</b> never samples RTT from retransmitted packets, because it is ambiguous which copy was ACKed.</p>`,
    scenario: 'timeout',
  },
  {
    title: 'Congestion window vs receiver window',
    body: `<p>Two limits apply at once:</p>
<p><b>rwnd</b> (receiver window, "Window limit" here) is how much the <i>receiver</i> can buffer. That is flow control.<br>
<b>cwnd</b> (congestion window) is the sender's estimate of what the <i>network</i> can carry. That is congestion control.</p>
<span class="formula">effective window = min(cwnd, rwnd)</span>
<p>Whichever is smaller limits sending. When rwnd is the limit, growing cwnd further is pointless, so this simulator stops growing it there.</p>`,
  },
  {
    title: 'Slow Start',
    body: `<p>At the start, or after a timeout, TCP doesn't know the path capacity. It begins with a small cwnd and adds <b>1 packet per ACK</b>. Every packet in a window produces an ACK, so cwnd <b>doubles every RTT</b>: 1, 2, 4, 8...</p>
<span class="formula">on new ACK:  cwnd += 1        (while cwnd < ssthresh)</span>
<p>"Slow" refers to starting at 1 rather than blasting a full window. The growth itself is exponential. It stops when cwnd reaches <b>ssthresh</b>, or when loss occurs.</p>`,
    scenario: 'slow_start',
  },
  {
    title: 'Congestion Avoidance',
    body: `<p>Once cwnd ≥ ssthresh, TCP is near the point where it last saw loss, so it probes cautiously: each ACK adds <code>1/cwnd</code>. A full window of ACKs then adds about <b>one packet per RTT</b>.</p>
<span class="formula">on new ACK:  cwnd += 1 / cwnd</span>
<p>On the cwnd chart this appears as a straight, gently rising line instead of a steep curve.</p>`,
    scenario: 'congestion_avoidance',
  },
  {
    title: 'AIMD',
    body: `<p><b>Additive Increase, Multiplicative Decrease</b>: grow by about +1 packet per RTT, and halve on loss. Across many flows sharing a link, AIMD converges toward a fair and efficient share; with a single flow it produces the characteristic <b>sawtooth</b>.</p>
<span class="formula">no loss: cwnd ← cwnd + 1   (per RTT)
loss:    ssthresh ← max(cwnd/2, 2)</span>
<p>In the sawtooth scenario, losses happen when cwnd exceeds what the path can hold: bandwidth × RTT (10 packets) plus the queue (10 packets) = 20.</p>`,
    scenario: 'aimd_sawtooth',
  },
  {
    title: 'Fast Retransmit',
    body: `<p>A single duplicate ACK might only mean reordering. <b>Three</b> duplicate ACKs strongly suggest the packet is lost while later ones are still getting through. TCP retransmits immediately instead of waiting for the RTO:</p>
<span class="formula">3rd duplicate ACK:
  ssthresh ← max(min(cwnd, FlightSize) / 2, 2)
  retransmit snd_una</span>
<p>This usually recovers a loss in about one RTT instead of a full timeout.</p>`,
    scenario: 'fast_retransmit',
  },
  {
    title: 'Fast Recovery (Reno)',
    body: `<p>Since duplicate ACKs prove packets are still leaving the network, collapsing to cwnd = 1 would be needlessly harsh. Reno instead:</p>
<span class="formula">enter:  cwnd ← ssthresh + 3
each further dup ACK:  cwnd += 1   (inflation)
first new ACK:  cwnd ← ssthresh     (deflation) → Congestion Avoidance</span>
<p>Inflation lets new packets go out while the hole is being repaired. Reno exits on the first new ACK even if it is a <i>partial</i> ACK, so two losses in one window cause two halvings. NewReno (RFC 6582) and SACK fix this.</p>`,
    scenario: 'fast_recovery',
  },
  {
    title: 'Timeouts',
    body: `<p>If too few packets get through to generate three duplicate ACKs (small window, or several losses in a row), only the retransmission timer can detect the loss. A timeout is treated as a severe congestion signal:</p>
<span class="formula">ssthresh ← max(min(cwnd, FlightSize) / 2, 2)
cwnd ← 1,  RTO ← 2·RTO,  go back to snd_una</span>
<p>The sender then slow-starts again. Without SACK it cannot know which later packets arrived, so it resends from the first unacknowledged one.</p>`,
    scenario: 'timeout',
  },
  {
    title: 'What this simulator simplifies',
    body: `<p>Sequence numbers count whole packets; there is no handshake, FIN, or byte stream. Time is discrete ticks, and all events within a tick are processed together. Every packet is ACKed immediately (no delayed ACKs). ACKs are never lost or reordered, and there is no SACK, ECN, or window scaling.</p>
<p>The congestion control itself follows RFC 5681 Reno, with RFC 6298 RTO estimation. See the README's <i>Known limitations</i> for the full list.</p>`,
  },
];

// Picks the most instructive event out of those produced by one step.
const PRIORITY = {
  TIMEOUT: 100, FAST_RETRANSMIT: 90, TRANSFER_COMPLETE: 85, PACKET_DROPPED: 80, STATE_CHANGE: 70,
  DUPLICATE_ACK: 40, PACKET_BUFFERED: 30, CWND_CHANGE: 20,
};

export function pickNotable(events) {
  let best = null, bestScore = 0;
  for (const e of events) {
    let score = PRIORITY[e.type] || 0;
    if (e.type === 'CWND_CHANGE' && !e.major) score = 0;
    if (e.type === 'DUPLICATE_ACK' && e.after !== 1 && e.after !== 3) score = 0;
    if (score > bestScore) { best = e; bestScore = score; }
  }
  return best;
}

// Events that pause playback when "pause on events" is checked.
export function isPauseWorthy(e) {
  return e.type === 'TIMEOUT' || e.type === 'FAST_RETRANSMIT' || e.type === 'PACKET_DROPPED' ||
    (e.type === 'STATE_CHANGE' && e.after === 1 && e.before === 2); // Fast Recovery -> CA
}

export function explain(e) {
  switch (e.type) {
    case 'PACKET_DROPPED':
      if (/queue full/.test(e.message)) {
        return { tone: 'loss', title: `Congestion loss: packet ${e.seq}`, body:
          'The bottleneck queue was full, so the router discarded the packet (drop-tail). This is the signal congestion control reacts to: the sender is offering more than bandwidth × RTT + buffer.' };
      }
      return { tone: 'loss', title: `Packet ${e.seq} lost`, body:
        'The sender does not know yet. It will find out from duplicate ACKs if later packets arrive (fast retransmit), or from its retransmission timer if they do not.' };
    case 'PACKET_BUFFERED':
      return { tone: 'recovery', title: `Out-of-order arrival: packet ${e.seq}`, body:
        'There is a gap before this packet, so the receiver cannot deliver it yet. It buffers the packet and repeats its cumulative ACK for the missing one, which the sender sees as a duplicate ACK.' };
    case 'DUPLICATE_ACK':
      if (e.after >= 3) return { tone: 'recovery', title: `Third duplicate ACK for ${e.seq}`, body:
        'Three duplicates almost certainly mean the packet is lost rather than reordered.' };
      return { tone: 'recovery', title: `Duplicate ACK for ${e.seq}`, body:
        'The receiver is still missing this packet, but something after it arrived. One or two duplicates could just be reordering, so TCP waits for a third before acting.' };
    case 'FAST_RETRANSMIT':
      return { tone: 'recovery', title: `Fast retransmit of packet ${e.seq}`, body:
        'Instead of waiting for the timer, the sender resends the missing packet now and halves ssthresh. Reno then enters Fast Recovery with cwnd = ssthresh + 3, since three packets have already left the network.' };
    case 'TIMEOUT':
      return { tone: 'loss', title: `Retransmission timeout (packet ${e.seq})`, body:
        'Not enough duplicate ACKs arrived to trigger fast retransmit, so the timer fired. TCP treats this as heavy congestion: cwnd drops to 1, ssthresh is halved, the RTO doubles, and the sender slow-starts again from the first unacknowledged packet.' };
    case 'STATE_CHANGE': {
      const to = ['Slow Start', 'Congestion Avoidance', 'Fast Recovery'][e.after];
      if (to === 'Congestion Avoidance' && e.before === 2) return { tone: 'good', title: 'Fast Recovery complete', body:
        'A new ACK confirmed the retransmission filled the hole. cwnd deflates to ssthresh, half its pre-loss value, and additive increase resumes: multiplicative decrease without a full restart.' };
      if (to === 'Congestion Avoidance') return { tone: 'good', title: 'Entering Congestion Avoidance', body:
        'cwnd reached ssthresh, so exponential growth stops. From here cwnd grows by about one packet per RTT (additive increase).' };
      if (to === 'Fast Recovery') return { tone: 'recovery', title: 'Entering Fast Recovery', body:
        'Each further duplicate ACK inflates cwnd by 1, letting new data flow while the lost packet is repaired.' };
      return { tone: 'loss', title: 'Back to Slow Start', body: 'After a timeout, cwnd restarts from 1 and grows exponentially up to the new, halved ssthresh.' };
    }
    case 'CWND_CHANGE':
      return { tone: e.after < e.before ? 'loss' : 'good', title: `cwnd ${e.before.toFixed(2)} → ${e.after.toFixed(2)}`, body: '' };
    case 'TRANSFER_COMPLETE':
      return { tone: 'good', title: 'Transfer complete', body:
        'Every packet has been acknowledged. Use the charts and event log to trace how each loss changed the window.' };
    default:
      return null;
  }
}

// Event-log categories used by the filters.
export function categoryOf(e) {
  switch (e.type) {
    case 'PACKET_SENT': case 'PACKET_DELIVERED': case 'PACKET_BUFFERED': case 'PACKET_DUPLICATE': return 'data';
    case 'ACK_SENT': case 'ACK_RECEIVED': return 'ack';
    case 'PACKET_DROPPED': case 'PACKET_RETRANSMITTED': case 'DUPLICATE_ACK': case 'FAST_RETRANSMIT': case 'TIMEOUT': return 'loss';
    case 'CWND_CHANGE': return e.major ? 'cc' : 'minor';
    case 'RTT_SAMPLE': return 'minor';
    default: return 'cc';
  }
}

export function kindClass(type) {
  switch (type) {
    case 'PACKET_SENT': case 'PACKET_DELIVERED': return 'k-data';
    case 'PACKET_BUFFERED': case 'PACKET_DUPLICATE': return 'k-cc';
    case 'ACK_SENT': case 'ACK_RECEIVED': return 'k-ack';
    case 'DUPLICATE_ACK': case 'PACKET_RETRANSMITTED': case 'FAST_RETRANSMIT': return 'k-retx';
    case 'PACKET_DROPPED': case 'TIMEOUT': return 'k-loss';
    case 'TRANSFER_COMPLETE': return 'k-ok';
    default: return 'k-cc';
  }
}
