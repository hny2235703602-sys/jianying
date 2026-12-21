// 剪影 Windows 原生版：截图覆盖层（选区 / 标注 / 工具栏 / 放大镜 / 文字输入 / 导出）
#include "app.h"
#include <cstdio>

using namespace Gdiplus;

// ─────────── 工具与样式数据 ───────────
static const int kLineWidths[5] = { 1, 2, 3, 5, 8 };

struct ToolDef { int tool; int icon; const wchar_t* name; wchar_t key; bool styleMenu; };
static const ToolDef kTools[16] = {
  { T_SELECT, 0, L"选择", L'V', false },
  { T_RECT, 1, L"矩形", L'R', true },
  { T_ROUNDRECT, 2, L"圆角矩形", L'U', true },
  { T_ELLIPSE, 3, L"椭圆", L'O', true },
  { T_ARROW, 4, L"箭头", L'A', true },
  { T_DARROW, 5, L"双箭头", L'D', true },
  { T_LINE, 6, L"直线", L'L', true },
  { T_POLYLINE, 7, L"折线", L'P', false },
  { T_PEN, 8, L"画笔", L'B', false },
  { T_HIGHLIGHT, 9, L"荧光笔", L'H', false },
  { T_MOSAIC, 10, L"马赛克", L'M', false },
  { T_BLUR, 11, L"模糊", L'F', false },
  { T_TEXT, 12, L"文字", L'T', false },
  { T_NUMBER, 13, L"序号", L'N', false },
  { T_MAGNIFIER, 14, L"放大镜", L'G', false },
  { T_ERASER, 15, L"橡皮擦", L'E', false },
};
static const wchar_t* kDashNames[3] = { L"实线", L"虚线", L"点线" };
static const wchar_t* kArrowNames[3] = { L"经典箭头", L"渐细箭头", L"粗箭头" };

enum { ACT_LONG = 200, ACT_UNDO, ACT_REDO, ACT_SAVE, ACT_COPY, ACT_PIN, ACT_OCR, ACT_CLOSE };
struct TBItem { int id; RECT r; };
struct PopRow { RECT r; int kind; int value; }; // kind 0=arrow 1=dash

struct Overlay {
  HWND hwnd = nullptr;
  RECT monRect{};
  int w = 0, h = 0;
  float dpi = 1.0f;
  int mode = SNIP_NORMAL;
  bool autoLong = false;
  bool selecting = true;
  bool layered = false;
  std::unique_ptr<Bitmap> base;
  int imgW = 0, imgH = 0;
  RECT view{ 0, 0, 0, 0 }; // 图片在窗口中的客户区像素位置
  double sx = 1, sy = 1;   // 图片像素 / 客户区像素
  double unit = 1;         // 图片像素 / DIP（视觉尺寸换算）
  RECT sel{ 0, 0, 0, 0 };  // 选区（图片坐标）

  int tool = T_RECT;
  int colorIndex = 0;
  float lineWidth = 3;
  int dash = DASH_SOLID;
  int arrowStyle = ARROW_CLASSIC;
  std::vector<Shape> shapes;
  bool hasCur = false;
  Shape cur;
  std::vector<std::vector<Shape>> undoStack, redoStack;
  int selectedShape = -1;
  bool moving = false;
  POINT moveAnchor{};
  Shape moveSnapshot;
  bool moveUndoPushed = false;
  bool hasDragOrigin = false;
  POINT dragOrigin{};
  bool resizingSel = false;
  int resizeEdge = 0; // 0 nw 1 n 2 ne 3 e 4 se 5 s 6 sw 7 w
  RECT resizeAnchor{};

  std::unique_ptr<Bitmap> surface;
  HDC memDC = nullptr;
  HBITMAP memBmp = nullptr;
  void* memBits = nullptr;

  std::vector<TBItem> tbItems;
  RECT tbRect{};
  bool tbVisible = false;
  int popupTool = -1;
  std::vector<PopRow> popRows;
  RECT popRect{};

  std::vector<uint8_t> basePix;
  bool basePixValid = false;
  bool loupeValid = false;
  int loupeCx = 0, loupeCy = 0;
  uint8_t loupeRGBA[4] = { 0, 0, 0, 255 };
  bool loupeHex = false;

  std::unique_ptr<Bitmap> mosaicLayer, blurLayer;
  int mosaicBlockCached = 0, blurRadiusCached = 0;

  bool textActive = false;
  HWND textHwnd = nullptr;
  int textEditingIndex = -1;
  std::vector<Shape> textSnapshot;
  POINT textOrigin{};
  int textColor = 0;
  float textWidth = 3;
  HFONT textFont = nullptr;
  HBRUSH textBrush = nullptr;

  std::wstring toastText;
  bool toastOn = false;
  DWORD toastUntil = 0;
  bool showSizeTip = false;
  bool mouseTracking = false;
};


static std::vector<Overlay*> g_overlays;
static const wchar_t* kOverlayClass = L"JianyingOverlay";

// ─────────── 小工具 ───────────
static Color PalColor(int idx, BYTE a = 255) {
  idx = std::max(0, std::min(6, idx));
  COLORREF c = kPaletteRGB[idx];
  return Color(a, GetRValue(c), GetGValue(c), GetBValue(c));
}

static POINT ToImg(const Overlay& o, POINT c) {
  return PtMake((int)lround((c.x - o.view.left) * o.sx), (int)lround((c.y - o.view.top) * o.sy));
}
static POINT ToClient(const Overlay& o, POINT p) {
  return PtMake(o.view.left + (int)lround(p.x / o.sx), o.view.top + (int)lround(p.y / o.sy));
}
static RECT RectToClient(const Overlay& o, const RECT& r) {
  POINT a = ToClient(o, PtMake(r.left, r.top));
  POINT b = ToClient(o, PtMake(r.right, r.bottom));
  return RECT{ a.x, a.y, b.x, b.y };
}
static POINT GetClientPoint(HWND hwnd, LPARAM lp) {
  POINT p{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
  return p;
}

static Font* MakeUiFont(float px, int style = FontStyleRegular) {
  static FontFamily* family = nullptr;
  if (!family) {
    family = new FontFamily(L"Microsoft YaHei UI");
    if (family->GetLastStatus() != Ok) { delete family; family = new FontFamily(L"Segoe UI"); }
  }
  return new Font(family, px, style, UnitPixel);
}

static void FillRoundRect(Graphics& g, const RECT& r, float rad, Brush* brush, Pen* pen = nullptr) {
  GraphicsPath path;
  float x = (float)r.left, y = (float)r.top, w = (float)RcW(r), h = (float)RcH(r);
  float rr = std::min(rad, std::min(w, h) / 2);
  path.AddArc(x, y, rr * 2, rr * 2, 180, 90);
  path.AddArc(x + w - rr * 2, y, rr * 2, rr * 2, 270, 90);
  path.AddArc(x + w - rr * 2, y + h - rr * 2, rr * 2, rr * 2, 0, 90);
  path.AddArc(x, y + h - rr * 2, rr * 2, rr * 2, 90, 90);
  path.CloseFigure();
  if (brush) g.FillPath(brush, &path);
  if (pen) g.DrawPath(pen, &path);
}

static void DrawTextG(Graphics& g, const std::wstring& text, float x, float y, float px, Color col, int style = FontStyleRegular, bool centerX = false, float boxW = 0) {
  Font* f = MakeUiFont(px, style);
  SolidBrush br(col);
  StringFormat sf;
  sf.SetFormatFlags(StringFormatFlagsNoWrap | StringFormatFlagsNoClip);
  if (centerX) {
    sf.SetAlignment(StringAlignmentCenter);
    g.DrawString(text.c_str(), -1, f, PointF(x + boxW / 2, y), &sf, &br);
  } else {
    g.DrawString(text.c_str(), -1, f, PointF(x, y), &sf, &br);
  }
  delete f;
}

// ─────────── 图标绘制（24×24 坐标系，居中缩放到 size） ───────────
static void DrawIcon(Graphics& g, int icon, float cx, float cy, float size, Color col) {
  float s = size / 24.0f;
  GraphicsState gs = g.Save();
  g.TranslateTransform(cx - 12 * s, cy - 12 * s);
  g.ScaleTransform(s, s);
  g.SetSmoothingMode(SmoothingModeAntiAlias);
  Pen pen(col, 1.9f);
  pen.SetStartCap(LineCapRound);
  pen.SetEndCap(LineCapRound);
  pen.SetLineJoin(LineJoinRound);
  SolidBrush br(col);
  auto line = [&](float x1, float y1, float x2, float y2) { g.DrawLine(&pen, x1, y1, x2, y2); };
  switch (icon) {
    case 0: { // select cursor
      PointF pts[] = { {5,3}, {11.5f,18}, {13.7f,11.7f}, {20,9.5f} };
      g.DrawPolygon(&pen, pts, 4);
      break;
    }
    case 1: g.DrawRectangle(&pen, 4.0f, 5.5f, 16.0f, 13.0f); break;
    case 2: { GraphicsPath p; p.AddArc((REAL)4, (REAL)5.5, (REAL)8, (REAL)8, (REAL)180, (REAL)90); p.AddArc((REAL)12, (REAL)5.5, (REAL)8, (REAL)8, (REAL)270, (REAL)90);
              p.AddArc((REAL)12, (REAL)10.5, (REAL)8, (REAL)8, (REAL)0, (REAL)90); p.AddArc((REAL)4, (REAL)10.5, (REAL)8, (REAL)8, (REAL)90, (REAL)90); p.CloseFigure(); g.DrawPath(&pen, &p); break; }
    case 3: g.DrawEllipse(&pen, 4.0f, 5.5f, 16.0f, 13.0f); break;
    case 4: line(5, 19, 19, 5); line(19, 5, 11, 5); line(19, 5, 19, 13); break;
    case 5: line(4, 12, 20, 12); line(4, 12, 8.5f, 8); line(4, 12, 8.5f, 16); line(20, 12, 15.5f, 8); line(20, 12, 15.5f, 16); break;
    case 6: line(5, 19, 19, 5); break;
    case 7: { PointF pts[] = { {4,17}, {8.5f,11}, {12.5f,15}, {15.5f,8}, {20,6} }; g.DrawLines(&pen, pts, 5); break; }
    case 8: { PointF pts[] = { {4,20}, {5,15.5f}, {16,4.5f}, {19.5f,8}, {8.5f,19} }; g.DrawPolygon(&pen, pts, 5); line(14, 6.5f, 17.5f, 10); break; }
    case 9: { PointF pts[] = { {5,16}, {12.5f,5}, {16.5f,7.8f}, {9,18.8f} }; g.DrawPolygon(&pen, pts, 4); line(5,16,4,20); line(4,20,8.5f,18.5f); line(11,19.5f,20,19.5f); break; }
    case 10: {
      for (int r = 0; r < 3; r++) for (int c = 0; c < 3; c++) {
        float x = 4 + c * 5.7f, y = 4 + r * 5.7f;
        if ((r + c) % 2 == 0) g.FillRectangle(&br, x, y, 4.2f, 4.2f);
        else g.DrawRectangle(&pen, x, y, 4.2f, 4.2f);
      }
      break;
    }
    case 11: g.DrawEllipse(&pen, 4, 4, 16, 16); g.DrawEllipse(&pen, 7.4f, 7.4f, 9.2f, 9.2f); g.FillEllipse(&br, 10.6f, 10.6f, 2.8f, 2.8f); break;
    case 12: line(5, 6.5f, 5, 5); line(5, 5, 19, 5); line(19, 5, 19, 6.5f); line(12, 5, 12, 19); line(8.5f, 19, 15.5f, 19); break;
    case 13: g.DrawEllipse(&pen, 3.8f, 3.8f, 16.4f, 16.4f); line(10.3f, 9.8f, 12.3f, 8.4f); line(12.3f, 8.4f, 12.3f, 15.6f); line(9.8f, 15.6f, 14.4f, 15.6f); break;
    case 14: g.DrawEllipse(&pen, 4.3f, 4.3f, 12.4f, 12.4f); line(15.2f, 15.2f, 20, 20); line(10.5f, 7.8f, 10.5f, 13.2f); line(7.8f, 10.5f, 13.2f, 10.5f); break;
    case 15: { PointF pts[] = { {8.5f,19}, {5.2f,19}, {3.5f,15.6f}, {14,5}, {19,10}, {9.5f,19} }; g.DrawPolygon(&pen, pts, 6); line(9.5f, 9.5f, 14.5f, 14.5f); line(8.5f, 19, 20, 19); break; }
    case 16: line(12, 3, 12, 21); line(8, 7, 12, 3); line(16, 7, 12, 3); line(8, 17, 12, 21); line(16, 17, 12, 21); break; // long
    case 17: { PointF pts[] = { {8,7}, {4,11}, {8,15} }; g.DrawLines(&pen, pts, 3); line(4, 11, 14, 11); g.DrawArc(&pen, 9, 11, 10, 10, 270, 180); break; } // undo
    case 18: { PointF pts[] = { {16,7}, {20,11}, {16,15} }; g.DrawLines(&pen, pts, 3); line(20, 11, 10, 11); g.DrawArc(&pen, 5, 11, 10, 10, 90, 180); break; } // redo
    case 19: line(12, 4, 12, 14); line(8, 10, 12, 14); line(16, 10, 12, 14); line(5, 18.5f, 5, 20); line(5, 20, 19, 20); line(19, 20, 19, 18.5f); break; // save
    case 20: g.DrawRectangle(&pen, 8, 8, 11, 11); { PointF pts[] = { {16,8}, {16,6.2f}, {14.8f,5}, {6.2f,5}, {5,6.2f}, {5,14.8f}, {6.2f,16}, {8,16} }; g.DrawLines(&pen, pts, 8); } break; // copy
    case 21: line(9, 4, 15, 4); line(10, 4, 9, 10); line(7, 13, 17, 13); line(15, 4, 16, 10); line(12, 13, 12, 20); break; // pin
    case 22: line(4, 8, 4, 5); line(4, 5, 7, 5); line(17, 5, 20, 5); line(20, 5, 20, 8); line(4, 16, 4, 19); line(4, 19, 7, 19); line(17, 19, 20, 19); line(20, 19, 20, 16); line(7, 9, 17, 9); line(7, 12, 17, 12); line(7, 15, 13, 15); break; // ocr
    case 23: line(6, 6, 18, 18); line(18, 6, 6, 18); break; // close
    default: break;
  }
  g.Restore(gs);
}

// ─────────── 形状工具 ───────────
static RECT ShapeBounds(Overlay& o, const Shape& s);

static void MeasureTextShape(const Shape& s, const Overlay& o, float* outW, float* outH) {
  float fontPx = (float)std::max(14.0f, s.width * 6.0f) * (float)o.unit;
  static Bitmap dummy(2, 2, PixelFormat32bppPARGB);
  Graphics g(&dummy);
  Font* f = MakeUiFont(fontPx, FontStyleBold);
  RectF layout(0, 0, 100000, 100000);
  RectF bound;
  g.MeasureString(s.text.c_str(), -1, f, layout, &bound);
  *outW = bound.Width;
  *outH = bound.Height;
  delete f;
}

static RECT ShapeBounds(Overlay& o, const Shape& s) {
  float u = (float)o.unit;
  if (s.tool == T_MAGNIFIER) {
    double r = std::max(36.0 * u, hypot((double)s.end.x - s.start.x, (double)s.end.y - s.start.y));
    return RcMake((int)(s.start.x - r), (int)(s.start.y - r), (int)(r * 2), (int)(r * 2));
  }
  if (s.tool == T_NUMBER) {
    int d = (int)lround(std::max(18.0f, s.width * 6.0f) * u);
    return RcMake(s.start.x - d / 2 - (int)(3 * u), s.start.y - d / 2 - (int)(3 * u), d + (int)(6 * u), d + (int)(6 * u));
  }
  if (s.tool == T_TEXT) {
    float tw = 0, th = 0;
    MeasureTextShape(s, o, &tw, &th);
    return RcMake(s.start.x - (int)(4 * u), s.start.y - (int)(4 * u), (int)(std::max(24.0f * u, tw) + 8 * u), (int)(std::max(20.0f * u, th) + 8 * u));
  }
  if ((s.tool == T_PEN || s.tool == T_HIGHLIGHT || s.tool == T_POLYLINE) && !s.pts.empty()) {
    int minX = s.pts[0].x, minY = s.pts[0].y, maxX = minX, maxY = minY;
    for (auto& p : s.pts) { minX = std::min(minX, (int)p.x); maxX = std::max(maxX, (int)p.x); minY = std::min(minY, (int)p.y); maxY = std::max(maxY, (int)p.y); }
    int pad = (int)lround(std::max(6.0f * u, (s.tool == T_HIGHLIGHT ? s.width * 3 : s.width) * u));
    return RcMake(minX - pad, minY - pad, maxX - minX + pad * 2, maxY - minY + pad * 2);
  }
  RECT r = RcNorm(s.start, s.end);
  return r;
}

static bool HitShape(Overlay& o, const Shape& s, POINT p, float tolDip = 8) {
  RECT b = ShapeBounds(o, s);
  int tol = (int)lround(tolDip * o.unit);
  RECT e = RcInset(b, -tol);
  return RcContains(e, p.x, p.y);
}

static int TopShapeAt(Overlay& o, POINT p) {
  for (int i = (int)o.shapes.size() - 1; i >= 0; i--) {
    if (HitShape(o, o.shapes[i], p)) return i;
  }
  return -1;
}

static void MoveShape(Shape& s, int dx, int dy) {
  s.start.x += dx; s.start.y += dy; s.end.x += dx; s.end.y += dy;
  for (auto& p : s.pts) { p.x += dx; p.y += dy; }
}

static void AddRoundRectPath(GraphicsPath& path, float x, float y, float w, float h, float r) {
  float rr = std::max(0.0f, std::min(r, std::min(w, h) / 2));
  path.AddArc(x, y, rr * 2, rr * 2, 180, 90);
  path.AddArc(x + w - rr * 2, y, rr * 2, rr * 2, 270, 90);
  path.AddArc(x + w - rr * 2, y + h - rr * 2, rr * 2, rr * 2, 0, 90);
  path.AddArc(x, y + h - rr * 2, rr * 2, rr * 2, 90, 90);
  path.CloseFigure();
}

static void DrawArrowHead(Graphics& g, PointF from, PointF to, float widthPx, int style, Color col) {
  double ang = atan2((double)(to.Y - from.Y), (double)(to.X - from.X));
  float len = style == ARROW_THICK ? 16 + widthPx : 12 + widthPx;
  double spread = style == ARROW_TAPER ? 0.28 : 0.45;
  PointF p1{ to.X - len * (float)cos(ang - spread), to.Y - len * (float)sin(ang - spread) };
  PointF p2{ to.X - len * (float)cos(ang + spread), to.Y - len * (float)sin(ang + spread) };
  SolidBrush br(col);
  PointF pts[3] = { to, p1, p2 };
  g.FillPolygon(&br, pts, 3);
}

static void DrawTaperedArrow(Graphics& g, PointF a, PointF b, float widthPx, Color col, bool both) {
  float dx = b.X - a.X, dy = b.Y - a.Y;
  float len = sqrtf(dx * dx + dy * dy);
  if (len <= 2) return;
  float ux = dx / len, uy = dy / len, px = -uy, py = ux;
  auto at = [&](float along, float side) { return PointF(a.X + ux * along + px * side, a.Y + uy * along + py * side); };
  SolidBrush br(col);
  if (both) {
    float midW = std::max(2.2f, widthPx * 1.15f);
    PointF pts[4] = { a, at(len / 2, midW), b, at(len / 2, -midW) };
    g.FillPolygon(&br, pts, 4);
  } else {
    float headLen = std::min(len * 0.34f, 12 + widthPx * 2.4f);
    float neck = std::max(len * 0.12f, len - headLen);
    float tailW = std::max(0.35f, widthPx * 0.08f);
    float neckW = std::max(tailW + 1.2f, widthPx * 0.72f);
    float headW = neckW + 4 + widthPx;
    PointF pts[6] = { at(0, tailW), at(neck, neckW), at(neck, headW), b, at(neck, -headW), at(neck, -neckW) };
    g.FillPolygon(&br, pts, 6);
  }
}

static Bitmap* GetMosaicLayer(Overlay& o) {
  if (!o.mosaicLayer || o.mosaicBlockCached != g_prefs.mosaicBlock) {
    o.mosaicLayer = MakeMosaicLayer(o.base.get(), g_prefs.mosaicBlock);
    o.mosaicBlockCached = g_prefs.mosaicBlock;
  }
  return o.mosaicLayer.get();
}
static Bitmap* GetBlurLayer(Overlay& o) {
  if (!o.blurLayer || o.blurRadiusCached != g_prefs.blurRadius) {
    o.blurLayer = MakeBlurLayer(o.base.get(), g_prefs.blurRadius);
    o.blurRadiusCached = g_prefs.blurRadius;
  }
  return o.blurLayer.get();
}

static void RenderShape(Graphics& g, Overlay& o, const Shape& s) {
  float u = (float)o.unit;
  Color col = PalColor(s.colorIndex, 255);
  float widthPx = std::max(1.0f, s.width * u);
  PointF a((float)s.start.x, (float)s.start.y), b((float)s.end.x, (float)s.end.y);

  if (s.tool == T_MOSAIC || s.tool == T_BLUR) {
    RECT r = RcNorm(s.start, s.end);
    if (RcW(r) < 1 || RcH(r) < 1) return;
    Bitmap* layer = s.tool == T_MOSAIC ? GetMosaicLayer(o) : GetBlurLayer(o);
    if (!layer) return;
    GraphicsState st = g.Save();
    g.SetClip(RectF((float)r.left, (float)r.top, (float)RcW(r), (float)RcH(r)), CombineModeIntersect);
    g.SetInterpolationMode(s.tool == T_BLUR ? InterpolationModeHighQualityBilinear : InterpolationModeNearestNeighbor);
    g.DrawImage(layer, RectF(0, 0, (float)o.imgW, (float)o.imgH));
    g.Restore(st);
    return;
  }
  if (s.tool == T_MAGNIFIER) {
    float radius = std::max(36.0f * u, (float)hypot((double)b.X - a.X, (double)b.Y - a.Y));
    float zoom = std::max(2.0f, s.width);
    float srcR = radius / zoom;
    GraphicsState st = g.Save();
    GraphicsPath clip;
    clip.AddEllipse(a.X - radius, a.Y - radius, radius * 2, radius * 2);
    g.SetClip(&clip, CombineModeIntersect);
    SolidBrush white(Color(255, 255, 255, 255));
    g.FillEllipse(&white, a.X - radius, a.Y - radius, radius * 2, radius * 2);
    g.SetInterpolationMode(InterpolationModeNearestNeighbor);
    g.SetPixelOffsetMode(PixelOffsetModeHalf);
    g.DrawImage(o.base.get(), RectF(a.X - radius, a.Y - radius, radius * 2, radius * 2), a.X - srcR, a.Y - srcR, srcR * 2, srcR * 2, UnitPixel);
    g.Restore(st);
    Pen ring(col, 2.5f * u);
    g.DrawEllipse(&ring, a.X - radius, a.Y - radius, radius * 2, radius * 2);
    float arm = std::min(10 * u, radius * 0.18f);
    Pen cross(Color(255, 255, 255, 255), std::max(1.0f, 1.0f * u));
    g.DrawLine(&cross, a.X - arm, a.Y, a.X + arm, a.Y);
    g.DrawLine(&cross, a.X, a.Y - arm, a.X, a.Y + arm);
    return;
  }

  Pen pen(col, widthPx);
  pen.SetStartCap(LineCapRound);
  pen.SetEndCap(LineCapRound);
  pen.SetLineJoin(LineJoinRound);
  SolidBrush br(col);
  if (s.dash != DASH_SOLID) {
    float pat[2];
    if (s.dash == DASH_DASHED) { pat[0] = 8.0f / std::max(1.0f, s.width); pat[1] = 5.0f / std::max(1.0f, s.width); }
    else { pat[0] = 2.0f / std::max(1.0f, s.width); pat[1] = 3.0f / std::max(1.0f, s.width); }
    pen.SetDashStyle(DashStyleCustom);
    pen.SetDashPattern(pat, 2);
  }

  switch (s.tool) {
    case T_RECT: {
      RECT r = RcNorm(s.start, s.end);
      g.DrawRectangle(&pen, (float)r.left, (float)r.top, (float)RcW(r), (float)RcH(r));
      break;
    }
    case T_ROUNDRECT: {
      RECT r = RcNorm(s.start, s.end);
      GraphicsPath path;
      AddRoundRectPath(path, (float)r.left, (float)r.top, (float)RcW(r), (float)RcH(r), 10 * u);
      g.DrawPath(&pen, &path);
      break;
    }
    case T_ELLIPSE: {
      RECT r = RcNorm(s.start, s.end);
      g.DrawEllipse(&pen, (float)r.left, (float)r.top, (float)std::max(1, RcW(r)), (float)std::max(1, RcH(r)));
      break;
    }
    case T_LINE: g.DrawLine(&pen, a, b); break;
    case T_ARROW:
    case T_DARROW: {
      bool both = s.tool == T_DARROW;
      if (s.arrowStyle == ARROW_TAPER) {
        DrawTaperedArrow(g, a, b, widthPx, col, both);
      } else {
        Pen lp(col, s.arrowStyle == ARROW_THICK ? widthPx * 2.4f : widthPx);
        lp.SetStartCap(LineCapRound); lp.SetEndCap(LineCapRound);
        g.DrawLine(&lp, a, b);
        DrawArrowHead(g, a, b, widthPx, s.arrowStyle, col);
        if (both) DrawArrowHead(g, b, a, widthPx, s.arrowStyle, col);
      }
      break;
    }
    case T_POLYLINE:
    case T_PEN:
    case T_HIGHLIGHT: {
      if (s.pts.size() < 2) break;
      if (s.tool == T_HIGHLIGHT) {
        Pen pp(PalColor(s.colorIndex, 89), widthPx * 3);
        pp.SetStartCap(LineCapRound); pp.SetEndCap(LineCapRound); pp.SetLineJoin(LineJoinRound);
        g.DrawLines(&pp, (const Point*)s.pts.data(), (int)s.pts.size());
      } else {
        g.DrawLines(&pen, (const Point*)s.pts.data(), (int)s.pts.size());
      }
      break;
    }
    case T_TEXT: {
      float fontPx = std::max(14.0f, s.width * 6.0f) * u;
      Font* f = MakeUiFont(fontPx, FontStyleBold);
      StringFormat sf;
      sf.SetFormatFlags(StringFormatFlagsNoWrap | StringFormatFlagsNoClip);
      g.DrawString(s.text.c_str(), -1, f, PointF(a.X, a.Y), &sf, &br);
      delete f;
      break;
    }
    case T_NUMBER: {
      float d = std::max(18.0f, s.width * 6.0f) * u;
      float r = d / 2;
      g.FillEllipse(&br, a.X - r, a.Y - r, d, d);
      Font* f = MakeUiFont(d * 0.55f, FontStyleBold);
      SolidBrush white(Color(255, 255, 255, 255));
      StringFormat sf;
      sf.SetAlignment(StringAlignmentCenter);
      sf.SetLineAlignment(StringAlignmentCenter);
      std::wstring num = std::to_wstring(s.number);
      g.DrawString(num.c_str(), -1, f, PointF(a.X, a.Y + d * 0.02f), &sf, &white);
      delete f;
      break;
    }
    default: break;
  }
}

static void RenderShapes(Graphics& g, Overlay& o, const std::vector<Shape>& list) {
  for (const auto& s : list) RenderShape(g, o, s);
}

// ─────────── 选区手柄 ───────────
static void HandlePoints(const Overlay& o, POINT pts[8]) {
  const RECT& r = o.sel;
  int mx = r.left + RcW(r) / 2, my = r.top + RcH(r) / 2;
  pts[0] = PtMake(r.left, r.top);
  pts[1] = PtMake(mx, r.top);
  pts[2] = PtMake(r.right, r.top);
  pts[3] = PtMake(r.right, my);
  pts[4] = PtMake(r.right, r.bottom);
  pts[5] = PtMake(mx, r.bottom);
  pts[6] = PtMake(r.left, r.bottom);
  pts[7] = PtMake(r.left, my);
}
static int HitHandle(Overlay& o, POINT imgPt) {
  if (o.sel.right - o.sel.left < 2 || o.sel.bottom - o.sel.top < 2) return -1;
  POINT pts[8];
  HandlePoints(o, pts);
  double tol = 9.0 * o.unit;
  int best = -1;
  double bestD = tol;
  for (int i = 0; i < 8; i++) {
    double d = hypot((double)imgPt.x - pts[i].x, (double)imgPt.y - pts[i].y);
    if (d <= bestD) { bestD = d; best = i; }
  }
  return best;
}

// ─────────── 工具栏布局与绘制 ───────────
static int ActionsFor(const Overlay& o, int* out, int maxN) {
  int n = 0;
  if (o.mode == SNIP_NORMAL) out[n++] = ACT_LONG;
  out[n++] = ACT_UNDO; out[n++] = ACT_REDO; out[n++] = ACT_SAVE; out[n++] = ACT_COPY;
  out[n++] = ACT_PIN; out[n++] = ACT_OCR; out[n++] = ACT_CLOSE;
  return n;
}
static int ActionIcon(int id) {
  switch (id) {
    case ACT_LONG: return 16; case ACT_UNDO: return 17; case ACT_REDO: return 18; case ACT_SAVE: return 19;
    case ACT_COPY: return 20; case ACT_PIN: return 21; case ACT_OCR: return 22; case ACT_CLOSE: return 23;
  }
  return 1;
}

static void LayoutToolbar(Overlay& o) {
  o.tbItems.clear();
  o.tbVisible = !o.selecting;
  if (!o.tbVisible) { o.tbRect = RECT{ 0, 0, 0, 0 }; return; }
  float s = o.dpi;
  int bw = ScaleI(30, s), th = ScaleI(40, s);
  int acts[10]; int nAct = ActionsFor(o, acts, 10);
  int total = ScaleI(8, s) + 16 * bw + ScaleI(8, s) + 7 * ScaleI(18, s) + ScaleI(8, s) + nAct * bw + ScaleI(8, s);
  RECT sd = RectToClient(o, o.sel);
  int x = (sd.left + sd.right) / 2 - total / 2;
  int y = sd.bottom + ScaleI(10, s);
  if (y + th > o.h - ScaleI(8, s)) y = sd.top - th - ScaleI(10, s);
  if (y < ScaleI(8, s)) {
    int lo = ScaleI(8, s);
    int hi = std::max(lo, o.h - th - ScaleI(8, s));
    y = std::max(lo, std::min(hi, (int)sd.top + ScaleI(8, s)));
  }
  if (o.w > total + ScaleI(16, s)) x = std::max(ScaleI(8, s), std::min(x, o.w - total - ScaleI(8, s)));
  else x = ScaleI(8, s);
  o.tbRect = RcMake(x, y, total, th);
  int cx = x + ScaleI(8, s), cy = y + ScaleI(5, s);
  for (int i = 0; i < 16; i++) {
    o.tbItems.push_back({ i, RcMake(cx, cy, bw, ScaleI(30, s)) });
    cx += bw;
  }
  cx += ScaleI(8, s);
  for (int i = 0; i < 7; i++) {
    RECT r = RcMake(cx + ScaleI(2, s), y + ScaleI(13, s), ScaleI(14, s), ScaleI(14, s));
    o.tbItems.push_back({ 100 + i, RcInset(r, -ScaleI(3, s)) });
    cx += ScaleI(18, s);
  }
  cx += ScaleI(8, s);
  for (int i = 0; i < nAct; i++) {
    o.tbItems.push_back({ acts[i], RcMake(cx, cy, bw, ScaleI(30, s)) });
    cx += bw;
  }
}

static RECT ToolButtonRect(Overlay& o, int tool) {
  for (auto& it : o.tbItems) if (it.id == tool) return it.r;
  return RECT{ 0, 0, 0, 0 };
}

static void PositionPopup(Overlay& o) {
  float s = o.dpi;
  int pw = ScaleI(184, s);
  int rows = 3 + ((o.popupTool == T_ARROW || o.popupTool == T_DARROW) ? 4 : 0);
  int ph = ScaleI(6, s) * 2 + rows * ScaleI(30, s) + ((o.popupTool == T_ARROW || o.popupTool == T_DARROW) ? ScaleI(1, s) + ScaleI(10, s) : 0);
  RECT btn = ToolButtonRect(o, o.popupTool);
  int x = btn.left;
  int y = o.tbRect.bottom + ScaleI(6, s);
  if (y + ph > o.h - ScaleI(8, s)) y = o.tbRect.top - ph - ScaleI(6, s);
  if (y < ScaleI(8, s)) y = ScaleI(8, s);
  x = std::max(ScaleI(8, s), std::min(x, o.w - pw - ScaleI(8, s)));
  o.popRect = RcMake(x, y, pw, ph);
  o.popRows.clear();
  int cy = y + ScaleI(6, s);
  bool arrows = (o.popupTool == T_ARROW || o.popupTool == T_DARROW);
  if (arrows) {
    for (int i = 0; i < 3; i++) {
      o.popRows.push_back({ RcMake(x + ScaleI(6, s), cy, pw - ScaleI(12, s), ScaleI(30, s)), 0, i });
      cy += ScaleI(30, s);
    }
    cy += ScaleI(5, s); // 分隔线
    cy += ScaleI(5, s);
  }
  for (int i = 0; i < 3; i++) {
    o.popRows.push_back({ RcMake(x + ScaleI(6, s), cy, pw - ScaleI(12, s), ScaleI(30, s)), 1, i });
    cy += ScaleI(30, s);
  }
}

static void OpenPopup(Overlay& o, int tool) {
  o.popupTool = tool;
  PositionPopup(o);
}
static void ClosePopup(Overlay& o) { o.popupTool = -1; o.popRows.clear(); }

static void DrawArrowSample(Graphics& g, int style, RECT r, Color ink) {
  float x = (float)r.left, y = (float)(r.top + RcH(r) / 2);
  float w = (float)RcW(r);
  PointF a(x + 2, y + 3), b(x + w - 2, y - 3);
  if (style == ARROW_TAPER) DrawTaperedArrow(g, a, b, 3.0f, ink, false);
  else {
    float lw = style == ARROW_THICK ? 4.6f : 2.0f;
    Pen p(ink, lw); p.SetStartCap(LineCapRound); p.SetEndCap(LineCapRound);
    g.DrawLine(&p, a.X, a.Y, b.X, b.Y);
    DrawArrowHead(g, a, b, style == ARROW_THICK ? 4.0f : 2.0f, style, ink);
  }
}
static void DrawDashSample(Graphics& g, int style, RECT r, Color ink) {
  float y = (float)(r.top + RcH(r) / 2);
  float x1 = (float)r.left + 2, x2 = (float)r.right - 2;
  Pen p(ink, 2.2f);
  p.SetStartCap(LineCapRound); p.SetEndCap(LineCapRound);
  if (style == DASH_DASHED) { float pat[2] = { 3.4f, 2.2f }; p.SetDashStyle(DashStyleCustom); p.SetDashPattern(pat, 2); }
  else if (style == DASH_DOTTED) { float pat[2] = { 0.7f, 1.9f }; p.SetDashStyle(DashStyleCustom); p.SetDashPattern(pat, 2); }
  g.DrawLine(&p, x1, y, x2, y);
}

static void DrawPopup(Graphics& g, Overlay& o) {
  if (o.popupTool < 0) return;
  float s = o.dpi;
  SolidBrush bg(Color(250, 250, 250, 252));
  Pen border(Color(255, 201, 206, 214), std::max(1.0f, s));
  FillRoundRect(g, o.popRect, 12 * s, &bg, &border);
  Color ink(255, 38, 42, 50);
  Color active(255, 30, 99, 214);
  for (const auto& row : o.popRows) {
    bool on = (row.kind == 0 && row.value == o.arrowStyle) || (row.kind == 1 && row.value == o.dash);
    if (on) {
      SolidBrush hl(Color(34, 47, 124, 246));
      FillRoundRect(g, row.r, 7 * s, &hl, nullptr);
    }
    RECT sample = RcMake(row.r.left + ScaleI(8, s), row.r.top + ScaleI(6, s), ScaleI(46, s), RcH(row.r) - ScaleI(12, s));
    if (row.kind == 0) DrawArrowSample(g, row.value, sample, on ? active : ink);
    else DrawDashSample(g, row.value, sample, on ? active : ink);
    const wchar_t* name = row.kind == 0 ? kArrowNames[row.value] : kDashNames[row.value];
    DrawTextG(g, name, (float)(row.r.left + ScaleI(64, s)), (float)(row.r.top + ScaleI(6, s)), 13 * s, on ? active : ink, on ? FontStyleBold : FontStyleRegular);
  }
  // 分隔线
  if (o.popupTool == T_ARROW || o.popupTool == T_DARROW) {
    int sepY = o.popRect.top + ScaleI(6 + 90 + 5, s);
    Pen sep(Color(255, 224, 227, 232), std::max(1.0f, s));
    g.DrawLine(&sep, o.popRect.left + ScaleI(10, s), sepY, o.popRect.right - ScaleI(10, s), sepY);
  }
}

static void DrawToolbar(Graphics& g, Overlay& o) {
  if (!o.tbVisible) return;
  float s = o.dpi;
  SolidBrush bg(Color(251, 244, 245, 247));
  Pen border(Color(255, 201, 206, 214), std::max(1.0f, s));
  FillRoundRect(g, o.tbRect, RcH(o.tbRect) / 2.0f, &bg, &border);
  Color ink(255, 42, 46, 54);
  Color activeCol(255, 255, 255, 255);
  Color accent(255, 47, 124, 246);
  for (const auto& it : o.tbItems) {
    if (it.id < 16) {
      bool on = it.id == o.tool;
      if (on) {
        SolidBrush ab(accent);
        FillRoundRect(g, RcInset(it.r, ScaleI(2, s)), 8 * s, &ab, nullptr);
      }
      DrawIcon(g, it.id, it.r.left + RcW(it.r) / 2.0f, it.r.top + RcH(it.r) / 2.0f, 18 * s, on ? activeCol : ink);
    } else if (it.id >= 100 && it.id < 107) {
      int ci = it.id - 100;
      RECT r = RcInset(it.r, ScaleI(3, s));
      SolidBrush cb(PalColor(ci));
      g.FillEllipse(&cb, (float)r.left, (float)r.top, (float)RcW(r), (float)RcH(r));
      if (ci == o.colorIndex) {
        Pen ring(Color(255, 38, 42, 49), std::max(1.4f, 1.4f * s));
        g.DrawEllipse(&ring, (float)(r.left - ScaleI(2, s)), (float)(r.top - ScaleI(2, s)), (float)(RcW(r) + ScaleI(4, s)), (float)(RcH(r) + ScaleI(4, s)));
      }
    } else {
      bool disabled = (it.id == ACT_UNDO && o.undoStack.empty()) || (it.id == ACT_REDO && o.redoStack.empty());
      Color c = ink;
      if (disabled) c = Color(90, 42, 46, 54);
      DrawIcon(g, ActionIcon(it.id), it.r.left + RcW(it.r) / 2.0f, it.r.top + RcH(it.r) / 2.0f, 18 * s, c);
    }
  }
}

// ─────────── 放大镜 / 提示 ───────────
static void EnsureBasePix(Overlay& o) {
  if (o.basePixValid) return;
  o.basePix = BitmapToPixels(o.base.get());
  o.basePixValid = true;
}

static std::wstring LoupeColorText(const Overlay& o) {
  int r = o.loupeRGBA[0], g = o.loupeRGBA[1], b = o.loupeRGBA[2], a = o.loupeRGBA[3];
  if (o.loupeHex) {
    if (a < 255) return Format(L"#%02X%02X%02X%02X", r, g, b, a);
    return Format(L"#%02X%02X%02X", r, g, b);
  }
  if (a < 255) return Format(L"rgba(%d, %d, %d, %.2f)", r, g, b, a / 255.0);
  return Format(L"rgb(%d, %d, %d)", r, g, b);
}

static void DrawLoupe(Graphics& g, Overlay& o) {
  if (!g_prefs.loupe || !o.loupeValid || o.selecting == false || o.hasDragOrigin) return;
  float s = o.dpi;
  int cardW = ScaleI(254, s), cardH = ScaleI(128, s);
  POINT cursor;
  GetCursorPos(&cursor);
  ScreenToClient(o.hwnd, &cursor);
  int x = cursor.x + ScaleI(22, s), y = cursor.y + ScaleI(22, s);
  if (x + cardW > o.w - ScaleI(8, s)) x = cursor.x - cardW - ScaleI(22, s);
  if (y + cardH > o.h - ScaleI(8, s)) y = cursor.y - cardH - ScaleI(22, s);
  x = std::max(ScaleI(8, s), std::min(x, o.w - cardW - ScaleI(8, s)));
  y = std::max(ScaleI(8, s), std::min(y, o.h - cardH - ScaleI(8, s)));
  RECT card = RcMake(x, y, cardW, cardH);
  SolidBrush bg(Color(242, 24, 27, 33));
  Pen border(Color(255, 70, 76, 88), std::max(1.0f, s));
  FillRoundRect(g, card, 12 * s, &bg, &border);

  // 10×10 像素放大格
  EnsureBasePix(o);
  int cell = ScaleI(11, s);
  int gx = x + ScaleI(8, s), gy = y + (cardH - cell * 10) / 2;
  SolidBrush board(Color(255, 17, 17, 17));
  g.FillRectangle(&board, (float)gx, (float)gy, (float)(cell * 10), (float)(cell * 10));
  for (int j = 0; j < 10; j++) for (int i = 0; i < 10; i++) {
    int px = o.loupeCx - 5 + i, py = o.loupeCy - 5 + j;
    Color c(255, 34, 37, 43);
    if (px >= 0 && py >= 0 && px < o.imgW && py < o.imgH) {
      const uint8_t* p = o.basePix.data() + ((size_t)py * o.imgW + px) * 4;
      c = Color(255, p[2], p[1], p[0]);
    }
    SolidBrush b(c);
    g.FillRectangle(&b, (float)(gx + i * cell), (float)(gy + j * cell), (float)cell, (float)cell);
  }
  Pen grid(Color(36, 255, 255, 255), 1.0f);
  for (int i = 1; i < 10; i++) {
    g.DrawLine(&grid, gx + i * cell, gy, gx + i * cell, gy + cell * 10);
    g.DrawLine(&grid, gx, gy + i * cell, gx + cell * 10, gy + i * cell);
  }
  Pen hi(Color(255, 47, 124, 246), std::max(1.6f, 2 * s));
  g.DrawRectangle(&hi, (float)(gx + 5 * cell + 1), (float)(gy + 5 * cell + 1), (float)(cell - 2), (float)(cell - 2));

  // 右侧信息
  int sx = gx + cell * 10 + ScaleI(8, s);
  Color light(255, 242, 244, 248), dim(255, 160, 168, 184);
  DrawTextG(g, Format(L"%d, %d", o.loupeCx, o.loupeCy), (float)sx, (float)(y + ScaleI(14, s)), 11.5f * s, dim);
  RECT sw = RcMake(sx, y + ScaleI(38, s), ScaleI(14, s), ScaleI(14, s));
  if (o.loupeRGBA[3] == 0) {
    SolidBrush cb(Color(255, 80, 80, 80));
    g.FillRectangle(&cb, (float)sw.left, (float)sw.top, (float)RcW(sw), (float)RcH(sw));
  } else {
    SolidBrush cb(Color(255, o.loupeRGBA[0], o.loupeRGBA[1], o.loupeRGBA[2]));
    g.FillRectangle(&cb, (float)sw.left, (float)sw.top, (float)RcW(sw), (float)RcH(sw));
  }
  Pen swp(Color(255, 200, 204, 212), 1.0f);
  g.DrawRectangle(&swp, (float)sw.left, (float)sw.top, (float)RcW(sw), (float)RcH(sw));
  DrawTextG(g, LoupeColorText(o), (float)(sx + ScaleI(20, s)), (float)(y + ScaleI(36, s)), 12.0f * s, light, FontStyleBold);
  DrawTextG(g, L"C 复制颜色", (float)sx, (float)(y + ScaleI(72, s)), 10.5f * s, dim);
  DrawTextG(g, L"Shift 切 RGB/HEX", (float)sx, (float)(y + ScaleI(90, s)), 10.5f * s, dim);
}

static void DrawSizeTip(Graphics& g, Overlay& o) {
  if (!o.showSizeTip) return;
  int wd = (int)lround((double)RcW(o.sel) / o.unit);
  int hd = (int)lround((double)RcH(o.sel) / o.unit);
  std::wstring text = Format(L"%d × %d", wd, hd);
  float s = o.dpi;
  RECT sd = RectToClient(o, o.sel);
  int tw = ScaleI(84, s), th = ScaleI(24, s);
  int x = std::max(ScaleI(8, s), std::min((int)sd.right - tw, o.w - tw - ScaleI(8, s)));
  int y = sd.bottom + ScaleI(6, s);
  if (y + th > o.h - ScaleI(8, s)) y = sd.bottom - th - ScaleI(6, s);
  if (y < ScaleI(8, s)) y = sd.top + ScaleI(6, s);
  RECT pill = RcMake(x, y, tw, th);
  SolidBrush bg(Color(220, 22, 25, 31));
  FillRoundRect(g, pill, 6 * s, &bg, nullptr);
  DrawTextG(g, text, (float)pill.left, (float)(pill.top + ScaleI(4, s)), 12 * s, Color(255, 255, 255, 255), FontStyleRegular, true, (float)tw);
}

static void DrawToast(Graphics& g, Overlay& o) {
  if (!o.toastOn) return;
  if (GetTickCount() > o.toastUntil) { o.toastOn = false; return; }
  float s = o.dpi;
  Font* f = MakeUiFont(13 * s);
  RectF bound;
  g.MeasureString(o.toastText.c_str(), -1, f, PointF(0, 0), &bound);
  delete f;
  int tw = (int)bound.Width + ScaleI(36, s), th = ScaleI(34, s);
  RECT pill = RcMake((o.w - tw) / 2, o.h - ScaleI(66, s), tw, th);
  SolidBrush bg(Color(230, 20, 23, 29));
  FillRoundRect(g, pill, th / 2.0f, &bg, nullptr);
  DrawTextG(g, o.toastText, (float)pill.left, (float)(pill.top + ScaleI(7, s)), 13 * s, Color(255, 255, 255, 255), FontStyleRegular, true, (float)tw);
}

static void ShowToast(Overlay& o, const std::wstring& text, DWORD ms = 1600) {
  o.toastText = text;
  o.toastOn = true;
  o.toastUntil = GetTickCount() + ms;
  SetTimer(o.hwnd, 9, ms + 30, nullptr);
}

// ─────────── 表面渲染与呈现 ───────────
static void DimOutside(Graphics& g, const Overlay& o, const RECT& hole, BYTE alpha, bool clearHole) {
  SolidBrush dim(Color(alpha, 0, 0, 0));
  if (!RcHasArea(hole)) { g.FillRectangle(&dim, 0, 0, o.w, o.h); return; }
  g.FillRectangle(&dim, 0, 0, o.w, hole.top);
  g.FillRectangle(&dim, 0, hole.bottom, o.w, o.h - hole.bottom);
  g.FillRectangle(&dim, 0, hole.top, hole.left, RcH(hole));
  g.FillRectangle(&dim, hole.right, hole.top, o.w - hole.right, RcH(hole));
}

static void RenderSurface(Overlay& o) {
  LayoutToolbar(o);
  if (o.popupTool >= 0) PositionPopup(o);
  Graphics g(o.surface.get());
  g.SetSmoothingMode(SmoothingModeAntiAlias);
  g.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);
  g.SetCompositingMode(CompositingModeSourceOver);
  if (o.layered) g.Clear(Color(1, 0, 0, 0));
  else g.Clear(Color(255, 0, 0, 0));

  // 1. 底图
  if (o.mode == SNIP_LONGEDIT) {
    g.Clear(Color(255, 20, 22, 27));
    g.DrawImage(o.base.get(), Rect(o.view.left, o.view.top, RcW(o.view), RcH(o.view)));
  } else if (o.mode == SNIP_CLEARBOARD) {
    // 透明底：不绘制底图
  } else {
    g.DrawImage(o.base.get(), 0, 0, o.w, o.h);
  }

  RECT selClient = RectToClient(o, o.sel);
  bool selValid = RcW(o.sel) > 1 && RcH(o.sel) > 1;

  if (o.selecting) {
    if (selValid) {
      DimOutside(g, o, selClient, 92, false);
      // 挖洞：不透明模式重绘底图；透明/分层模式填 alpha=1（保证鼠标命中，视觉上透明）
      GraphicsState st = g.Save();
      g.SetClip(Rect((int)o.view.left, (int)o.view.top, (int)RcW(o.view), (int)RcH(o.view)), CombineModeIntersect);
      g.SetClip(Rect((int)selClient.left, (int)selClient.top, (int)RcW(selClient), (int)RcH(selClient)), CombineModeIntersect);
      if (o.layered) {
        g.SetCompositingMode(CompositingModeSourceCopy);
        SolidBrush hole(Color(1, 0, 0, 0));
        g.FillRectangle(&hole, (int)selClient.left, (int)selClient.top, (int)RcW(selClient), (int)RcH(selClient));
      } else {
        g.SetCompositingMode(CompositingModeSourceCopy);
        if (o.mode == SNIP_CLEARBOARD) {
          SolidBrush hole(Color(255, 0, 0, 0));
          g.FillRectangle(&hole, (int)selClient.left, (int)selClient.top, (int)RcW(selClient), (int)RcH(selClient));
        } else {
          g.DrawImage(o.base.get(), Rect((int)o.view.left, (int)o.view.top, (int)RcW(o.view), (int)RcH(o.view)));
        }
      }
      g.Restore(st);
      Pen wb(Color(255, 255, 255, 255), std::max(1.0f, 2 * o.dpi));
      g.DrawRectangle(&wb, (float)selClient.left, (float)selClient.top, (float)RcW(selClient), (float)RcH(selClient));
    } else {
      DimOutside(g, o, RECT{ 0, 0, 0, 0 }, 87, false);
    }
  } else {
    // 编辑阶段
    if (o.mode != SNIP_LONGEDIT) {
      DimOutside(g, o, selClient, 97, false);
    }
    if (selValid) {
      GraphicsState st = g.Save();
      g.TranslateTransform((float)o.view.left, (float)o.view.top);
      g.ScaleTransform((float)RcW(o.view) / o.imgW, (float)RcH(o.view) / o.imgH);
      g.SetClip(RectF((float)o.sel.left, (float)o.sel.top, (float)RcW(o.sel), (float)RcH(o.sel)), CombineModeIntersect);
      RenderShapes(g, o, o.shapes);
      if (o.hasCur) RenderShape(g, o, o.cur);
      g.Restore(st);
    }
    // 选中图形虚线框
    if (o.selectedShape >= 0 && o.selectedShape < (int)o.shapes.size()) {
      RECT b = ShapeBounds(o, o.shapes[o.selectedShape]);
      RECT bc = RectToClient(o, b);
      int pad = ScaleI(4, o.dpi);
      Pen sp(Color(255, 47, 124, 246), std::max(1.0f, 1.3f * o.dpi));
      float dashPat[2] = { 4.0f, 3.0f };
      sp.SetDashStyle(DashStyleCustom); sp.SetDashPattern(dashPat, 2);
      g.DrawRectangle(&sp, (float)(bc.left - pad), (float)(bc.top - pad), (float)(RcW(bc) + pad * 2), (float)(RcH(bc) + pad * 2));
    }
    if (selValid) {
      Pen sb(Color(255, 47, 124, 246), std::max(1.0f, 1.5f * o.dpi));
      g.DrawRectangle(&sb, (float)selClient.left, (float)selClient.top, (float)RcW(selClient), (float)RcH(selClient));
      POINT hp[8];
      HandlePoints(o, hp);
      float rad = 4.5f * o.dpi;
      Pen hpen(Color(255, 47, 124, 246), std::max(1.0f, 1.5f * o.dpi));
      SolidBrush hbr(Color(255, 255, 255, 255));
      for (int i = 0; i < 8; i++) {
        POINT c = ToClient(o, hp[i]);
        g.FillEllipse(&hbr, c.x - rad, c.y - rad, rad * 2, rad * 2);
        g.DrawEllipse(&hpen, c.x - rad, c.y - rad, rad * 2, rad * 2);
      }
    }
    DrawToolbar(g, o);
    DrawPopup(g, o);
  }
  DrawLoupe(g, o);
  DrawSizeTip(g, o);
  DrawToast(g, o);
}

static void Present(Overlay& o) {
  RenderSurface(o);
  if (o.layered) {
    int w = o.w, h = o.h;
    BitmapData bd;
    Rect r(0, 0, w, h);
    if (o.surface->LockBits(&r, ImageLockModeRead, PixelFormat32bppPARGB, &bd) == Ok) {
      for (int y = 0; y < h; y++) memcpy((uint8_t*)o.memBits + (size_t)y * w * 4, (uint8_t*)bd.Scan0 + y * bd.Stride, (size_t)w * 4);
      o.surface->UnlockBits(&bd);
    }
    POINT ptDst{ o.monRect.left, o.monRect.top };
    POINT ptSrc{ 0, 0 };
    SIZE sz{ w, h };
    BLENDFUNCTION bf{ AC_SRC_OVER, 0, 255, AC_SRC_ALPHA };
    UpdateLayeredWindow(o.hwnd, nullptr, &ptDst, &sz, o.memDC, &ptSrc, 0, &bf, ULW_ALPHA);
  } else {
    InvalidateRect(o.hwnd, nullptr, FALSE);
  }
}

// ─────────── 撤销 / 选择 / 文字输入 ───────────
static void PushUndo(Overlay& o) {
  o.undoStack.push_back(o.shapes);
  if (o.undoStack.size() > 80) o.undoStack.erase(o.undoStack.begin());
  o.redoStack.clear();
}
static void Undo(Overlay& o) {
  if (o.undoStack.empty()) return;
  o.redoStack.push_back(o.shapes);
  o.shapes = o.undoStack.back(); o.undoStack.pop_back();
  o.selectedShape = -1; o.hasCur = false;
  Present(o);
}
static void Redo(Overlay& o) {
  if (o.redoStack.empty()) return;
  o.undoStack.push_back(o.shapes);
  o.shapes = o.redoStack.back(); o.redoStack.pop_back();
  o.selectedShape = -1; o.hasCur = false;
  Present(o);
}

static void SelectTool(Overlay& o, int tool) {
  o.tool = tool;
  o.selectedShape = -1;
  ClosePopup(o);
  Present(o);
}

static void OnToolClick(Overlay& o, int tool) {
  bool styleMenu = kTools[tool].styleMenu;
  if (styleMenu && o.tool == tool) {
    if (o.popupTool == tool) ClosePopup(o); else OpenPopup(o, tool);
    Present(o);
    return;
  }
  o.tool = tool;
  o.selectedShape = -1;
  if (styleMenu) OpenPopup(o, tool); else ClosePopup(o);
  Present(o);
}

static void OnAction(Overlay& o, int act);
static void StartLongFromSelection(Overlay& o);
struct SaveSnipReq { std::unique_ptr<Bitmap> bmp; std::wstring name; };

static void CommitText(Overlay& o) {
  if (!o.textActive) return;
  o.textActive = false;
  std::wstring text;
  if (o.textHwnd) {
    text = Trim(GetWindowTextStr(o.textHwnd));
    HWND h = o.textHwnd;
    o.textHwnd = nullptr;
    DestroyWindow(h);
  }
  if (o.textFont) { DeleteObject(o.textFont); o.textFont = nullptr; }
  int color = o.textColor;
  float width = o.textWidth;
  POINT origin = o.textOrigin;
  int editIdx = o.textEditingIndex;
  std::vector<Shape> snap = o.textSnapshot;
  o.textSnapshot.clear();
  o.textEditingIndex = -1;
  if (!text.empty()) {
    if (editIdx < 0) PushUndo(o);
    Shape s;
    s.tool = T_TEXT; s.start = origin; s.end = origin; s.colorIndex = color; s.width = width; s.text = text;
    if (editIdx >= 0 && editIdx < (int)snap.size()) { s.dash = snap[editIdx].dash; s.arrowStyle = snap[editIdx].arrowStyle; }
    o.shapes.push_back(s);
  } else if (editIdx >= 0) {
    if (!snap.empty()) o.shapes = snap;
    if (!o.undoStack.empty()) o.undoStack.pop_back();
  }
  if (o.hwnd) { SetFocus(o.hwnd); Present(o); }
}

static void CancelText(Overlay& o) {
  if (!o.textActive) return;
  o.textActive = false;
  if (o.textHwnd) { HWND h = o.textHwnd; o.textHwnd = nullptr; DestroyWindow(h); }
  if (o.textFont) { DeleteObject(o.textFont); o.textFont = nullptr; }
  if (!o.textSnapshot.empty()) {
    o.shapes = o.textSnapshot;
    if (!o.undoStack.empty()) o.undoStack.pop_back();
  }
  o.textSnapshot.clear();
  o.textEditingIndex = -1;
  if (o.hwnd) { SetFocus(o.hwnd); Present(o); }
}

static LRESULT CALLBACK TextEditSubclass(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR ref) {
  Overlay* o = (Overlay*)ref;
  switch (msg) {
    case WM_KEYDOWN:
      if (wp == VK_RETURN) { if (o) CommitText(*o); return 0; }
      if (wp == VK_ESCAPE) { if (o) CancelText(*o); return 0; }
      break;
    case WM_CHAR:
      if (wp == L'\r' || wp == L'\n' || wp == 27) return 0;
      break;
    case WM_CTLCOLOREDIT: {
      HDC hdc = (HDC)wp;
      if (o) {
        SetTextColor(hdc, kPaletteRGB[std::max(0, std::min(6, o->textColor))]);
        SetBkColor(hdc, RGB(28, 32, 40));
        if (o->textBrush) return (LRESULT)o->textBrush;
      }
      break;
    }
    case WM_KILLFOCUS:
      if (o && o->textActive) {
        // 延迟提交，避免在切换窗口时重入
        Overlay* owner = o;
        PostMessageW(owner->hwnd, WM_APP + 20, 0, 0);
        return 0;
      }
      break;
    case WM_NCDESTROY:
      RemoveWindowSubclass(hwnd, TextEditSubclass, id);
      break;
  }
  return DefSubclassProc(hwnd, msg, wp, lp);
}

static void BeginText(Overlay& o, POINT origin, int editingIndex = -1) {
  if (o.textActive) CommitText(o);
  int colorIdx = o.colorIndex;
  float widthDip = o.lineWidth;
  std::wstring initial;
  std::vector<Shape> snapshot;
  int editIdx = -1;
  if (editingIndex >= 0 && editingIndex < (int)o.shapes.size() && o.shapes[editingIndex].tool == T_TEXT) {
    const Shape& old = o.shapes[editingIndex];
    colorIdx = old.colorIndex; widthDip = old.width; initial = old.text;
    snapshot = o.shapes;
    o.colorIndex = colorIdx; o.lineWidth = widthDip;
    PushUndo(o);
    o.shapes.erase(o.shapes.begin() + editingIndex);
    o.selectedShape = -1;
    editIdx = editingIndex;
  }
  o.textActive = true;
  o.textEditingIndex = editIdx;
  o.textSnapshot = snapshot;
  o.textOrigin = origin;
  o.textColor = colorIdx;
  o.textWidth = widthDip;

  float s = o.dpi;
  float fontDip = std::max(14.0f, widthDip * 6.0f);
  float fontPx = fontDip * s;
  POINT c = ToClient(o, origin);
  int x = c.x - ScaleI(3, s), y = c.y - ScaleI(5, s);
  int w = ScaleI(300, s);
  if (x + w > o.w - ScaleI(8, s)) x = std::max(ScaleI(8, s), o.w - w - ScaleI(8, s));
  int h = (int)(fontPx * 1.55f) + ScaleI(8, s);
  if (!o.textBrush) o.textBrush = CreateSolidBrush(RGB(28, 32, 40));
  if (o.textFont) DeleteObject(o.textFont);
  o.textFont = CreateFontW(-(int)lround(fontPx), 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
    OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Microsoft YaHei UI");
  HWND edit = nullptr;
  if (!o.layered) {
    // 普通覆盖层：用子窗口 EDIT，天然盖在覆盖层之上，并支持输入法
    edit = CreateWindowExW(0, L"EDIT", initial.c_str(),
      WS_CHILD | WS_BORDER | ES_AUTOHSCROLL | ES_LEFT | WS_VISIBLE, x, y, w, h, o.hwnd, nullptr, g_hInst, nullptr);
  } else {
    // 分层窗口（透明白板）：使用置顶弹出 EDIT
    POINT sp{ o.monRect.left + x, o.monRect.top + y };
    edit = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW, L"EDIT", initial.c_str(),
      WS_POPUP | WS_BORDER | ES_AUTOHSCROLL | ES_LEFT | WS_VISIBLE, sp.x, sp.y, w, h, nullptr, nullptr, g_hInst, nullptr);
  }
  if (!edit) { o.textActive = false; return; }
  o.textHwnd = edit;
  SendMessageW(edit, WM_SETFONT, (WPARAM)o.textFont, TRUE);
  SendMessageW(edit, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, MAKELPARAM(4, 4));
  SetWindowSubclass(edit, TextEditSubclass, 1, (DWORD_PTR)&o);
  if (o.layered) SetWindowPos(edit, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
  SetFocus(edit);
  SendMessageW(edit, EM_SETSEL, 0, -1);
  Present(o);
}

// ─────────── 导出与动作 ───────────
static std::unique_ptr<Bitmap> RenderExport(Overlay& o) {
  int x1 = std::max(0, (int)floor((double)o.sel.left));
  int y1 = std::max(0, (int)floor((double)o.sel.top));
  int x2 = std::min(o.imgW, (int)ceil((double)o.sel.right));
  int y2 = std::min(o.imgH, (int)ceil((double)o.sel.bottom));
  int cw = std::max(1, x2 - x1), ch = std::max(1, y2 - y1);
  auto out = std::make_unique<Bitmap>(cw, ch, PixelFormat32bppPARGB);
  Graphics g(out.get());
  g.SetSmoothingMode(SmoothingModeAntiAlias);
  g.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);
  g.SetCompositingMode(CompositingModeSourceOver);
  g.TranslateTransform((float)-x1, (float)-y1);
  if (o.mode != SNIP_CLEARBOARD) {
    g.SetCompositingMode(CompositingModeSourceCopy);
    g.DrawImage(o.base.get(), RectF(0, 0, (float)o.imgW, (float)o.imgH));
    g.SetCompositingMode(CompositingModeSourceOver);
  }
  RenderShapes(g, o, o.shapes);
  return out;
}

static bool RememberRegion(Overlay& o) {
  if (o.mode != SNIP_NORMAL) return false;
  RECT sd = RectToClient(o, o.sel);
  g_prefs.lastX = o.monRect.left + sd.left;
  g_prefs.lastY = o.monRect.top + sd.top;
  g_prefs.lastW = RcW(sd);
  g_prefs.lastH = RcH(sd);
  SavePrefs();
  return true;
}

static RECT GlobalRegion(const Overlay& o) {
  RECT sd = RectToClient(o, o.sel);
  RcOffset(sd, o.monRect.left, o.monRect.top);
  return sd;
}

static void SnipCloseOthers(Overlay* keep);

static void OnAction(Overlay& o, int act) {
  if (o.textActive) CommitText(o);
  if (!(RcW(o.sel) > 2 && RcH(o.sel) > 2)) return;
  switch (act) {
    case ACT_LONG: StartLongFromSelection(o); break;
    case ACT_UNDO: Undo(o); break;
    case ACT_REDO: Redo(o); break;
    case ACT_COPY: case ACT_SAVE: case ACT_PIN: case ACT_OCR: {
      auto img = RenderExport(o);
      if (!img) return;
      if (act == ACT_OCR) {
        ShowToast(o, L"正在识别文字，请稍候…", 2200);
        OcrRecognizeAsync(img.get());
        return;
      }
      SetLastImage(img.get());
      RememberRegion(o);
      if (g_prefs.history && o.mode != SNIP_LONGEDIT) {
        SaveHistory(img.get(), (o.mode == SNIP_WHITEBOARD || o.mode == SNIP_CLEARBOARD) ? L"Board_" : L"");
      }
      if (act == ACT_COPY) {
        CopyBitmapToClipboard(img.get());
        PostMessageW(g_hostWnd, WM_APP_CLOSE_SNIPS, 0, 0);
      } else if (act == ACT_PIN) {
        PinsCreateFromBitmap(img.get());
        PostMessageW(g_hostWnd, WM_APP_CLOSE_SNIPS, 0, 0);
      } else if (act == ACT_SAVE) {
        auto* req = new SaveSnipReq();
        req->bmp = std::move(img);
        req->name = L"剪影_" + TimestampTag() + L".png";
        PostMessageW(g_hostWnd, WM_APP_SAVE_SNIP, 0, (LPARAM)req);
      }
      break;
    }
    case ACT_CLOSE: PostMessageW(g_hostWnd, WM_APP_CLOSE_SNIPS, 0, 0); break;
    default: break;
  }
}

static void StartLongFromSelection(Overlay& o) {
  if (o.mode != SNIP_NORMAL) return;
  RECT* region = new RECT(GlobalRegion(o));
  PostMessageW(g_hostWnd, WM_APP_START_LONG, 0, (LPARAM)region);
}

void SnipHandleHotkey(int id) {
  if (id != HOTKEY_SNIP_ESC || g_overlays.empty()) return;
  Overlay* o = g_overlays.back();
  if (o->textActive) { CancelText(*o); return; }
  if (o->popupTool >= 0) { ClosePopup(*o); Present(*o); return; }
  SnipCloseAll();
}

bool SnipHandleHostMessage(UINT msg, WPARAM, LPARAM lp) {
  if (msg == WM_APP_CLOSE_SNIPS) {
    SnipCloseAll();
    return true;
  }
  if (msg == WM_APP_START_LONG) {
    RECT* r = (RECT*)lp;
    if (r) {
      SnipCloseAll();
      LongStart(*r);
      delete r;
    }
    return true;
  }
  if (msg == WM_APP_SAVE_SNIP) {
    auto* req = (SaveSnipReq*)lp;
    if (req) {
      SnipCloseAll();
      SavePngDialog(nullptr, req->bmp.get(), req->name);
      delete req;
    }
    return true;
  }
  return false;
}

// ─────────── 选区与指针逻辑 ───────────
static RECT SelectionDrag(const Overlay& o, POINT origin, POINT p, bool shift, bool alt) {
  int dx = p.x - origin.x, dy = p.y - origin.y;
  if (shift) {
    int side = std::max(abs(dx), abs(dy));
    dx = (dx >= 0 ? 1 : -1) * side;
    dy = (dy >= 0 ? 1 : -1) * side;
  }
  RECT r;
  if (alt) r = RcMake(origin.x - abs(dx), origin.y - abs(dy), abs(dx) * 2, abs(dy) * 2);
  else {
    r.left = std::min(origin.x, origin.x + dx); r.top = std::min(origin.y, origin.y + dy);
    r.right = std::max(origin.x, origin.x + dx); r.bottom = std::max(origin.y, origin.y + dy);
  }
  return RcIntersect(r, RcMake(0, 0, o.imgW, o.imgH));
}

static void ResizeSelection(Overlay& o, POINT p) {
  int minS = std::max(2, (int)lround(8 * o.unit));
  int l = o.resizeAnchor.left, t = o.resizeAnchor.top, r = o.resizeAnchor.right, b = o.resizeAnchor.bottom;
  if (o.resizeEdge == 0 || o.resizeEdge == 6 || o.resizeEdge == 7) l = std::max(0, std::min((int)p.x, r - minS));
  if (o.resizeEdge == 2 || o.resizeEdge == 3 || o.resizeEdge == 4) r = std::min(o.imgW, std::max((int)p.x, l + minS));
  if (o.resizeEdge == 0 || o.resizeEdge == 1 || o.resizeEdge == 2) t = std::max(0, std::min((int)p.y, b - minS));
  if (o.resizeEdge == 4 || o.resizeEdge == 5 || o.resizeEdge == 6) b = std::min(o.imgH, std::max((int)p.y, t + minS));
  if (r - l < minS) { if (o.resizeEdge == 0 || o.resizeEdge == 6 || o.resizeEdge == 7) l = r - minS; else r = l + minS; }
  if (b - t < minS) { if (o.resizeEdge == 0 || o.resizeEdge == 1 || o.resizeEdge == 2) t = b - minS; else b = t + minS; }
  l = std::max(0, std::min(l, o.imgW)); r = std::max(0, std::min(r, o.imgW));
  t = std::max(0, std::min(t, o.imgH)); b = std::max(0, std::min(b, o.imgH));
  if (r - l >= 2 && b - t >= 2) o.sel = RECT{ l, t, r, b };
}

static void EndSelecting(Overlay& o) {
  o.hasDragOrigin = false;
  o.showSizeTip = false;
  if (!(RcW(o.sel) > 4 * o.unit && RcH(o.sel) > 4 * o.unit)) {
    o.sel = RECT{ 0, 0, 0, 0 };
    Present(o);
    return;
  }
  o.selecting = false;
  o.loupeValid = false;
  SnipCloseOthers(&o);
  SetFocus(o.hwnd);
  Present(o);
  if (o.autoLong && o.mode == SNIP_NORMAL) StartLongFromSelection(o);
}

static void UpdateLoupe(Overlay& o, POINT client) {
  if (!g_prefs.loupe || o.selecting == false) { o.loupeValid = false; return; }
  POINT p = ToImg(o, client);
  if (p.x < 0 || p.y < 0 || p.x >= o.imgW || p.y >= o.imgH) { o.loupeValid = false; return; }
  EnsureBasePix(o);
  int cx = std::max(0, std::min(o.imgW - 1, (int)p.x)), cy = std::max(0, std::min(o.imgH - 1, (int)p.y));
  o.loupeValid = true; o.loupeCx = cx; o.loupeCy = cy;
  const uint8_t* q = o.basePix.data() + ((size_t)cy * o.imgW + cx) * 4;
  // 预乘还原为直通 alpha 颜色（截图不透明，clearboard 为 0）
  int a = q[3];
  if (a == 0) { o.loupeRGBA[0] = o.loupeRGBA[1] = o.loupeRGBA[2] = 0; o.loupeRGBA[3] = 0; }
  else {
    o.loupeRGBA[0] = (uint8_t)std::min(255, q[2] * 255 / a);
    o.loupeRGBA[1] = (uint8_t)std::min(255, q[1] * 255 / a);
    o.loupeRGBA[2] = (uint8_t)std::min(255, q[0] * 255 / a);
    o.loupeRGBA[3] = (uint8_t)a;
  }
}

static void UpdateCursor(Overlay& o, POINT client) {
  if (o.selecting) { SetCursor(LoadCursorW(nullptr, IDC_CROSS)); return; }
  POINT img = ToImg(o, client);
  int h = HitHandle(o, img);
  if (h >= 0) {
    const wchar_t* cur = IDC_ARROW;
    if (h == 0 || h == 4) cur = IDC_SIZENWSE;
    else if (h == 2 || h == 6) cur = IDC_SIZENESW;
    else if (h == 1 || h == 5) cur = IDC_SIZENS;
    else cur = IDC_SIZEWE;
    SetCursor(LoadCursorW(nullptr, cur));
    return;
  }
  if (o.tool == T_SELECT) {
    SetCursor(LoadCursorW(nullptr, TopShapeAt(o, img) >= 0 ? IDC_SIZEALL : IDC_ARROW));
  } else if (o.tool == T_TEXT) SetCursor(LoadCursorW(nullptr, IDC_IBEAM));
  else if (o.tool == T_ERASER) SetCursor(LoadCursorW(nullptr, TopShapeAt(o, img) >= 0 ? IDC_HAND : IDC_ARROW));
  else SetCursor(LoadCursorW(nullptr, IDC_CROSS));
}

// ─────────── 窗口过程 ───────────
static void SnipCloseOthers(Overlay* keep) {
  auto copy = g_overlays;
  for (Overlay* p : copy) {
    if (p == keep) continue;
    auto it = std::find(g_overlays.begin(), g_overlays.end(), p);
    if (it != g_overlays.end()) g_overlays.erase(it);
    if (p->hwnd) DestroyWindow(p->hwnd);
  }
}

static LRESULT CALLBACK OverlayProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
  Overlay* o = (Overlay*)GetWindowLongPtrW(hwnd, GWLP_USERDATA);
  if (msg == WM_NCCREATE) {
    CREATESTRUCTW* cs = (CREATESTRUCTW*)lp;
    o = (Overlay*)cs->lpCreateParams;
    SetWindowLongPtrW(hwnd, GWLP_USERDATA, (LONG_PTR)o);
    o->hwnd = hwnd;
    return TRUE;
  }
  if (!o) return DefWindowProcW(hwnd, msg, wp, lp);

  switch (msg) {
    case WM_ERASEBKGND: return 1;
    case WM_CTLCOLOREDIT: {
      HDC hdc = (HDC)wp;
      if (o->textHwnd && (HWND)lp == o->textHwnd && o->textBrush) {
        SetTextColor(hdc, kPaletteRGB[std::max(0, std::min(6, o->textColor))]);
        SetBkColor(hdc, RGB(28, 32, 40));
        return (LRESULT)o->textBrush;
      }
      break;
    }
    case WM_PAINT: {
      PAINTSTRUCT ps;
      HDC hdc = BeginPaint(hwnd, &ps);
      if (!o->layered && o->surface) {
        Graphics g(hdc);
        g.DrawImage(o->surface.get(), 0, 0, o->w, o->h);
      }
      EndPaint(hwnd, &ps);
      return 0;
    }
    case WM_SETCURSOR:
      if (LOWORD(lp) == HTCLIENT) {
        POINT pt;
        GetCursorPos(&pt);
        ScreenToClient(hwnd, &pt);
        UpdateCursor(*o, pt);
        return TRUE;
      }
      break;
    case WM_MOUSEMOVE: {
      POINT cp = GetClientPoint(hwnd, lp);
      POINT p = ToImg(*o, cp);
      if (!o->mouseTracking) {
        TRACKMOUSEEVENT tme = { sizeof(tme), TME_LEAVE, hwnd, 0 };
        TrackMouseEvent(&tme);
        o->mouseTracking = true;
      }
      if (o->resizingSel) {
        ResizeSelection(*o, p);
        o->showSizeTip = true;
        Present(*o);
        return 0;
      }
      if (o->selecting && o->hasDragOrigin) {
        o->sel = SelectionDrag(*o, o->dragOrigin, p, (wp & MK_SHIFT) != 0, (GetKeyState(VK_MENU) & 0x8000) != 0);
        o->showSizeTip = true;
        Present(*o);
        return 0;
      }
      if (o->moving) {
        if (!o->moveUndoPushed) { PushUndo(*o); o->moveUndoPushed = true; }
        int dx = p.x - o->moveAnchor.x, dy = p.y - o->moveAnchor.y;
        Shape ns = o->moveSnapshot;
        MoveShape(ns, dx, dy);
        o->shapes[o->selectedShape] = ns;
        Present(*o);
        return 0;
      }
      if (o->hasCur) {
        o->cur.end = p;
        if (o->cur.tool == T_PEN || o->cur.tool == T_HIGHLIGHT || o->cur.tool == T_POLYLINE) {
          POINT last = o->cur.pts.empty() ? o->cur.start : o->cur.pts.back();
          if (hypot((double)p.x - last.x, (double)p.y - last.y) >= std::max(1.0, 0.8 * o->unit)) o->cur.pts.push_back(p);
        }
        Present(*o);
        return 0;
      }
      if (o->selecting) {
        bool was = o->loupeValid; int ocx = o->loupeCx, ocy = o->loupeCy;
        UpdateLoupe(*o, cp);
        if (was != o->loupeValid || ocx != o->loupeCx || ocy != o->loupeCy || o->loupeValid) Present(*o);
      }
      UpdateCursor(*o, cp);
      return 0;
    }
    case WM_MOUSELEAVE:
      o->mouseTracking = false;
      if (o->loupeValid) { o->loupeValid = false; Present(*o); }
      return 0;
    case WM_LBUTTONDOWN: {
      SetFocus(hwnd);
      if (o->textActive) CommitText(*o);
      POINT cp = GetClientPoint(hwnd, lp);
      POINT p = ToImg(*o, cp);
      if (o->selecting) {
        ClosePopup(*o);
        o->hasDragOrigin = true;
        o->dragOrigin = p;
        o->sel = RcMake(p.x, p.y, 0, 0);
        o->loupeValid = false;
        SetCapture(hwnd);
        Present(*o);
        return 0;
      }
      // 弹出样式层
      if (o->popupTool >= 0) {
        for (const auto& row : o->popRows) {
          if (RcContains(row.r, cp.x, cp.y)) {
            if (row.kind == 0) o->arrowStyle = row.value; else o->dash = row.value;
            Present(*o);
            return 0;
          }
        }
        ClosePopup(*o);
        // 关闭弹层后继续处理本次点击（可直接开始绘制或点击工具栏）
      }
      // 工具栏
      if (o->tbVisible) {
        for (const auto& it : o->tbItems) {
          if (RcContains(it.r, cp.x, cp.y)) {
            if (it.id < 16) OnToolClick(*o, it.id);
            else if (it.id >= 100 && it.id < 107) { o->colorIndex = it.id - 100; Present(*o); }
            else OnAction(*o, it.id);
            return 0;
          }
        }
      }
      // 手柄
      int h = HitHandle(*o, p);
      if (h >= 0) {
        o->resizingSel = true;
        o->resizeEdge = h;
        o->resizeAnchor = o->sel;
        SetCapture(hwnd);
        return 0;
      }
      if (o->tool == T_SELECT) {
        int idx = TopShapeAt(*o, p);
        if (idx >= 0) {
          // 双击判定
          static DWORD lastClickTick = 0; static int lastClickIdx = -1; static POINT lastClickPt{};
          DWORD now = GetTickCount();
          bool dbl = (now - lastClickTick < (DWORD)GetDoubleClickTime()) && lastClickIdx == idx && abs(lastClickPt.x - cp.x) < 5 && abs(lastClickPt.y - cp.y) < 5;
          lastClickTick = now; lastClickIdx = idx; lastClickPt = cp;
          if (dbl && o->shapes[idx].tool == T_TEXT) {
            BeginText(*o, o->shapes[idx].start, idx);
            return 0;
          }
          o->selectedShape = idx;
          o->moving = true;
          o->moveAnchor = p;
          o->moveSnapshot = o->shapes[idx];
          o->moveUndoPushed = false;
          SetCapture(hwnd);
        } else {
          o->selectedShape = -1;
        }
        Present(*o);
        return 0;
      }
      if (o->tool == T_ERASER) {
        int idx = TopShapeAt(*o, p);
        if (idx >= 0) {
          PushUndo(*o);
          o->shapes.erase(o->shapes.begin() + idx);
          o->selectedShape = -1;
          Present(*o);
        }
        return 0;
      }
      if (o->tool == T_TEXT) { BeginText(*o, p); return 0; }
      if (o->tool == T_NUMBER) {
        PushUndo(*o);
        int mx = 0;
        for (auto& s : o->shapes) if (s.tool == T_NUMBER) mx = std::max(mx, s.number);
        Shape s; s.tool = T_NUMBER; s.start = p; s.end = p; s.colorIndex = o->colorIndex; s.width = o->lineWidth; s.number = mx + 1;
        o->shapes.push_back(s);
        o->selectedShape = -1;
        Present(*o);
        return 0;
      }
      Shape s;
      s.tool = o->tool; s.start = p; s.end = p; s.colorIndex = o->colorIndex; s.width = o->lineWidth; s.dash = o->dash; s.arrowStyle = o->arrowStyle;
      if (s.tool == T_PEN || s.tool == T_HIGHLIGHT || s.tool == T_POLYLINE) s.pts.push_back(p);
      o->cur = s; o->hasCur = true; o->selectedShape = -1;
      SetCapture(hwnd);
      Present(*o);
      return 0;
    }
    case WM_LBUTTONUP: {
      ReleaseCapture();
      POINT cp = GetClientPoint(hwnd, lp);
      POINT p = ToImg(*o, cp);
      if (o->resizingSel) { o->resizingSel = false; o->showSizeTip = false; Present(*o); return 0; }
      if (o->moving) { o->moving = false; Present(*o); return 0; }
      if (o->selecting && o->hasDragOrigin) {
        double moved = hypot((double)p.x - o->dragOrigin.x, (double)p.y - o->dragOrigin.y);
        if (moved < 4 * o->unit) {
          o->sel = RECT{ 0, 0, 0, 0 };
          o->hasDragOrigin = false; o->showSizeTip = false;
          Present(*o);
          return 0;
        }
        o->sel = SelectionDrag(*o, o->dragOrigin, p, (GetKeyState(VK_SHIFT) & 0x8000) != 0, (GetKeyState(VK_MENU) & 0x8000) != 0);
        EndSelecting(*o);
        return 0;
      }
      if (o->hasCur) {
        Shape s = o->cur;
        bool keep = false;
        if (s.tool == T_MAGNIFIER) {
          if (hypot((double)s.end.x - s.start.x, (double)s.end.y - s.start.y) < 36 * o->unit) s.end = PtMake(s.start.x + (int)(36 * o->unit), s.start.y);
          keep = true;
        } else if (hypot((double)s.end.x - s.start.x, (double)s.end.y - s.start.y) > 3 * o->unit || s.pts.size() > 2) {
          keep = true;
        }
        if (keep) { PushUndo(*o); o->shapes.push_back(s); }
        o->hasCur = false;
        Present(*o);
      }
      return 0;
    }
    case WM_RBUTTONUP:
      if (o->popupTool >= 0) { ClosePopup(*o); Present(*o); }
      else if (o->textActive) CancelText(*o);
      else SnipCloseAll();
      return 0;
    case WM_MOUSEWHEEL: {
      if (!o->selecting && o->tool == T_MAGNIFIER) {
        int delta = GET_WHEEL_DELTA_WPARAM(wp);
        int idx = 0;
        for (int i = 0; i < 5; i++) if (fabsf(kLineWidths[i] - o->lineWidth) < 0.1f) idx = i;
        idx = std::max(1, std::min(4, idx + (delta > 0 ? 1 : -1)));
        o->lineWidth = (float)kLineWidths[idx];
        if (!o->shapes.empty() && o->shapes.back().tool == T_MAGNIFIER) o->shapes.back().width = o->lineWidth;
        if (o->hasCur && o->cur.tool == T_MAGNIFIER) o->cur.width = o->lineWidth;
        Present(*o);
      }
      return 0;
    }
    case WM_KEYDOWN: {
      bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
      bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
      if (o->selecting) {
        if (wp == VK_SHIFT) { if (g_prefs.loupe && o->loupeValid) { o->loupeHex = !o->loupeHex; Present(*o); } return 0; }
        if (wp == 'C' && !ctrl) {
          if (o->loupeValid) {
            std::wstring text = LoupeColorText(*o);
            CopyTextToClipboard(text);
            ShowToast(*o, L"已复制颜色 " + text);
            Present(*o);
          }
          return 0;
        }
        if (wp == VK_ESCAPE) { SnipCloseAll(); return 0; }
        if (wp == VK_F5) { /* 刷新在编辑阶段，同 mac 行为留作空 */ }
        return 0;
      }
      if (wp == VK_ESCAPE) {
        if (o->popupTool >= 0) { ClosePopup(*o); Present(*o); return 0; }
        SnipCloseAll();
        return 0;
      }
      if (ctrl && wp == 'Z') { if (shift) Redo(*o); else Undo(*o); return 0; }
      if (ctrl && wp == 'Y') { Redo(*o); return 0; }
      if (ctrl && wp == 'C') { OnAction(*o, ACT_COPY); return 0; }
      if (ctrl && wp == 'S') { OnAction(*o, ACT_SAVE); return 0; }
      if (ctrl && wp == 'T') { OnAction(*o, ACT_PIN); return 0; }
      if (ctrl && wp == 'W') { SnipCloseAll(); return 0; }
      if (ctrl || (GetKeyState(VK_MENU) & 0x8000)) return 0;
      if (wp == VK_RETURN) { OnAction(*o, ACT_COPY); return 0; }
      if (wp == VK_DELETE || wp == VK_BACK) {
        if (o->selectedShape >= 0 && o->selectedShape < (int)o->shapes.size()) {
          PushUndo(*o);
          o->shapes.erase(o->shapes.begin() + o->selectedShape);
          o->selectedShape = -1;
          Present(*o);
        } else if (wp == VK_BACK) Undo(*o);
        return 0;
      }
      if (wp >= '1' && wp <= '5') { o->lineWidth = (float)kLineWidths[wp - '1']; ShowToast(*o, Format(L"线条粗细 %d", kLineWidths[wp - '1']), 700); Present(*o); return 0; }
      for (int i = 0; i < 16; i++) {
        if (wp == (WPARAM)kTools[i].key) { SelectTool(*o, kTools[i].tool); return 0; }
      }
      return 0;
    }
    case WM_TIMER:
      if (wp == 9) { KillTimer(hwnd, 9); Present(*o); }
      return 0;
    case WM_APP + 20: // 文字输入失焦后提交
      if (o->textActive) CommitText(*o);
      return 0;
    case WM_NCDESTROY: {
      auto it = std::find(g_overlays.begin(), g_overlays.end(), o);
      if (it != g_overlays.end()) g_overlays.erase(it);
      if (g_overlays.empty()) UnregisterHotKey(g_hostWnd, HOTKEY_SNIP_ESC);
      if (o->textHwnd) { HWND h = o->textHwnd; o->textHwnd = nullptr; DestroyWindow(h); }
      if (o->textFont) DeleteObject(o->textFont);
      if (o->textBrush) DeleteObject(o->textBrush);
      if (o->memBmp) DeleteObject(o->memBmp);
      if (o->memDC) DeleteDC(o->memDC);
      delete o;
      return 0;
    }
  }
  return DefWindowProcW(hwnd, msg, wp, lp);
}

void SnipRegisterClass() {
  WNDCLASSEXW wc = {};
  wc.cbSize = sizeof(wc);
  wc.style = CS_DBLCLKS;
  wc.lpfnWndProc = OverlayProc;
  wc.hInstance = g_hInst;
  wc.hCursor = LoadCursorW(nullptr, IDC_CROSS);
  wc.hbrBackground = nullptr;
  wc.lpszClassName = kOverlayClass;
  RegisterClassExW(&wc);
}

static Overlay* CreateOverlay(const RECT& monRect, std::unique_ptr<Bitmap> base, int mode, bool autoLong, bool editing, const RECT* initialSel) {
  auto* o = new Overlay();
  o->monRect = monRect;
  o->w = RcW(monRect);
  o->h = RcH(monRect);
  o->mode = mode;
  o->autoLong = autoLong;
  o->base = std::move(base);
  o->imgW = (int)o->base->GetWidth();
  o->imgH = (int)o->base->GetHeight();
  o->selecting = !editing;
  o->layered = (mode == SNIP_CLEARBOARD);
  DWORD ex = WS_EX_TOPMOST | WS_EX_TOOLWINDOW | (o->layered ? WS_EX_LAYERED : 0);
  HWND hwnd = CreateWindowExW(ex, kOverlayClass, L"", WS_POPUP, monRect.left, monRect.top, o->w, o->h, nullptr, nullptr, g_hInst, o);
  if (!hwnd) { delete o; return nullptr; }
  o->dpi = DpiScale(hwnd);
  if (mode == SNIP_LONGEDIT) {
    float s = o->dpi;
    int availW = std::max(1, o->w - ScaleI(72, s));
    int availH = std::max(1, o->h - ScaleI(144, s));
    double fit = std::min((double)availW / o->imgW, (double)availH / o->imgH);
    int vw = (int)lround(o->imgW * fit), vh = (int)lround(o->imgH * fit);
    o->view = RcMake((o->w - vw) / 2, (o->h - vh) / 2 + ScaleI(16, s), vw, vh);
  } else {
    o->view = RcMake(0, 0, o->w, o->h);
  }
  o->sx = (double)o->imgW / std::max(1, RcW(o->view));
  o->sy = (double)o->imgH / std::max(1, RcH(o->view));
  o->unit = (double)o->imgW * o->dpi / std::max(1, RcW(o->view));
  o->surface = std::make_unique<Bitmap>(o->w, o->h, PixelFormat32bppPARGB);
  if (o->layered) {
    HDC sdc = GetDC(nullptr);
    o->memDC = CreateCompatibleDC(sdc);
    BITMAPINFO bi = {};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = o->w; bi.bmiHeader.biHeight = -o->h;
    bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32; bi.bmiHeader.biCompression = BI_RGB;
    o->memBmp = CreateDIBSection(o->memDC, &bi, DIB_RGB_COLORS, &o->memBits, nullptr, 0);
    SelectObject(o->memDC, o->memBmp);
    ReleaseDC(nullptr, sdc);
  }
  if (initialSel) {
    o->sel = *initialSel;
    o->selecting = false;
  }
  if (g_overlays.empty()) RegisterHotKey(g_hostWnd, HOTKEY_SNIP_ESC, 0, VK_ESCAPE);
  g_overlays.push_back(o);
  ShowWindow(hwnd, SW_SHOWNOACTIVATE);
  SetWindowPos(hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
  Present(*o);
  return o;
}

static BOOL CALLBACK EnumMonitorsForSnip(HMONITOR mon, HDC, LPRECT, LPARAM lp) {
  auto* list = (std::vector<RECT>*)lp;
  MONITORINFO mi = { sizeof(mi) };
  if (GetMonitorInfoW(mon, &mi)) list->push_back(mi.rcMonitor);
  return TRUE;
}

bool SnipStart(int mode, bool autoLong, const RECT* region) {
  if (LongActive()) LongCancel();
  SnipCloseAll();
  POINT cursor;
  GetCursorPos(&cursor);
  HMONITOR curMon = MonitorFromPoint(cursor, MONITOR_DEFAULTTONEAREST);
  MONITORINFO curMi = { sizeof(curMi) };
  GetMonitorInfoW(curMon, &curMi);

  if (mode == SNIP_WHITEBOARD || mode == SNIP_CLEARBOARD) {
    RECT mr = curMi.rcMonitor;
    int w = RcW(mr), h = RcH(mr);
    auto base = std::make_unique<Bitmap>(w, h, PixelFormat32bppPARGB);
    if (mode == SNIP_WHITEBOARD) {
      Graphics g(base.get());
      g.Clear(Color(255, 255, 255, 255));
    } else {
      // 透明底：清零像素
      BitmapData bd; Rect r(0, 0, w, h);
      if (base->LockBits(&r, ImageLockModeWrite, PixelFormat32bppPARGB, &bd) == Ok) {
        for (int y = 0; y < h; y++) memset((uint8_t*)bd.Scan0 + y * bd.Stride, 0, (size_t)w * 4);
        base->UnlockBits(&bd);
      }
    }
    Overlay* o = CreateOverlay(mr, std::move(base), mode, false, false, nullptr);
    if (!o) return false;
    SetForegroundWindow(o->hwnd);
    SetFocus(o->hwnd);
    return true;
  }

  if (mode == SNIP_NORMAL && region) {
    RECT rg = *region;
    HMONITOR mon = MonitorFromRect(&rg, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi = { sizeof(mi) };
    if (!GetMonitorInfoW(mon, &mi)) mi.rcMonitor = curMi.rcMonitor;
    RECT clipped = RcIntersect(rg, mi.rcMonitor);
    if (RcW(clipped) < 8 || RcH(clipped) < 8) {
      // 区域已不在屏幕内：退回全屏选区
      return SnipStart(SNIP_NORMAL, false, nullptr);
    }
    auto base = CaptureScreenRect(mi.rcMonitor);
    if (!base) {
      MessageBoxW(nullptr, L"无法截取屏幕。", L"剪影", MB_ICONWARNING);
      return false;
    }
    RECT sel = clipped;
    RcOffset(sel, -mi.rcMonitor.left, -mi.rcMonitor.top);
    Overlay* o = CreateOverlay(mi.rcMonitor, std::move(base), SNIP_NORMAL, false, true, &sel);
    if (!o) return false;
    SetForegroundWindow(o->hwnd);
    SetFocus(o->hwnd);
    Present(*o);
    return true;
  }

  std::vector<RECT> mons;
  EnumDisplayMonitors(nullptr, nullptr, EnumMonitorsForSnip, (LPARAM)&mons);
  Overlay* key = nullptr;
  for (const RECT& mr : mons) {
    auto base = CaptureScreenRect(mr);
    if (!base) continue;
    Overlay* o = CreateOverlay(mr, std::move(base), SNIP_NORMAL, autoLong, false, nullptr);
    if (!o) continue;
    if (mr.left == curMi.rcMonitor.left && mr.top == curMi.rcMonitor.top) key = o;
  }
  if (g_overlays.empty()) {
    MessageBoxW(nullptr, L"无法截取屏幕。请确认系统允许剪影捕获屏幕后重试。", L"剪影", MB_ICONWARNING);
    return false;
  }
  if (!key) key = g_overlays.front();
  SetForegroundWindow(key->hwnd);
  SetFocus(key->hwnd);
  SetWindowPos(key->hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
  Present(*key);
  return true;
}

void SnipStartRegion(const RECT& region) {
  SnipStart(SNIP_NORMAL, false, &region);
}

bool SnipActive() { return !g_overlays.empty(); }

void SnipCloseAll() {
  auto copy = g_overlays;
  g_overlays.clear();
  for (Overlay* o : copy) {
    if (o && o->hwnd) {
      if (GetCapture() == o->hwnd) ReleaseCapture();
      DestroyWindow(o->hwnd);
    }
  }
}

void SnipEditLong(std::unique_ptr<Bitmap> img, const RECT& hostMonitor) {
  SnipCloseAll();
  if (!img) return;
  Overlay* o = CreateOverlay(hostMonitor, std::move(img), SNIP_LONGEDIT, false, true, nullptr);
  if (!o) return;
  o->sel = RcMake(0, 0, o->imgW, o->imgH);
  SetForegroundWindow(o->hwnd);
  SetFocus(o->hwnd);
  SetWindowPos(o->hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
  Present(*o);
}
