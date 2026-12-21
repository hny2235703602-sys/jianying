// 纯 C++ 长截屏算法自测（可在 macOS/Linux/Windows 直接编译运行）
#include "../src/stitch.h"
#include <cstdio>
#include <cstring>
#include <cassert>

static std::vector<uint8_t> MakeContent(int w, int h) {
  std::vector<uint8_t> d((size_t)w * h * 4);
  for (int y = 0; y < h; y++) {
    for (int x = 0; x < w; x++) {
      size_t i = ((size_t)y * w + x) * 4;
      int v = 238 - (((x * 7 + y * 13) % 17) < 3 ? 12 : 0);
      int line = y / 34, inLine = y % 34;
      if (inLine >= 0 && inLine < 20) {
        uint32_t seed = (uint32_t)(line * 2654435761u);
        int start = 30 + (seed % 80);
        int end = start + 220 + ((seed >> 8) % 360);
        if (x >= start && x < std::min(w - 30, end)) {
          int block = (x - start) / 9;
          uint32_t ws = seed ^ (uint32_t)(block * 40503);
          if (ws % 5 != 0 && ((x - start) % 9) < 6) v = 30 + (ws % 70);
        }
      }
      if (line % 7 == 3 && x > w * 0.65 && x < w * 0.65 + 140 && (y % 34) >= 6 && (y % 34) < 26) {
        d[i] = 200; d[i + 1] = 120 + (line % 3) * 30; d[i + 2] = 50; d[i + 3] = 255;
        continue;
      }
      d[i] = (uint8_t)v; d[i + 1] = (uint8_t)v; d[i + 2] = (uint8_t)std::min(255, v + 4); d[i + 3] = 255;
    }
  }
  return d;
}

static void BlitRow(std::vector<uint8_t>& dst, int dw, int dy, const std::vector<uint8_t>& src, int sw, int sy) {
  memcpy(dst.data() + (size_t)dy * dw * 4, src.data() + (size_t)sy * sw * 4, (size_t)sw * 4);
}

static std::vector<uint8_t> MakeViewport(int w, const std::vector<uint8_t>& content, const std::vector<uint8_t>& header, const std::vector<uint8_t>& footer,
  int headerH, int footerH, int offset, int contentViewH) {
  int h = headerH + contentViewH + footerH;
  std::vector<uint8_t> out((size_t)w * h * 4);
  for (int y = 0; y < headerH; y++) BlitRow(out, w, y, header, w, y);
  for (int y = 0; y < contentViewH; y++) BlitRow(out, w, headerH + y, content, w, offset + y);
  for (int y = 0; y < footerH; y++) BlitRow(out, w, headerH + contentViewH + y, footer, w, y);
  return out;
}

static void TestSticky() {
  int w = 720, headerH = 52, footerH = 44, viewH = 640, contentH = 2600;
  int contentViewH = viewH - headerH - footerH;
  auto content = MakeContent(w, contentH);
  std::vector<uint8_t> header((size_t)w * headerH * 4), footer((size_t)w * footerH * 4);
  for (int y = 0; y < headerH; y++) for (int x = 0; x < w; x++) {
    size_t i = ((size_t)y * w + x) * 4;
    header[i] = 190; header[i + 1] = 70 + ((x * 3 + y * 17) % 90); header[i + 2] = 40 + y * 3; header[i + 3] = 255;
  }
  for (int y = 0; y < footerH; y++) for (int x = 0; x < w; x++) {
    size_t i = ((size_t)y * w + x) * 4;
    footer[i] = 70; footer[i + 1] = 40 + ((x * 5 + y * 29) % 90); footer[i + 2] = 180 + y * 2; footer[i + 3] = 255;
  }
  auto first = MakeViewport(w, content, header, footer, headerH, footerH, 0, contentViewH);
  LongStitcher st(first, w, viewH);
  int offsets[] = { 0, 0, 36, 95, 180, 240, 420, 430, 700, 980, 1100, 950, 1250, 1600, 1900, 2040, 2040 };
  int appendedTotal = 0;
  for (int off : offsets) {
    auto frame = MakeViewport(w, content, header, footer, headerH, footerH, off, contentViewH);
    auto r = st.Process(frame, 0);
    appendedTotal += r.appended;
  }
  int visible = 2040 + contentViewH;
  assert(st.accH() == headerH + visible + footerH);
  assert(appendedTotal == 2040);
  assert(st.headerH() == headerH);
  assert(st.footerH() == footerH);
  std::vector<uint8_t> expected((size_t)w * (headerH + visible + footerH) * 4);
  for (int y = 0; y < headerH; y++) BlitRow(expected, w, y, header, w, y);
  for (int y = 0; y < visible; y++) BlitRow(expected, w, headerH + y, content, w, y);
  for (int y = 0; y < footerH; y++) BlitRow(expected, w, headerH + visible + y, footer, w, y);
  assert(st.acc() == expected);
  printf("OK 长截屏拼接：17 帧含吸顶吸底/周期文本/回滚，逐像素一致（%dx%d）\n", w, st.accH());
}

static void TestNoSticky() {
  int w = 640, vh = 560, ch = 1800;
  auto content = MakeContent(w, ch);
  std::vector<uint8_t> empty;
  auto vp = [&](int off) { return MakeViewport(w, content, empty, empty, 0, 0, off, vh); };
  auto first = vp(0);
  LongStitcher st(first, w, vh);
  int seq[] = { 0, 25, 80, 190, 360, 200, 500, 760, 900, 1240 };
  int lastOff = 0;
  for (int off : seq) {
    auto r = st.Process(vp(off), 0);
    if (off != lastOff) {
      assert(r.hasShift && r.shift == off - lastOff);
    }
    lastOff = off;
  }
  assert(st.accH() == 1240 + vh);
  auto expected = content;
  assert(st.acc().size() >= expected.size());
  assert(memcmp(st.acc().data(), expected.data(), expected.size()) == 0);
  printf("OK 长截屏位移：上下滚动 10 帧全部精确命中\n");
}

int main() {
  TestSticky();
  TestNoSticky();
  printf("全部 C++ 算法测试通过\n");
  return 0;
}
