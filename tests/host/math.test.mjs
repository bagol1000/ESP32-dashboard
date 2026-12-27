// Host-side checks of the pure math used on the device.
// The formulas below are mirrored 1:1 in lvgl_port.c (rotation) and
// widget_candles.cpp (price_to_y / y_to_price). Run: node tests/host/math.test.mjs
import assert from 'node:assert/strict';

const LW = 820, LH = 320;   // logical landscape
const PW = 320, PH = 820;   // physical portrait panel

// ---- lvgl_port.c: rot_map() ----
function rotMap(rot, x, y) {
  if (rot === 90) return [PW - 1 - y, x];
  return [y, PH - 1 - x];           // 270
}

// ---- widget_candles.cpp ----
function priceToY(v, lo, hi, top, h) {
  if (hi - lo < 1e-9) return top + Math.floor(h / 2);
  return top + Math.round((hi - v) * (h - 1) / (hi - lo));
}
function yToPrice(y, lo, hi, top, h) {
  return hi - (y - top) * (hi - lo) / (h - 1);
}

let passed = 0;
function test(name, fn) { fn(); passed++; console.log('PASS', name); }

for (const rot of [90, 270]) {
  test(`rotation ${rot} is a bijection 820x320 -> 320x820`, () => {
    const seen = new Uint8Array(PW * PH);
    for (let y = 0; y < LH; y++) for (let x = 0; x < LW; x++) {
      const [px, py] = rotMap(rot, x, y);
      assert.ok(px >= 0 && px < PW && py >= 0 && py < PH, `out of range ${px},${py}`);
      const i = py * PW + px;
      assert.equal(seen[i], 0, `pixel ${px},${py} written twice`);
      seen[i] = 1;
    }
    assert.equal(seen.reduce((a, b) => a + b, 0), PW * PH);
  });
}

test('rotation 90 corners', () => {
  assert.deepEqual(rotMap(90, 0, 0), [319, 0]);
  assert.deepEqual(rotMap(90, 819, 319), [0, 819]);
});
test('rotation 270 corners', () => {
  assert.deepEqual(rotMap(270, 0, 0), [0, 819]);
  assert.deepEqual(rotMap(270, 819, 319), [319, 0]);
});

test('priceToY maps hi to top and lo to bottom row', () => {
  assert.equal(priceToY(110, 100, 110, 6, 190), 6);
  assert.equal(priceToY(100, 100, 110, 6, 190), 6 + 189);
  assert.equal(priceToY(105, 100, 110, 0, 101), 50);
});
test('priceToY flat range is centred', () => {
  assert.equal(priceToY(5, 5, 5, 10, 100), 60);
});
test('yToPrice inverts priceToY at grid lines', () => {
  const lo = 96500.5, hi = 98123.25, top = 4, h = 188;
  for (const y of [4, 50, 100, 191]) {
    const p = yToPrice(y, lo, hi, top, h);
    assert.ok(Math.abs(priceToY(p, lo, hi, top, h) - y) <= 1);
  }
});

// ---- widget_candles.cpp: whole-pixel candle grid ----
function candleXc(i, count, xRight, cw) {
  return xRight - (count - 1 - i) * cw - Math.trunc(cw / 2);
}
function candleGeometry(plotW, count, minSlots = 40) {
  const slots = count > minSlots ? count : minSlots;
  let cw = Math.trunc(plotW / slots);
  if (cw < 3) cw = 3;
  let bw = Math.round(cw * 0.62);
  if (bw % 2 === 0) bw++;
  if (bw > cw - 1) bw = cw - 1;
  if (bw < 1) bw = 1;
  return { cw, bw };
}

test('candles: equal spacing, odd body, no overlap, inside the plot', () => {
  const x0 = 248, plotW = 496;                       // candle screen: 820 - 236 - 20 - 68
  const xRight = x0 + plotW - 1;
  for (const count of [2, 5, 39, 40, 41, 64]) {
    const { cw, bw } = candleGeometry(plotW, count);
    assert.equal(bw % 2, 1, 'body width is odd so the wick is centred');
    assert.ok(bw < cw, 'at least 1 px between bodies');
    let prevRight = -Infinity;
    for (let i = 0; i < count; i++) {
      const xc = candleXc(i, count, xRight, cw);
      const left = xc - Math.trunc(bw / 2), right = xc + Math.trunc(bw / 2);
      assert.ok(left >= x0 && right <= xRight, `candle ${i}/${count} inside the plot`);
      assert.ok(left > prevRight, 'bodies do not touch');
      if (i > 0) assert.equal(xc - candleXc(i - 1, count, xRight, cw), cw, 'constant pitch');
      prevRight = right;
    }
  }
});

// ---- lvgl_port.c: 16x16 SRAM-tiled rotate_area() ----
function rotateAreaTiled(rot, src, dst, a, tile = 16) {
  const x1 = Math.max(0, a.x1), y1 = Math.max(0, a.y1);
  const x2 = Math.min(LW - 1, a.x2), y2 = Math.min(LH - 1, a.y2);
  if (x2 < x1 || y2 < y1) return;
  const inTile = Array.from({ length: tile }, () => new Uint32Array(tile));
  const outTile = Array.from({ length: tile }, () => new Uint32Array(tile));

  for (let by = y1; by <= y2; by += tile) {
    const bh = (by + tile <= y2 + 1) ? tile : (y2 + 1 - by);
    for (let bx = x1; bx <= x2; bx += tile) {
      const bw = (bx + tile <= x2 + 1) ? tile : (x2 + 1 - bx);
      for (let r = 0; r < bh; r++) {
        for (let c = 0; c < bw; c++) inTile[r][c] = src[(by + r) * LW + (bx + c)];
      }
      if (rot === 90) {
        const px0 = LH - by - bh;
        for (let r = 0; r < bh; r++) {
          const dstCol = bh - 1 - r;
          for (let c = 0; c < bw; c++) outTile[c][dstCol] = inTile[r][c];
        }
        for (let c = 0; c < bw; c++) {
          for (let k = 0; k < bh; k++) dst[(bx + c) * LH + px0 + k] = outTile[c][k];
        }
      } else {
        const py0 = LW - bx - bw;
        for (let r = 0; r < bh; r++) {
          for (let c = 0; c < bw; c++) outTile[bw - 1 - c][r] = inTile[r][c];
        }
        for (let k = 0; k < bw; k++) {
          for (let r = 0; r < bh; r++) dst[(py0 + k) * LH + by + r] = outTile[k][r];
        }
      }
    }
  }
}

for (const rot of [90, 270]) {
  test(`tiled rotate_area (${rot}) matches rotMap for full screen and misaligned sub-rects`, () => {
    const src = new Uint32Array(LW * LH);
    for (let i = 0; i < src.length; i++) src[i] = i + 1;
    const areas = [
      { x1: 0, y1: 0, x2: LW - 1, y2: LH - 1 },
      { x1: 3, y1: 7, x2: 55, y2: 41 },
      { x1: 805, y1: 305, x2: 819, y2: 319 },
      { x1: 15, y1: 15, x2: 17, y2: 17 },
      { x1: 410, y1: 160, x2: 410, y2: 160 },
    ];
    for (const a of areas) {
      const dst = new Uint32Array(PW * PH);
      rotateAreaTiled(rot, src, dst, a);
      for (let y = a.y1; y <= a.y2; y++) {
        for (let x = a.x1; x <= a.x2; x++) {
          const [px, py] = rotMap(rot, x, y);
          assert.equal(dst[py * PW + px], src[y * LW + x], `rot=${rot} (${x},${y}) -> (${px},${py})`);
        }
      }
    }
  });
}

// ---- widget_candles.cpp: nice_step() ----
function niceStep(span, target) {
  if (span <= 0 || target < 1) return 1;
  const raw = span / target;
  const mag = Math.pow(10, Math.floor(Math.log10(raw)));
  const norm = raw / mag;
  const step = norm <= 1.5 ? 1 : norm <= 3.0 ? 2 : norm <= 7.0 ? 5 : 10;
  return step * mag;
}

test('niceStep selects clean 1/2/5 * 10^n tick spacing across scales', () => {
  assert.equal(niceStep(10, 5), 2);
  assert.equal(niceStep(24, 5), 5);
  assert.equal(niceStep(1000, 5), 200);
  assert.ok(Math.abs(niceStep(0.042, 5) - 0.01) < 1e-9);
  assert.equal(niceStep(1500, 5), 200);
  assert.equal(niceStep(1600, 5), 500);
});

// ---- screen_macro.cpp: piecewise-linear VIX scale (0..20, 20..30, 30..60) ----
function vixNorm(v) {
  if (v <= 0) return 0;
  if (v >= 60) return 1;
  if (v <= 20) return (v / 20) / 3;
  if (v <= 30) return (1 + (v - 20) / 10) / 3;
  return (2 + (v - 30) / 30) / 3;
}

test('VIX piecewise-linear scale places zone boundaries at 1/3 and 2/3', () => {
  assert.equal(vixNorm(0), 0);
  assert.ok(Math.abs(vixNorm(20) - 1 / 3) < 1e-9);
  assert.ok(Math.abs(vixNorm(30) - 2 / 3) < 1e-9);
  assert.equal(vixNorm(60), 1);
  assert.equal(vixNorm(95), 1);
});

// ---- widget_candles.cpp: EMA(9) / EMA(20) overlay ----
function emaSeries(closes, period) {
  if (!closes.length) return [];
  const alpha = 2 / (period + 1);
  const out = [closes[0]];
  let ema = closes[0];
  for (let i = 1; i < closes.length; i++) {
    ema = alpha * closes[i] + (1 - alpha) * ema;
    out.push(ema);
  }
  return out;
}

test('emaSeries seeds at closes[0], preserves constants, and EMA(9) leads EMA(20)', () => {
  assert.deepEqual(emaSeries([], 9), []);
  assert.deepEqual(emaSeries([42], 20), [42]);

  const flat = Array(25).fill(105.5);
  for (const p of [9, 20]) {
    const res = emaSeries(flat, p);
    assert.equal(res.length, flat.length);
    for (const v of res) assert.ok(Math.abs(v - 105.5) < 1e-12);
  }

  // Exact single-step smoothing factors: 2/(9+1)=0.2, 2/(20+1)=2/21
  assert.ok(Math.abs(emaSeries([100, 110], 9)[1] - 102) < 1e-12);
  assert.ok(Math.abs(emaSeries([100, 121], 20)[1] - 102) < 1e-12);

  // Step jump: EMA(9) responds faster than EMA(20), both rise monotonically toward 200
  const step = [100, ...Array(30).fill(200)];
  const e9 = emaSeries(step, 9);
  const e20 = emaSeries(step, 20);
  assert.equal(e9[0], 100);
  assert.equal(e20[0], 100);
  for (let i = 1; i < step.length; i++) {
    assert.ok(e9[i] > e9[i - 1], `EMA9 rising at ${i}`);
    assert.ok(e20[i] > e20[i - 1], `EMA20 rising at ${i}`);
    assert.ok(e9[i] > e20[i], `EMA9 faster than EMA20 at ${i}`);
    assert.ok(e9[i] < 200 && e20[i] < 200);
  }
});

// ---- screen_chart.cpp: compute_rsi14() ----
function rsi14(closes) {
  if (closes.length < 15) return -1;
  let gain = 0, loss = 0;
  for (let i = 1; i <= 14; i++) {
    const d = closes[i] - closes[i - 1];
    if (d > 0) gain += d;
    else if (d < 0) loss -= d;
  }
  let avgGain = gain / 14;
  let avgLoss = loss / 14;
  for (let i = 15; i < closes.length; i++) {
    const d = closes[i] - closes[i - 1];
    const g = d > 0 ? d : 0;
    const l = d < 0 ? -d : 0;
    avgGain = (avgGain * 13 + g) / 14;
    avgLoss = (avgLoss * 13 + l) / 14;
  }
  if (avgGain === 0 && avgLoss === 0) return 50;
  if (avgLoss === 0) return 100;
  return 100 - (100 / (1 + avgGain / avgLoss));
}

test('rsi14 handles short/flat/monotonic series and matches exact Wilder smoothing', () => {
  assert.equal(rsi14([]), -1);
  assert.equal(rsi14([100]), -1);
  assert.equal(rsi14(Array(14).fill(100)), -1);

  assert.equal(rsi14(Array(15).fill(100)), 50);
  assert.equal(rsi14(Array(30).fill(100)), 50);

  const up = Array.from({ length: 20 }, (_, i) => 100 + i);
  const dn = Array.from({ length: 20 }, (_, i) => 100 - i);
  assert.equal(rsi14(up), 100);
  assert.equal(rsi14(dn), 0);

  // Equal alternating +1 / -1 over 14 diffs -> exact 50
  const alt = Array.from({ length: 15 }, (_, i) => (i % 2 === 0 ? 100 : 101));
  assert.ok(Math.abs(rsi14(alt) - 50) < 1e-12);

  // Exact Wilder check: 10 diffs of +2, 4 diffs of -1 => avgGain=20/14, avgLoss=4/14, RS=5 => 83.3333...
  const seq = [100];
  for (let i = 0; i < 10; i++) seq.push(seq[seq.length - 1] + 2);
  for (let i = 0; i < 4; i++) seq.push(seq[seq.length - 1] - 1);
  assert.ok(Math.abs(rsi14(seq) - (100 - 100 / 6)) < 1e-9);

  // Next diff -2: avgGain=(20/14*13)/14=260/196, avgLoss=(4/14*13+2)/14=80/196, RS=3.25
  seq.push(seq[seq.length - 1] - 2);
  assert.ok(Math.abs(rsi14(seq) - (100 - 100 / 4.25)) < 1e-9);

  // Overbought / oversold classification bounds
  const mostlyUp = [100];
  for (let i = 1; i < 30; i++) mostlyUp.push(mostlyUp[i - 1] + (i % 5 === 0 ? -1 : 2));
  assert.ok(rsi14(mostlyUp) >= 70 && rsi14(mostlyUp) <= 100);

  const mostlyDn = [100];
  for (let i = 1; i < 30; i++) mostlyDn.push(mostlyDn[i - 1] + (i % 5 === 0 ? 1 : -2));
  assert.ok(rsi14(mostlyDn) <= 30 && rsi14(mostlyDn) >= 0);
});

// ---- screen_chart.cpp: fmt_span() ----
function formatSpan(spanSec) {
  if (spanSec < 3600) {
    let m = Math.floor((spanSec + 30) / 60);
    if (m < 1) m = 1;
    return `${m}M`;
  }
  if (spanSec < 86400) {
    const h = Math.floor((spanSec + 1800) / 3600);
    return `${h}H`;
  }
  const d = Math.floor((spanSec + 43200) / 86400);
  return `${d}D`;
}

test('formatSpan formats minute, hour, and day spans cleanly', () => {
  assert.equal(formatSpan(1), '1M');
  assert.equal(formatSpan(29), '1M');
  assert.equal(formatSpan(30), '1M');
  assert.equal(formatSpan(90), '2M');
  assert.equal(formatSpan(29 * 60), '29M');
  assert.equal(formatSpan(59 * 60), '59M');

  assert.equal(formatSpan(3600), '1H');
  assert.equal(formatSpan(63 * 60), '1H');       // 64 x 1m candles
  assert.equal(formatSpan(5399), '1H');
  assert.equal(formatSpan(5400), '2H');
  assert.equal(formatSpan(63 * 300), '5H');      // 64 x 5m candles (5.25h)
  assert.equal(formatSpan(63 * 900), '16H');     // 64 x 15m candles (15.75h)

  assert.equal(formatSpan(86400), '1D');
  assert.equal(formatSpan(63 * 1800), '1D');     // 64 x 30m candles (1.3125d)
  assert.equal(formatSpan(63 * 3600), '3D');     // 64 x 1h candles (2.625d)
  assert.equal(formatSpan(64 * 86400), '64D');   // 64d span
});

// ---- widget_sparkline.cpp: mini candles mode layout ----
function miniCandleLayout(w, n) {
  const xLeft = 2;
  const xRight = w - 3;
  const plotW = xRight - xLeft + 1;
  let maxFit = Math.floor(plotW / 5);
  if (maxFit < 2) maxFit = 2;
  const m = n > maxFit ? maxFit : n;
  const start = n - m;
  const slot = Math.floor(plotW / m);
  let bodyW = Math.floor((slot * 68) / 100);
  if (bodyW < 3) bodyW = 3;
  if (bodyW > 9) bodyW = 9;
  if ((bodyW & 1) === 0) bodyW -= 1;
  while (bodyW > slot - 2 && bodyW >= 5) bodyW -= 2;
  const halfB = Math.floor(bodyW / 2);
  const ox = xLeft + Math.floor((plotW - m * slot) / 2);
  const candles = [];
  for (let j = 0; j < m; j++) {
    const cx = ox + j * slot + Math.floor(slot / 2);
    candles.push({ idx: start + j, cx, x0: cx - halfB, x1: cx + halfB });
  }
  return { m, slot, bodyW, xLeft, xRight, candles };
}

test('mini candles layout: odd body, >=2px gap, no overlap across all watchlist tile widths', () => {
  // 4x2 (181), 3x2 (245), 2x2/2x1 (374), 1x1 hero (772) + compact card widths
  for (const w of [165, 181, 245, 374, 772]) {
    for (const n of [2, 10, 32, 64]) {
      const L = miniCandleLayout(w, n);
      assert.ok(L.m >= 2 && L.m <= n);
      assert.ok(L.bodyW >= 3 && L.bodyW <= 9 && (L.bodyW & 1) === 1, `odd body for w=${w}, n=${n}`);
      assert.ok(L.slot - L.bodyW >= 2, `gap >= 2 for w=${w}, n=${n}`);
      assert.equal(L.candles[L.candles.length - 1].idx, n - 1, 'shows most recent candle');
      for (let i = 0; i < L.candles.length; i++) {
        const c = L.candles[i];
        assert.ok(c.x0 >= L.xLeft && c.x1 <= L.xRight, `inside plot for w=${w}, n=${n}`);
        if (i > 0) assert.ok(c.x0 > L.candles[i - 1].x1 + 1, `no overlap for w=${w}, n=${n}`);
      }
    }
  }
});

// ---- screen_chart.cpp: daily_abs_diff() ----
function dailyAbsDiff(price, pct) {
  if (!Number.isFinite(price) || !Number.isFinite(pct) || price <= 0) return 0;
  const denom = 100 + pct;
  if (denom <= 1e-3) return 0;
  return price * pct / denom;
}

test('dailyAbsDiff recovers exact daily absolute change from price and change_pct', () => {
  assert.ok(Math.abs(dailyAbsDiff(110, 10) - 10) < 1e-9);
  assert.ok(Math.abs(dailyAbsDiff(90, -10) - (-10)) < 1e-9);
  assert.equal(dailyAbsDiff(150, 0), 0);
  assert.equal(dailyAbsDiff(0, 5), 0);
  assert.equal(dailyAbsDiff(100, -100), 0);
  assert.equal(dailyAbsDiff(NaN, 5), 0);
  // Round-trip from arbitrary previous close
  for (const [pc, cur] of [[27667.27, 28118.25], [96420.5, 91234.1], [0.4521, 0.4899]]) {
    const pct = (cur - pc) / pc * 100;
    assert.ok(Math.abs(dailyAbsDiff(cur, pct) - (cur - pc)) < 1e-6);
  }
});

console.log(`${passed} tests passed`);
