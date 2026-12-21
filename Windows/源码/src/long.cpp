// 剪影 Windows 原生版：长截屏（选框 / 拉伸手柄 / HUD 预览 / 定时抓帧拼接）
#include "app.h"
#include "stitch.h"

using namespace Gdiplus;

struct LongState {
  bool active = false;
  bool busy = false;
  bool resizing = false;
  bool finishing = false;
  RECT region{};
  RECT displayRect{};
  RECT workRect{};
  float dpi = 1.0f;
  HWND border[4] = {};
  HWND topHandle = nullptr;
  HWND bottomHandle = nullptr;
  HWND hud = nullptr;
  std::unique_ptr<LongStitcher> st;
  std::unique_ptr<Bitmap> preview;
  DWORD lastChromeChange = 0;
  int resizeEdge = 0; // 0 top, 1 bottom
  int startCursorY = 0;
  RECT anchor{};
  bool escReg = false, enterReg = false;
  std::wstring message;
  int hudW = 0, hudH = 0;
  RECT btnCancel{}, btnDone{};
};
static LongState g_long;
static const wchar_t* kStripClass = L"JianyingLongStrip";
static const wchar_t* kHandleClass = L"JianyingLongHandle";
static const wchar_t* kHudClass = L"JianyingLongHud";

static void HideFromCapture(HWND hwnd) {
  typedef BOOL(WINAPI* SetWindowDisplayAffinityFn)(HWND, DWORD);
  static SetWindowDisplayAffinityFn fn = nullptr;
  static bool tried = false;
  if (!tried) {
    tried = true;
    HMODULE u = GetModuleHandleW(L"user32.dll");
    if (u) fn = (SetWindowDisplayAffinityFn)GetProcAddress(u, "SetWindowDisplayAffinity");
  }
  if (fn) fn(hwnd, 0x00000011); // WDA_EXCLUDEFROMCAPTURE
}

static float MonitorScaleFromRect(const RECT& r) {
  POINT pt{ (r.left + r.right) / 2, (r.top + r.bottom) / 2 };
  HMONITOR mon = MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST);
  typedef HRESULT(WINAPI* GetDpiForMonitorFn)(HMONITOR, int, UINT*, UINT*);
  static GetDpiForMonitorFn fn = nullptr;
  static bool tried = false;
  if (!tried) {
    tried = true;
    HMODULE sh = LoadLibraryW(L"shcore.dll");
    if (sh) fn = (GetDpiForMonitorFn)GetProcAddress(sh, "GetDpiForMonitor");
  }
  UINT dx = 96, dy = 96;
  if (fn && mon) { if (FAILED(fn(mon, 0, &dx, &dy)) || !dx) dx = 96; }
  return dx / 96.0f;
}

static Font* LongFont(float px, int style = FontStyleRegular) {
  static FontFamily* family = nullptr;
  if (!family) {
    family = new FontFamily(L"Microsoft YaHei UI");
    if (family->GetLastStatus() != Ok) { delete family; family = new FontFamily(L"Segoe UI"); }
  }
  return new Font(family, px, style, UnitPixel);
}

static void LongDrawText(Graphics& g, const std::wstring& t, float x, float y, float px, Color col, int style = FontStyleRegular) {
  Font* f = LongFont(px, style);
  SolidBrush br(col);
  StringFormat sf;
  sf.SetFormatFlags(StringFormatFlagsNoWrap | StringFormatFlagsNoClip);
  g.DrawString(t.c_str(), -1, f, PointF(x, y), &sf, &br);
  delete f;
}

static void LongDrawRoundRect(Graphics& g, const RECT& r, float rad, Brush* brush, Pen* pen = nullptr) {
  GraphicsPath p;
  float x = (float)r.left, y = (float)r.top, w = (float)RcW(r), h = (float)RcH(r);
  p.AddArc(x, y, rad * 2, rad * 2, 180, 90);
  p.AddArc(x + w - rad * 2, y, rad * 2, rad * 2, 270, 90);
  p.AddArc(x + w - rad * 2, y + h - rad * 2, rad * 2, rad * 2, 0, 90);
  p.AddArc(x, y + h - rad * 2, rad * 2, rad * 2, 90, 90);
  p.CloseFigure();
  if (brush) g.FillPath(brush, &p);
  if (pen) g.DrawPath(pen, &p);
}

// ─────────── 边框窗口 ───────────
static LRESULT CALLBACK StripProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
  if (msg == WM_ERASEBKGND) return 1;
  if (msg == WM_PAINT) {
    PAINTSTRUCT ps;
    HDC hdc = BeginPaint(hwnd, &ps);
    RECT rc;
    GetClientRect(hwnd, &rc);
    HBRUSH br = CreateSolidBrush(RGB(47, 124, 246));
    FillRect(hdc, &rc, br);
    DeleteObject(br);
    EndPaint(hwnd, &ps);
    return 0;
  }
  return DefWindowProcW(hwnd, msg, wp, lp);
}

// ─────────── 拉伸手柄 ───────────
static void HandlePaint(HWND hwnd, float s) {
  PAINTSTRUCT ps;
  HDC hdc = BeginPaint(hwnd, &ps);
  RECT rc;
  GetClientRect(hwnd, &rc);
  Graphics g(hdc);
  g.SetSmoothingMode(SmoothingModeAntiAlias);
  int pw = (int)lround(78 * s), ph = (int)lround(11 * s);
  RECT pill = RcMake((RcW(rc) - pw) / 2, (RcH(rc) - ph) / 2, pw, ph);
  SolidBrush blue(Color(255, 47, 124, 246));
  Pen white(Color(255, 255, 255, 255), std::max(1.0f, 1.5f * s));
  LongDrawRoundRect(g, pill, ph / 2.0f, &blue, &white);
  SolidBrush dot(Color(235, 255, 255, 255));
  for (int i = -2; i <= 2; i++) {
    float cx = (pill.left + pill.right) / 2.0f + i * 4.5f * s;
    float cy = (pill.top + pill.bottom) / 2.0f;
    g.FillEllipse(&dot, cx - 1.5f * s, cy - 1.5f * s, 3.0f * s, 3.0f * s);
  }
  EndPaint(hwnd, &ps);
}

static void LongLayoutChrome();

static LRESULT CALLBACK HandleProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
  switch (msg) {
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {
      float s = DpiScale(hwnd);
      HandlePaint(hwnd, s);
      return 0;
    }
    case WM_SETCURSOR: SetCursor(LoadCursorW(nullptr, IDC_SIZENS)); return TRUE;
    case WM_LBUTTONDOWN:
      if (!g_long.active) return 0;
      g_long.resizing = true;
      g_long.resizeEdge = (hwnd == g_long.topHandle) ? 0 : 1;
      g_long.anchor = g_long.region;
      POINT cur;
      GetCursorPos(&cur);
      g_long.startCursorY = cur.y;
      SetCapture(hwnd);
      return 0;
    case WM_MOUSEMOVE:
      if (g_long.resizing && GetCapture() == hwnd) {
        POINT cur;
        GetCursorPos(&cur);
        int dy = cur.y - g_long.startCursorY;
        RECT a = g_long.anchor;
        int minH = (int)lround(36 * g_long.dpi);
        RECT r = a;
        if (g_long.resizeEdge == 1) {
          int bottom = std::min((int)g_long.displayRect.bottom, std::max((int)a.top + minH, (int)a.bottom + dy));
          r.bottom = bottom;
        } else {
          int top = std::max((int)g_long.displayRect.top, std::min((int)a.bottom - minH, (int)a.top + dy));
          r.top = top;
        }
        g_long.region = r;
        LongLayoutChrome();
      }
      return 0;
    case WM_LBUTTONUP:
      if (g_long.resizing) {
        g_long.resizing = false;
        ReleaseCapture();
        g_long.st.reset();
        g_long.preview.reset();
        g_long.message = L"选区已调整，等待新画面…";
        g_long.lastChromeChange = 0;
        if (g_long.hud) InvalidateRect(g_long.hud, nullptr, FALSE);
      }
      return 0;
  }
  return DefWindowProcW(hwnd, msg, wp, lp);
}

// ─────────── HUD ───────────
static void HudPaint(HWND hwnd) {
  PAINTSTRUCT ps;
  HDC hdc = BeginPaint(hwnd, &ps);
  float s = g_long.dpi;
  int W = g_long.hudW, H = g_long.hudH;
  Graphics g(hdc);
  g.SetSmoothingMode(SmoothingModeAntiAlias);
  g.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);
  SolidBrush bg(Color(255, 24, 27, 34));
  g.FillRectangle(&bg, 0, 0, W, H);
  Pen border(Color(255, 54, 60, 74), std::max(1.0f, s));
  g.DrawRectangle(&border, 0.5f, 0.5f, (float)W - 1, (float)H - 1);

  int pad = (int)lround(12 * s);
  // 标题 + 绿点
  SolidBrush dot(Color(255, 57, 217, 138));
  float dr = 3.5f * s;
  g.FillEllipse(&dot, (float)pad, (float)(pad + 7 * s), dr * 2, dr * 2);
  LongDrawText(g, L"长截屏", (float)(pad + 14 * s), (float)(pad - 1 * s), 13.5f * s, Color(255, 238, 241, 246), FontStyleBold);
  LongDrawText(g, g_long.st ? L"拼接中…" : L"准备中…", (float)(W - pad - 58 * s), (float)(pad + 1 * s), 11.0f * s, Color(255, 154, 164, 181));

  // 预览区
  RECT pv = RcMake(pad, pad + (int)lround(26 * s), W - pad * 2, (int)lround(122 * s));
  SolidBrush pvBg(Color(255, 21, 24, 32));
  g.FillRectangle(&pvBg, (float)pv.left, (float)pv.top, (float)RcW(pv), (float)RcH(pv));
  Pen pvBorder(Color(255, 43, 48, 60), 1.0f);
  g.DrawRectangle(&pvBorder, (float)pv.left, (float)pv.top, (float)RcW(pv), (float)RcH(pv));
  if (g_long.preview) {
    int pw = (int)g_long.preview->GetWidth(), ph = (int)g_long.preview->GetHeight();
    float k = std::min((float)(RcW(pv) - 4) / pw, (float)(RcH(pv) - 4) / ph);
    int dw = std::max(1, (int)lround(pw * k)), dh = std::max(1, (int)lround(ph * k));
    int dx = pv.left + (RcW(pv) - dw) / 2, dy = pv.top + (RcH(pv) - dh) / 2;
    g.SetInterpolationMode(InterpolationModeHighQualityBilinear);
    g.DrawImage(g_long.preview.get(), dx, dy, dw, dh);
  }

  // 信息与提示
  int iy = pv.bottom + (int)lround(8 * s);
  std::wstring info;
  if (g_long.st) {
    info = Format(L"%d × %d 像素 · %d 段", g_long.st->width(), g_long.st->accH(), g_long.st->segs());
  } else if (!g_long.message.empty()) {
    info = g_long.message;
  } else {
    info = L"等待第一帧画面…";
  }
  LongDrawText(g, info, (float)pad, (float)iy, 11.5f * s, Color(255, 207, 214, 226));
  LongDrawText(g, L"滚动自动拼接 · Esc 取消 / Enter 完成", (float)pad, (float)(iy + (int)lround(19 * s)), 10.5f * s, Color(255, 129, 139, 156));

  // 按钮
  int bh = (int)lround(30 * s);
  int by = H - pad - bh;
  int gap = (int)lround(8 * s);
  int bw = (W - pad * 2 - gap) / 2;
  g_long.btnCancel = RcMake(pad, by, bw, bh);
  g_long.btnDone = RcMake(pad + bw + gap, by, bw, bh);
  SolidBrush cancelBg(Color(255, 52, 57, 68));
  Pen cancelBorder(Color(255, 92, 99, 114), 1.0f);
  LongDrawRoundRect(g, g_long.btnCancel, 8 * s, &cancelBg, &cancelBorder);
  LongDrawText(g, L"取消", (float)(g_long.btnCancel.left + bw / 2 - 13 * s), (float)(by + 5 * s), 12.5f * s, Color(255, 238, 241, 246));
  SolidBrush doneBg(Color(255, 47, 124, 246));
  LongDrawRoundRect(g, g_long.btnDone, 8 * s, &doneBg, nullptr);
  LongDrawText(g, L"完成", (float)(g_long.btnDone.left + bw / 2 - 13 * s), (float)(by + 5 * s), 12.5f * s, Color(255, 255, 255, 255), FontStyleBold);
  EndPaint(hwnd, &ps);
}

static LRESULT CALLBACK HudProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
  switch (msg) {
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: HudPaint(hwnd); return 0;
    case WM_LBUTTONDOWN: {
      POINT cp{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
      if (RcContains(g_long.btnDone, cp.x, cp.y)) LongFinish();
      else if (RcContains(g_long.btnCancel, cp.x, cp.y)) LongCancel();
      return 0;
    }
    case WM_KEYDOWN:
      if (wp == VK_ESCAPE) LongCancel();
      else if (wp == VK_RETURN) LongFinish();
      return 0;
  }
  return DefWindowProcW(hwnd, msg, wp, lp);
}

void LongRegisterClass() {
  WNDCLASSEXW wc = {};
  wc.cbSize = sizeof(wc);
  wc.hInstance = g_hInst;
  wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
  wc.hbrBackground = nullptr;

  wc.lpfnWndProc = StripProc;
  wc.lpszClassName = kStripClass;
  RegisterClassExW(&wc);

  wc.lpfnWndProc = HandleProc;
  wc.lpszClassName = kHandleClass;
  wc.hCursor = LoadCursorW(nullptr, IDC_SIZENS);
  RegisterClassExW(&wc);

  wc.lpfnWndProc = HudProc;
  wc.lpszClassName = kHudClass;
  RegisterClassExW(&wc);
}

// ─────────── 布局 ───────────
static void LongLayoutChrome() {
  if (!g_long.active) return;
  float s = g_long.dpi;
  const RECT& r = g_long.region;
  int bw = 2;
  auto place = [](HWND h, int x, int y, int w, int hh) {
    if (h) SetWindowPos(h, HWND_TOPMOST, x, y, std::max(1, w), std::max(1, hh), SWP_NOACTIVATE);
  };
  place(g_long.border[0], r.left - 1, r.top - 2, RcW(r) + 2, bw);
  place(g_long.border[1], r.left - 1, r.bottom, RcW(r) + 2, bw);
  place(g_long.border[2], r.left - 2, r.top, bw, RcH(r));
  place(g_long.border[3], r.right, r.top, bw, RcH(r));

  int hw = (int)lround(148 * s), hh = (int)lround(16 * s);
  int hx = r.left + RcW(r) / 2 - hw / 2;
  int ty = r.top - hh - 2;
  if (ty < g_long.displayRect.top) ty = r.top + 2;
  int by = r.bottom + 2;
  if (by + hh > g_long.displayRect.bottom) by = r.bottom - hh - 2;
  place(g_long.topHandle, hx, ty, hw, hh);
  place(g_long.bottomHandle, hx, by, hw, hh);

  // HUD 位置
  int gap = (int)lround(12 * s);
  int W = g_long.hudW, H = g_long.hudH;
  const RECT& w = g_long.workRect;
  int x, y;
  if (r.right + gap + W <= w.right - 6) { x = r.right + gap; y = r.top; }
  else if (r.left - gap - W >= w.left + 6) { x = r.left - gap - W; y = r.top; }
  else if (r.bottom + gap + H <= w.bottom - 6) { x = std::min(std::max((int)w.left + 6, (int)r.right - W), (int)w.right - W - 6); y = r.bottom + gap; }
  else if (r.top - gap - H >= w.top + 6) { x = std::min(std::max((int)w.left + 6, (int)r.right - W), (int)w.right - W - 6); y = r.top - gap - H; }
  else {
    x = std::max((int)w.left + 6, std::min((int)r.right - W - (int)lround(10 * s), (int)w.right - W - 6));
    y = std::max((int)w.top + 6, std::min((int)r.top + (int)lround(10 * s), (int)w.bottom - H - 6));
  }
  place(g_long.hud, x, y, W, H);
}

// ─────────── 预览 ───────────
static void LongUpdatePreview() {
  if (!g_long.st) return;
  int W = g_long.st->width(), H = g_long.st->accH();
  float s = g_long.dpi;
  int pvW = std::max(1, g_long.hudW - (int)lround(24 * s) - 4);
  int pvH = std::max(1, (int)lround(122 * s) - 4);
  auto acc = BitmapFromPixels(g_long.st->acc().data(), W, H);
  if (!acc) return;
  float k = std::min((float)pvW / W, (float)pvH / H);
  int dw = std::max(1, (int)lround(W * k)), dh = std::max(1, (int)lround(H * k));
  auto prev = std::make_unique<Bitmap>(dw, dh, PixelFormat32bppPARGB);
  {
    Graphics g(prev.get());
    g.SetInterpolationMode(InterpolationModeHighQualityBilinear);
    g.SetPixelOffsetMode(PixelOffsetModeHalf);
    g.DrawImage(acc.get(), 0, 0, dw, dh);
  }
  g_long.preview = std::move(prev);
  if (g_long.hud) InvalidateRect(g_long.hud, nullptr, FALSE);
}

static std::vector<uint8_t> LongCapturePixels(int* outW, int* outH) {
  auto img = CaptureScreenRect(g_long.region);
  if (!img) return {};
  int w = 0, h = 0;
  auto px = BitmapToPixels(img.get(), &w, &h);
  if (outW) *outW = w;
  if (outH) *outH = h;
  return px;
}

void LongTick() {
  if (!g_long.active || g_long.busy || g_long.resizing) return;
  if (!g_long.st) {
    if (GetTickCount() - g_long.lastChromeChange < 320) return;
    g_long.busy = true;
    int w = 0, h = 0;
    auto px = LongCapturePixels(&w, &h);
    if (g_long.active && !g_long.resizing && w > 0 && h > 0 && (int)px.size() >= w * h * 4) {
      g_long.st = std::make_unique<LongStitcher>(std::move(px), w, h);
      g_long.message.clear();
      LongUpdatePreview();
    }
    g_long.busy = false;
    return;
  }
  g_long.busy = true;
  int w = 0, h = 0;
  auto px = LongCapturePixels(&w, &h);
  if (g_long.active && !g_long.resizing && g_long.st && w == g_long.st->width() && h == g_long.st->viewportH()) {
    auto r = g_long.st->Process(px, 0);
    if (r.changed) LongUpdatePreview();
  }
  g_long.busy = false;
}

// ─────────── 启动 / 结束 ───────────
bool LongActive() { return g_long.active; }

bool LongStart(const RECT& region) {
  if (g_long.active) LongCancel();
  if (RcW(region) < 24 || RcH(region) < 24) return false;
  HMONITOR mon = MonitorFromRect(&region, MONITOR_DEFAULTTONEAREST);
  MONITORINFO mi = { sizeof(mi) };
  if (!GetMonitorInfoW(mon, &mi)) return false;
  RECT r = RcIntersect(region, mi.rcMonitor);
  if (RcW(r) < 24 || RcH(r) < 24) return false;
  if (RcH(r) < 36) r.bottom = std::min((int)mi.rcMonitor.bottom, (int)r.top + 36);
  g_long = LongState();
  g_long.active = true;
  g_long.region = r;
  g_long.displayRect = mi.rcMonitor;
  g_long.workRect = mi.rcWork;
  g_long.dpi = MonitorScaleFromRect(r);
  float s = g_long.dpi;
  g_long.hudW = (int)lround(292 * s);
  g_long.hudH = (int)lround(252 * s);

  for (int i = 0; i < 4; i++) {
    g_long.border[i] = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TRANSPARENT, kStripClass, L"", WS_POPUP,
      0, 0, 2, 2, nullptr, nullptr, g_hInst, nullptr);
    if (g_long.border[i]) {
      HideFromCapture(g_long.border[i]);
      EnableWindow(g_long.border[i], FALSE);
      ShowWindow(g_long.border[i], SW_SHOWNOACTIVATE);
    }
  }
  int hw = (int)lround(148 * s), hh = (int)lround(16 * s);
  g_long.topHandle = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW, kHandleClass, L"", WS_POPUP, 0, 0, hw, hh, nullptr, nullptr, g_hInst, nullptr);
  g_long.bottomHandle = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW, kHandleClass, L"", WS_POPUP, 0, 0, hw, hh, nullptr, nullptr, g_hInst, nullptr);
  if (g_long.topHandle) { HideFromCapture(g_long.topHandle); ShowWindow(g_long.topHandle, SW_SHOWNOACTIVATE); }
  if (g_long.bottomHandle) { HideFromCapture(g_long.bottomHandle); ShowWindow(g_long.bottomHandle, SW_SHOWNOACTIVATE); }
  g_long.hud = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW, kHudClass, L"长截屏", WS_POPUP, 0, 0, g_long.hudW, g_long.hudH, nullptr, nullptr, g_hInst, nullptr);
  if (g_long.hud) { HideFromCapture(g_long.hud); ShowWindow(g_long.hud, SW_SHOWNOACTIVATE); }
  LongLayoutChrome();
  g_long.lastChromeChange = GetTickCount();

  g_long.escReg = RegisterHotKey(g_hostWnd, HOTKEY_LONG_ESC, 0, VK_ESCAPE) != FALSE;
  g_long.enterReg = RegisterHotKey(g_hostWnd, HOTKEY_LONG_ENTER, 0, VK_RETURN) != FALSE;
  SetTimer(g_hostWnd, TIMER_LONG, 220, nullptr);
  LongTick();
  return true;
}

static void LongStopChrome() {
  KillTimer(g_hostWnd, TIMER_LONG);
  if (g_long.escReg) { UnregisterHotKey(g_hostWnd, HOTKEY_LONG_ESC); g_long.escReg = false; }
  if (g_long.enterReg) { UnregisterHotKey(g_hostWnd, HOTKEY_LONG_ENTER); g_long.enterReg = false; }
  for (int i = 0; i < 4; i++) if (g_long.border[i]) { DestroyWindow(g_long.border[i]); g_long.border[i] = nullptr; }
  if (g_long.topHandle) { DestroyWindow(g_long.topHandle); g_long.topHandle = nullptr; }
  if (g_long.bottomHandle) { DestroyWindow(g_long.bottomHandle); g_long.bottomHandle = nullptr; }
  if (g_long.hud) { DestroyWindow(g_long.hud); g_long.hud = nullptr; }
  g_long.active = false;
  g_long.resizing = false;
  g_long.preview.reset();
}

void LongCancel() {
  if (!g_long.active) return;
  LongStopChrome();
  g_long.st.reset();
  g_long.busy = false;
  g_long.finishing = false;
}

void LongFinish() {
  if (!g_long.active || g_long.finishing) return;
  g_long.finishing = true;
  if (g_long.st && !g_long.resizing) {
    int w = 0, h = 0;
    auto px = LongCapturePixels(&w, &h);
    if (w == g_long.st->width() && h == g_long.st->viewportH()) g_long.st->Process(px, 0);
  }
  std::unique_ptr<Bitmap> out;
  if (g_long.st) {
    out = BitmapFromPixels(g_long.st->acc().data(), g_long.st->width(), g_long.st->accH());
  }
  RECT host = g_long.displayRect;
  RECT region = g_long.region;
  LongStopChrome();
  g_long.st.reset();
  g_long.busy = false;
  g_long.finishing = false;
  if (!out) return;
  CopyBitmapToClipboard(out.get());
  SetLastImage(out.get());
  if (g_prefs.history) SaveHistory(out.get(), L"Long_");
  // 找到选区所在显示器
  HMONITOR mon = MonitorFromRect(&region, MONITOR_DEFAULTTONEAREST);
  MONITORINFO mi = { sizeof(mi) };
  if (GetMonitorInfoW(mon, &mi)) host = mi.rcMonitor;
  SnipEditLong(std::move(out), host);
}

void LongHandleHotkey(int id) {
  if (!g_long.active) return;
  if (id == HOTKEY_LONG_ESC) LongCancel();
  else if (id == HOTKEY_LONG_ENTER) LongFinish();
}

void LongCleanup() {
  if (g_long.active) LongCancel();
}
