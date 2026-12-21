#include "stitch.h"
#include <limits>
#include <numeric>

static const int kMaxLongHeight = 28000;

LongStitcher::LongStitcher(std::vector<uint8_t> first, int w, int h)
    : w_(w), viewportH_(h), acc_(std::move(first)), accH_(h), last_(acc_) {}

double LongStitcher::RowMeanDiff(const Frame& a, int ay, const Frame& b, int by, int stepX) const {
  if (ay < 0 || by < 0 || ay >= a.h || by >= b.h) return 999;
  int sx = std::max(1, stepX);
  const uint8_t* ia = a.data + (size_t)ay * a.w * 4;
  const uint8_t* ib = b.data + (size_t)by * b.w * 4;
  double sum = 0; int n = 0;
  for (int x = 0; x < a.w; x += sx) {
    int pa = x * 4, pb = x * 4;
    sum += std::abs((ia[pa] + ia[pa + 1] + ia[pa + 2]) - (ib[pb] + ib[pb + 1] + ib[pb + 2])) / 3.0;
    n++;
  }
  return n > 0 ? sum / n : 999;
}

void LongStitcher::InsertBeforeFooter(const Frame& cur, int startRow, int count) {
  if (count <= 0 || startRow < 0 || startRow + count > cur.h) return;
  size_t rowBytes = (size_t)w_ * 4;
  size_t atRow = (size_t)std::max(0, accH_ - footerH_);
  if (atRow > (size_t)accH_) atRow = accH_;
  size_t at = std::min(acc_.size(), atRow * rowBytes);
  const uint8_t* src = cur.data + (size_t)startRow * rowBytes;
  acc_.insert(acc_.begin() + at, src, src + (size_t)count * rowBytes);
  accH_ += count;
}

void LongStitcher::LockSticky(int top, int bot) {
  if (stickyLocked_) return;
  int cap = viewportH_ * 2 / 5;
  headerH_ = std::min(std::max(0, top), cap);
  footerH_ = std::min(std::max(0, bot), cap);
  stickyLocked_ = true;
}

double LongStitcher::ShiftScore(const Frame& prev, const Frame& cur, int s, int stepX, int stepY) const {
  int ch = cur.h, ph = prev.h;
  int guardTop = (int)(ch * 0.07);
  int guardBot = (int)(ch * 0.03);
  int r0 = std::max(guardTop, s < 0 ? -s : 0);
  int r1 = std::min(ch - guardBot, ph - s);
  if (r1 - r0 < std::max(8, ch / 20)) return 999;
  int sx = std::max(1, stepX), sy = std::max(1, stepY);
  double sum = 0; int cnt = 0;
  for (int y = r0; y < r1; y += sy) {
    const uint8_t* rc = cur.data + (size_t)y * cur.w * 4;
    const uint8_t* rp = prev.data + (size_t)(y + s) * prev.w * 4;
    for (int x = 0; x < cur.w; x += sx) {
      int ci = x * 4, pi = x * 4;
      sum += std::abs((rc[ci] + rc[ci + 1] + rc[ci + 2]) - (rp[pi] + rp[pi + 1] + rp[pi + 2])) / 3.0;
      cnt++;
    }
  }
  return cnt > 0 ? sum / cnt : 999;
}

double LongStitcher::FastAlignCost(const Frame& cur, const Frame& acc, int P) const {
  int overlap = acc.h - P;
  if (overlap <= 0) return 999;
  double sum = 0; int cnt = 0;
  const double bands[3][2] = { {0.07, 0.16}, {0.30, 0.38}, {0.55, 0.63} };
  for (auto& band : bands) {
    int yb = (int)(cur.h * band[0]);
    int ye = std::min(overlap, (int)(cur.h * band[1]));
    if (ye - yb < 6) continue;
    int bh = ye - yb;
    int sy = std::max(1, bh / 8);
    int sx = std::max(1, cur.w / 64);
    for (int y = yb; y < ye; y += sy) {
      const uint8_t* rc = cur.data + (size_t)y * cur.w * 4;
      const uint8_t* ra = acc.data + (size_t)(P + y) * acc.w * 4;
      for (int x = 0; x < cur.w; x += sx) {
        int ci = x * 4, ai = x * 4;
        sum += std::abs((rc[ci] + rc[ci + 1] + rc[ci + 2]) - (ra[ai] + ra[ai + 1] + ra[ai + 2])) / 3.0;
        cnt++;
      }
    }
  }
  return cnt > 0 ? sum / cnt : 999;
}

std::vector<LongStitcher::Cand> LongStitcher::MatchShift(const Frame& prev, const Frame& cur, int hint) const {
  int h = cur.h, width = w_;
  if (h <= 24 || prev.h != h || prev.w != cur.w) return {};
  int fineCols = std::min(160, std::max(32, width / 12));
  int fineStep = std::max(1, width / fineCols);
  int coarseCols = 16;
  int coarseStep = std::max(1, width / coarseCols);

  auto grayRows = [](const Frame& p, int stepX, int cols) {
    std::vector<uint8_t> out((size_t)p.h * cols);
    for (int y = 0; y < p.h; y++) {
      const uint8_t* row = p.data + (size_t)y * p.w * 4;
      uint8_t* drow = out.data() + (size_t)y * cols;
      int x = 0;
      for (int c = 0; c < cols; c++) {
        drow[c] = (uint8_t)((row[x * 4] + row[x * 4 + 1] + row[x * 4 + 2]) / 3);
        x += stepX;
      }
    }
    return out;
  };

  auto prevFine = grayRows(prev, fineStep, fineCols);
  auto curFine = grayRows(cur, fineStep, fineCols);
  auto prevCoarse = grayRows(prev, coarseStep, coarseCols);
  auto curCoarse = grayRows(cur, coarseStep, coarseCols);

  std::vector<int> contentYs;
  int yStart = (int)(h * 0.08), yEnd = (int)(h * 0.92);
  for (int y = yStart; y < yEnd; y++) {
    const uint8_t* row = prevFine.data() + (size_t)y * fineCols;
    int lo = 255, hi = 0;
    for (int c = 0; c < fineCols; c++) { if (row[c] < lo) lo = row[c]; if (row[c] > hi) hi = row[c]; }
    if (hi - lo >= 18) contentYs.push_back(y);
  }
  if (contentYs.size() < 8) return {};

  int bandH = std::max(6, std::min(18, h / 18));
  const double quantiles[9] = { 0.06, 0.16, 0.27, 0.38, 0.50, 0.62, 0.73, 0.84, 0.92 };
  std::vector<int> anchors;
  for (double q : quantiles) {
    int idx = std::min((int)contentYs.size() - 1, std::max(0, (int)((contentYs.size() - 1) * q)));
    int target = contentYs[idx];
    int best = target, bestD = std::numeric_limits<int>::max();
    for (int cy : contentYs) {
      if (cy + bandH <= h && std::abs(cy - target) < bestD) { bestD = std::abs(cy - target); best = cy; }
    }
    if (best + bandH <= h && std::find(anchors.begin(), anchors.end(), best) == anchors.end()) anchors.push_back(best);
  }
  if (anchors.empty()) return {};
  int maxShift = std::max(4, (int)(h * 0.92));

  auto coarseBand = [&](int prevY, int curY) {
    int dy0 = std::max(0, -curY), dy1 = std::min(bandH - 1, h - 1 - curY);
    int rows = dy1 - dy0 + 1;
    if (rows < 4) return 999.0;
    int sum = 0;
    for (int dy = dy0; dy <= dy1; dy++) {
      const uint8_t* p = prevCoarse.data() + (size_t)(prevY + dy) * coarseCols;
      const uint8_t* c = curCoarse.data() + (size_t)(curY + dy) * coarseCols;
      for (int i = 0; i < coarseCols; i++) sum += std::abs((int)p[i] - (int)c[i]);
    }
    return (double)sum / (rows * coarseCols);
  };

  auto bandScore = [&](int prevY, int curY) {
    if (prevY < 0 || prevY + bandH > h) return 999.0;
    std::vector<double> costs;
    costs.reserve(bandH);
    for (int dy = 0; dy < bandH; dy++) {
      int cy = curY + dy;
      if (cy < 0 || cy >= h) continue;
      const uint8_t* p = prevFine.data() + (size_t)(prevY + dy) * fineCols;
      const uint8_t* c = curFine.data() + (size_t)cy * fineCols;
      int s = 0;
      for (int i = 0; i < fineCols; i++) s += std::abs((int)p[i] - (int)c[i]);
      costs.push_back((double)s / fineCols);
    }
    if (costs.size() < 4) return 999.0;
    std::sort(costs.begin(), costs.end());
    size_t drop = costs.size() >= 8 ? costs.size() / 4 : 0;
    size_t keep = costs.size() - drop;
    double sum = 0;
    for (size_t i = 0; i < keep; i++) sum += costs[i];
    return sum / keep;
  };

  struct Vote { int shift; double score; };
  std::vector<Vote> votes;
  for (int anchor : anchors) {
    double zero = bandScore(anchor, anchor);
    int candS[5]; double candSc[5]; int candN = 0;
    auto pushCand = [&](int s, double sc) {
      if (sc >= 999) return;
      if (candN < 5) { candS[candN] = s; candSc[candN] = sc; candN++; return; }
      int wi = 0;
      for (int k = 1; k < candN; k++) if (candSc[k] > candSc[wi]) wi = k;
      if (sc < candSc[wi]) { candS[wi] = s; candSc[wi] = sc; }
    };
    for (int s = 1; s <= maxShift; s++) {
      pushCand(s, coarseBand(anchor, anchor - s));
      int upY = anchor + s;
      if (upY + bandH <= h) pushCand(-s, coarseBand(anchor, upY));
    }
    int bestS = 0; double best = 999;
    for (int ci = 0; ci < candN; ci++) {
      for (int d = -2; d <= 2; d++) {
        int s2 = candS[ci] + d;
        if (s2 != 0 && std::abs(s2) <= maxShift) {
          double sc = bandScore(anchor, anchor - s2);
          if (sc < best) { best = sc; bestS = s2; }
        }
      }
    }
    if (bestS != 0 && best <= 14 && (best + 1.0 <= zero || best < 3)) votes.push_back({ bestS, best });
  }
  if (votes.empty()) return {};

  std::vector<Cand> clusters;
  for (const auto& v : votes) {
    int cnt = 0, sumS = 0; double sumSc = 0;
    for (const auto& x : votes) if (std::abs(x.shift - v.shift) <= 3) { cnt++; sumS += x.shift; sumSc += x.score; }
    int meanS = (int)lround((double)sumS / cnt);
    double meanSc = sumSc / cnt;
    bool exists = false;
    for (const auto& c : clusters) if (std::abs(c.shift - meanS) <= 2) { exists = true; break; }
    if (!exists) clusters.push_back({ meanS, meanSc, cnt });
  }
  if (clusters.empty()) return {};
  std::sort(clusters.begin(), clusters.end(), [](const Cand& a, const Cand& b) {
    if (a.n != b.n) return a.n > b.n;
    return a.score < b.score;
  });

  if (hint > 6) {
    for (int sign : { 1, -1 }) {
      int hs = hint * sign;
      int tol = std::max(4, hint / 8);
      int cnt = 0, sumS = 0; double minSc = 999;
      for (const auto& x : votes) if (std::abs(x.shift - hs) <= tol) { cnt++; sumS += x.shift; minSc = std::min(minSc, x.score); }
      if (cnt >= 1 && minSc <= clusters[0].score + 2.5 && minSc <= 12) {
        int meanS = (int)lround((double)sumS / cnt);
        clusters.insert(clusters.begin(), Cand{ meanS, minSc, cnt + 100 });
        break;
      }
    }
  }

  auto trimmedAcrossAnchors = [](std::vector<double> list) {
    if (list.empty()) return 999.0;
    std::sort(list.begin(), list.end());
    size_t keep = std::max<size_t>(1, (list.size() + 1) / 2);
    double sum = 0;
    for (size_t i = 0; i < keep; i++) sum += list[i];
    return sum / keep;
  };

  auto refine = [&](int shift) -> Cand {
    if (shift == 0) return { 0, 999, 0 };
    int refined = shift;
    double refinedScore = 999;
    const int deltas[7] = { 0, -1, 1, -2, 2, -3, 3 };
    for (int d : deltas) {
      int s = refined + d;
      if (s == 0 || std::abs(s) > maxShift) continue;
      std::vector<double> scores;
      for (int anchor : anchors) {
        double sc = bandScore(anchor, anchor - s);
        if (sc < 999) scores.push_back(sc);
      }
      double sc = trimmedAcrossAnchors(scores);
      if (sc < refinedScore) { refinedScore = sc; refined = s; }
    }
    return { refined, refinedScore, 0 };
  };

  std::vector<Cand> out;
  for (const auto& chosen : clusters) {
    if (chosen.n < 2 && chosen.score > 3) continue;
    double rival = 999;
    for (const auto& v : votes) if (std::abs(v.shift - chosen.shift) > 3) rival = std::min(rival, v.score);
    if (rival < 999 && chosen.score > 0.8 && rival < chosen.score + 2.0) {
      bool hintAgrees = hint > 6 && std::abs(std::abs(chosen.shift) - hint) <= std::max(8, hint / 5);
      if (!hintAgrees) continue;
    }
    if (hint > 30 && std::abs(std::abs(chosen.shift) - hint) > std::max(16, hint / 3) && chosen.score > 0.4) continue;
    Cand r = refine(chosen.shift);
    if (r.shift == 0 || r.score > 14) continue;
    r.n = chosen.n;
    bool dup = false;
    for (const auto& c : out) if (c.shift == r.shift) { dup = true; break; }
    if (!dup) out.push_back(r);
  }
  std::sort(out.begin(), out.end(), [](const Cand& a, const Cand& b) {
    if (a.n != b.n) return a.n > b.n;
    if (std::abs(a.score - b.score) > 1e-9) return a.score < b.score;
    return std::abs(b.shift) < std::abs(a.shift);
  });
  if (out.size() > 4) out.resize(4);
  return out;
}

void LongStitcher::StickyMargins(const Frame& prev, const Frame& cur, int shift, int& top, int& bot) const {
  if (std::abs(shift) < 4) { top = headerH_; bot = footerH_; return; }
  int stepX = std::max(1, w_ / 80);
  int h = cur.h;
  auto isSticky = [&](int y) {
    double stay = RowMeanDiff(prev, y, cur, y, stepX);
    double moved = RowMeanDiff(prev, y, cur, y - shift, stepX);
    return stay <= 6 && moved >= stay + 8;
  };
  int t = 0;
  while (t < h / 3 && isSticky(t)) t++;
  int b = 0;
  while (b < h / 3 && isSticky(h - 1 - b)) b++;
  top = t; bot = b;
}

LongStitcher::AppendEval LongStitcher::EvaluateAppend(const Frame& cur, int shift, int headerH, int footerH) const {
  int newOffset = offset_ + shift;
  if (!(shift > 0 && newOffset > captured_)) return { true, 0, false, 0, 0 };
  int extra = newOffset - captured_;
  if (accH_ + extra > kMaxLongHeight) return { false, 0, false, 0, 0 };
  int start = cur.h - footerH - extra;
  if (start < headerH || extra < 2 || start + extra > cur.h - footerH) return { false, 0, false, 0, 0 };
  Frame accF{ acc_.data(), w_, accH_ };
  int probe = headerH + 4;
  int accProbe = probe + newOffset;
  int band = std::min(24, std::min(start - probe, accH_ - footerH - accProbe));
  if (band >= 4 && accProbe >= headerH) {
    double d = 0;
    int stepX = std::max(1, w_ / 100);
    for (int r = 0; r < band; r++) d += RowMeanDiff(cur, probe + r, accF, accProbe + r, stepX);
    d /= band;
    if (d > 12) return { false, 0, false, 0, 0 };
  }
  int tail = accH_ - footerH - extra;
  if (tail >= 0 && tail + extra <= accH_) {
    double sum = 0;
    int samples = std::min(extra, 12);
    for (int i = 0; i < samples; i++) {
      int yy = start + (extra - 1) * i / std::max(samples - 1, 1);
      int ay = tail + (yy - start);
      sum += RowMeanDiff(cur, yy, accF, ay, std::max(1, w_ / 80));
    }
    if (samples >= 3 && sum / samples < 2.5) return { true, 0, true, 0, 0 };
  }
  return { true, extra, false, start, extra };
}

int LongStitcher::AppendScrolled(const Frame& cur, int shift) {
  int newOffset = offset_ + shift;
  if (!(shift > 0 && newOffset > captured_)) {
    offset_ = newOffset;
    lastTop_ = offset_;
    return 0;
  }
  int extra = newOffset - captured_;
  int start = cur.h - footerH_ - extra;
  if (start < headerH_ || extra < 2 || start + extra > cur.h - footerH_) return -1;
  InsertBeforeFooter(cur, start, extra);
  offset_ = newOffset;
  captured_ = newOffset;
  lastTop_ = offset_;
  return extra;
}

StitchResult LongStitcher::Process(const std::vector<uint8_t>& curData, int hint) {
  StitchResult res;
  if ((int)curData.size() < w_ * viewportH_ * 4) { res.note = "size-mismatch"; return res; }
  Frame cur{ curData.data(), w_, viewportH_ };
  Frame last{ last_.data(), w_, viewportH_ };
  int sx = std::max(1, w_ / 140);
  int sy = std::max(2, viewportH_ / 220);
  double zero = ShiftScore(last, cur, 0, sx, sy);
  if (zero < 0.8) { res.note = "static"; return res; }
  auto cands = MatchShift(last, cur, hint);
  if (cands.empty()) { res.note = "unmatched"; return res; }

  for (const auto& cand : cands) {
    int shift = cand.shift;
    if (std::abs(shift) < 2) continue;
    if (shift > 0) {
      int top = headerH_, bot = footerH_;
      int mTop = 0, mBot = 0;
      bool haveMargins = false;
      if (!stickyLocked_) {
        StickyMargins(last, cur, shift, mTop, mBot);
        int cap = viewportH_ * 2 / 5;
        top = std::min(std::max(0, mTop), cap);
        bot = std::min(std::max(0, mBot), cap);
        haveMargins = true;
      }
      AppendEval ev = EvaluateAppend(cur, shift, top, bot);
      if (!ev.ok) continue;
      if (ev.duplicate && cands.size() > 1) continue;
      if (haveMargins) LockSticky(mTop, mBot);
      int n = AppendScrolled(cur, shift);
      if (n < 0) continue;
      res.hasShift = true; res.shift = shift; res.appended = n; res.changed = n > 0;
      res.note = n > 0 ? "down" : "down-dup";
      if (n > 0) segs_++;
      last_ = curData;
      return res;
    }
    offset_ += shift;
    if (offset_ < 0) offset_ = 0;
    lastTop_ = offset_;
    last_ = curData;
    res.hasShift = true; res.shift = shift; res.note = "up";
    return res;
  }
  res.note = "reject";
  return res;
}
