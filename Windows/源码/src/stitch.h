// 长截屏拼接引擎（纯 C++，可脱离 Win32 单独测试）
#pragma once
#include <cstdint>
#include <vector>
#include <string>
#include <cmath>
#include <algorithm>

struct StitchResult {
  bool changed = false;
  int appended = 0;
  int shift = 0;
  bool hasShift = false;
  std::string note;
};

class LongStitcher {
public:
  LongStitcher(std::vector<uint8_t> first, int w, int h);
  int width() const { return w_; }
  int viewportH() const { return viewportH_; }
  int accH() const { return accH_; }
  int segs() const { return segs_; }
  int headerH() const { return headerH_; }
  int footerH() const { return footerH_; }
  const std::vector<uint8_t>& acc() const { return acc_; }
  const std::vector<uint8_t>& last() const { return last_; }

  StitchResult Process(const std::vector<uint8_t>& cur, int hint = 0);

private:
  struct Frame { const uint8_t* data; int w, h; };
  struct Cand { int shift; double score; int n; };

  double RowMeanDiff(const Frame& a, int ay, const Frame& b, int by, int stepX) const;
  void LockSticky(int top, int bot);
  double ShiftScore(const Frame& prev, const Frame& cur, int s, int stepX, int stepY) const;
  double FastAlignCost(const Frame& cur, const Frame& acc, int P) const;
  std::vector<Cand> MatchShift(const Frame& prev, const Frame& cur, int hint) const;
  void StickyMargins(const Frame& prev, const Frame& cur, int shift, int& top, int& bot) const;
  struct AppendEval { bool ok; int n; bool duplicate; int start; int extra; };
  AppendEval EvaluateAppend(const Frame& cur, int shift, int headerH, int footerH) const;
  int AppendScrolled(const Frame& cur, int shift);
  void InsertBeforeFooter(const Frame& cur, int startRow, int count);

  int w_, viewportH_;
  std::vector<uint8_t> acc_;
  int accH_ = 0;
  std::vector<uint8_t> last_;
  int lastTop_ = 0;
  int segs_ = 1;
  int offset_ = 0;
  int captured_ = 0;
  int headerH_ = 0;
  int footerH_ = 0;
  bool stickyLocked_ = false;
};
