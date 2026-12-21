// 剪影 Windows 原生版：贴图悬浮窗
#include "app.h"

using namespace Gdiplus;

struct Pin {
  HWND hwnd = nullptr;
  std::unique_ptr<Bitmap> bmp;
  int x = 0, y = 0, w = 0, h = 0;
  double opacity = 1.0;
  float dpi = 1.0f;
  int dragMode = 0; // 0 none, 1 move, 2.. bit1 left bit2 right bit4 top bit8 bottom
  POINT startCursor{};
  RECT startRect{};
};

static std::vector<Pin*> g_pins;
static const wchar_t* kPinClass = L"JianyingPinWnd";
static const wchar_t* kPinClassNoShadow = L"JianyingPinWndNoShadow";

static float MonitorScaleAt(POINT pt) {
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
  if (fn && mon) {
    if (FAILED(fn(mon, 0, &dx, &dy)) || !dx) dx = 96;
  }
  return dx / 96.0f;
}

static void GetWorkArea(POINT pt, RECT* work) {
  HMONITOR mon = MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST);
  MONITORINFO mi = { sizeof(mi) };
  if (GetMonitorInfoW(mon, &mi)) *work = mi.rcWork;
  else SystemParametersInfoW(SPI_GETWORKAREA, 0, work, 0);
}

static int PinHitEdge(Pin* p, POINT client) {
  int m = std::max(5, (int)lround(7 * p->dpi));
  if (p->w <= m * 2 || p->h <= m * 2) return 0;
  int e = 0;
  if (client.x < m) e |= 1;
  if (client.x > p->w - m) e |= 2;
  if (client.y < m) e |= 4;
  if (client.y > p->h - m) e |= 8;
  return e;
}

static void PinApplyRect(Pin* p, const RECT& r) {
  p->x = r.left; p->y = r.top; p->w = std::max(24, (int)(r.right - r.left)); p->h = std::max(24, (int)(r.bottom - r.top));
  SetWindowPos(p->hwnd, HWND_TOPMOST, p->x, p->y, p->w, p->h, SWP_NOACTIVATE);
  InvalidateRect(p->hwnd, nullptr, FALSE);
}

static void PinClose(Pin* p) {
  if (p && p->hwnd) DestroyWindow(p->hwnd);
}

static void PinCopy(Pin* p) {
  if (p && p->bmp) CopyBitmapToClipboard(p->bmp.get());
}

static void PinSave(Pin* p) {
  if (!p || !p->bmp) return;
  SavePngDialog(p->hwnd, p->bmp.get(), L"剪影_贴图_" + TimestampTag() + L".png");
}

static void PinRotate(Pin* p) {
  if (!p || !p->bmp) return;
  int W = (int)p->bmp->GetWidth(), H = (int)p->bmp->GetHeight();
  auto nb = std::make_unique<Bitmap>(H, W, PixelFormat32bppPARGB);
  {
    Graphics g(nb.get());
    g.SetInterpolationMode(InterpolationModeNearestNeighbor);
    g.SetPixelOffsetMode(PixelOffsetModeHalf);
    g.TranslateTransform((float)H, 0);
    g.RotateTransform(90);
    g.DrawImage(p->bmp.get(), 0, 0, W, H);
  }
  p->bmp = std::move(nb);
  int cx = p->x + p->w / 2, cy = p->y + p->h / 2;
  int nw = p->h, nh = p->w;
  RECT r = RcMake(cx - nw / 2, cy - nh / 2, nw, nh);
  PinApplyRect(p, r);
}

static void PinFlip(Pin* p) {
  if (!p || !p->bmp) return;
  int W = (int)p->bmp->GetWidth(), H = (int)p->bmp->GetHeight();
  auto nb = std::make_unique<Bitmap>(W, H, PixelFormat32bppPARGB);
  {
    Graphics g(nb.get());
    g.SetInterpolationMode(InterpolationModeNearestNeighbor);
    g.SetPixelOffsetMode(PixelOffsetModeHalf);
    g.TranslateTransform((float)W, 0);
    g.ScaleTransform(-1, 1);
    g.DrawImage(p->bmp.get(), 0, 0, W, H);
  }
  p->bmp = std::move(nb);
  InvalidateRect(p->hwnd, nullptr, FALSE);
}

static void PinGray(Pin* p) {
  if (!p || !p->bmp) return;
  int W = (int)p->bmp->GetWidth(), H = (int)p->bmp->GetHeight();
  auto nb = std::make_unique<Bitmap>(W, H, PixelFormat32bppPARGB);
  {
    Graphics g(nb.get());
    g.SetInterpolationMode(InterpolationModeNearestNeighbor);
    g.SetPixelOffsetMode(PixelOffsetModeHalf);
    ColorMatrix cm = {};
    cm.m[0][0] = 0.299f; cm.m[0][1] = 0.299f; cm.m[0][2] = 0.299f;
    cm.m[1][0] = 0.587f; cm.m[1][1] = 0.587f; cm.m[1][2] = 0.587f;
    cm.m[2][0] = 0.114f; cm.m[2][1] = 0.114f; cm.m[2][2] = 0.114f;
    cm.m[3][3] = 1.0f; cm.m[4][4] = 1.0f;
    ImageAttributes ia;
    ia.SetColorMatrix(&cm);
    g.DrawImage(p->bmp.get(), Rect(0, 0, W, H), 0, 0, W, H, UnitPixel, &ia);
  }
  p->bmp = std::move(nb);
  InvalidateRect(p->hwnd, nullptr, FALSE);
}

static LRESULT CALLBACK PinProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
  Pin* p = (Pin*)GetWindowLongPtrW(hwnd, GWLP_USERDATA);
  if (msg == WM_NCCREATE) {
    CREATESTRUCTW* cs = (CREATESTRUCTW*)lp;
    p = (Pin*)cs->lpCreateParams;
    SetWindowLongPtrW(hwnd, GWLP_USERDATA, (LONG_PTR)p);
    p->hwnd = hwnd;
    return TRUE;
  }
  if (!p) return DefWindowProcW(hwnd, msg, wp, lp);
  switch (msg) {
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {
      PAINTSTRUCT ps;
      HDC hdc = BeginPaint(hwnd, &ps);
      Graphics g(hdc);
      g.SetInterpolationMode(InterpolationModeHighQualityBilinear);
      if (p->bmp) g.DrawImage(p->bmp.get(), 0, 0, p->w, p->h);
      Pen border(Color(115, 255, 255, 255), 1.0f);
      g.DrawRectangle(&border, 0.5f, 0.5f, (float)std::max(1, p->w - 1), (float)std::max(1, p->h - 1));
      EndPaint(hwnd, &ps);
      return 0;
    }
    case WM_LBUTTONDBLCLK:
      PinClose(p);
      return 0;
    case WM_LBUTTONDOWN: {
      SetForegroundWindow(hwnd);
      POINT cp{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
      int edge = PinHitEdge(p, cp);
      p->dragMode = edge ? (10 + edge) : 1;
      GetCursorPos(&p->startCursor);
      p->startRect = RcMake(p->x, p->y, p->w, p->h);
      SetCapture(hwnd);
      return 0;
    }
    case WM_MOUSEMOVE: {
      if (p->dragMode) {
        POINT cur;
        GetCursorPos(&cur);
        int dx = cur.x - p->startCursor.x, dy = cur.y - p->startCursor.y;
        RECT r = p->startRect;
        int minS = std::max(24, (int)lround(24 * p->dpi));
        if (p->dragMode == 1) {
          r.left += dx; r.right += dx; r.top += dy; r.bottom += dy;
        } else {
          int edge = p->dragMode - 10;
          if (edge & 1) { r.left = std::min(r.left + dx, r.right - minS); }
          if (edge & 2) { r.right = std::max(r.right + dx, r.left + minS); }
          if (edge & 4) { r.top = std::min(r.top + dy, r.bottom - minS); }
          if (edge & 8) { r.bottom = std::max(r.bottom + dy, r.top + minS); }
          if (r.right - r.left < minS) r.right = r.left + minS;
          if (r.bottom - r.top < minS) r.bottom = r.top + minS;
        }
        PinApplyRect(p, r);
      } else {
        POINT cp{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        int edge = PinHitEdge(p, cp);
        const wchar_t* cur = IDC_SIZEALL;
        if (edge == 0) cur = IDC_SIZEALL;
        else if ((edge & 1) && (edge & 4)) cur = IDC_SIZENWSE;
        else if ((edge & 2) && (edge & 4)) cur = IDC_SIZENESW;
        else if ((edge & 1) && (edge & 8)) cur = IDC_SIZENESW;
        else if ((edge & 2) && (edge & 8)) cur = IDC_SIZENWSE;
        else if (edge & (1 | 2)) cur = IDC_SIZEWE;
        else if (edge & (4 | 8)) cur = IDC_SIZENS;
        SetCursor(LoadCursorW(nullptr, cur));
      }
      return 0;
    }
    case WM_LBUTTONUP:
      if (p->dragMode) { p->dragMode = 0; ReleaseCapture(); }
      return 0;
    case WM_RBUTTONUP: {
      SetForegroundWindow(hwnd);
      POINT pt;
      GetCursorPos(&pt);
      HMENU menu = CreatePopupMenu();
      AppendMenuW(menu, MF_STRING, 1, L"复制");
      AppendMenuW(menu, MF_STRING, 2, L"另存为…");
      AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
      AppendMenuW(menu, MF_STRING, 3, L"顺时针旋转 90°");
      AppendMenuW(menu, MF_STRING, 4, L"水平翻转");
      AppendMenuW(menu, MF_STRING, 5, L"灰度");
      AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
      AppendMenuW(menu, MF_STRING, 6, L"关闭");
      if (g_pins.size() > 1) AppendMenuW(menu, MF_STRING, 7, L"关闭全部贴图");
      int cmd = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, 0, hwnd, nullptr);
      DestroyMenu(menu);
      switch (cmd) {
        case 1: PinCopy(p); break;
        case 2: PinSave(p); break;
        case 3: PinRotate(p); break;
        case 4: PinFlip(p); break;
        case 5: PinGray(p); break;
        case 6: PinClose(p); break;
        case 7: PinsCloseAll(); break;
      }
      return 0;
    }
    case WM_MOUSEWHEEL: {
      int delta = GET_WHEEL_DELTA_WPARAM(wp);
      if (GetKeyState(VK_CONTROL) & 0x8000) {
        double f = delta > 0 ? 1.08 : 0.92;
        int cx = p->x + p->w / 2, cy = p->y + p->h / 2;
        int nw = std::max(24, std::min(12000, (int)lround(p->w * f)));
        int nh = std::max(24, std::min(12000, (int)lround(p->h * f)));
        RECT r = RcMake(cx - nw / 2, cy - nh / 2, nw, nh);
        PinApplyRect(p, r);
        return 0;
      }
      if (GetKeyState(VK_MENU) & 0x8000) {
        p->opacity = std::max(0.15, std::min(1.0, p->opacity + (delta > 0 ? 0.08 : -0.08)));
        SetLayeredWindowAttributes(hwnd, 0, (BYTE)lround(p->opacity * 255), LWA_ALPHA);
        return 0;
      }
      return 0;
    }
    case WM_KEYDOWN: {
      bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
      if (wp == VK_ESCAPE || wp == VK_DELETE || wp == VK_BACK) { PinClose(p); return 0; }
      if (ctrl && wp == 'C') { PinCopy(p); return 0; }
      if (ctrl && wp == 'S') { PinSave(p); return 0; }
      return 0;
    }
    case WM_NCDESTROY: {
      auto it = std::find(g_pins.begin(), g_pins.end(), p);
      if (it != g_pins.end()) g_pins.erase(it);
      delete p;
      return 0;
    }
  }
  return DefWindowProcW(hwnd, msg, wp, lp);
}

void PinsRegisterClass() {
  WNDCLASSEXW wc = {};
  wc.cbSize = sizeof(wc);
  wc.style = CS_DBLCLKS | CS_DROPSHADOW;
  wc.lpfnWndProc = PinProc;
  wc.hInstance = g_hInst;
  wc.hCursor = LoadCursorW(nullptr, IDC_SIZEALL);
  wc.hbrBackground = nullptr;
  wc.lpszClassName = kPinClass;
  RegisterClassExW(&wc);
  wc.style = CS_DBLCLKS;
  wc.lpszClassName = kPinClassNoShadow;
  RegisterClassExW(&wc);
}

void PinsCreateFromBitmap(Bitmap* src, bool centerCursor) {
  if (!src) return;
  POINT cursor;
  GetCursorPos(&cursor);
  RECT work;
  GetWorkArea(cursor, &work);
  float scale = MonitorScaleAt(cursor);
  auto* p = new Pin();
  p->bmp = CloneBitmap(src);
  p->dpi = scale;
  int imgW = (int)p->bmp->GetWidth(), imgH = (int)p->bmp->GetHeight();
  int w = (int)lround(imgW / scale), h = (int)lround(imgH / scale);
  int maxW = (int)(RcW(work) * 0.9), maxH = (int)(RcH(work) * 0.9);
  if (w > maxW || h > maxH) {
    double k = std::min((double)maxW / w, (double)maxH / h);
    w = std::max(24, (int)lround(w * k)); h = std::max(24, (int)lround(h * k));
  }
  int x = work.left + (RcW(work) - w) / 2, y = work.top + (RcH(work) - h) / 2;
  if (centerCursor) { x = cursor.x - w / 2; y = cursor.y - h / 2; }
  x = std::max((int)work.left, std::min(x, (int)work.right - w));
  y = std::max((int)work.top, std::min(y, (int)work.bottom - h));
  p->x = x; p->y = y; p->w = w; p->h = h;
  HWND hwnd = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_LAYERED, g_prefs.pinShadow ? kPinClass : kPinClassNoShadow, L"剪影贴图", WS_POPUP,
    x, y, w, h, nullptr, nullptr, g_hInst, p);
  if (!hwnd) { delete p; return; }
  SetLayeredWindowAttributes(hwnd, 0, 255, LWA_ALPHA);
  g_pins.push_back(p);
  ShowWindow(hwnd, SW_SHOWNOACTIVATE);
  SetWindowPos(hwnd, HWND_TOPMOST, x, y, w, h, SWP_NOACTIVATE | SWP_SHOWWINDOW);
  InvalidateRect(hwnd, nullptr, FALSE);
}

void PinsCreateText(const std::wstring& text) {
  POINT cursor;
  GetCursorPos(&cursor);
  float s = MonitorScaleAt(cursor);
  std::wstring clean;
  for (wchar_t c : text) { if (c != L'\r') clean.push_back(c); }
  if (clean.empty()) return;

  // 先用 1×1 画布测量并折行
  int padX = (int)lround(14 * s), padY = (int)lround(14 * s), lineH = (int)lround(22 * s);
  int boxW = (int)lround(300 * s);
  float fontPx = 14 * s;
  static Bitmap probe(2, 2, PixelFormat32bppPARGB);
  Graphics pg(&probe);
  Font* font = new Font(L"Microsoft YaHei UI", fontPx, FontStyleRegular, UnitPixel);
  if (font->GetLastStatus() != Ok) { delete font; font = new Font(L"Segoe UI", fontPx, FontStyleRegular, UnitPixel); }
  std::vector<std::wstring> lines;
  size_t pos = 0;
  while (pos <= clean.size()) {
    size_t nl = clean.find(L'\n', pos);
    std::wstring para = clean.substr(pos, nl == std::wstring::npos ? std::wstring::npos : nl - pos);
    std::wstring line;
    for (wchar_t ch : para) {
      std::wstring test = line + ch;
      RectF bound;
      pg.MeasureString(test.c_str(), -1, font, PointF(0, 0), &bound);
      if (!line.empty() && bound.Width > (float)(boxW - padX * 2)) {
        lines.push_back(line);
        line = std::wstring(1, ch);
      } else {
        line = test;
      }
    }
    lines.push_back(line);
    if (nl == std::wstring::npos) break;
    pos = nl + 1;
  }
  int needH = std::max((int)lround(72 * s), (int)lines.size() * lineH + padY * 2);
  auto bmp = std::make_unique<Bitmap>(boxW, needH, PixelFormat32bppPARGB);
  {
    Graphics g(bmp.get());
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    g.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);
    GraphicsPath path;
    float rad = 10 * s;
    float x = 1, y = 1, w = boxW - 2, h = needH - 2;
    path.AddArc(x, y, rad * 2, rad * 2, 180, 90);
    path.AddArc(x + w - rad * 2, y, rad * 2, rad * 2, 270, 90);
    path.AddArc(x + w - rad * 2, y + h - rad * 2, rad * 2, rad * 2, 0, 90);
    path.AddArc(x, y + h - rad * 2, rad * 2, rad * 2, 90, 90);
    path.CloseFigure();
    SolidBrush fill(Color(242, 28, 31, 37));
    g.FillPath(&fill, &path);
    Pen border(Color(40, 255, 255, 255), 1.0f);
    g.DrawPath(&border, &path);
    SolidBrush tb(Color(255, 244, 246, 250));
    StringFormat sf;
    sf.SetFormatFlags(StringFormatFlagsNoWrap | StringFormatFlagsNoClip);
    sf.SetLineAlignment(StringAlignmentCenter);
    for (size_t i = 0; i < lines.size(); i++) {
      g.DrawString(lines[i].c_str(), -1, font, PointF((float)padX, (float)(padY + (int)i * lineH + lineH / 2)), &sf, &tb);
    }
  }
  delete font;
  PinsCreateFromBitmap(bmp.get(), true);
}

bool PinClipboard() {
  auto img = ClipboardImage();
  if (img) {
    SetLastImage(img.get());
    PinsCreateFromBitmap(img.get());
    return true;
  }
  std::wstring text = ClipboardText();
  if (!Trim(text).empty()) {
    PinsCreateText(text);
    return true;
  }
  return false;
}

bool PinLast() {
  if (!g_lastImage) return false;
  PinsCreateFromBitmap(g_lastImage.get());
  return true;
}

void PinsShowAll() {
  for (Pin* p : g_pins) {
    ShowWindow(p->hwnd, SW_SHOWNOACTIVATE);
    SetWindowPos(p->hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
  }
}
void PinsHideAll() {
  for (Pin* p : g_pins) ShowWindow(p->hwnd, SW_HIDE);
}
void PinsCloseAll() {
  auto copy = g_pins;
  for (Pin* p : copy) if (p && p->hwnd) DestroyWindow(p->hwnd);
}
