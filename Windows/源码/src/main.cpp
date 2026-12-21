// 剪影 Windows 原生版：入口、托盘、全局热键、菜单、活动窗口枚举
#include "app.h"
#include <shellapi.h>
#include <dwmapi.h>
#include <objbase.h>

using namespace Gdiplus;

enum {
  CMD_SNIP = 101, CMD_SNIP_LAST, CMD_SNIP_ACTIVE, CMD_SNIP_DELAY, CMD_SNIP_SIZE, CMD_SNIP_LONG,
  CMD_WHITEBOARD, CMD_CLEARBOARD, CMD_PIN_CLIP, CMD_PIN_LAST, CMD_PINS_SHOW, CMD_PINS_HIDE,
  CMD_HISTORY, CMD_PREFS, CMD_ABOUT, CMD_QUIT
};

static RECT g_pendingRegion{};
static bool g_pendingValid = false;
static bool g_showSnipOnStart = false;
static bool g_longOnStart = false;
static int g_startMode = SNIP_NORMAL;
static int g_startPrefs = -1;
static std::wstring g_startPinText;
static bool g_startPinClip = false;
static bool g_startCustom = false;

void RequestRegionSnip(const RECT& r, int delayMs) {
  g_pendingRegion = r;
  g_pendingValid = true;
  SetTimer(g_hostWnd, TIMER_CUSTOM_SNIP, (UINT)std::max(1, delayMs), nullptr);
}

// ─────────── 活动窗口矩形（物理像素） ───────────
struct EnumCtx {
  DWORD selfPid;
  RECT rect{};
  bool found = false;
};

static BOOL CALLBACK EnumActiveProc(HWND h, LPARAM lp) {
  auto* ctx = (EnumCtx*)lp;
  if (ctx->found) return FALSE;
  if (!IsWindowVisible(h) || IsIconic(h)) return TRUE;
  int len = GetWindowTextLengthW(h);
  if (len <= 0) return TRUE;
  wchar_t cls[128] = {};
  GetClassNameW(h, cls, 128);
  static const wchar_t* skip[] = { L"Progman", L"WorkerW", L"Shell_TrayWnd", L"Shell_SecondaryTrayWnd",
    L"Windows.UI.Core.CoreWindow", L"ForegroundStaging", L"MultitaskingViewFrame", L"TaskListThumbnailWnd",
    L"XamlExplorerHostIslandWindow", L"DV2ControlHost", L"#32768" };
  for (auto* s : skip) if (wcscmp(cls, s) == 0) return TRUE;
  DWORD pid = 0;
  GetWindowThreadProcessId(h, &pid);
  if (pid == ctx->selfPid) return TRUE;
  LONG_PTR ex = GetWindowLongPtrW(h, GWL_EXSTYLE);
  if (ex & WS_EX_TOOLWINDOW) return TRUE;
  int cloaked = 0;
  if (SUCCEEDED(DwmGetWindowAttribute(h, 14, &cloaked, sizeof(cloaked))) && cloaked != 0) return TRUE;
  RECT r = {};
  if (FAILED(DwmGetWindowAttribute(h, 9, &r, sizeof(r)))) {
    if (!GetWindowRect(h, &r)) return TRUE;
  }
  int w = RcW(r), hh = RcH(r);
  if (w < 40 || hh < 40) return TRUE;
  wchar_t title[16] = {};
  GetWindowTextW(h, title, 16);
  if (title[0] == 0) return TRUE;
  ctx->rect = r;
  ctx->found = true;
  return FALSE;
}

static bool GetActiveWindowRect(RECT* out) {
  EnumCtx ctx;
  ctx.selfPid = GetCurrentProcessId();
  EnumWindows(EnumActiveProc, (LPARAM)&ctx);
  if (ctx.found && out) *out = ctx.rect;
  return ctx.found;
}

// ─────────── 托盘与菜单 ───────────
static void ExecuteMenuCmd(int cmd) {
  switch (cmd) {
    case CMD_SNIP: SnipStart(SNIP_NORMAL); break;
    case CMD_SNIP_LAST:
      if (g_prefs.lastW >= 4 && g_prefs.lastH >= 4) {
        RECT r = RcMake(g_prefs.lastX, g_prefs.lastY, g_prefs.lastW, g_prefs.lastH);
        SnipStartRegion(r);
      } else SnipStart(SNIP_NORMAL);
      break;
    case CMD_SNIP_ACTIVE: {
      RECT r;
      if (GetActiveWindowRect(&r)) SnipStartRegion(r); else SnipStart(SNIP_NORMAL);
      break;
    }
    case CMD_SNIP_DELAY: SetTimer(g_hostWnd, TIMER_DELAY_SNIP, 3000, nullptr); break;
    case CMD_SNIP_SIZE: ShowCustomSizeDialog(); break;
    case CMD_SNIP_LONG: SnipStart(SNIP_NORMAL, true); break;
    case CMD_WHITEBOARD: SnipStart(SNIP_WHITEBOARD); break;
    case CMD_CLEARBOARD: SnipStart(SNIP_CLEARBOARD); break;
    case CMD_PIN_CLIP:
      if (!PinClipboard()) TrayNotify(L"剪影", L"剪贴板里没有图片或文字");
      break;
    case CMD_PIN_LAST:
      if (!PinLast()) TrayNotify(L"剪影", L"还没有可贴图的截图");
      break;
    case CMD_PINS_SHOW: PinsShowAll(); break;
    case CMD_PINS_HIDE: PinsHideAll(); break;
    case CMD_HISTORY: ShellExecuteW(nullptr, L"open", HistoryDir().c_str(), nullptr, nullptr, SW_SHOWNORMAL); break;
    case CMD_PREFS: ShowPrefs(0); break;
    case CMD_ABOUT: ShowPrefs(4); break;
    case CMD_QUIT: DestroyWindow(g_hostWnd); break;
  }
}

static void ShowTrayMenu() {
  HMENU menu = CreatePopupMenu();
  AppendMenuW(menu, MF_STRING, CMD_SNIP, L"截屏\tF1");
  AppendMenuW(menu, MF_STRING, CMD_SNIP_LAST, L"重复上一次区域");
  AppendMenuW(menu, MF_STRING, CMD_SNIP_ACTIVE, L"活动窗口截屏");
  AppendMenuW(menu, MF_STRING, CMD_SNIP_DELAY, L"延时 3 秒截屏");
  AppendMenuW(menu, MF_STRING, CMD_SNIP_SIZE, L"自定义尺寸截屏…");
  AppendMenuW(menu, MF_STRING, CMD_SNIP_LONG, L"长截屏");
  AppendMenuW(menu, MF_STRING, CMD_WHITEBOARD, L"白板模式");
  AppendMenuW(menu, MF_STRING, CMD_CLEARBOARD, L"透明白板");
  AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(menu, MF_STRING, CMD_PIN_CLIP, L"贴图（剪贴板）\tF3");
  AppendMenuW(menu, MF_STRING, CMD_PIN_LAST, L"最近一次截图贴图");
  AppendMenuW(menu, MF_STRING, CMD_PINS_SHOW, L"显示全部贴图");
  AppendMenuW(menu, MF_STRING, CMD_PINS_HIDE, L"隐藏全部贴图");
  AppendMenuW(menu, MF_STRING, CMD_HISTORY, L"截图历史目录");
  AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(menu, MF_STRING, CMD_PREFS, L"首选项…");
  AppendMenuW(menu, MF_STRING, CMD_ABOUT, L"关于剪影");
  AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(menu, MF_STRING, CMD_QUIT, L"退出");
  POINT pt;
  GetCursorPos(&pt);
  SetForegroundWindow(g_hostWnd);
  int cmd = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, 0, g_hostWnd, nullptr);
  DestroyMenu(menu);
  PostMessageW(g_hostWnd, WM_NULL, 0, 0);
  if (cmd) ExecuteMenuCmd(cmd);
}

// ─────────── 托盘 ───────────
static void TrayAdd() {
  NOTIFYICONDATAW nid = {};
  nid.cbSize = sizeof(nid);
  nid.hWnd = g_hostWnd;
  nid.uID = TRAY_ICON_ID;
  nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
  nid.uCallbackMessage = WM_APP_TRAY;
  int sz = GetSystemMetrics(SM_CXSMICON);
  nid.hIcon = (HICON)LoadImageW(g_hInst, MAKEINTRESOURCEW(1), IMAGE_ICON, sz, sz, LR_DEFAULTCOLOR);
  wcsncpy_s(nid.szTip, L"剪影 - 截图 · 标注 · 贴图", _TRUNCATE);
  Shell_NotifyIconW(NIM_ADD, &nid);
  if (!g_prefs.trayHintShown) {
    g_prefs.trayHintShown = true;
    SavePrefs();
    NOTIFYICONDATAW info = nid;
    info.uFlags = NIF_INFO;
    info.dwInfoFlags = NIIF_INFO;
    wcsncpy_s(info.szInfoTitle, L"剪影", _TRUNCATE);
    wcsncpy_s(info.szInfo, L"剪影已启动：按 F1 截屏，F3 贴图，右键托盘图标打开菜单", _TRUNCATE);
    Shell_NotifyIconW(NIM_MODIFY, &info);
  }
}

static void TrayRemove() {
  NOTIFYICONDATAW nid = {};
  nid.cbSize = sizeof(nid);
  nid.hWnd = g_hostWnd;
  nid.uID = TRAY_ICON_ID;
  Shell_NotifyIconW(NIM_DELETE, &nid);
}

// ─────────── Host 窗口过程 ───────────
static LRESULT CALLBACK HostProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
  switch (msg) {
    case WM_APP_TRAY:
      if (lp == WM_LBUTTONUP || lp == WM_LBUTTONDBLCLK) SnipStart(SNIP_NORMAL);
      else if (lp == WM_RBUTTONUP || lp == WM_CONTEXTMENU) ShowTrayMenu();
      return 0;
    case WM_HOTKEY:
      if (wp == HOTKEY_SNIP) SnipStart(SNIP_NORMAL);
      else if (wp == HOTKEY_PIN) { if (!PinClipboard()) TrayNotify(L"剪影", L"剪贴板里没有图片或文字"); }
      else if (wp == HOTKEY_SNIP_ESC) SnipHandleHotkey((int)wp);
      else LongHandleHotkey((int)wp);
      return 0;
    case WM_TIMER:
      if (wp == TIMER_DELAY_SNIP) {
        KillTimer(hwnd, TIMER_DELAY_SNIP);
        if (!LongActive()) SnipStart(SNIP_NORMAL);
      } else if (wp == TIMER_CUSTOM_SNIP) {
        KillTimer(hwnd, TIMER_CUSTOM_SNIP);
        if (g_pendingValid) {
          g_pendingValid = false;
          SnipStartRegion(g_pendingRegion);
        }
      } else if (wp == TIMER_LONG) {
        LongTick();
      }
      return 0;
    case WM_APP_OCR_DONE:
      OcrOnDone((OcrResult*)lp);
      return 0;
    case WM_APP_CLOSE_SNIPS:
    case WM_APP_START_LONG:
    case WM_APP_SAVE_SNIP:
      SnipHandleHostMessage(msg, wp, lp);
      return 0;
    case WM_APP + 30:
      SnipStart(SNIP_NORMAL);
      return 0;
    case WM_CLOSE:
      DestroyWindow(hwnd);
      return 0;
    case WM_DESTROY:
      LongCleanup();
      SnipCloseAll();
      PinsCloseAll();
      TrayRemove();
      UnregisterHotKey(hwnd, HOTKEY_SNIP);
      UnregisterHotKey(hwnd, HOTKEY_PIN);
      PostQuitMessage(0);
      return 0;
  }
  return DefWindowProcW(hwnd, msg, wp, lp);
}

// ─────────── 入口 ───────────
int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, PWSTR, int) {
  g_hInst = hInst;
  typedef BOOL(WINAPI* SetDpiCtxFn)(HANDLE);
  if (HMODULE u = GetModuleHandleW(L"user32.dll")) {
    auto fn = (SetDpiCtxFn)GetProcAddress(u, "SetProcessDpiAwarenessContext");
    if (fn) fn((HANDLE)-4);
  }
  CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
  GdiplusStartupInput gsi;
  ULONG_PTR gdipToken = 0;
  GdiplusStartup(&gdipToken, &gsi, nullptr);
  INITCOMMONCONTROLSEX icc = { sizeof(icc), ICC_BAR_CLASSES | ICC_STANDARD_CLASSES | ICC_WIN95_CLASSES };
  InitCommonControlsEx(&icc);

  // 调试辅助：--dump-clip <png路径> 把当前剪贴板图片另存为 PNG 后退出（用于自动化验证）
  {
    int argc0 = 0;
    LPWSTR* argv0 = CommandLineToArgvW(GetCommandLineW(), &argc0);
    if (argv0) {
      for (int i = 1; i + 1 < argc0; i++) {
        if (std::wstring(argv0[i]) == L"--dump-clip") {
          auto img = ClipboardImage();
          if (img) SavePng(img.get(), argv0[i + 1]);
          LocalFree(argv0);
          GdiplusShutdown(gdipToken);
          CoUninitialize();
          return img ? 0 : 2;
        }
      }
      LocalFree(argv0);
    }
  }

  // 单实例
  HANDLE mutex = CreateMutexW(nullptr, TRUE, L"Local\\JianyingNativeSingleInstance");
  if (mutex && GetLastError() == ERROR_ALREADY_EXISTS) {
    if (HWND prev = FindWindowW(APP_CLASS_HOST, nullptr)) PostMessageW(prev, WM_APP + 30, 0, 0);
    GdiplusShutdown(gdipToken);
    return 0;
  }

  LoadPrefs();
  WNDCLASSEXW wc = {};
  wc.cbSize = sizeof(wc);
  wc.lpfnWndProc = HostProc;
  wc.hInstance = hInst;
  wc.hIcon = LoadIconW(hInst, MAKEINTRESOURCEW(1));
  wc.lpszClassName = APP_CLASS_HOST;
  RegisterClassExW(&wc);
  g_hostWnd = CreateWindowExW(0, APP_CLASS_HOST, L"剪影", WS_OVERLAPPED, 0, 0, 0, 0, nullptr, nullptr, hInst, nullptr);
  if (!g_hostWnd) { GdiplusShutdown(gdipToken); return 1; }

  SnipRegisterClass();
  PinsRegisterClass();
  LongRegisterClass();
  UiRegisterClasses();

  TrayAdd();
  RegisterHotKey(g_hostWnd, HOTKEY_SNIP, 0, VK_F1);
  RegisterHotKey(g_hostWnd, HOTKEY_PIN, 0, VK_F3);

  // 命令行参数（便于脚本/测试直接打开对应界面）
  int argc = 0;
  LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
  for (int i = 1; i < argc; i++) {
    std::wstring a = argv[i];
    if (a == L"--snip") g_showSnipOnStart = true;
    else if (a == L"--long") { g_showSnipOnStart = true; g_longOnStart = true; }
    else if (a == L"--whiteboard") { g_startMode = SNIP_WHITEBOARD; g_showSnipOnStart = true; }
    else if (a == L"--clearboard") { g_startMode = SNIP_CLEARBOARD; g_showSnipOnStart = true; }
    else if (a == L"--prefs") g_startPrefs = 0;
    else if (a == L"--prefs-snip") g_startPrefs = 1;
    else if (a == L"--prefs-pin") g_startPrefs = 2;
    else if (a == L"--prefs-guide") g_startPrefs = 3;
    else if (a == L"--prefs-about") g_startPrefs = 4;
    else if (a == L"--pin-clip") g_startPinClip = true;
    else if (a == L"--pin-text") g_startPinText = L"剪影 Windows 原生版\n把截图贴在屏幕上，随时对照";
    else if (a == L"--custom") g_startCustom = true;
    else if (a == L"--ocr-demo") ShowOcrWindow(L"剪影 Windows 原生版\n本地截图、标注与贴图工具", L"", true);
  }
  if (argv) LocalFree(argv);

  if (g_showSnipOnStart) SnipStart(g_startMode, g_longOnStart);
  if (g_startPrefs >= 0) ShowPrefs(g_startPrefs);
  if (g_startPinClip) PinClipboard();
  if (!g_startPinText.empty()) PinsCreateText(g_startPinText);
  if (g_startCustom) ShowCustomSizeDialog();

  MSG msg;
  while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
    TranslateMessage(&msg);
    DispatchMessageW(&msg);
  }
  if (mutex) CloseHandle(mutex);
  GdiplusShutdown(gdipToken);
  CoUninitialize();
  return 0;
}
