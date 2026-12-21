// 剪影 Windows 原生版（Win32 + GDI+，无第三方运行时）
#pragma once
#ifndef UNICODE
#define UNICODE
#define _UNICODE
#endif
#include <windows.h>
#include <windowsx.h>
#include <gdiplus.h>
#include <commctrl.h>
#include <shlobj.h>
#include <shellapi.h>
#include <string>
#include <vector>
#include <memory>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>

#define APP_NAME L"剪影"
#define APP_VERSION L"3.3.0"
#define APP_TITLE L"剪影"
#define APP_CLASS_HOST L"JianyingHostWnd"
#define WM_APP_TRAY (WM_APP + 1)
#define WM_APP_OCR_DONE (WM_APP + 3)
#define WM_APP_CUSTOM_SIZE_DONE (WM_APP + 4)
#define WM_APP_CLOSE_SNIPS (WM_APP + 5)
#define WM_APP_START_LONG (WM_APP + 6)
#define WM_APP_SAVE_SNIP (WM_APP + 7)
#define TIMER_DELAY_SNIP 1
#define TIMER_CUSTOM_SNIP 2
#define TIMER_LONG 3
#define HOTKEY_SNIP 1
#define HOTKEY_PIN 2
#define HOTKEY_LONG_ESC 3
#define HOTKEY_LONG_ENTER 4
#define HOTKEY_SNIP_ESC 5
#define TRAY_ICON_ID 1

enum Tool {
  T_SELECT = 0, T_RECT, T_ROUNDRECT, T_ELLIPSE, T_ARROW, T_DARROW, T_LINE, T_POLYLINE,
  T_PEN, T_HIGHLIGHT, T_MOSAIC, T_BLUR, T_TEXT, T_NUMBER, T_MAGNIFIER, T_ERASER, T_COUNT
};
enum { DASH_SOLID = 0, DASH_DASHED, DASH_DOTTED };
enum { ARROW_CLASSIC = 0, ARROW_TAPER, ARROW_THICK };
enum SnipMode { SNIP_NORMAL = 0, SNIP_WHITEBOARD = 1, SNIP_CLEARBOARD = 2, SNIP_LONGEDIT = 3 };

struct Shape {
  int tool = T_RECT;
  POINT start{ 0, 0 };
  POINT end{ 0, 0 };
  std::vector<POINT> pts;
  int colorIndex = 0;
  float width = 3; // DIP 粗细（1/2/3/5/8）
  std::wstring text;
  int dash = DASH_SOLID;
  int arrowStyle = ARROW_CLASSIC;
  int number = 1;
};

struct Prefs {
  bool loupe = true;
  bool history = true;
  bool pinShadow = true;
  int mosaicBlock = 8;
  int blurRadius = 10;
  int lastX = 0, lastY = 0, lastW = 0, lastH = 0;
  bool trayHintShown = false;
};

struct OcrResult {
  bool ok = false;
  std::wstring text;
  std::wstring error;
};

// ─────────── 全局 ───────────
extern HINSTANCE g_hInst;
extern HWND g_hostWnd;
extern Prefs g_prefs;
extern std::unique_ptr<Gdiplus::Bitmap> g_lastImage;
extern const COLORREF kPaletteRGB[7];

// ─────────── 几何辅助 ───────────
inline int RcW(const RECT& r) { return r.right - r.left; }
inline int RcH(const RECT& r) { return r.bottom - r.top; }
inline RECT RcMake(int x, int y, int w, int h) { RECT r{ x, y, x + w, y + h }; return r; }
inline bool RcHasArea(const RECT& r) { return r.right > r.left && r.bottom > r.top; }
inline bool RcContains(const RECT& r, int x, int y) { return x >= r.left && x < r.right && y >= r.top && y < r.bottom; }
inline RECT RcNorm(POINT a, POINT b) {
  RECT r{ std::min(a.x, b.x), std::min(a.y, b.y), std::max(a.x, b.x), std::max(a.y, b.y) };
  return r;
}
inline RECT RcIntersect(const RECT& a, const RECT& b) {
  RECT r{ std::max(a.left, b.left), std::max(a.top, b.top), std::min(a.right, b.right), std::min(a.bottom, b.bottom) };
  if (r.right < r.left) r.right = r.left;
  if (r.bottom < r.top) r.bottom = r.top;
  return r;
}
inline RECT RcInset(const RECT& r, int d) { return RECT{ r.left + d, r.top + d, r.right - d, r.bottom - d }; }
inline void RcOffset(RECT& r, int dx, int dy) { r.left += dx; r.right += dx; r.top += dy; r.bottom += dy; }
inline POINT PtMake(int x, int y) { POINT p{ x, y }; return p; }

// ─────────── 通用 ───────────
float DpiScale(HWND hwnd);
int ScaleI(int v, float s);
std::wstring Format(const wchar_t* fmt, ...);
std::wstring TimestampTag();
std::wstring AppDataDir();
std::wstring HistoryDir();
void LoadPrefs();
void SavePrefs();
void EnsureDir(const std::wstring& dir);
void TrayNotify(const wchar_t* title, const wchar_t* msg);
void RequestRegionSnip(const RECT& r, int delayMs);
void SetLastImage(Gdiplus::Bitmap* bmp);
std::wstring Utf8ToWide(const std::string& s);
std::string WideToUtf8(const std::wstring& s);
std::wstring Trim(const std::wstring& s);
std::wstring GetWindowTextStr(HWND hwnd);

// ─────────── 图像 / 剪贴板 ───────────
std::unique_ptr<Gdiplus::Bitmap> CaptureScreenRect(const RECT& r);
std::unique_ptr<Gdiplus::Bitmap> CloneBitmap(Gdiplus::Bitmap* b);
std::unique_ptr<Gdiplus::Bitmap> CropBitmap(Gdiplus::Bitmap* b, const RECT& r);
std::vector<uint8_t> BitmapToPixels(Gdiplus::Bitmap* b, int* outW = nullptr, int* outH = nullptr);
std::unique_ptr<Gdiplus::Bitmap> BitmapFromPixels(const uint8_t* px, int w, int h);
bool SavePng(Gdiplus::Bitmap* bmp, const std::wstring& path);
bool SavePngMemory(Gdiplus::Bitmap* bmp, std::vector<uint8_t>& out);
std::unique_ptr<Gdiplus::Bitmap> LoadBitmapFromMemory(const uint8_t* data, size_t size);
std::unique_ptr<Gdiplus::Bitmap> LoadBitmapFromFile(const std::wstring& path);
bool CopyBitmapToClipboard(Gdiplus::Bitmap* bmp);
std::unique_ptr<Gdiplus::Bitmap> ClipboardImage();
bool CopyTextToClipboard(const std::wstring& text);
std::wstring ClipboardText();
bool SavePngDialog(HWND owner, Gdiplus::Bitmap* bmp, const std::wstring& defaultName, std::wstring* savedPath = nullptr);
std::unique_ptr<Gdiplus::Bitmap> MakeMosaicLayer(Gdiplus::Bitmap* base, int block);
std::unique_ptr<Gdiplus::Bitmap> MakeBlurLayer(Gdiplus::Bitmap* base, int radius);
bool SaveHistory(Gdiplus::Bitmap* bmp, const wchar_t* prefix);

// ─────────── 贴图 ───────────
void PinsRegisterClass();
void PinsCreateFromBitmap(Gdiplus::Bitmap* src, bool centerCursor = true);
void PinsCreateText(const std::wstring& text);
bool PinClipboard();
bool PinLast();
void PinsShowAll();
void PinsHideAll();
void PinsCloseAll();

// ─────────── 截图覆盖层 ───────────
void SnipRegisterClass();
bool SnipStart(int mode = SNIP_NORMAL, bool autoLong = false, const RECT* region = nullptr);
void SnipStartRegion(const RECT& region);
bool SnipActive();
void SnipCloseAll();
void SnipEditLong(std::unique_ptr<Gdiplus::Bitmap> img, const RECT& hostMonitor);
bool SnipHandleHostMessage(UINT msg, WPARAM wp, LPARAM lp);
void SnipHandleHotkey(int id);

// ─────────── 长截屏 ───────────
void LongRegisterClass();
bool LongStart(const RECT& region);
void LongCancel();
void LongFinish();
bool LongActive();
void LongTick();
void LongHandleHotkey(int id);
void LongCleanup();

// ─────────── OCR ───────────
void OcrRecognizeAsync(Gdiplus::Bitmap* bmp);
void OcrOnDone(OcrResult* res);

// ─────────── 窗口：首选项 / 自定义尺寸 / OCR 结果 ───────────
void UiRegisterClasses();
void ShowPrefs(int tab = -1);
void ShowCustomSizeDialog();
void ShowOcrWindow(const std::wstring& text, const std::wstring& error, bool copied);
void ShowPinTextFromClipboard();
