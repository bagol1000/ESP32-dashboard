// Generates Inter Tight 4-bpp LVGL v8 fonts for Finboard Standard UI with Polish diacritics
// and equalized tabular digit advances (0-9).
// Usage: node tools/gen_std_fonts.mjs <folder-with-InterTight-500/600/700.ttf>

import { execFileSync } from "node:child_process";
import fs from "node:fs";
import path from "node:path";

const fontDir = process.argv[2];
if (!fontDir) {
  console.error("Usage: node tools/gen_std_fonts.mjs <ttf-folder>");
  process.exit(1);
}

const outDir = path.resolve(process.cwd());

const R_PL =
  "0x20-0x7E,0xB7,0xD3,0xF3,0x104-0x107,0x118-0x119,0x141-0x144,0x15A-0x15B,0x179-0x17C,0x2014,0x2212";
const R_CAPS_NUM = "0x20,0x24,0x25,0x2B,0x2C,0x2D,0x2E,0x30-0x39,0x41-0x5A,0x2014,0x2212";
const R_NUM = "0x20,0x24,0x25,0x2B,0x2C,0x2D,0x2E,0x30-0x39,0x2014,0x2212";
const R_PCT = "0x20,0x25,0x2B,0x2C,0x2D,0x2E,0x30-0x39,0x2212";
const R_CLK = "0x30-0x39,0x3A";
const R_CAPS = "0x20,0x2D,0x2E,0x30-0x39,0x41-0x5A";

const SPECS = [
  { name: "it_sb_20_num", w: 600, size: 20, range: R_NUM },
  { name: "it_sb_24_pl", w: 600, size: 24, range: R_PL },
  { name: "it_sb_28_pl", w: 600, size: 28, range: R_PL },
  { name: "it_sb_32_pl", w: 600, size: 32, range: R_PL },
  { name: "it_b_36_pl", w: 700, size: 36, range: R_PL },
  { name: "it_sb_36_num", w: 600, size: 36, range: R_NUM },
  { name: "it_sb_44_num", w: 600, size: 44, range: R_NUM },
  { name: "it_sb_54_caps", w: 600, size: 54, range: R_CAPS_NUM },
  { name: "it_b_64_pl", w: 700, size: 64, range: R_PL },
  { name: "it_sb_84_num", w: 600, size: 84, range: R_NUM },
  { name: "it_b_88_caps", w: 700, size: 88, range: R_CAPS },
  { name: "it_sb_108_num", w: 600, size: 108, range: R_NUM },
  { name: "it_b_154_num", w: 700, size: 154, range: R_PCT },
  { name: "it_b_168_num", w: 700, size: 168, range: R_CLK },
  { name: "it_sb_196_num", w: 600, size: 196, range: R_CLK },
];

/** Equalize adv_w for digits '0'..'9' (tabular-nums) directly in LVGL glyph_dsc[]. */
function equalizeTabularDigits(cText) {
  // Build map from glyph_id (1-based) to unicode codepoint from bitmap comments `/* U+XXXX "..." */`
  const cpById = [];
  const cpRe = /\/\*\s*U\+([0-9A-Fa-f]{4,6})\s/g;
  let m;
  while ((m = cpRe.exec(cText)) !== null) {
    cpById.push(parseInt(m[1], 16));
  }

  // Locate glyph_dsc array entries
  const dscStart = cText.indexOf("static const lv_font_fmt_txt_glyph_dsc_t glyph_dsc[]");
  if (dscStart < 0) return cText;
  const dscEnd = cText.indexOf("};", dscStart);
  if (dscEnd < 0) return cText;

  const block = cText.slice(dscStart, dscEnd);
  const entryRe =
    /\{\.bitmap_index = (\d+), \.adv_w = (\d+), \.box_w = (\d+), \.box_h = (\d+), \.ofs_x = (-?\d+), \.ofs_y = (-?\d+)\}/g;

  const entries = [];
  while ((m = entryRe.exec(block)) !== null) {
    entries.push({
      full: m[0],
      index: m.index,
      bitmap_index: Number(m[1]),
      adv_w: Number(m[2]),
      box_w: Number(m[3]),
      box_h: Number(m[4]),
      ofs_x: Number(m[5]),
      ofs_y: Number(m[6]),
    });
  }

  // entries[0] is reserved glyph 0; entries[1..N] correspond to cpById[0..N-1]
  if (entries.length !== cpById.length + 1) return cText;

  let maxDigitAdv = 0;
  for (let i = 0; i < cpById.length; i++) {
    const cp = cpById[i];
    if (cp >= 0x30 && cp <= 0x39) {
      maxDigitAdv = Math.max(maxDigitAdv, entries[i + 1].adv_w);
    }
  }
  if (maxDigitAdv === 0) return cText;

  let out = "";
  let cursor = 0;
  for (let i = 0; i < entries.length; i++) {
    const e = entries[i];
    out += block.slice(cursor, e.index);
    const cp = i > 0 ? cpById[i - 1] : -1;
    if (cp >= 0x30 && cp <= 0x39 && e.adv_w !== maxDigitAdv) {
      const deltaPx = Math.round((maxDigitAdv - e.adv_w) / 32);
      const newOfsX = e.ofs_x + deltaPx;
      out += `{.bitmap_index = ${e.bitmap_index}, .adv_w = ${maxDigitAdv}, .box_w = ${e.box_w}, .box_h = ${e.box_h}, .ofs_x = ${newOfsX}, .ofs_y = ${e.ofs_y}}`;
    } else {
      out += e.full;
    }
    cursor = e.index + e.full.length;
  }
  out += block.slice(cursor);

  return cText.slice(0, dscStart) + out + cText.slice(dscEnd);
}

function estimateRodata(cText) {
  // Count hex bytes in glyph_bitmap[] + 16 B per glyph_dsc entry
  const bmStart = cText.indexOf("glyph_bitmap[]");
  const bmEnd = cText.indexOf("};", bmStart);
  const bmSlice = bmStart >= 0 && bmEnd >= 0 ? cText.slice(bmStart, bmEnd) : "";
  const bmBytes = (bmSlice.match(/0x[0-9a-fA-F]+/g) || []).length;
  const dscCount = (cText.match(/\{\.bitmap_index =/g) || []).length;
  return bmBytes + dscCount * 16 + 128;
}

let totalRodata = 0;
for (const spec of SPECS) {
  const ttf = path.join(fontDir, `InterTight-${spec.w}.ttf`);
  const outPath = path.join(outDir, `${spec.name}.c`);
  const args = [
    "--yes",
    "lv_font_conv",
    "--bpp",
    "4",
    "--no-kerning",
    "--format",
    "lvgl",
    "--lv-include",
    "lvgl.h",
    "--size",
    String(spec.size),
    "--font",
    ttf,
    "-r",
    spec.range,
    "-o",
    outPath,
  ];
  execFileSync("cmd.exe", ["/c", "npx", ...args], { stdio: "inherit" });
  const raw = fs.readFileSync(outPath, "utf8");
  const fixed = equalizeTabularDigits(raw);
  fs.writeFileSync(outPath, fixed, "utf8");
  const ro = estimateRodata(fixed);
  totalRodata += ro;
  console.log(`${spec.name.padEnd(16)} size=${String(spec.size).padStart(3)}px  est_rodata=${(ro / 1024).toFixed(1)} KB`);
}
console.log(`TOTAL est .rodata: ${(totalRodata / 1024).toFixed(1)} KB`);
