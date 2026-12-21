'use strict';

/**
 * 长截屏拼接引擎（从 macOS 版 LongStitcher 移植）。
 *
 * 像素格式：BGRA，8bit，每像素 4 字节，第 0 行 = 图像顶部。
 * 位移 s 的含义：cur[r] 对应 prev[r + s]。
 *   s > 0 → 内容整体上移 s 像素，即页面「往下滚」（下方露出新内容）
 *   s < 0 → 内容整体下移 |s| 像素，即页面「往上滚」
 */

function lum(data, i) {
  return (data[i] + data[i + 1] + data[i + 2]) / 3;
}

function rowMeanDiff(a, ay, b, by, stepX) {
  if (ay < 0 || by < 0 || ay >= a.h || by >= b.h) return 999;
  const sx = Math.max(1, stepX);
  const ia = ay * a.w * 4;
  const ib = by * b.w * 4;
  const ad = a.data, bd = b.data;
  let sum = 0, n = 0;
  for (let x = 0; x < a.w; x += sx) {
    const pa = ia + x * 4, pb = ib + x * 4;
    sum += Math.abs((ad[pa] + ad[pa + 1] + ad[pa + 2]) - (bd[pb] + bd[pb + 1] + bd[pb + 2])) / 3;
    n++;
  }
  return n > 0 ? sum / n : 999;
}

class LongStitcher {
  constructor(first) {
    if (!first || !first.w || !first.h || !first.data) throw new Error('invalid first frame');
    const data = Buffer.isBuffer(first.data) ? Buffer.from(first.data) : Buffer.from(first.data.buffer || first.data);
    this.width = first.w;
    this.viewportH = first.h;
    this.acc = { w: first.w, h: first.h, data };
    this.lastPix = { w: first.w, h: first.h, data };
    this.lastTop = 0;
    this.segs = 1;
    this.analysisW = Math.min(240, Math.max(32, Math.floor(first.w / 5)));
    this.offset = 0;
    this.captured = 0;
    this.headerH = 0;
    this.footerH = 0;
    this.stickyLocked = false;
  }

  get minOverlap() {
    return Math.max(24, Math.floor(this.viewportH * 0.16));
  }

  accumulated() {
    return this.acc;
  }

  // ─────────── 基础读写 ───────────

  insertBeforeFooter(cur, startRow, count) {
    if (count <= 0 || startRow < 0 || startRow + count > cur.h) return;
    const rowBytes = this.width * 4;
    const at = Math.max(0, Math.min(this.acc.data.length, (this.acc.h - this.footerH) * rowBytes));
    const chunk = cur.data.subarray(startRow * rowBytes, (startRow + count) * rowBytes);
    this.acc.data = Buffer.concat([this.acc.data.subarray(0, at), chunk, this.acc.data.subarray(at)]);
    this.acc.h += count;
  }

  prependRows(cur, count) {
    if (count <= 0 || count > cur.h) return;
    const rowBytes = this.width * 4;
    const chunk = cur.data.subarray(0, count * rowBytes);
    this.acc.data = Buffer.concat([chunk, this.acc.data]);
    this.acc.h += count;
  }

  lockSticky(top, bot) {
    if (this.stickyLocked) return;
    const cap = Math.floor(this.viewportH * 2 / 5);
    this.headerH = Math.min(Math.max(0, top), cap);
    this.footerH = Math.min(Math.max(0, bot), cap);
    this.stickyLocked = true;
  }

  // ─────────── 位移匹配 ───────────

  matchShift(prev, cur, hint) {
    const h = cur.h;
    const width = this.width;
    if (h <= 24 || prev.h !== h || prev.w !== cur.w) return null;
    const fineCols = Math.min(160, Math.max(32, Math.floor(width / 12)));
    const fineStep = Math.max(1, Math.floor(width / fineCols));
    const coarseCols = 16;
    const coarseStep = Math.max(1, Math.floor(width / coarseCols));

    const grayRows = (p, stepX, cols) => {
      const out = new Uint8Array(p.h * cols);
      const d = p.data;
      for (let y = 0; y < p.h; y++) {
        const rowBase = y * p.w * 4;
        const drow = y * cols;
        let x = 0;
        for (let c = 0; c < cols; c++) {
          const i = rowBase + x * 4;
          out[drow + c] = (d[i] + d[i + 1] + d[i + 2]) / 3 | 0;
          x += stepX;
        }
      }
      return out;
    };

    const prevFine = grayRows(prev, fineStep, fineCols);
    const curFine = grayRows(cur, fineStep, fineCols);
    const prevCoarse = grayRows(prev, coarseStep, coarseCols);
    const curCoarse = grayRows(cur, coarseStep, coarseCols);

    const contentYs = [];
    const yStart = Math.floor(h * 0.08);
    const yEnd = Math.floor(h * 0.92);
    for (let y = yStart; y < yEnd; y++) {
      const row = y * fineCols;
      let lo = 255, hi = 0;
      for (let c = 0; c < fineCols; c++) {
        const v = prevFine[row + c];
        if (v < lo) lo = v;
        if (v > hi) hi = v;
      }
      if (hi - lo >= 18) contentYs.push(y);
    }
    if (contentYs.length < 8) return null;

    const bandH = Math.max(6, Math.min(18, Math.floor(h / 18)));
    const quantiles = [0.06, 0.16, 0.27, 0.38, 0.50, 0.62, 0.73, 0.84, 0.92];
    const anchors = [];
    for (const q of quantiles) {
      const idx = Math.min(contentYs.length - 1, Math.max(0, Math.floor((contentYs.length - 1) * q)));
      const target = contentYs[idx];
      let best = target, bestD = Infinity;
      for (const cy of contentYs) {
        if (cy + bandH <= h && Math.abs(cy - target) < bestD) { bestD = Math.abs(cy - target); best = cy; }
      }
      if (best + bandH <= h && !anchors.includes(best)) anchors.push(best);
    }
    if (!anchors.length) return null;
    const maxShift = Math.max(4, Math.floor(h * 0.92));

    const coarseBand = (prevY, curY) => {
      const dy0 = Math.max(0, -curY);
      const dy1 = Math.min(bandH - 1, h - 1 - curY);
      const rows = dy1 - dy0 + 1;
      if (rows < 4) return 999;
      let sum = 0;
      for (let dy = dy0; dy <= dy1; dy++) {
        const p = (prevY + dy) * coarseCols;
        const c = (curY + dy) * coarseCols;
        for (let i = 0; i < coarseCols; i++) sum += Math.abs(prevCoarse[p + i] - curCoarse[c + i]);
      }
      return sum / (rows * coarseCols);
    };

    const bandScore = (prevY, curY) => {
      if (prevY < 0 || prevY + bandH > h) return 999;
      const costs = [];
      for (let dy = 0; dy < bandH; dy++) {
        const cy = curY + dy;
        if (cy < 0 || cy >= h) continue;
        const p = (prevY + dy) * fineCols;
        const c = cy * fineCols;
        let s = 0;
        for (let i = 0; i < fineCols; i++) s += Math.abs(prevFine[p + i] - curFine[c + i]);
        costs.push(s / fineCols);
      }
      if (costs.length < 4) return 999;
      costs.sort((a, b) => a - b);
      const drop = costs.length >= 8 ? Math.floor(costs.length / 4) : 0;
      const keep = costs.length - drop;
      let sum = 0;
      for (let i = 0; i < keep; i++) sum += costs[i];
      return sum / keep;
    };

    const votes = [];
    for (const anchor of anchors) {
      const zero = bandScore(anchor, anchor);
      let candS = [], candSc = [];
      for (let s = 1; s <= maxShift; s++) {
        const sc1 = coarseBand(anchor, anchor - s);
        if (sc1 < 999) {
          if (candSc.length < 5) { candS.push(s); candSc.push(sc1); }
          else {
            let wi = 0;
            for (let k = 1; k < candSc.length; k++) if (candSc[k] > candSc[wi]) wi = k;
            if (sc1 < candSc[wi]) { candS[wi] = s; candSc[wi] = sc1; }
          }
        }
        const upY = anchor + s;
        if (upY + bandH <= h) {
          const sc2 = coarseBand(anchor, upY);
          if (sc2 < 999) {
            if (candSc.length < 5) { candS.push(-s); candSc.push(sc2); }
            else {
              let wi = 0;
              for (let k = 1; k < candSc.length; k++) if (candSc[k] > candSc[wi]) wi = k;
              if (sc2 < candSc[wi]) { candS[wi] = -s; candSc[wi] = sc2; }
            }
          }
        }
      }
      let bestS = 0, best = 999;
      for (const cs of candS) {
        for (let d = -2; d <= 2; d++) {
          const s2 = cs + d;
          if (s2 !== 0 && Math.abs(s2) <= maxShift) {
            const sc = bandScore(anchor, anchor - s2);
            if (sc < best) { best = sc; bestS = s2; }
          }
        }
      }
      if (bestS !== 0 && best <= 14 && (best + 1.0 <= zero || best < 3)) votes.push({ shift: bestS, score: best });
    }
    if (!votes.length) return null;

    // 把投票聚成若干候选位移（±3 像素内视为同一簇），按票数多、分数低排序。
    const clusters = [];
    for (const v of votes) {
      const near = votes.filter((x) => Math.abs(x.shift - v.shift) <= 3);
      const meanS = Math.round(near.reduce((a, b) => a + b.shift, 0) / near.length);
      const meanSc = near.reduce((a, b) => a + b.score, 0) / near.length;
      if (!clusters.some((c) => Math.abs(c.shift - meanS) <= 2)) {
        clusters.push({ shift: meanS, score: meanSc, n: near.length });
      }
    }
    if (!clusters.length) return [];
    clusters.sort((a, b) => b.n - a.n || a.score - b.score);

    // 滚轮提示如果本身能对上，优先选与提示一致的候选。
    if (hint > 6) {
      for (const sign of [1, -1]) {
        const hs = hint * sign;
        const near = votes.filter((x) => Math.abs(x.shift - hs) <= Math.max(4, Math.floor(hint / 8)));
        if (near.length >= 1) {
          const sc = Math.min(...near.map((x) => x.score));
          const top = clusters[0];
          if (sc <= top.score + 2.5 && sc <= 12) {
            const meanS = Math.round(near.reduce((a, b) => a + b.shift, 0) / near.length);
            clusters.unshift({ shift: meanS, score: sc, n: near.length + 100 });
            break;
          }
        }
      }
    }

    const trimmedAcrossAnchors = (list) => {
      if (!list.length) return 999;
      const sorted = list.slice().sort((a, b) => a - b);
      const keep = Math.max(1, Math.ceil(sorted.length / 2));
      let sum = 0;
      for (let i = 0; i < keep; i++) sum += sorted[i];
      return sum / keep;
    };

    // 像素级精修：锚点之间取截尾平均，吸顶栏挡住的锚点不否决正确位移。
    const refine = (shift) => {
      if (shift === 0) return { shift: 0, score: 999 };
      let refined = shift, refinedScore = 999;
      for (const d of [0, -1, 1, -2, 2, -3, 3]) {
        const s = refined + d;
        if (s === 0 || Math.abs(s) > maxShift) continue;
        const scores = [];
        for (const anchor of anchors) {
          const sc = bandScore(anchor, anchor - s);
          if (sc < 999) scores.push(sc);
        }
        const sc = trimmedAcrossAnchors(scores);
        if (sc < refinedScore) { refinedScore = sc; refined = s; }
      }
      return { shift: refined, score: refinedScore };
    };

    const out = [];
    for (const chosen of clusters) {
      if (chosen.n < 2 && chosen.score > 3) continue;
      let rival = 999;
      for (const v of votes) if (Math.abs(v.shift - chosen.shift) > 3 && v.score < rival) rival = v.score;
      if (rival < 999 && chosen.score > 0.8 && rival < chosen.score + 2.0) {
        const hintAgrees = hint > 6 && Math.abs(Math.abs(chosen.shift) - hint) <= Math.max(8, Math.floor(hint / 5));
        if (!hintAgrees) continue;
      }
      if (hint > 30 && Math.abs(Math.abs(chosen.shift) - hint) > Math.max(16, Math.floor(hint / 3)) && chosen.score > 0.4) continue;
      const r = refine(chosen.shift);
      if (r.shift === 0 || r.score > 14) continue;
      if (!out.some((c) => c.shift === r.shift)) out.push({ shift: r.shift, score: r.score, n: chosen.n });
    }
    // 票数优先，其次分数；再其次优先绝对值更大的位移（周期重复内容下，真实滚动通常更大）。
    out.sort((a, b) => b.n - a.n || a.score - b.score || Math.abs(b.shift) - Math.abs(a.shift));
    return out.slice(0, 4);
  }

  stickyMargins(prev, cur, shift) {
    if (Math.abs(shift) < 4) return { top: this.headerH, bot: this.footerH };
    const stepX = Math.max(1, Math.floor(this.width / 80));
    const h = cur.h;
    const isSticky = (y) => {
      const stay = rowMeanDiff(prev, y, cur, y, stepX);
      const moved = rowMeanDiff(prev, y, cur, y - shift, stepX);
      return stay <= 6 && moved >= stay + 8;
    };
    let top = 0;
    while (top < Math.floor(h / 3) && isSticky(top)) top++;
    let bot = 0;
    while (bot < Math.floor(h / 3) && isSticky(h - 1 - bot)) bot++;
    return { top, bot };
  }

  evaluateAppend(cur, shift, headerH, footerH) {
    const newOffset = this.offset + shift;
    if (!(shift > 0 && newOffset > this.captured)) return { ok: true, n: 0, noChange: true };
    const extra = newOffset - this.captured;
    // 单张长图上限 28000 像素：保证 Chromium canvas 能正常显示与导出
    if (this.acc.h + extra > 28000) return { ok: false, reason: 'max-height' };
    const start = cur.h - footerH - extra;
    if (start < headerH || extra < 2 || start + extra > cur.h - footerH) return { ok: false, reason: 'guard1' };
    // 重叠区校验：连续检查一小段行带（单行可能恰好落在空白行上，被周期内容骗过）
    const probe = headerH + 4;
    const accProbe = probe + newOffset;
    const band = Math.min(24, start - probe, this.acc.h - footerH - accProbe);
    if (band >= 4 && accProbe >= headerH) {
      let d = 0;
      const stepX = Math.max(1, Math.floor(this.width / 100));
      for (let r = 0; r < band; r++) d += rowMeanDiff(cur, probe + r, this.acc, accProbe + r, stepX);
      d /= band;
      if (d > 12) return { ok: false, reason: 'probe', d };
    }
    const tail = this.acc.h - footerH - extra;
    if (tail >= 0 && tail + extra <= this.acc.h) {
      let sum = 0;
      const samples = Math.min(extra, 12);
      for (let i = 0; i < samples; i++) {
        const yy = start + Math.floor((extra - 1) * i / Math.max(samples - 1, 1));
        const ay = tail + (yy - start);
        sum += rowMeanDiff(cur, yy, this.acc, ay, Math.max(1, Math.floor(this.width / 80)));
      }
      if (samples >= 3 && sum / samples < 2.5) return { ok: true, n: 0, duplicate: true };
    }
    return { ok: true, n: extra, start, extra };
  }

  appendScrolled(cur, shift) {
    const newOffset = this.offset + shift;
    if (!(shift > 0 && newOffset > this.captured)) {
      this.offset = newOffset;
      this.lastTop = this.offset;
      return 0;
    }
    const extra = newOffset - this.captured;
    const start = cur.h - this.footerH - extra;
    if (start < this.headerH || extra < 2 || start + extra > cur.h - this.footerH) {
      return -1;
    }
    this.insertBeforeFooter(cur, start, extra);
    this.offset = newOffset;
    this.captured = newOffset;
    this.lastTop = this.offset;
    return extra;
  }

  shiftScore(prev, cur, s, stepX, stepY) {
    const ch = cur.h, ph = prev.h, cw = cur.w;
    const guardTop = Math.floor(ch * 0.07);
    const guardBot = Math.floor(ch * 0.03);
    const r0 = Math.max(guardTop, s < 0 ? -s : 0);
    const r1 = Math.min(ch - guardBot, ph - s);
    if (r1 - r0 < Math.max(8, Math.floor(ch / 20))) return 999;
    const sx = Math.max(1, stepX), sy = Math.max(1, stepY);
    let sum = 0, cnt = 0;
    const cd = cur.data, pd = prev.data;
    const cbpr = cur.w * 4, pbpr = prev.w * 4;
    for (let y = r0; y < r1; y += sy) {
      const rc = y * cbpr, rp = (y + s) * pbpr;
      for (let x = 0; x < cw; x += sx) {
        const ci = rc + x * 4, pi = rp + x * 4;
        sum += Math.abs((cd[ci] + cd[ci + 1] + cd[ci + 2]) - (pd[pi] + pd[pi + 1] + pd[pi + 2])) / 3;
        cnt++;
      }
    }
    return cnt > 0 ? sum / cnt : 999;
  }

  fastAlignCost(cur, acc, P) {
    const ch = cur.h;
    const overlap = acc.h - P;
    if (overlap <= 0) return 999;
    let sum = 0, cnt = 0;
    const bands = [[0.07, 0.16], [0.30, 0.38], [0.55, 0.63]];
    const cd = cur.data, ad = acc.data;
    for (const [f0, f1] of bands) {
      const yb = Math.floor(ch * f0);
      const ye = Math.min(overlap, Math.floor(ch * f1));
      if (ye - yb < 6) continue;
      const bh = ye - yb;
      const sy = Math.max(1, Math.floor(bh / 8));
      const sx = Math.max(1, Math.floor(cur.w / 64));
      for (let y = yb; y < ye; y += sy) {
        const rc = y * cur.w * 4, ra = (P + y) * acc.w * 4;
        for (let x = 0; x < cur.w; x += sx) {
          const ci = rc + x * 4, ai = ra + x * 4;
          sum += Math.abs((cd[ci] + cd[ci + 1] + cd[ci + 2]) - (ad[ai] + ad[ai + 1] + ad[ai + 2])) / 3;
          cnt++;
        }
      }
    }
    return cnt > 0 ? sum / cnt : 999;
  }

  // ─────────── 主流程 ───────────

  process(data, hint = 0) {
    const cur = { w: this.width, h: this.viewportH, data };
    const res = { changed: false, appended: 0, shift: null, note: '' };
    if (cur.data.length < cur.w * cur.h * 4) { res.note = 'size-mismatch'; return res; }
    const sx = Math.max(1, Math.floor(this.width / 140));
    const sy = Math.max(2, Math.floor(this.viewportH / 220));
    const zero = this.shiftScore(this.lastPix, cur, 0, sx, sy);
    if (zero < 0.8) { res.note = 'static'; return res; }
    const cands = this.matchShift(this.lastPix, cur, hint);
    if (!cands || !cands.length) { res.note = 'unmatched'; return res; }

    for (const cand of cands) {
      const shift = cand.shift;
      if (Math.abs(shift) < 2) continue;
      if (shift > 0) {
        let top = this.headerH, bot = this.footerH;
        let margins = null;
        if (!this.stickyLocked) {
          margins = this.stickyMargins(this.lastPix, cur, shift);
          const cap = Math.floor(this.viewportH * 2 / 5);
          top = Math.min(Math.max(0, margins.top), cap);
          bot = Math.min(Math.max(0, margins.bot), cap);
        }
        const ev = this.evaluateAppend(cur, shift, top, bot);
        if (!ev.ok) continue;
        // 和长图尾部完全重复：如果还有别的候选位移，先尝试别的，避免把回滚误判成重复下滚。
        if (ev.duplicate && cands.length > 1) continue;
        if (margins) this.lockSticky(margins.top, margins.bot);
        const n = this.appendScrolled(cur, shift);
        if (n < 0) continue;
        res.shift = shift;
        res.appended = n;
        res.changed = n > 0;
        res.note = n > 0 ? `down+${n}` : 'down';
        if (n > 0) this.segs++;
        this.lastPix = cur;
        return res;
      }
      // 向上回滚（负位移）：若正位移候选都不可用才采纳
      this.offset += shift;
      if (this.offset < 0) this.offset = 0;
      this.lastTop = this.offset;
      this.lastPix = cur;
      res.shift = shift;
      res.note = 'up';
      return res;
    }
    res.note = 'reject';
    return res;
  }

  /** 选区高度变化后重新吸收新增边缘（未在界面中使用，保留给算法测试/扩展）。 */
  resize(frame, topDelta, bottomDelta) {
    const cur = { w: this.width, h: frame.h, data: frame.data };
    if (cur.w !== this.width) return false;
    const newH = cur.h;
    let changed = false;
    if (this.lastTop === null) {
      const lo = Math.max(0, this.acc.h - Math.floor(this.viewportH * 2.5));
      const hi = this.acc.h - this.minOverlap;
      let bestP = -1, best = 999;
      for (let P = lo; P <= hi; P++) {
        const c = this.fastAlignCost(cur, this.acc, P);
        if (c < best) { best = c; bestP = P; }
      }
      if (bestP >= 0) this.lastTop = bestP;
    }
    if (this.lastTop !== null) {
      const pnew = this.lastTop - topDelta;
      const contentEndCur = Math.max(this.headerH, newH - this.footerH);
      if (pnew < 0) {
        const K = Math.min(-pnew, newH);
        if (K > 0) { this.prependRows(cur, K); changed = true; }
        this.lastTop = 0;
        const contentEndAcc = Math.max(this.headerH, this.acc.h - this.footerH);
        const start = Math.max(this.headerH, contentEndAcc);
        if (start < contentEndCur) {
          this.insertBeforeFooter(cur, start, contentEndCur - start);
          changed = true;
        }
      } else {
        this.lastTop = pnew;
        const contentEndAcc = Math.max(this.headerH, this.acc.h - this.footerH);
        const start = Math.max(this.headerH, contentEndAcc - pnew);
        if (start < contentEndCur) {
          this.insertBeforeFooter(cur, start, contentEndCur - start);
          changed = true;
        }
      }
    } else {
      if (topDelta > 0) {
        const K = Math.min(topDelta, newH);
        if (K > 0) { this.prependRows(cur, K); changed = true; }
      }
      if (bottomDelta > 0) {
        const contentEndCur = Math.max(this.headerH, newH - this.footerH);
        const d = Math.min(bottomDelta, Math.max(0, contentEndCur - this.headerH));
        if (d > 0) {
          this.insertBeforeFooter(cur, contentEndCur - d, d);
          changed = true;
        }
      }
    }
    this.viewportH = newH;
    this.lastPix = cur;
    if (changed) this.segs++;
    return changed;
  }
}

module.exports = { LongStitcher };
