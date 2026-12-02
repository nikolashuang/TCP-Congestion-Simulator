// Canvas rendering of the sender, link, receiver and sequence space.
// Draws only what the C++ engine reports in sim_state_json(): packet
// positions are interpolated between the engine's depart/arrive ticks.

const C = {
  bg: '#0e1626', panel: '#111a2c', border: '#1e2a42', text: '#dbe3f0', muted: '#8a97b1',
  blue: '#3b82f6', green: '#22c55e', red: '#ef4444', orange: '#f59e0b', violet: '#a78bfa', slate: '#334155',
};
const MONO = '11px ui-monospace, SFMono-Regular, Menlo, Consolas, monospace';

function roundRect(ctx, x, y, w, h, r) {
  ctx.beginPath();
  ctx.moveTo(x + r, y);
  ctx.arcTo(x + w, y, x + w, y + h, r);
  ctx.arcTo(x + w, y + h, x, y + h, r);
  ctx.arcTo(x, y + h, x, y, r);
  ctx.arcTo(x, y, x + w, y, r);
  ctx.closePath();
}

export class NetworkView {
  constructor(canvas) {
    this.canvas = canvas;
    this.ctx = canvas.getContext('2d');
    this.marks = []; // transient drop markers {x, y, born, label}
    this.resize();
    window.addEventListener('resize', () => this.resize());
  }

  resize() {
    const dpr = window.devicePixelRatio || 1;
    const rect = this.canvas.getBoundingClientRect();
    this.w = Math.max(320, rect.width);
    this.h = Math.max(240, rect.height);
    this.canvas.width = Math.round(this.w * dpr);
    this.canvas.height = Math.round(this.h * dpr);
    this.ctx.setTransform(dpr, 0, 0, dpr, 0, 0);
    this.layout();
  }

  layout() {
    const compact = this.w < 640;
    this.boxW = compact ? 104 : 168;
    this.pad = 12;
    this.stripH = 64;
    this.topH = this.h - this.stripH - this.pad;
    this.laneL = this.pad + this.boxW + 18;
    this.laneR = this.w - this.pad - this.boxW - 18;
    this.dataY = this.pad + this.topH * 0.36;
    this.ackY = this.pad + this.topH * 0.72;
  }

  // Called by the app for each PACKET_DROPPED event so the loss stays visible
  // for a few simulated ticks (it does not fade while playback is paused).
  addDropMark(event) {
    const queueOverflow = /queue full/.test(event.message);
    const x = queueOverflow ? this.laneL + 18 : (this.laneL + this.laneR) / 2;
    this.marks.push({ x, tick: event.tick, label: String(event.seq), queueOverflow });
    if (this.marks.length > 60) this.marks.shift();
  }

  clearMarks() { this.marks = []; }

  draw(state, progress) {
    const ctx = this.ctx;
    ctx.clearRect(0, 0, this.w, this.h);
    if (!state) return;
    // Engine state is "after tick T-1"; animate within that tick.
    const vt = Math.max(0, state.tick - 1 + progress);

    this.drawLanes(state);
    this.drawSender(state);
    this.drawReceiver(state);
    this.drawPackets(state, vt);
    this.drawAcks(state, vt);
    this.drawMarks(vt);
    this.drawSequenceStrip(state);
  }

  drawLanes(state) {
    const ctx = this.ctx;
    ctx.strokeStyle = C.border;
    ctx.lineWidth = 2;
    ctx.setLineDash([6, 6]);
    for (const y of [this.dataY, this.ackY]) {
      ctx.beginPath();
      ctx.moveTo(this.laneL, y);
      ctx.lineTo(this.laneR, y);
      ctx.stroke();
    }
    ctx.setLineDash([]);
    ctx.fillStyle = C.muted;
    ctx.font = MONO;
    ctx.textAlign = 'center';
    const mid = (this.laneL + this.laneR) / 2;
    const narrow = this.laneR - this.laneL < 260;
    ctx.fillText(narrow ? 'data →' : `data  →   latency ${state.network.latency} ticks`, mid, this.dataY - 22);
    ctx.fillText(narrow ? '← ACKs' : '←  cumulative ACKs', mid, this.ackY + 30);
  }

  box(x, title, lines) {
    const ctx = this.ctx;
    const y = this.pad, h = this.topH - this.pad;
    roundRect(ctx, x, y, this.boxW, h, 8);
    ctx.fillStyle = C.panel;
    ctx.fill();
    ctx.strokeStyle = C.border;
    ctx.lineWidth = 1;
    ctx.stroke();
    ctx.fillStyle = C.text;
    ctx.font = '600 12px Inter, system-ui, sans-serif';
    ctx.textAlign = 'left';
    ctx.fillText(title, x + 10, y + 18);
    ctx.font = MONO;
    lines.forEach((l, i) => {
      ctx.fillStyle = l.color || C.muted;
      ctx.fillText(l.text, x + 10, y + 36 + i * 15);
    });
    return y + 36 + lines.length * 15;
  }

  chips(x, y, maxW, maxY, items, label) {
    const ctx = this.ctx;
    ctx.fillStyle = C.muted;
    ctx.font = '10px Inter, system-ui, sans-serif';
    ctx.textAlign = 'left';
    ctx.fillText(label, x, y);
    y += 6;
    const cw = 30, ch = 16, gap = 3;
    const perRow = Math.max(1, Math.floor((maxW + gap) / (cw + gap)));
    const rows = Math.max(1, Math.floor((maxY - y + gap) / (ch + gap)));
    const capacity = perRow * rows;
    const shown = items.length > capacity ? items.slice(0, capacity - 1) : items;
    ctx.font = MONO;
    ctx.textAlign = 'center';
    shown.forEach((it, i) => {
      const cx = x + (i % perRow) * (cw + gap);
      const cy = y + Math.floor(i / perRow) * (ch + gap);
      roundRect(ctx, cx, cy, cw, ch, 3);
      ctx.fillStyle = it.color + '33';
      ctx.fill();
      ctx.strokeStyle = it.color;
      ctx.stroke();
      ctx.fillStyle = C.text;
      ctx.fillText(String(it.label), cx + cw / 2, cy + 12);
    });
    if (items.length > shown.length) {
      const i = shown.length;
      ctx.fillStyle = C.muted;
      ctx.fillText(`+${items.length - shown.length}`, x + (i % perRow) * (cw + gap) + cw / 2, y + Math.floor(i / perRow) * (ch + gap) + 12);
    }
    if (items.length === 0) {
      ctx.fillStyle = C.muted;
      ctx.textAlign = 'left';
      ctx.fillText('empty', x, y + 12);
    }
  }

  drawSender(state) {
    const s = state.sender;
    const x = this.pad;
    const y = this.box(x, 'SENDER', [
      { text: `cwnd ${s.cwnd.toFixed(2)}`, color: C.blue },
      { text: `next seq ${s.nextSequence}` },
      { text: `snd_una ${s.lastAcked}` },
    ]);
    const bottom = this.pad + this.topH - this.pad - 6;
    const queue = state.network.queue;
    const hasQueue = queue.length > 0 || state.network.queueDrops > 0;
    const split = hasQueue ? y + (bottom - y) * 0.62 : bottom;
    this.chips(x + 10, y + 8, this.boxW - 20, split - 4,
      s.outstandingPackets.map((p) => ({ label: p.seq, color: p.retx ? C.orange : C.blue })), 'Outstanding (unACKed)');
    if (hasQueue) {
      this.chips(x + 10, split + 8, this.boxW - 20, bottom,
        queue.map((p) => ({ label: p.seq, color: p.retx ? C.orange : C.slate })), `Bottleneck queue (${queue.length})`);
    }
  }

  drawReceiver(state) {
    const r = state.receiver;
    const x = this.w - this.pad - this.boxW;
    const y = this.box(x, 'RECEIVER', [
      { text: `expecting ${r.expected}`, color: C.green },
      { text: `delivered ${r.delivered}` },
      { text: `duplicates ${r.duplicates}` },
    ]);
    this.chips(x + 10, y + 8, this.boxW - 20, this.pad + this.topH - this.pad - 6,
      r.buffer.map((seq) => ({ label: seq, color: C.violet })), 'Out-of-order buffer');
  }

  // Groups items leaving in the same tick into a short "train" so bursts stay readable.
  trains(items, keyFn) {
    const groups = new Map();
    for (const it of items) {
      const k = keyFn(it);
      if (!groups.has(k)) groups.set(k, []);
      groups.get(k).push(it);
    }
    return groups;
  }

  drawPackets(state, vt) {
    const ctx = this.ctx;
    const span = this.laneR - this.laneL;
    const groups = this.trains(state.network.packets, (p) => p.depart + ':' + p.arrive);
    for (const group of groups.values()) {
      // network.packets is in transmission order: the first packet sent leads the train.
      const spacing = Math.min(34, (span * 0.85) / group.length);
      group.forEach((p, i) => {
        const dur = Math.max(1, p.arrive - p.depart);
        let frac = (vt - p.depart) / dur;
        let color = p.retx ? C.orange : C.blue;
        if (p.dropped) {
          const dropFrac = (p.dropTick - p.depart) / dur;
          if (frac >= dropFrac - 0.08) color = C.red;
          frac = Math.min(frac, dropFrac);
        }
        frac = Math.max(0, Math.min(1, frac));
        const x = this.laneL + frac * span - i * spacing;
        if (x < this.laneL - 4) return; // still serialising out of the sender
        this.packet(x, this.dataY, p.seq, color, spacing);
      });
    }
  }

  drawAcks(state, vt) {
    const span = this.laneR - this.laneL;
    const groups = this.trains(state.network.acks, (a) => a.depart);
    for (const group of groups.values()) {
      const spacing = Math.min(34, (span * 0.85) / group.length);
      group.forEach((a, i) => {
        const dur = Math.max(1, a.arrive - a.depart);
        const frac = Math.max(0, Math.min(1, (vt - a.depart) / dur));
        const x = this.laneR - frac * span + i * spacing;
        if (x > this.laneR + 4) return;
        this.packet(x, this.ackY, 'A' + a.ack, C.green, spacing);
      });
    }
  }

  packet(cx, cy, label, color, spacing) {
    const ctx = this.ctx;
    const w = Math.max(4, Math.min(30, spacing - 3)), h = 18;
    roundRect(ctx, cx - w / 2, cy - h / 2, w, h, Math.min(4, w / 2));
    ctx.fillStyle = color;
    ctx.fill();
    if (w >= 22) {
      ctx.fillStyle = '#fff';
      ctx.font = w >= 28 ? MONO : '9px ui-monospace, Menlo, Consolas, monospace';
      ctx.textAlign = 'center';
      ctx.fillText(String(label), cx, cy + 4);
    }
  }

  drawMarks(vt) {
    const ctx = this.ctx;
    const LIFE = 4; // ticks
    this.marks = this.marks.filter((m) => vt - m.tick < LIFE && vt >= m.tick - 1);
    // stack labels of simultaneous drops at the same spot
    const seen = new Map();
    for (const m of this.marks) {
      const key = Math.round(m.x);
      const n = seen.get(key) || 0;
      seen.set(key, n + 1);
      ctx.globalAlpha = Math.max(0.15, 1 - Math.max(0, vt - m.tick) / LIFE);
      ctx.strokeStyle = C.red;
      ctx.lineWidth = 3;
      const r = 8, y = this.dataY;
      if (n === 0) {
        ctx.beginPath();
        ctx.moveTo(m.x - r, y - r); ctx.lineTo(m.x + r, y + r);
        ctx.moveTo(m.x + r, y - r); ctx.lineTo(m.x - r, y + r);
        ctx.stroke();
      }
      ctx.fillStyle = C.red;
      ctx.font = MONO;
      ctx.textAlign = 'center';
      if (n < 4) ctx.fillText(`${m.label} lost${m.queueOverflow ? ' (queue full)' : ''}`, m.x, y + 24 + n * 13);
      else if (n === 4) ctx.fillText('…', m.x, y + 24 + n * 13);
      ctx.globalAlpha = 1;
    }
    ctx.lineWidth = 1;
  }

  // Sequence-number space as seen by the sender: ACKed | in flight | usable window | not yet allowed.
  drawSequenceStrip(state) {
    const ctx = this.ctx;
    const s = state.sender;
    const top = this.h - this.stripH + 4;
    const x0 = this.pad;
    const width = this.w - 2 * this.pad;
    const cell = 22;
    const n = Math.floor(width / cell);
    const start = Math.max(0, Math.min(s.lastAcked - 4, state.totalPackets - n));
    const windowEnd = s.lastAcked + s.effectiveWindow;
    const outstanding = new Map(s.outstandingPackets.map((p) => [p.seq, p]));

    ctx.font = '10px Inter, system-ui, sans-serif';
    ctx.textAlign = 'left';
    ctx.fillStyle = C.muted;
    ctx.fillText(width < 520
      ? `Window [${s.lastAcked}, ${windowEnd}) = ${s.effectiveWindow}`
      : `Sender sequence space — window [${s.lastAcked}, ${windowEnd}) = min(cwnd ${Math.floor(s.cwnd)}, rwnd ${s.windowSize}) = ${s.effectiveWindow}`, x0, top);

    const y = top + 8, h = 22;
    for (let i = 0; i < n; i++) {
      const seq = start + i;
      if (seq >= state.totalPackets) break;
      const x = x0 + i * cell;
      let fill = C.slate + '55', stroke = C.border;
      if (seq < s.lastAcked) { fill = C.green + '55'; stroke = C.green; }
      else if (outstanding.has(seq) && seq < s.nextSequence) {
        const p = outstanding.get(seq);
        fill = (p.retx ? C.orange : C.blue) + '66'; stroke = p.retx ? C.orange : C.blue;
      } else if (seq < windowEnd) { fill = 'transparent'; stroke = C.blue; }
      roundRect(ctx, x + 1, y, cell - 2, h, 3);
      ctx.fillStyle = fill;
      ctx.fill();
      ctx.strokeStyle = stroke;
      ctx.stroke();
      ctx.fillStyle = seq < windowEnd ? C.text : C.muted;
      ctx.font = '9px ui-monospace, Menlo, Consolas, monospace';
      ctx.textAlign = 'center';
      ctx.fillText(String(seq), x + cell / 2, y + 14);
    }
    // window bracket
    const wx0 = x0 + (s.lastAcked - start) * cell;
    const wx1 = x0 + Math.min(windowEnd - start, n) * cell;
    if (wx1 > wx0) {
      ctx.strokeStyle = C.blue;
      ctx.lineWidth = 2;
      ctx.beginPath();
      ctx.moveTo(wx0 + 1, y + h + 6); ctx.lineTo(wx0 + 1, y + h + 10); ctx.lineTo(wx1 - 1, y + h + 10); ctx.lineTo(wx1 - 1, y + h + 6);
      ctx.stroke();
      ctx.lineWidth = 1;
    }
  }
}
