// Host-side checks of market_hours.cpp. The functions below mirror the C++ 1:1
// (C integer division = Math.trunc) and are compared with the time zone database
// that ships with Node (Intl). Run: node tests/host/market.test.mjs
import assert from 'node:assert/strict';

const div = (a, b) => Math.trunc(a / b);

// ---- market_hours.cpp mirror ----
function daysFromCivil(y, m, d) {
  y -= m <= 2 ? 1 : 0;
  const era = div(y >= 0 ? y : y - 399, 400);
  const yoe = y - era * 400;
  const doy = div(153 * (m + (m > 2 ? -3 : 9)) + 2, 5) + d - 1;
  const doe = yoe * 365 + div(yoe, 4) - div(yoe, 100) + doy;
  return era * 146097 + doe - 719468;
}
function civilFromDays(z) {
  z += 719468;
  const era = div(z >= 0 ? z : z - 146096, 146097);
  const doe = z - era * 146097;
  const yoe = div(doe - div(doe, 1460) + div(doe, 36524) - div(doe, 146096), 365);
  const doy = doe - (365 * yoe + div(yoe, 4) - div(yoe, 100));
  const mp = div(5 * doy + 2, 153);
  const d = doy - div(153 * mp + 2, 5) + 1;
  const m = mp < 10 ? mp + 3 : mp - 9;
  return [yoe + era * 400 + (m <= 2 ? 1 : 0), m, d];
}
const weekday = (days) => ((days % 7) + 11) % 7;
function daysInMonth(y, m) {
  const dim = [31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31];
  if (m === 2 && (y % 4 === 0 && (y % 100 !== 0 || y % 400 === 0))) return 29;
  return dim[m - 1];
}
function nthDow(y, m, dow, n) {
  const first = weekday(daysFromCivil(y, m, 1));
  return 1 + (dow - first + 7) % 7 + 7 * (n - 1);
}
function lastDow(y, m, dow) {
  const dim = daysInMonth(y, m);
  const wd = weekday(daysFromCivil(y, m, dim));
  return dim - (wd - dow + 7) % 7;
}
function easterDays(y) {
  const a = y % 19, b = div(y, 100), c = y % 100;
  const d = div(b, 4), e = b % 4, f = div(b + 8, 25), g = div(b - f + 1, 3);
  const h = (19 * a + b - d - g + 15) % 30;
  const i = div(c, 4), k = c % 4;
  const l = (32 + 2 * e + 2 * i - h - k) % 7;
  const mm = div(a + 11 * h + 22 * l, 451);
  const month = div(h + l - 7 * mm + 114, 31);
  const day = (h + l - 7 * mm + 114) % 31 + 1;
  return daysFromCivil(y, month, day);
}
const yearOf = (utc) => civilFromDays(div(utc, 86400))[0];
function usDst(utc) {
  const y = yearOf(utc);
  const start = daysFromCivil(y, 3, nthDow(y, 3, 0, 2)) * 86400 + 7 * 3600;
  const end = daysFromCivil(y, 11, nthDow(y, 11, 0, 1)) * 86400 + 6 * 3600;
  return utc >= start && utc < end;
}
function euDst(utc) {
  const y = yearOf(utc);
  const start = daysFromCivil(y, 3, lastDow(y, 3, 0)) * 86400 + 3600;
  const end = daysFromCivil(y, 10, lastDow(y, 10, 0)) * 86400 + 3600;
  return utc >= start && utc < end;
}
function usFixed(today, y, m, d, satToFri) {
  const h = daysFromCivil(y, m, d);
  const wd = weekday(h);
  if (wd === 6) return satToFri && today === h - 1;
  if (wd === 0) return today === h + 1;
  return today === h;
}
function usHoliday(today, y, m, d) {
  if (usFixed(today, y, 1, 1, false)) return true;
  if (usFixed(today, y, 6, 19, true)) return true;
  if (usFixed(today, y, 7, 4, true)) return true;
  if (usFixed(today, y, 12, 25, true)) return true;
  if (m === 1 && d === nthDow(y, 1, 1, 3)) return true;
  if (m === 2 && d === nthDow(y, 2, 1, 3)) return true;
  if (m === 5 && d === lastDow(y, 5, 1)) return true;
  if (m === 9 && d === nthDow(y, 9, 1, 1)) return true;
  if (m === 11 && d === nthDow(y, 11, 4, 4)) return true;
  if (today === easterDays(y) - 2) return true;
  return false;
}
function plHoliday(today, y, m, d) {
  const fixed = [[1, 1], [1, 6], [5, 1], [5, 3], [8, 15], [11, 1], [11, 11], [12, 24], [12, 25], [12, 26], [12, 31]];
  if (fixed.some(([fm, fd]) => fm === m && fd === d)) return true;
  const e = easterDays(y);
  return today === e - 2 || today === e + 1 || today === e + 60;
}
function euHoliday(today, y, m, d) {
  for (const [fm, fd] of [[1,1],[5,1],[12,24],[12,25],[12,26],[12,31]])
    if (m === fm && d === fd) return true;
  const e = easterDays(y);
  return today === e - 2 || today === e + 1;
}
const CLOSED = 'CLOSED', PRE = 'PRE', OPEN = 'OPEN', AFTER = 'AFTER';
function marketSession(m, utc) {
  if (m === 'CRYPTO') return OPEN;
  if (utc < 1700000000) return CLOSED;
  const offH = (m === 'US' || m === 'FUTURES') ? (usDst(utc) ? -4 : -5) : (euDst(utc) ? 2 : 1);
  const local = utc + offH * 3600;
  const days = div(local, 86400);
  const minutes = div(local - days * 86400, 60);
  const wd = weekday(days);
  const [y, mo, d] = civilFromDays(days);
  if (m === 'FUTURES') {
    if (wd === 6) return CLOSED;
    if (wd === 0) return minutes >= 1080 ? OPEN : CLOSED;
    if (usFixed(days, y, 1, 1, false) || usFixed(days, y, 12, 25, true)) return CLOSED;
    if (wd === 5) return minutes < 1020 ? OPEN : CLOSED;
    if (minutes >= 1020 && minutes < 1080) return CLOSED;
    return OPEN;
  }
  if (wd === 0 || wd === 6) return CLOSED;
  if (m === 'US') {
    if (usHoliday(days, y, mo, d)) return CLOSED;
    if (minutes >= 240 && minutes < 570) return PRE;
    if (minutes >= 570 && minutes < 960) return OPEN;
    if (minutes >= 960 && minutes < 1200) return AFTER;
    return CLOSED;
  }
  if (m === 'EU') {
    if (euHoliday(days, y, mo, d)) return CLOSED;
    return minutes >= 540 && minutes < 1050 ? OPEN : CLOSED;
  }
  if (plHoliday(days, y, mo, d)) return CLOSED;
  return minutes >= 540 && minutes < 1025 ? OPEN : CLOSED;
}

// ---- helpers ----
let passed = 0;
function test(name, fn) { fn(); passed++; console.log('PASS', name); }

// utc seconds of a wall-clock time in a zone, via the tz database
function zoned(zone, y, mo, d, h, mi) {
  const guess = Date.UTC(y, mo - 1, d, h, mi) / 1000;
  for (const off of [-5, -4, 1, 2]) {
    const t = guess - off * 3600;
    const p = Object.fromEntries(new Intl.DateTimeFormat('en-US', {
      timeZone: zone, hourCycle: 'h23', year: 'numeric', month: 'numeric', day: 'numeric',
      hour: 'numeric', minute: 'numeric',
    }).formatToParts(new Date(t * 1000)).map((x) => [x.type, x.value]));
    if (+p.year === y && +p.month === mo && +p.day === d && +p.hour === h && +p.minute === mi) return t;
  }
  throw new Error(`cannot resolve ${zone} ${y}-${mo}-${d} ${h}:${mi}`);
}
const ny = (...a) => zoned('America/New_York', ...a);
const waw = (...a) => zoned('Europe/Warsaw', ...a);

function tzOffsetHours(zone, utc) {
  const p = Object.fromEntries(new Intl.DateTimeFormat('en-US', {
    timeZone: zone, hourCycle: 'h23', year: 'numeric', month: 'numeric', day: 'numeric',
    hour: 'numeric', minute: 'numeric', second: 'numeric',
  }).formatToParts(new Date(utc * 1000)).map((x) => [x.type, x.value]));
  const asUtc = Date.UTC(+p.year, +p.month - 1, +p.day, +p.hour, +p.minute, +p.second) / 1000;
  return (asUtc - utc) / 3600;
}

// ---- tests ----
test('civil date round trip and weekday', () => {
  assert.equal(daysFromCivil(1970, 1, 1), 0);
  assert.equal(weekday(0), 4);                                   // Thursday
  assert.equal(weekday(daysFromCivil(2026, 11, 17)), 2);         // Tuesday
  for (let z = 19000; z < 23000; z += 37) {
    const [y, m, d] = civilFromDays(z);
    assert.equal(daysFromCivil(y, m, d), z);
    const js = new Date(z * 86400000);
    assert.deepEqual([y, m, d], [js.getUTCFullYear(), js.getUTCMonth() + 1, js.getUTCDate()]);
  }
});

test('US and EU DST match the tz database every 30 min, 2024-2031', () => {
  const start = Date.UTC(2024, 0, 1) / 1000, end = Date.UTC(2032, 0, 1) / 1000;
  for (let t = start; t < end; t += 1800) {
    assert.equal(usDst(t) ? -4 : -5, tzOffsetHours('America/New_York', t), `US at ${t}`);
    assert.equal(euDst(t) ? 2 : 1, tzOffsetHours('Europe/Warsaw', t), `PL at ${t}`);
  }
});

test('Easter Sunday', () => {
  const known = { 2024: [3, 31], 2025: [4, 20], 2026: [4, 5], 2027: [3, 28], 2028: [4, 16], 2030: [4, 21] };
  for (const [y, [m, d]] of Object.entries(known)) assert.equal(easterDays(+y), daysFromCivil(+y, m, d));
});

test('NYSE full-day holidays 2026 and 2027', () => {
  const list = {
    2026: ['1-1', '1-19', '2-16', '4-3', '5-25', '6-19', '7-3', '9-7', '11-26', '12-25'],
    2027: ['1-1', '1-18', '2-15', '3-26', '5-31', '6-18', '7-5', '9-6', '11-25', '12-24'],
  };
  for (const [ys, expected] of Object.entries(list)) {
    const y = +ys, found = [];
    for (let m = 1; m <= 12; m++) for (let d = 1; d <= daysInMonth(y, m); d++) {
      const days = daysFromCivil(y, m, d);
      const wd = weekday(days);
      if (wd !== 0 && wd !== 6 && usHoliday(days, y, m, d)) found.push(`${m}-${d}`);
    }
    assert.deepEqual(found, expected);
  }
});

test('GPW holidays on weekdays 2026 and 2027', () => {
  const list = {
    2026: ['1-1', '1-6', '4-3', '4-6', '5-1', '6-4', '11-11', '12-24', '12-25', '12-31'],
    2027: ['1-1', '1-6', '3-26', '3-29', '5-3', '5-27', '11-1', '11-11', '12-24', '12-31'],
  };
  for (const [ys, expected] of Object.entries(list)) {
    const y = +ys, found = [];
    for (let m = 1; m <= 12; m++) for (let d = 1; d <= daysInMonth(y, m); d++) {
      const days = daysFromCivil(y, m, d);
      const wd = weekday(days);
      if (wd !== 0 && wd !== 6 && plHoliday(days, y, m, d)) found.push(`${m}-${d}`);
    }
    assert.deepEqual(found, expected);
  }
});

test('US sessions on a regular day (Tue 17 Nov 2026, winter time)', () => {
  assert.equal(marketSession('US', ny(2026, 11, 17, 3, 59)), CLOSED);
  assert.equal(marketSession('US', ny(2026, 11, 17, 4, 0)), PRE);
  assert.equal(marketSession('US', ny(2026, 11, 17, 9, 29)), PRE);
  assert.equal(marketSession('US', ny(2026, 11, 17, 9, 30)), OPEN);
  assert.equal(marketSession('US', ny(2026, 11, 17, 15, 59)), OPEN);
  assert.equal(marketSession('US', ny(2026, 11, 17, 16, 0)), AFTER);
  assert.equal(marketSession('US', ny(2026, 11, 17, 19, 59)), AFTER);
  assert.equal(marketSession('US', ny(2026, 11, 17, 20, 0)), CLOSED);
});

test('US open seen from Warsaw: 15:30 normally, 14:30 in the weeks the DST dates differ', () => {
  assert.equal(marketSession('US', waw(2026, 11, 17, 15, 29)), PRE);
  assert.equal(marketSession('US', waw(2026, 11, 17, 15, 30)), OPEN);
  assert.equal(marketSession('US', waw(2026, 11, 17, 21, 59)), OPEN);
  assert.equal(marketSession('US', waw(2026, 11, 17, 22, 0)), AFTER);
  // US already on summer time (from 8 Mar 2026), Poland not yet (29 Mar 2026)
  assert.equal(marketSession('US', waw(2026, 3, 17, 14, 29)), PRE);
  assert.equal(marketSession('US', waw(2026, 3, 17, 14, 30)), OPEN);
  assert.equal(marketSession('US', waw(2026, 3, 17, 21, 0)), AFTER);
  // summer: both on DST
  assert.equal(marketSession('US', waw(2026, 7, 15, 15, 30)), OPEN);
});

test('US weekend and holidays are closed all day', () => {
  assert.equal(marketSession('US', ny(2026, 11, 21, 12, 0)), CLOSED);   // Saturday
  assert.equal(marketSession('US', ny(2026, 11, 22, 12, 0)), CLOSED);   // Sunday
  assert.equal(marketSession('US', ny(2026, 11, 26, 12, 0)), CLOSED);   // Thanksgiving
  assert.equal(marketSession('US', ny(2026, 7, 3, 12, 0)), CLOSED);     // 4 July observed
  assert.equal(marketSession('US', ny(2026, 11, 27, 12, 0)), OPEN);     // day after Thanksgiving
});

test('GPW sessions', () => {
  assert.equal(marketSession('PL', waw(2026, 11, 17, 8, 59)), CLOSED);
  assert.equal(marketSession('PL', waw(2026, 11, 17, 9, 0)), OPEN);
  assert.equal(marketSession('PL', waw(2026, 11, 17, 17, 4)), OPEN);
  assert.equal(marketSession('PL', waw(2026, 11, 17, 17, 5)), CLOSED);
  assert.equal(marketSession('PL', waw(2026, 7, 15, 9, 0)), OPEN);      // summer time
  assert.equal(marketSession('PL', waw(2026, 7, 15, 8, 59)), CLOSED);
  assert.equal(marketSession('PL', waw(2026, 11, 11, 12, 0)), CLOSED);  // Independence Day
  assert.equal(marketSession('PL', waw(2026, 11, 14, 12, 0)), CLOSED);  // Saturday
  assert.equal(marketSession('PL', waw(2026, 6, 4, 12, 0)), CLOSED);    // Corpus Christi
});

test('crypto is always open; an unsynced clock means closed for stocks', () => {
  assert.equal(marketSession('CRYPTO', 0), OPEN);
  assert.equal(marketSession('US', 1000), CLOSED);
  assert.equal(marketSession('PL', 1000), CLOSED);
  assert.equal(marketSession('FUTURES', 1000), CLOSED);
  assert.equal(marketSession('EU', 1000), CLOSED);
});

test('CME futures sessions (Sun 18:00 ET -> Fri 17:00 ET, daily 17:00-18:00 ET break)', () => {
  assert.equal(marketSession('FUTURES', ny(2026, 11, 21, 12, 0)), CLOSED); // Saturday
  assert.equal(marketSession('FUTURES', ny(2026, 11, 22, 17, 59)), CLOSED); // Sunday before open
  assert.equal(marketSession('FUTURES', ny(2026, 11, 22, 18, 0)), OPEN);    // Sunday open
  assert.equal(marketSession('FUTURES', ny(2026, 11, 17, 2, 0)), OPEN);     // Tue overnight
  assert.equal(marketSession('FUTURES', ny(2026, 11, 17, 16, 59)), OPEN);
  assert.equal(marketSession('FUTURES', ny(2026, 11, 17, 17, 0)), CLOSED);  // daily break
  assert.equal(marketSession('FUTURES', ny(2026, 11, 17, 17, 59)), CLOSED);
  assert.equal(marketSession('FUTURES', ny(2026, 11, 17, 18, 0)), OPEN);
  assert.equal(marketSession('FUTURES', ny(2026, 11, 20, 16, 59)), OPEN);   // Friday before close
  assert.equal(marketSession('FUTURES', ny(2026, 11, 20, 17, 0)), CLOSED);  // Friday close
  assert.equal(marketSession('FUTURES', ny(2026, 12, 25, 12, 0)), CLOSED);  // Christmas
});

test('EU / XETRA sessions (09:00-17:30 CET/CEST)', () => {
  assert.equal(marketSession('EU', waw(2026, 11, 17, 8, 59)), CLOSED);
  assert.equal(marketSession('EU', waw(2026, 11, 17, 9, 0)), OPEN);
  assert.equal(marketSession('EU', waw(2026, 11, 17, 17, 29)), OPEN);
  assert.equal(marketSession('EU', waw(2026, 11, 17, 17, 30)), CLOSED);
  assert.equal(marketSession('EU', waw(2026, 11, 11, 12, 0)), OPEN);       // PL holiday, not EU
  assert.equal(marketSession('EU', waw(2026, 5, 1, 12, 0)), CLOSED);       // Labour Day
});

console.log(`${passed} tests passed`);
