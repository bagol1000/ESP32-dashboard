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

console.log(`${passed} tests passed`);
