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

console.log(`${passed} tests passed`);
