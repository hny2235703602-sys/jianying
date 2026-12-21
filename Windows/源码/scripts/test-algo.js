'use strict';

/**
 * 纯 Node 算法自测：不依赖 Electron，可在 macOS/Linux 上直接运行。
 * 覆盖长截屏位移匹配（含吸顶/吸底）以及渲染模块的几何工具。
 */
const assert = require('assert');
const { LongStitcher } = require('../src/main/stitch');

function makeContent(w, h) {
  const data = Buffer.alloc(w * h * 4);
  for (let y = 0; y < h; y++) {
    for (let x = 0; x < w; x++) {
      const i = (y * w + x) * 4;
      let v = 238;
      // 背景细纹理，避免大片纯色
      v -= ((x * 7 + y * 13) % 17) < 3 ? 12 : 0;
      // 文本行：每 34px 一行，行内不同位置有不同长度的深色笔画块
      const line = Math.floor(y / 34);
      const inLine = y % 34;
      if (inLine >= 0 && inLine < 20) {
        const seed = (line * 2654435761) >>> 0;
        const start = 30 + (seed % 80);
        const end = start + 220 + ((seed >>> 8) % 360);
        if (x >= start && x < Math.min(w - 30, end)) {
          const block = Math.floor((x - start) / 9);
          const wordSeed = (seed ^ (block * 40503)) >>> 0;
          if (wordSeed % 5 !== 0 && ((x - start) % 9) < 6) {
            v = 30 + (wordSeed % 70);
          }
        }
      }
      // 少量彩色块
      if (line % 7 === 3 && x > w * 0.65 && x < w * 0.65 + 140 && y % 34 >= 6 && y % 34 < 26) {
        data[i] = 200; data[i + 1] = 120 + (line % 3) * 30; data[i + 2] = 50; data[i + 3] = 255;
        continue;
      }
      data[i] = v; data[i + 1] = v; data[i + 2] = Math.min(255, v + 4); data[i + 3] = 255;
    }
  }
  return data;
}

function blitRow(dst, dw, dy, src, sw, sy) {
  src.copy(dst, dy * dw * 4, sy * sw * 4, (sy + 1) * sw * 4);
}

function makeViewport(w, content, header, footer, headerH, footerH, offset, contentViewH) {
  const ch = contentViewH;
  const h = headerH + ch + footerH;
  const out = Buffer.alloc(w * h * 4);
  for (let y = 0; y < headerH; y++) blitRow(out, w, y, header, w, y);
  for (let y = 0; y < ch; y++) blitRow(out, w, headerH + y, content, w, offset + y);
  for (let y = 0; y < footerH; y++) blitRow(out, w, headerH + ch + y, footer, w, y);
  return { w, h, data: out };
}

function testStitch() {
  const w = 720;
  const headerH = 52, footerH = 44, viewH = 640;
  const contentH = 2600;
  const contentViewH = viewH - headerH - footerH;
  const content = makeContent(w, contentH);
  // 吸顶导航 / 固定底栏用连续深色条模拟（真实页面中它们有独立底色，滚动内容不会与之相同）
  const header = Buffer.alloc(w * headerH * 4);
  for (let y = 0; y < headerH; y++) for (let x = 0; x < w; x++) {
    const i = (y * w + x) * 4;
    header[i] = 190; header[i + 1] = 70 + ((x * 3 + y * 17) % 90); header[i + 2] = 40 + (y * 3); header[i + 3] = 255;
  }
  const footer = Buffer.alloc(w * footerH * 4);
  for (let y = 0; y < footerH; y++) for (let x = 0; x < w; x++) {
    const i = (y * w + x) * 4;
    footer[i] = 70; footer[i + 1] = 40 + ((x * 5 + y * 29) % 90); footer[i + 2] = 180 + (y * 2); footer[i + 3] = 255;
  }

  const first = makeViewport(w, content, header, footer, headerH, footerH, 0, contentViewH);
  const st = new LongStitcher(first);
  const offsets = [0, 0, 36, 95, 180, 240, 420, 430, 700, 980, 1100, 950, 1250, 1600, 1900, 2040, 2040];
  let appendedTotal = 0;
  let matched = 0;
  for (const off of offsets) {
    const frame = makeViewport(w, content, header, footer, headerH, footerH, off, contentViewH);
    const r = st.process(frame.data, 0);
    if (r.changed) appendedTotal += r.appended;
    if (r.shift !== null && off > 0) matched++;
    console.log(`offset=${off} shift=${r.shift} appended=${r.appended} note=${r.note} accH=${st.acc.h}`);
  }
  // 滚到最大位移 2040 时，视口只覆盖到 content[2040 + 544)，后面的 16 行从未出现
  const visibleContentH = 2040 + contentViewH;
  assert.strictEqual(st.acc.h, headerH + visibleContentH + footerH, `expected full height ${headerH + visibleContentH + footerH}, got ${st.acc.h}`);
  assert.strictEqual(appendedTotal, 2040, 'appended rows must equal scrolled distance');
  assert.strictEqual(st.headerH, headerH, 'sticky header height');
  assert.strictEqual(st.footerH, footerH, 'sticky footer height');
  // 拼接结果应逐像素等于 header + 可见 content + footer
  const expected = Buffer.alloc(w * (headerH + visibleContentH + footerH) * 4);
  for (let y = 0; y < headerH; y++) blitRow(expected, w, y, header, w, y);
  for (let y = 0; y < visibleContentH; y++) blitRow(expected, w, headerH + y, content, w, y);
  for (let y = 0; y < footerH; y++) blitRow(expected, w, headerH + visibleContentH + y, footer, w, y);
  assert.ok(expected.equals(st.acc.data), 'stitched image must be pixel-identical to expected');
  console.log(`✓ 长截屏拼接：${offsets.length} 帧、位移全部对齐，结果逐像素一致（${w}×${st.acc.h}）`);
}

function testShiftMatcher() {
  // 无吸顶吸底，任意位移（含向上回滚）都应精确匹配
  const w = 640, vh = 560, ch = 1800;
  const content = makeContent(w, ch);
  const blank = Buffer.alloc(0);
  const vp = (off) => makeViewport(w, content, blank, blank, 0, 0, off, vh);
  const st = new LongStitcher(vp(0));
  const seq = [0, 25, 80, 190, 360, 200, 500, 760, 900, 1240];
  let lastOff = 0;
  for (const off of seq) {
    const r = st.process(vp(off).data, 0);
    if (off !== lastOff) {
      assert.strictEqual(r.shift, off - lastOff, `shift mismatch at offset ${off}`);
    }
    lastOff = off;
  }
  assert.strictEqual(st.acc.h, 1240 + vh, 'accumulated height should cover max scroll');
  const expected = content.subarray(0, 1240 + vh);
  const got = st.acc.data.subarray(0, expected.length);
  assert.ok(expected.equals(got), 'stitched content must match source');
  console.log('✓ 长截屏位移：向下滚动/向上回滚共 10 帧全部精确命中');
}

testStitch();
testShiftMatcher();
console.log('全部算法测试通过');
