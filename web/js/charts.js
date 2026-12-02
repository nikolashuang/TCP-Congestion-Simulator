// Minimal dependency-free canvas chart: line series, point series,
// vertical annotation markers, and a hover tooltip.

const AXIS = '#2a3754', GRID = '#1a2438', TEXT = '#8a97b1';
const FONT = '11px ui-monospace, SFMono-Regular, Menlo, Consolas, monospace';

function niceStep(range, target) {
  const raw = range / Math.max(1, target);
  const mag = Math.pow(10, Math.floor(Math.log10(raw)));
  const n = raw / mag;
  return (n < 1.5 ? 1 : n < 3 ? 2 : n < 7 ? 5 : 10) * mag;
}

export class Chart {
  constructor(canvas, opts = {}) {
    this.canvas = canvas;
    this.ctx = canvas.getContext('2d');
    this.opts = { yLabel: '', xLabel: 'tick', minYMax: 1, ...opts };
    this.data = { series: [], dots: [], markers: [] };
    this.hoverX = null;
    this.tip = document.createElement('div');
    this.tip.className = 'chart-tip';
    this.tip.hidden = true;
    canvas.parentElement.appendChild(this.tip);
    canvas.addEventListener('mousemove', (e) => this.onMove(e));
    canvas.addEventListener('mouseleave', () => { this.hoverX = null; this.tip.hidden = true; this.render(); });
    this.resize();
    window.addEventListener('resize', () => { this.resize(); this.render(); });
  }

  resize() {
    const dpr = window.devicePixelRatio || 1;
    const r = this.canvas.getBoundingClientRect();
    this.w = Math.max(200, r.width);
    this.h = Math.max(120, r.height);
    this.canvas.width = Math.round(this.w * dpr);
    this.canvas.height = Math.round(this.h * dpr);
    this.ctx.setTransform(dpr, 0, 0, dpr, 0, 0);
    this.plot = { l: 44, r: this.w - 10, t: 10, b: this.h - 24 };
  }

  setData(data) { this.data = { series: [], dots: [], markers: [], ...data }; this.render(); }

  bounds() {
    let xMax = this.opts.minXMax || 50, yMax = this.opts.minYMax;
    for (const s of this.data.series) for (const p of s.points) { if (p[0] > xMax) xMax = p[0]; if (p[1] > yMax) yMax = p[1]; }
    for (const s of this.data.dots) for (const p of s.points) { if (p[0] > xMax) xMax = p[0]; if (p[1] > yMax) yMax = p[1]; }
    if (this.opts.xMax) xMax = Math.max(xMax, this.opts.xMax);
    if (this.opts.yMax) yMax = Math.max(yMax, this.opts.yMax);
    return { xMax, yMax: yMax * 1.08 };
  }

  sx(x) { return this.plot.l + (x / this.b.xMax) * (this.plot.r - this.plot.l); }
  sy(y) { return this.plot.b - (y / this.b.yMax) * (this.plot.b - this.plot.t); }

  render() {
    const ctx = this.ctx, p = this.plot;
    this.b = this.bounds();
    ctx.clearRect(0, 0, this.w, this.h);

    // grid + axes
    ctx.font = FONT;
    ctx.fillStyle = TEXT;
    ctx.strokeStyle = GRID;
    ctx.lineWidth = 1;
    const yStep = niceStep(this.b.yMax, 5);
    ctx.textAlign = 'right';
    for (let y = 0; y <= this.b.yMax; y += yStep) {
      const py = Math.round(this.sy(y)) + 0.5;
      ctx.beginPath(); ctx.moveTo(p.l, py); ctx.lineTo(p.r, py); ctx.stroke();
      ctx.fillText(+y.toFixed(2) + '', p.l - 6, py + 4);
    }
    const xStep = niceStep(this.b.xMax, Math.max(3, Math.floor((p.r - p.l) / 80)));
    ctx.textAlign = 'center';
    for (let x = 0; x <= this.b.xMax; x += xStep) {
      const px = Math.round(this.sx(x)) + 0.5;
      ctx.beginPath(); ctx.moveTo(px, p.t); ctx.lineTo(px, p.b); ctx.stroke();
      ctx.fillText(String(Math.round(x)), px, p.b + 15);
    }
    ctx.strokeStyle = AXIS;
    ctx.beginPath(); ctx.moveTo(p.l, p.t); ctx.lineTo(p.l, p.b); ctx.lineTo(p.r, p.b); ctx.stroke();
    if (this.opts.yLabel) {
      ctx.save();
      ctx.translate(11, (p.t + p.b) / 2);
      ctx.rotate(-Math.PI / 2);
      ctx.fillText(this.opts.yLabel, 0, 0);
      ctx.restore();
    }

    // markers
    const dense = this.data.markers.length > (p.r - p.l) / 40;
    for (const m of this.data.markers) {
      const px = Math.round(this.sx(m.x)) + 0.5;
      ctx.strokeStyle = m.color + '88';
      ctx.setLineDash([3, 3]);
      ctx.beginPath(); ctx.moveTo(px, p.t); ctx.lineTo(px, p.b); ctx.stroke();
      ctx.setLineDash([]);
      if (!dense) {
        ctx.fillStyle = m.color;
        ctx.textAlign = 'center';
        ctx.fillText(m.label, px, p.t + 10);
      }
    }

    // line series (min/max per pixel column keeps peaks on long runs)
    for (const s of this.data.series) {
      if (!s.points.length) continue;
      ctx.strokeStyle = s.color;
      ctx.lineWidth = s.width || 1.8;
      ctx.setLineDash(s.dashed ? [6, 4] : []);
      ctx.beginPath();
      const pts = s.points;
      const perPx = pts.length / Math.max(1, p.r - p.l);
      if (perPx <= 2) {
        pts.forEach((pt, i) => {
          const x = this.sx(pt[0]), y = this.sy(pt[1]);
          if (i === 0) ctx.moveTo(x, y);
          else if (s.step) { ctx.lineTo(x, this.sy(pts[i - 1][1])); ctx.lineTo(x, y); }
          else ctx.lineTo(x, y);
        });
      } else {
        let col = -1, lo = 0, hi = 0, first = true;
        const flush = () => {
          if (col < 0) return;
          if (first) { ctx.moveTo(col, this.sy(lo)); first = false; }
          ctx.lineTo(col, this.sy(lo));
          ctx.lineTo(col, this.sy(hi));
        };
        for (const pt of pts) {
          const c = Math.round(this.sx(pt[0]));
          if (c !== col) { flush(); col = c; lo = hi = pt[1]; }
          else { lo = Math.min(lo, pt[1]); hi = Math.max(hi, pt[1]); }
        }
        flush();
      }
      ctx.stroke();
      ctx.setLineDash([]);
    }

    // point series
    for (const s of this.data.dots) {
      ctx.fillStyle = s.color;
      ctx.strokeStyle = s.color;
      const r = s.radius || 2;
      for (const pt of s.points) {
        const x = this.sx(pt[0]), y = this.sy(pt[1]);
        if (s.shape === 'x') {
          ctx.lineWidth = 1.6;
          ctx.beginPath();
          ctx.moveTo(x - 3, y - 3); ctx.lineTo(x + 3, y + 3);
          ctx.moveTo(x + 3, y - 3); ctx.lineTo(x - 3, y + 3);
          ctx.stroke();
        } else {
          ctx.fillRect(x - r / 2, y - r / 2, r, r);
        }
      }
    }
    ctx.lineWidth = 1;

    // hover crosshair
    if (this.hoverX !== null) {
      const px = Math.round(this.sx(this.hoverX)) + 0.5;
      ctx.strokeStyle = '#94a3b8';
      ctx.beginPath(); ctx.moveTo(px, p.t); ctx.lineTo(px, p.b); ctx.stroke();
    }
  }

  onMove(e) {
    if (!this.b) return;
    const r = this.canvas.getBoundingClientRect();
    const mx = e.clientX - r.left;
    if (mx < this.plot.l || mx > this.plot.r) { this.hoverX = null; this.tip.hidden = true; this.render(); return; }
    const x = Math.round(((mx - this.plot.l) / (this.plot.r - this.plot.l)) * this.b.xMax);
    this.hoverX = x;
    const lines = [`tick ${x}`];
    for (const s of this.data.series) {
      const pt = findAt(s.points, x);
      if (pt) lines.push(`<span style="color:${s.color}">${s.name}</span> ${fmt(pt[1])}`);
    }
    const tol = Math.max(1, this.b.xMax / 200);
    for (const m of this.data.markers) if (Math.abs(m.x - x) <= tol) lines.push(`<span style="color:${m.color}">${escapeHtml(m.text)}</span>`);
    if (this.opts.tooltipExtra) lines.push(...this.opts.tooltipExtra(x));
    this.tip.innerHTML = lines.join('<br>');
    this.tip.hidden = false;
    const tw = this.tip.offsetWidth;
    this.tip.style.left = Math.min(mx + 12, this.w - tw - 4) + 'px';
    this.tip.style.top = '8px';
    this.render();
  }
}

function findAt(points, x) {
  // points are sorted by x; binary search for the last point <= x
  let lo = 0, hi = points.length - 1, best = null;
  while (lo <= hi) {
    const mid = (lo + hi) >> 1;
    if (points[mid][0] <= x) { best = points[mid]; lo = mid + 1; } else hi = mid - 1;
  }
  return best;
}
function fmt(v) { return Number.isInteger(v) ? String(v) : v.toFixed(2); }
export function escapeHtml(s) {
  return String(s).replace(/[&<>"]/g, (c) => ({ '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;' }[c]));
}
