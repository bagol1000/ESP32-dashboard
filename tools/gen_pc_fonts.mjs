// Generates the 6 Inter Tight 4-bpp LVGL v8 fonts for the PC Monitor screen (pc-monitor-820x320.html).
// Usage: node tools/gen_pc_fonts.mjs <folder-with-InterTight-600-tnum.ttf-and-InterTight-800-tnum.ttf>

import { execFileSync } from "node:child_process";
import fs from "node:fs";
import path from "node:path";

const fontDir = process.argv[2];
if (!fontDir) {
  console.error("Usage: node tools/gen_pc_fonts.mjs <ttf-folder>");
  process.exit(1);
}

const outDir = path.resolve(process.cwd());
const R_ALL = "0x20-0x7E,0xB0,0x2191,0x2193";
const R_60  = "0x2D,0x30-0x39"; // digits 0-9 + '-' for "--" offline/missing state

const SPECS = [
  { name: "pc_sb_18", w: 600, size: 18, range: R_ALL },
  { name: "pc_eb_18", w: 800, size: 18, range: R_ALL },
  { name: "pc_eb_24", w: 800, size: 24, range: R_ALL },
  { name: "pc_eb_28", w: 800, size: 28, range: R_ALL },
  { name: "pc_eb_40", w: 800, size: 40, range: R_ALL },
  { name: "pc_eb_60", w: 800, size: 60, range: R_60 },
];

function equalizeTabularDigits(cText) {
  const cpById = [];
  const cpRe = /\/\*\s*U\+([0-9A-Fa-f]{4,6})\s/g;
  let m;
  while ((m = cpRe.exec(cText)) !== null) {
    cpById.push(parseInt(m[1], 16));
  }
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

function inspectFont(cText) {
  const lh = (cText.match(/\.line_height = (\d+)/) || [])[1] || "?";
  const bl = (cText.match(/\.base_line = (\d+)/) || [])[1] || "?";
  const bmStart = cText.indexOf("glyph_bitmap[]");
  const bmEnd = cText.indexOf("};", bmStart);
  const bmSlice = bmStart >= 0 && bmEnd >= 0 ? cText.slice(bmStart, bmEnd) : "";
  const bmBytes = (bmSlice.match(/0x[0-9a-fA-F]+/g) || []).length;
  const dscCount = (cText.match(/\{\.bitmap_index =/g) || []).length;
  return { lh: Number(lh), bl: Number(bl), ro: bmBytes + dscCount * 16 + 128 };
}

let total = 0;
for (const spec of SPECS) {
  const ttf = path.join(fontDir, `InterTight-${spec.w}-tnum.ttf`);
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
  const info = inspectFont(fixed);
  total += info.ro;
  console.log(
    `${spec.name.padEnd(10)} size=${String(spec.size).padStart(2)}  line_h=${info.lh}  base_line=${info.bl}  ascent=${info.lh - info.bl}  rodata=${(info.ro / 1024).toFixed(1)} KB`,
  );
}
console.log(`TOTAL PC fonts .rodata: ${(total / 1024).toFixed(1)} KB`);
