// 剪影 Windows 原生版：首选项（含使用说明）、自定义尺寸对话框、OCR 结果窗口
#include "app.h"
#include <cstdio>

using namespace Gdiplus;

const wchar_t* kGuideText =
  L"怎么截屏\r\n"
  L"· 按 F1 或左键点击托盘图标，屏幕变暗后按住左键拖拽框选区域，松开进入标注。拖拽时按 Shift 为正方形，按 Alt 以起点为中心。\r\n"
  L"· 托盘右键菜单还有：重复上一次区域、活动窗口截屏、延时 3 秒、自定义尺寸、长截屏、白板 / 透明白板。\r\n"
  L"· 选区阶段放大镜显示像素颜色：按 C 复制颜色值，按 Shift 切换 HEX / RGB。\r\n"
  L"\r\n"
  L"标注时的按键\r\n"
  L"· 工具切换：V 选择 · R 矩形 · U 圆角矩形 · O 椭圆 · A 箭头 · D 双箭头 · L 直线 · P 折线 · B 画笔 · H 荧光笔 · M 马赛克 · F 模糊 · T 文字 · N 序号 · G 放大镜 · E 橡皮擦。\r\n"
  L"· 粗细 / 撤销：数字 1–5 切换线条粗细；Ctrl+Z 撤销，Ctrl+Shift+Z 或 Ctrl+Y 重做；Delete 删除选中图形，未选中时 Backspace 撤销上一步。\r\n"
  L"· 完成：Enter 或 Ctrl+C 复制并关闭；Ctrl+S 保存 PNG；Ctrl+T 贴到屏幕上；Esc 或 Ctrl+W 取消。\r\n"
  L"· 文字 / 选择：文字工具点击输入，Enter 确认、Esc 取消；选择工具可拖动图形，双击文字可重新编辑；放大镜工具滚轮调倍率。\r\n"
  L"\r\n"
  L"长截屏与贴图\r\n"
  L"· 长截屏：工具栏点「长截屏」或托盘菜单选「长截屏」，框选后滚动页面自动拼接；拖上下蓝色手柄可调高度；Enter 完成，Esc 取消。完成后自动复制并进入标注界面。\r\n"
  L"· 贴图：按 F3 把剪贴板内容贴成悬浮图（图片直接贴，文字生成文字卡片）；Ctrl+T 贴当前截图。\r\n"
  L"· 贴图操作：拖动移动，拖边缘或四角缩放，双击或 Esc 关闭；Alt+滚轮调透明度，Ctrl+滚轮缩放；右键可复制、另存为 PNG、旋转、翻转、灰度或关闭全部。\r\n"
  L"\r\n"
  L"数据与隐私\r\n"
  L"· 截图历史保存在 %USERPROFILE%\\.剪影\\history（可在「关于」页打开）。所有数据只保存在本机，不联网、不上传；OCR 使用 Windows 内置离线识别。\r\n";

static Font* UiFont(float px, int style = FontStyleRegular) {
  static FontFamily* family = nullptr;
  if (!family) {
    family = new FontFamily(L"Microsoft YaHei UI");
    if (family->GetLastStatus() != Ok) { delete family; family = new FontFamily(L"Segoe UI"); }
  }
  return new Font(family, px, style, UnitPixel);
}
static void UiText(Graphics& g, const std::wstring& t, float x, float y, float px, Color col, int style = FontStyleRegular) {
  Font* f = UiFont(px, style);
  SolidBrush br(col);
  StringFormat sf;
  sf.SetFormatFlags(StringFormatFlagsNoWrap | StringFormatFlagsNoClip);
  g.DrawString(t.c_str(), -1, f, PointF(x, y), &sf, &br);
  delete f;
}
static void UiCard(Graphics& g, const RECT& r, float rad, Brush* fill, Pen* border) {
  GraphicsPath p;
  float x = (float)r.left, y = (float)r.top, w = (float)RcW(r), h = (float)RcH(r);
  p.AddArc(x, y, rad * 2, rad * 2, 180, 90);
  p.AddArc(x + w - rad * 2, y, rad * 2, rad * 2, 270, 90);
  p.AddArc(x + w - rad * 2, y + h - rad * 2, rad * 2, rad * 2, 0, 90);
  p.AddArc(x, y + h - rad * 2, rad * 2, rad * 2, 90, 90);
  p.CloseFigure();
  if (fill) g.FillPath(fill, &p);
  if (border) g.DrawPath(border, &p);
}
static void UiRoundFill(Graphics& g, const RECT& r, float rad, Brush* fill) { UiCard(g, r, rad, fill, nullptr); }

// ─────────── 首选项 ───────────
struct PrefsWin {
  HWND hwnd = nullptr;
  int tab = 0;
  float s = 1.0f;
  HFONT font = nullptr, fontBold = nullptr, fontSmall = nullptr;
  HBRUSH whiteBrush = nullptr;
  HICON icon = nullptr;
  RECT tabRects[5] = {};
  RECT cardMosaic = {}, cardBlur = {};
  RECT editGuide = {};
  std::vector<HWND> ctrls[5];
};
static PrefsWin* g_pw = nullptr;
static const wchar_t* kPrefsClass = L"JianyingPrefsWnd";
static const wchar_t* kCustomClass = L"JianyingCustomSizeWnd";
static const wchar_t* kOcrClass = L"JianyingOcrWnd";

static const wchar_t* kTabNames[5] = { L"通用", L"截屏", L"贴图", L"使用说明", L"关于" };

static HFONT MakeFont(float px, float s, bool bold = false) {
  return CreateFontW(-(int)lround(px * s), 0, 0, 0, bold ? FW_BOLD : FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
    OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Microsoft YaHei UI");
}

static void PrefsSelectTab(PrefsWin* p, int tab) {
  if (!p) return;
  p->tab = std::max(0, std::min(4, tab));
  for (int i = 0; i < 5; i++) {
    for (HWND h : p->ctrls[i]) ShowWindow(h, i == p->tab ? SW_SHOW : SW_HIDE);
  }
  InvalidateRect(p->hwnd, nullptr, TRUE);
}

static void PrefsLayout(PrefsWin* p) {
  RECT rc;
  GetClientRect(p->hwnd, &rc);
  float s = p->s;
  int x = ScaleI(172, s), w = RcW(rc) - x - ScaleI(24, s);
  // 通用
  if (p->ctrls[0].size() >= 2) {
    MoveWindow(p->ctrls[0][0], x + ScaleI(14, s), ScaleI(244, s), w - ScaleI(28, s), ScaleI(26, s), TRUE);
    MoveWindow(p->ctrls[0][1], x + ScaleI(14, s), ScaleI(276, s), w - ScaleI(28, s), ScaleI(26, s), TRUE);
  }
  // 截屏
  p->cardMosaic = RcMake(x, ScaleI(108, s), w, ScaleI(30, s));
  p->cardBlur = RcMake(x, ScaleI(184, s), w, ScaleI(30, s));
  if (p->ctrls[1].size() >= 2) {
    MoveWindow(p->ctrls[1][0], x + ScaleI(16, s), ScaleI(108, s), w - ScaleI(32, s), ScaleI(30, s), TRUE);
    MoveWindow(p->ctrls[1][1], x + ScaleI(16, s), ScaleI(184, s), w - ScaleI(32, s), ScaleI(30, s), TRUE);
  }
  // 贴图
  if (!p->ctrls[2].empty()) {
    MoveWindow(p->ctrls[2][0], x + ScaleI(14, s), ScaleI(98, s), w - ScaleI(28, s), ScaleI(26, s), TRUE);
  }
  // 使用说明
  p->editGuide = RcMake(x, ScaleI(58, s), w, RcH(rc) - ScaleI(58 + 18, s));
  if (!p->ctrls[3].empty()) {
    MoveWindow(p->ctrls[3][0], p->editGuide.left, p->editGuide.top, RcW(p->editGuide), RcH(p->editGuide), TRUE);
  }
  // 关于
  if (!p->ctrls[4].empty()) {
    MoveWindow(p->ctrls[4][0], x + w - ScaleI(116, s), ScaleI(352, s), ScaleI(96, s), ScaleI(30, s), TRUE);
  }
}

static LRESULT CALLBACK PrefsProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
  PrefsWin* p = (PrefsWin*)GetWindowLongPtrW(hwnd, GWLP_USERDATA);
  if (msg == WM_NCCREATE) {
    CREATESTRUCTW* cs = (CREATESTRUCTW*)lp;
    p = (PrefsWin*)cs->lpCreateParams;
    SetWindowLongPtrW(hwnd, GWLP_USERDATA, (LONG_PTR)p);
    p->hwnd = hwnd;
    return TRUE;
  }
  if (!p) return DefWindowProcW(hwnd, msg, wp, lp);
  switch (msg) {
    case WM_ERASEBKGND: return 1;
    case WM_CTLCOLORSTATIC: {
      HDC hdc = (HDC)wp;
      SetBkMode(hdc, TRANSPARENT);
      HWND c = (HWND)lp;
      // 说明页的多行 EDIT 也发送 WM_CTLCOLORSTATIC
      if (c == (p->ctrls[3].empty() ? nullptr : p->ctrls[3][0])) {
        SetBkColor(hdc, RGB(255, 255, 255));
        SetTextColor(hdc, RGB(45, 52, 64));
        return (LRESULT)p->whiteBrush;
      }
      return (LRESULT)p->whiteBrush;
    }
    case WM_CTLCOLORBTN: {
      HDC hdc = (HDC)wp;
      SetBkMode(hdc, TRANSPARENT);
      return (LRESULT)p->whiteBrush;
    }
    case WM_PAINT: {
      PAINTSTRUCT ps;
      HDC hdc = BeginPaint(hwnd, &ps);
      RECT rc;
      GetClientRect(hwnd, &rc);
      float s = p->s;
      Graphics g(hdc);
      g.SetSmoothingMode(SmoothingModeAntiAlias);
      g.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);
      SolidBrush bg(Color(255, 245, 246, 248));
      g.FillRectangle(&bg, 0, 0, RcW(rc), RcH(rc));
      // 侧栏
      int sideW = ScaleI(148, s);
      SolidBrush sideBg(Color(255, 238, 240, 244));
      g.FillRectangle(&sideBg, 0, 0, sideW, RcH(rc));
      Pen sideLine(Color(255, 223, 227, 234), 1.0f);
      g.DrawLine(&sideLine, (float)sideW, 0.0f, (float)sideW, (float)RcH(rc));
      if (p->icon) {
        int isz = ScaleI(34, s);
        DrawIconEx(hdc, ScaleI(18, s), ScaleI(18, s), p->icon, isz, isz, 0, nullptr, DI_NORMAL);
      }
      UiText(g, L"剪影", (float)ScaleI(60, s), (float)ScaleI(15, s), 16 * s, Color(255, 34, 38, 46), FontStyleBold);
      UiText(g, L"Windows 原生版", (float)ScaleI(60, s), (float)ScaleI(40, s), 10.5f * s, Color(255, 124, 133, 148));
      Color ink(255, 60, 67, 80), white(255, 255, 255, 255);
      for (int i = 0; i < 5; i++) {
        p->tabRects[i] = RcMake(ScaleI(10, s), ScaleI(86 + i * 38, s), ScaleI(128, s), ScaleI(34, s));
        if (i == p->tab) {
          SolidBrush blue(Color(255, 47, 124, 246));
          UiRoundFill(g, p->tabRects[i], 8 * s, &blue);
        }
        UiText(g, kTabNames[i], (float)(p->tabRects[i].left + ScaleI(12, s)), (float)(p->tabRects[i].top + ScaleI(7, s)), 13.5f * s, i == p->tab ? white : ink, i == p->tab ? FontStyleBold : FontStyleRegular);
      }
      UiText(g, L"所有数据仅保存在本机", (float)ScaleI(16, s), (float)(RcH(rc) - ScaleI(28, s)), 10.5f * s, Color(255, 147, 155, 170));

      int x = ScaleI(172, s), w = RcW(rc) - x - ScaleI(24, s);
      UiText(g, kTabNames[p->tab], (float)x, (float)ScaleI(16, s), 19 * s, Color(255, 34, 38, 46), FontStyleBold);
      SolidBrush cardFill(Color(255, 255, 255, 255));
      Pen cardBorder(Color(255, 226, 230, 237), std::max(1.0f, s));
      Color dark(255, 31, 36, 44), body(255, 74, 83, 98), muted(255, 123, 132, 147), accent(255, 47, 124, 246);
      auto card = [&](int y, int h) { RECT r = RcMake(x, y, w, h); UiCard(g, r, 12 * s, &cardFill, &cardBorder); return r; };

      if (p->tab == 0) {
        RECT c1 = card(ScaleI(60, s), ScaleI(132, s));
        UiText(g, L"全局热键", (float)(c1.left + ScaleI(16, s)), (float)(c1.top + ScaleI(12, s)), 13.5f * s, dark, FontStyleBold);
        UiText(g, L"F1    截屏", (float)(c1.left + ScaleI(16, s)), (float)(c1.top + ScaleI(42, s)), 13 * s, body);
        UiText(g, L"F3    将剪贴板内容贴为悬浮图", (float)(c1.left + ScaleI(16, s)), (float)(c1.top + ScaleI(68, s)), 13 * s, body);
        UiText(g, L"全局热键在剪影运行期间始终生效（包括其他程序在前台时）。", (float)(c1.left + ScaleI(16, s)), (float)(c1.top + ScaleI(98, s)), 11.5f * s, muted);
        RECT c2 = card(ScaleI(204, s), ScaleI(118, s));
        UiText(g, L"截屏辅助", (float)(c2.left + ScaleI(16, s)), (float)(c2.top + ScaleI(12, s)), 13.5f * s, dark, FontStyleBold);
        UiText(g, L"修改立即生效并自动保存。剪影常驻系统托盘：", (float)x, (float)ScaleI(340, s), 12 * s, muted);
        UiText(g, L"左键点击托盘图标开始截屏，右键打开完整菜单。", (float)x, (float)ScaleI(360, s), 12 * s, muted);
      } else if (p->tab == 1) {
        RECT c1 = card(ScaleI(60, s), ScaleI(192, s));
        UiText(g, L"马赛克块大小（像素）", (float)(c1.left + ScaleI(16, s)), (float)(c1.top + ScaleI(12, s)), 13.5f * s, dark, FontStyleBold);
        UiText(g, std::to_wstring(g_prefs.mosaicBlock), (float)(c1.right - ScaleI(52, s)), (float)(c1.top + ScaleI(12, s)), 13.5f * s, accent, FontStyleBold);
        UiText(g, L"模糊强度（半径像素）", (float)(c1.left + ScaleI(16, s)), (float)(c1.top + ScaleI(88, s)), 13.5f * s, dark, FontStyleBold);
        UiText(g, std::to_wstring(g_prefs.blurRadius), (float)(c1.right - ScaleI(52, s)), (float)(c1.top + ScaleI(88, s)), 13.5f * s, accent, FontStyleBold);
        UiText(g, L"马赛克和模糊直接作用于截图原图，屏幕预览与导出结果一致。", (float)(c1.left + ScaleI(16, s)), (float)(c1.top + ScaleI(158, s)), 11.5f * s, muted);
        RECT c2 = card(ScaleI(264, s), ScaleI(196, s));
        UiText(g, L"工具快捷键", (float)(c2.left + ScaleI(16, s)), (float)(c2.top + ScaleI(12, s)), 13.5f * s, dark, FontStyleBold);
        const wchar_t* keys[16] = { L"V  选择", L"R  矩形", L"U  圆角矩形", L"O  椭圆", L"A  箭头", L"D  双箭头", L"L  直线", L"P  折线",
          L"B  画笔", L"H  荧光笔", L"M  马赛克", L"F  模糊", L"T  文字", L"N  序号", L"G  放大镜", L"E  橡皮擦" };
        int colW = (w - ScaleI(48, s)) / 2;
        for (int i = 0; i < 16; i++) {
          int col = i % 2, row = i / 2;
          UiText(g, keys[i], (float)(c2.left + ScaleI(16, s) + col * colW), (float)(c2.top + ScaleI(40, s) + row * ScaleI(19, s)), 12 * s, body);
        }
        UiText(g, L"Ctrl+Z 撤销 · Ctrl+Shift+Z 重做 · 1–5 切换线条粗细", (float)x, (float)ScaleI(472, s), 12 * s, muted);
        UiText(g, L"Enter / Ctrl+C 复制并关闭 · Ctrl+S 保存 · Ctrl+T 贴图 · Esc 取消", (float)x, (float)ScaleI(492, s), 12 * s, muted);
      } else if (p->tab == 2) {
        card(ScaleI(60, s), ScaleI(72, s));
        RECT c2 = card(ScaleI(144, s), ScaleI(238, s));
        UiText(g, L"操作方式", (float)(c2.left + ScaleI(16, s)), (float)(c2.top + ScaleI(12, s)), 13.5f * s, dark, FontStyleBold);
        const wchar_t* lines[5] = {
          L"· 双击贴图关闭，Esc 关闭；拖动贴图可移动，拖动边缘或四角可调整大小。",
          L"· Alt + 滚轮调节透明度，Ctrl + 滚轮缩放，Ctrl+C 复制，Ctrl+S 另存为 PNG。",
          L"· 右键贴图可复制、另存为 PNG、顺时针旋转 90°、水平翻转、灰度或关闭全部贴图。",
          L"· 托盘菜单「贴图（剪贴板）」F3：剪贴板是图片就直接贴图，是文字就生成深色文字卡片。",
          L"· 贴图窗口始终置顶，切换窗口不会隐藏。"
        };
        for (int i = 0; i < 5; i++) UiText(g, lines[i], (float)(c2.left + ScaleI(16, s)), (float)(c2.top + ScaleI(44, s) + i * ScaleI(32, s)), 12 * s, body);
      } else if (p->tab == 4) {
        RECT c1 = card(ScaleI(60, s), ScaleI(118, s));
        if (p->icon) {
          int isz = ScaleI(64, s);
          DrawIconEx(hdc, c1.left + ScaleI(18, s), c1.top + ScaleI(26, s), p->icon, isz, isz, 0, nullptr, DI_NORMAL);
        }
        UiText(g, L"剪影", (float)(c1.left + ScaleI(98, s)), (float)(c1.top + ScaleI(20, s)), 22 * s, dark, FontStyleBold);
        UiText(g, L"版本 3.3.0 · Windows 原生版", (float)(c1.left + ScaleI(98, s)), (float)(c1.top + ScaleI(56, s)), 12.5f * s, body);
        UiText(g, L"本地截图、标注、贴图与长截屏工具 · 单文件原生程序", (float)(c1.left + ScaleI(98, s)), (float)(c1.top + ScaleI(80, s)), 12 * s, muted);
        RECT c2 = card(ScaleI(192, s), ScaleI(132, s));
        UiText(g, L"隐私与离线", (float)(c2.left + ScaleI(16, s)), (float)(c2.top + ScaleI(12, s)), 13.5f * s, dark, FontStyleBold);
        UiText(g, L"所有截图与历史记录只保存在本机，不联网、不上传。", (float)(c2.left + ScaleI(16, s)), (float)(c2.top + ScaleI(42, s)), 12 * s, body);
        UiText(g, L"文字识别使用 Windows 内置离线 OCR，不随安装包携带模型；", (float)(c2.left + ScaleI(16, s)), (float)(c2.top + ScaleI(64, s)), 12 * s, body);
        UiText(g, L"识别结果只会写入本机剪贴板。", (float)(c2.left + ScaleI(16, s)), (float)(c2.top + ScaleI(86, s)), 12 * s, body);
        RECT c3 = card(ScaleI(338, s), ScaleI(84, s));
        UiText(g, L"历史记录位置", (float)(c3.left + ScaleI(16, s)), (float)(c3.top + ScaleI(12, s)), 13.5f * s, dark, FontStyleBold);
        UiText(g, HistoryDir(), (float)(c3.left + ScaleI(16, s)), (float)(c3.top + ScaleI(46, s)), 11.5f * s, body);
      }
      EndPaint(hwnd, &ps);
      return 0;
    }
    case WM_LBUTTONDOWN: {
      POINT cp{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
      for (int i = 0; i < 5; i++) {
        if (RcContains(p->tabRects[i], cp.x, cp.y)) { PrefsSelectTab(p, i); break; }
      }
      return 0;
    }
    case WM_HSCROLL: {
      HWND tb = (HWND)lp;
      if (!tb) break;
      int pos = (int)SendMessageW(tb, TBM_GETPOS, 0, 0);
      if (!p->ctrls[1].empty() && tb == p->ctrls[1][0]) { g_prefs.mosaicBlock = std::max(4, std::min(24, pos)); SavePrefs(); InvalidateRect(hwnd, nullptr, FALSE); }
      else if (p->ctrls[1].size() > 1 && tb == p->ctrls[1][1]) { g_prefs.blurRadius = std::max(4, std::min(24, pos)); SavePrefs(); InvalidateRect(hwnd, nullptr, FALSE); }
      return 0;
    }
    case WM_COMMAND: {
      int id = LOWORD(wp), code = HIWORD(wp);
      if (code == BN_CLICKED) {
        if (id == 201) { g_prefs.loupe = SendDlgItemMessageW(hwnd, 201, BM_GETCHECK, 0, 0) == BST_CHECKED; SavePrefs(); }
        else if (id == 202) { g_prefs.history = SendDlgItemMessageW(hwnd, 202, BM_GETCHECK, 0, 0) == BST_CHECKED; SavePrefs(); }
        else if (id == 203) { g_prefs.pinShadow = SendDlgItemMessageW(hwnd, 203, BM_GETCHECK, 0, 0) == BST_CHECKED; SavePrefs(); }
        else if (id == 230) { ShellExecuteW(hwnd, L"open", HistoryDir().c_str(), nullptr, nullptr, SW_SHOWNORMAL); }
      }
      return 0;
    }
    case WM_CLOSE: DestroyWindow(hwnd); return 0;
    case WM_NCDESTROY:
      if (g_pw == p) g_pw = nullptr;
      if (p->font) DeleteObject(p->font);
      if (p->fontBold) DeleteObject(p->fontBold);
      if (p->fontSmall) DeleteObject(p->fontSmall);
      if (p->whiteBrush) DeleteObject(p->whiteBrush);
      delete p;
      return 0;
  }
  return DefWindowProcW(hwnd, msg, wp, lp);
}

void ShowPrefs(int tab) {
  if (g_pw && IsWindow(g_pw->hwnd)) {
    if (tab >= 0) PrefsSelectTab(g_pw, tab);
    ShowWindow(g_pw->hwnd, SW_SHOW);
    SetForegroundWindow(g_pw->hwnd);
    return;
  }
  auto* p = new PrefsWin();
  p->s = 1.0f;
  DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU;
  DWORD ex = WS_EX_APPWINDOW;
  RECT wr = { 0, 0, ScaleI(580, p->s), ScaleI(590, p->s) };
  AdjustWindowRectEx(&wr, style, FALSE, ex);
  p->s = 1.0f;
  POINT cur;
  GetCursorPos(&cur);
  HMONITOR mon = MonitorFromPoint(cur, MONITOR_DEFAULTTONEAREST);
  float ms = 1.0f;
  {
    typedef HRESULT(WINAPI* GetDpiForMonitorFn)(HMONITOR, int, UINT*, UINT*);
    HMODULE sh = LoadLibraryW(L"shcore.dll");
    auto fn = sh ? (GetDpiForMonitorFn)GetProcAddress(sh, "GetDpiForMonitor") : nullptr;
    UINT dx = 96, dy = 96;
    if (fn && SUCCEEDED(fn(mon, 0, &dx, &dy)) && dx) ms = dx / 96.0f;
  }
  p->s = ms;
  wr = { 0, 0, ScaleI(580, ms), ScaleI(590, ms) };
  AdjustWindowRectEx(&wr, style, FALSE, ex);
  MONITORINFO mi = { sizeof(mi) };
  GetMonitorInfoW(mon, &mi);
  int W = RcW(wr), H = RcH(wr);
  int x = mi.rcWork.left + (RcW(mi.rcWork) - W) / 2, y = mi.rcWork.top + (RcH(mi.rcWork) - H) / 2;
  HWND hwnd = CreateWindowExW(ex, kPrefsClass, L"剪影 首选项", style, x, y, W, H, nullptr, nullptr, g_hInst, p);
  if (!hwnd) { delete p; return; }
  g_pw = p;
  HICON ico = LoadIconW(g_hInst, MAKEINTRESOURCEW(1));
  SendMessageW(hwnd, WM_SETICON, ICON_SMALL, (LPARAM)ico);
  SendMessageW(hwnd, WM_SETICON, ICON_BIG, (LPARAM)ico);
  p->icon = (HICON)LoadImageW(g_hInst, MAKEINTRESOURCEW(1), IMAGE_ICON, ScaleI(34, ms), ScaleI(34, ms), LR_DEFAULTCOLOR);
  p->whiteBrush = CreateSolidBrush(RGB(255, 255, 255));
  p->font = MakeFont(12.5f, ms);
  p->fontBold = MakeFont(13.5f, ms, true);
  p->fontSmall = MakeFont(12.2f, ms);

  auto make = [&](int tabIdx, const wchar_t* cls, const wchar_t* text, DWORD st, DWORD exst, int id, int w, int h) {
    HWND c = CreateWindowExW(exst, cls, text, WS_CHILD | st, 0, 0, w, h, hwnd, (HMENU)(INT_PTR)id, g_hInst, nullptr);
    SendMessageW(c, WM_SETFONT, (WPARAM)p->font, TRUE);
    p->ctrls[tabIdx].push_back(c);
    return c;
  };
  make(0, L"BUTTON", L"截屏时显示像素放大镜（C 复制颜色，Shift 切 RGB/HEX）", BS_AUTOCHECKBOX, 0, 201, 300, 24);
  make(0, L"BUTTON", L"截图后自动保存历史截图到 .剪影\\history 目录", BS_AUTOCHECKBOX, 0, 202, 300, 24);
  SendDlgItemMessageW(hwnd, 201, BM_SETCHECK, g_prefs.loupe ? BST_CHECKED : BST_UNCHECKED, 0);
  SendDlgItemMessageW(hwnd, 202, BM_SETCHECK, g_prefs.history ? BST_CHECKED : BST_UNCHECKED, 0);

  HWND t1 = make(1, TRACKBAR_CLASSW, L"", TBS_HORZ | TBS_NOTICKS, 0, 210, 200, 28);
  SendMessageW(t1, TBM_SETRANGE, TRUE, MAKELPARAM(4, 24));
  SendMessageW(t1, TBM_SETPOS, TRUE, g_prefs.mosaicBlock);
  HWND t2 = make(1, TRACKBAR_CLASSW, L"", TBS_HORZ | TBS_NOTICKS, 0, 211, 200, 28);
  SendMessageW(t2, TBM_SETRANGE, TRUE, MAKELPARAM(4, 24));
  SendMessageW(t2, TBM_SETPOS, TRUE, g_prefs.blurRadius);

  make(2, L"BUTTON", L"贴图窗口显示阴影（新建贴图生效）", BS_AUTOCHECKBOX, 0, 203, 300, 24);
  SendDlgItemMessageW(hwnd, 203, BM_SETCHECK, g_prefs.pinShadow ? BST_CHECKED : BST_UNCHECKED, 0);

  HWND ed = make(3, L"EDIT", kGuideText, ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL | WS_VSCROLL, WS_EX_CLIENTEDGE, 220, 100, 100);
  SendMessageW(ed, WM_SETFONT, (WPARAM)p->fontSmall, TRUE);

  make(4, L"BUTTON", L"打开目录", BS_PUSHBUTTON, 0, 230, 90, 30);

  PrefsLayout(p);
  PrefsSelectTab(p, tab >= 0 ? tab : 0);
  ShowWindow(hwnd, SW_SHOW);
  SetForegroundWindow(hwnd);
}

// ─────────── 自定义尺寸对话框 ───────────
struct CustomWin { HWND hwnd = nullptr; float s = 1.0f; HFONT font = nullptr; HWND wEdit = nullptr, hEdit = nullptr; };
static CustomWin* g_cw = nullptr;

static LRESULT CALLBACK CustomEditSub(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR ref) {
  if (msg == WM_KEYDOWN) {
    HWND parent = GetParent(hwnd);
    if (wp == VK_RETURN) { SendMessageW(parent, WM_COMMAND, MAKEWPARAM(IDOK, BN_CLICKED), 0); return 0; }
    if (wp == VK_ESCAPE) { SendMessageW(parent, WM_COMMAND, MAKEWPARAM(IDCANCEL, BN_CLICKED), 0); return 0; }
  }
  if (msg == WM_CHAR && (wp == L'\r' || wp == L'\n' || wp == 27)) return 0;
  if (msg == WM_NCDESTROY) RemoveWindowSubclass(hwnd, CustomEditSub, id);
  return DefSubclassProc(hwnd, msg, wp, lp);
}

static LRESULT CALLBACK CustomProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
  CustomWin* c = (CustomWin*)GetWindowLongPtrW(hwnd, GWLP_USERDATA);
  if (msg == WM_NCCREATE) {
    c = (CustomWin*)((CREATESTRUCTW*)lp)->lpCreateParams;
    SetWindowLongPtrW(hwnd, GWLP_USERDATA, (LONG_PTR)c);
    c->hwnd = hwnd;
    return TRUE;
  }
  if (!c) return DefWindowProcW(hwnd, msg, wp, lp);
  switch (msg) {
    case WM_ERASEBKGND: return 1;
    case WM_CTLCOLORSTATIC: {
      HDC hdc = (HDC)wp;
      SetBkMode(hdc, TRANSPARENT);
      return (LRESULT)GetStockObject(NULL_BRUSH);
    }
    case WM_PAINT: {
      PAINTSTRUCT ps;
      HDC hdc = BeginPaint(hwnd, &ps);
      RECT rc;
      GetClientRect(hwnd, &rc);
      float s = c->s;
      Graphics g(hdc);
      SolidBrush bg(Color(255, 245, 246, 248));
      g.FillRectangle(&bg, 0, 0, RcW(rc), RcH(rc));
      UiText(g, L"以鼠标当前位置为中心，截取指定大小的区域：", 18 * s, 14 * s, 13 * s, Color(255, 77, 86, 101));
      UiText(g, L"宽度", 18 * s, 54 * s, 13 * s, Color(255, 57, 65, 79), FontStyleBold);
      UiText(g, L"像素", 102 * s, 56 * s, 12 * s, Color(255, 124, 133, 148));
      UiText(g, L"高度", 156 * s, 54 * s, 13 * s, Color(255, 57, 65, 79), FontStyleBold);
      UiText(g, L"像素", 240 * s, 56 * s, 12 * s, Color(255, 124, 133, 148));
      UiText(g, L"输入 20–10000 之间的整数，超出屏幕的部分会自动裁剪。", 18 * s, 98 * s, 11.5f * s, Color(255, 138, 147, 162));
      EndPaint(hwnd, &ps);
      return 0;
    }
    case WM_COMMAND: {
      int id = LOWORD(wp);
      if (id == IDOK) {
        wchar_t bw[32] = {}, bh[32] = {};
        GetWindowTextW(c->wEdit, bw, 32);
        GetWindowTextW(c->hEdit, bh, 32);
        int w = std::max(20, std::min(10000, _wtoi(bw) ? _wtoi(bw) : 800));
        int h = std::max(20, std::min(10000, _wtoi(bh) ? _wtoi(bh) : 500));
        POINT cur;
        GetCursorPos(&cur);
        RECT region = RcMake(cur.x - w / 2, cur.y - h / 2, w, h);
        DestroyWindow(hwnd);
        RequestRegionSnip(region, 260);
        return 0;
      }
      if (id == IDCANCEL) { DestroyWindow(hwnd); return 0; }
      return 0;
    }
    case WM_CLOSE: DestroyWindow(hwnd); return 0;
    case WM_NCDESTROY:
      if (g_cw == c) g_cw = nullptr;
      if (c->font) DeleteObject(c->font);
      delete c;
      return 0;
  }
  return DefWindowProcW(hwnd, msg, wp, lp);
}

void ShowCustomSizeDialog() {
  if (g_cw && IsWindow(g_cw->hwnd)) { SetForegroundWindow(g_cw->hwnd); return; }
  auto* c = new CustomWin();
  POINT cur;
  GetCursorPos(&cur);
  HMONITOR mon = MonitorFromPoint(cur, MONITOR_DEFAULTTONEAREST);
  float ms = 1.0f;
  {
    typedef HRESULT(WINAPI* GetDpiForMonitorFn)(HMONITOR, int, UINT*, UINT*);
    HMODULE sh = LoadLibraryW(L"shcore.dll");
    auto fn = sh ? (GetDpiForMonitorFn)GetProcAddress(sh, "GetDpiForMonitor") : nullptr;
    UINT dx = 96, dy = 96;
    if (fn && SUCCEEDED(fn(mon, 0, &dx, &dy)) && dx) ms = dx / 96.0f;
  }
  c->s = ms;
  DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU;
  RECT wr = { 0, 0, ScaleI(330, ms), ScaleI(190, ms) };
  AdjustWindowRectEx(&wr, style, FALSE, 0);
  MONITORINFO mi = { sizeof(mi) };
  GetMonitorInfoW(mon, &mi);
  int W = RcW(wr), H = RcH(wr);
  int x = mi.rcWork.left + (RcW(mi.rcWork) - W) / 2, y = mi.rcWork.top + (RcH(mi.rcWork) - H) / 2;
  HWND hwnd = CreateWindowExW(WS_EX_TOPMOST | WS_EX_APPWINDOW, kCustomClass, L"自定义尺寸截屏", style, x, y, W, H, nullptr, nullptr, g_hInst, c);
  if (!hwnd) { delete c; return; }
  g_cw = c;
  c->font = MakeFont(13, ms);
  auto mkEdit = [&](int id, const wchar_t* text, int x, int y, int w, int h) {
    HWND e = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", text, WS_CHILD | WS_VISIBLE | ES_NUMBER | ES_CENTER | ES_AUTOHSCROLL,
      x, y, w, h, hwnd, (HMENU)(INT_PTR)id, g_hInst, nullptr);
    SendMessageW(e, WM_SETFONT, (WPARAM)c->font, TRUE);
    SetWindowSubclass(e, CustomEditSub, 1, 0);
    return e;
  };
  c->wEdit = mkEdit(301, L"800", ScaleI(58, ms), ScaleI(50, ms), ScaleI(46, ms), ScaleI(26, ms));
  c->hEdit = mkEdit(302, L"500", ScaleI(194, ms), ScaleI(50, ms), ScaleI(46, ms), ScaleI(26, ms));
  auto mkBtn = [&](int id, const wchar_t* text, int x, int y, int w, int h, bool def) {
    HWND b = CreateWindowExW(0, L"BUTTON", text, WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON | (def ? BS_DEFPUSHBUTTON : 0),
      x, y, w, h, hwnd, (HMENU)(INT_PTR)id, g_hInst, nullptr);
    SendMessageW(b, WM_SETFONT, (WPARAM)c->font, TRUE);
    return b;
  };
  mkBtn(IDCANCEL, L"取消", ScaleI(178, ms), ScaleI(144, ms), ScaleI(62, ms), ScaleI(28, ms), false);
  mkBtn(IDOK, L"开始截屏", ScaleI(248, ms), ScaleI(144, ms), ScaleI(68, ms), ScaleI(28, ms), true);
  ShowWindow(hwnd, SW_SHOW);
  SetForegroundWindow(hwnd);
  SetFocus(c->wEdit);
  SendMessageW(c->wEdit, EM_SETSEL, 0, -1);
}

// ─────────── OCR 结果窗口 ───────────
struct OcrWin {
  HWND hwnd = nullptr;
  float s = 1.0f;
  HFONT font = nullptr, fontBig = nullptr, fontSmall = nullptr;
  HWND edit = nullptr, copyBtn = nullptr, closeBtn = nullptr;
  std::wstring text, error, subtitle;
  bool copied = false;
};
static OcrWin* g_ow = nullptr;

static void OcrLayout(OcrWin* w) {
  RECT rc;
  GetClientRect(w->hwnd, &rc);
  float s = w->s;
  int pad = ScaleI(20, s);
  int btnY = RcH(rc) - ScaleI(44, s);
  int btnH = ScaleI(30, s);
  MoveWindow(w->edit, pad, ScaleI(72, s), RcW(rc) - pad * 2, btnY - ScaleI(8, s) - ScaleI(72, s), TRUE);
  MoveWindow(w->copyBtn, RcW(rc) - pad - ScaleI(90, s) - ScaleI(72, s), btnY, ScaleI(90, s), btnH, TRUE);
  MoveWindow(w->closeBtn, RcW(rc) - pad - ScaleI(64, s), btnY, ScaleI(64, s), btnH, TRUE);
}

static LRESULT CALLBACK OcrProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
  OcrWin* w = (OcrWin*)GetWindowLongPtrW(hwnd, GWLP_USERDATA);
  if (msg == WM_NCCREATE) {
    w = (OcrWin*)((CREATESTRUCTW*)lp)->lpCreateParams;
    SetWindowLongPtrW(hwnd, GWLP_USERDATA, (LONG_PTR)w);
    w->hwnd = hwnd;
    return TRUE;
  }
  if (!w) return DefWindowProcW(hwnd, msg, wp, lp);
  switch (msg) {
    case WM_ERASEBKGND: return 1;
    case WM_CTLCOLORSTATIC: {
      HDC hdc = (HDC)wp;
      SetBkMode(hdc, TRANSPARENT);
      SetTextColor(hdc, RGB(45, 52, 64));
      return (LRESULT)GetStockObject(WHITE_BRUSH);
    }
    case WM_PAINT: {
      PAINTSTRUCT ps;
      HDC hdc = BeginPaint(hwnd, &ps);
      RECT rc;
      GetClientRect(hwnd, &rc);
      float s = w->s;
      Graphics g(hdc);
      SolidBrush bg(Color(255, 245, 246, 248));
      g.FillRectangle(&bg, 0, 0, RcW(rc), RcH(rc));
      UiText(g, L"文字识别结果", 20 * s, 12 * s, 17 * s, Color(255, 34, 38, 46), FontStyleBold);
      UiText(g, w->subtitle, 20 * s, 42 * s, 12 * s, Color(255, 122, 132, 148));
      EndPaint(hwnd, &ps);
      return 0;
    }
    case WM_SIZE:
      if (w->edit) OcrLayout(w);
      return 0;
    case WM_COMMAND: {
      int id = LOWORD(wp);
      if (id == 401) {
        std::wstring t = Trim(GetWindowTextStr(w->edit));
        if (!t.empty()) {
          CopyTextToClipboard(t);
          SetWindowTextW(w->copyBtn, L"已复制");
          SetTimer(hwnd, 5, 1200, nullptr);
        }
      } else if (id == 402) {
        DestroyWindow(hwnd);
      }
      return 0;
    }
    case WM_TIMER:
      if (wp == 5) { KillTimer(hwnd, 5); SetWindowTextW(w->copyBtn, L"复制文字"); }
      return 0;
    case WM_KEYDOWN:
      if (wp == VK_ESCAPE) DestroyWindow(hwnd);
      return 0;
    case WM_CLOSE: DestroyWindow(hwnd); return 0;
    case WM_NCDESTROY:
      if (g_ow == w) g_ow = nullptr;
      if (w->font) DeleteObject(w->font);
      if (w->fontBig) DeleteObject(w->fontBig);
      if (w->fontSmall) DeleteObject(w->fontSmall);
      delete w;
      return 0;
  }
  return DefWindowProcW(hwnd, msg, wp, lp);
}

static void OcrApplyContent(OcrWin* w) {
  std::wstring sub;
  if (!w->error.empty()) {
    sub = L"识别失败";
    w->text = L"";
    SetWindowTextW(w->edit, w->error.c_str());
  } else if (w->text.empty()) {
    sub = L"识别完成，但没有发现文字";
    SetWindowTextW(w->edit, L"未识别到文字");
  } else {
    sub = Format(L"识别完成 · 共 %d 个字符 · 已自动复制到剪贴板", (int)w->text.size());
    SetWindowTextW(w->edit, w->text.c_str());
  }
  w->subtitle = sub;
  EnableWindow(w->copyBtn, !w->text.empty());
  InvalidateRect(w->hwnd, nullptr, FALSE);
}

void ShowOcrWindow(const std::wstring& text, const std::wstring& error, bool copied) {
  if (!(g_ow && IsWindow(g_ow->hwnd))) {
    auto* w = new OcrWin();
    w->s = 1.0f;
    POINT cur;
    GetCursorPos(&cur);
    HMONITOR mon = MonitorFromPoint(cur, MONITOR_DEFAULTTONEAREST);
    float ms = 1.0f;
    {
      typedef HRESULT(WINAPI* GetDpiForMonitorFn)(HMONITOR, int, UINT*, UINT*);
      HMODULE sh = LoadLibraryW(L"shcore.dll");
      auto fn = sh ? (GetDpiForMonitorFn)GetProcAddress(sh, "GetDpiForMonitor") : nullptr;
      UINT dx = 96, dy = 96;
      if (fn && SUCCEEDED(fn(mon, 0, &dx, &dy)) && dx) ms = dx / 96.0f;
    }
    w->s = ms;
    DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_THICKFRAME | WS_MINIMIZEBOX | WS_MAXIMIZEBOX;
    RECT wr = { 0, 0, ScaleI(560, ms), ScaleI(460, ms) };
    AdjustWindowRectEx(&wr, style, FALSE, 0);
    MONITORINFO mi = { sizeof(mi) };
    GetMonitorInfoW(mon, &mi);
    int W = RcW(wr), H = RcH(wr);
    int x = mi.rcWork.left + (RcW(mi.rcWork) - W) / 2, y = mi.rcWork.top + (RcH(mi.rcWork) - H) / 2;
    HWND hwnd = CreateWindowExW(WS_EX_TOPMOST | WS_EX_APPWINDOW, kOcrClass, L"文字识别结果 - 剪影", style, x, y, W, H, nullptr, nullptr, g_hInst, w);
    if (!hwnd) { delete w; return; }
    g_ow = w;
    HICON ico = LoadIconW(g_hInst, MAKEINTRESOURCEW(1));
    SendMessageW(hwnd, WM_SETICON, ICON_SMALL, (LPARAM)ico);
    SendMessageW(hwnd, WM_SETICON, ICON_BIG, (LPARAM)ico);
    w->font = MakeFont(14, ms);
    w->fontBig = MakeFont(17, ms, true);
    w->fontSmall = MakeFont(12, ms);
    w->edit = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"", WS_CHILD | WS_VISIBLE | ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL | WS_VSCROLL,
      0, 0, 100, 100, hwnd, (HMENU)400, g_hInst, nullptr);
    SendMessageW(w->edit, WM_SETFONT, (WPARAM)w->font, TRUE);
    w->copyBtn = CreateWindowExW(0, L"BUTTON", L"复制文字", WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON, 0, 0, 90, 30, hwnd, (HMENU)401, g_hInst, nullptr);
    w->closeBtn = CreateWindowExW(0, L"BUTTON", L"关闭", WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON, 0, 0, 64, 30, hwnd, (HMENU)402, g_hInst, nullptr);
    SendMessageW(w->copyBtn, WM_SETFONT, (WPARAM)w->fontSmall, TRUE);
    SendMessageW(w->closeBtn, WM_SETFONT, (WPARAM)w->fontSmall, TRUE);
    OcrLayout(w);
    w->text = text; w->error = error; w->copied = copied;
    OcrApplyContent(w);
    ShowWindow(hwnd, SW_SHOW);
    SetForegroundWindow(hwnd);
    return;
  }
  g_ow->text = text; g_ow->error = error; g_ow->copied = copied;
  OcrApplyContent(g_ow);
  ShowWindow(g_ow->hwnd, SW_SHOW);
  SetForegroundWindow(g_ow->hwnd);
}

void UiRegisterClasses() {
  WNDCLASSEXW wc = {};
  wc.cbSize = sizeof(wc);
  wc.hInstance = g_hInst;
  wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
  wc.hIcon = LoadIconW(g_hInst, MAKEINTRESOURCEW(1));
  wc.hbrBackground = nullptr;

  wc.lpfnWndProc = PrefsProc;
  wc.lpszClassName = kPrefsClass;
  RegisterClassExW(&wc);

  wc.lpfnWndProc = CustomProc;
  wc.lpszClassName = kCustomClass;
  RegisterClassExW(&wc);

  wc.lpfnWndProc = OcrProc;
  wc.lpszClassName = kOcrClass;
  RegisterClassExW(&wc);
}
