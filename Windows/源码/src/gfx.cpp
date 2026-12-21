#include "app.h"
#include <cstdarg>
#include <cwchar>
#include <ctime>
#include <cstdio>
#include <cstdarg>

using namespace Gdiplus;

HINSTANCE g_hInst = nullptr;
HWND g_hostWnd = nullptr;
Prefs g_prefs;
std::unique_ptr<Bitmap> g_lastImage;


const COLORREF kPaletteRGB[7] = {
  RGB(0xf0, 0x45, 0x45), RGB(0xfa, 0x8c, 0x2e), RGB(0xfa, 0xd1, 0x2e),
  RGB(0x38, 0xbf, 0x6b), RGB(0x38, 0x85, 0xfa), RGB(0x8f, 0x5c, 0xf0), RGB(0xff, 0xff, 0xff)
};

// ─────────── 通用 ───────────
float DpiScale(HWND hwnd) {
  typedef UINT(WINAPI* GetDpiForWindowFn)(HWND);
  static GetDpiForWindowFn fn = nullptr;
  static bool tried = false;
  if (!tried) {
    tried = true;
    HMODULE u = GetModuleHandleW(L"user32.dll");
    fn = u ? (GetDpiForWindowFn)GetProcAddress(u, "GetDpiForWindow") : nullptr;
  }
  UINT dpi = 96;
  if (fn && hwnd) dpi = fn(hwnd);
  if (!dpi) dpi = 96;
  return dpi / 96.0f;
}
int ScaleI(int v, float s) { return (int)lround(v * s); }

std::wstring Format(const wchar_t* fmt, ...) {
  wchar_t buf[1024];
  va_list ap;
  va_start(ap, fmt);
  _vsnwprintf_s(buf, _countof(buf), _TRUNCATE, fmt, ap);
  va_end(ap);
  return buf;
}

std::wstring TimestampTag() {
  SYSTEMTIME st;
  GetLocalTime(&st);
  return Format(L"%04d%02d%02d_%02d%02d%02d_%03d", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond, st.wMilliseconds);
}

void EnsureDir(const std::wstring& dir) {
  if (dir.empty()) return;
  std::wstring norm = dir;
  for (auto& c : norm) if (c == L'/') c = L'\\';
  // 逐级 CreateDirectoryW（对中文路径和 Wine 都更稳）
  size_t start = 0;
  if (norm.size() >= 3 && norm[1] == L':' && norm[2] == L'\\') start = 3;
  for (size_t i = start; i <= norm.size(); i++) {
    if (i == norm.size() || norm[i] == L'\\') {
      if (i > 0) CreateDirectoryW(norm.substr(0, i).c_str(), nullptr);
    }
  }
}

std::wstring AppDataDir() {
  wchar_t path[MAX_PATH] = {};
  if (FAILED(SHGetFolderPathW(nullptr, CSIDL_APPDATA, nullptr, 0, path))) {
    wchar_t* env = _wgetenv(L"APPDATA");
    if (env) wcscpy_s(path, env);
  }
  std::wstring dir = std::wstring(path) + L"\\剪影";
  EnsureDir(dir);
  return dir;
}

std::wstring HistoryDir() {
  wchar_t path[MAX_PATH] = {};
  if (!GetEnvironmentVariableW(L"USERPROFILE", path, MAX_PATH)) {
    SHGetFolderPathW(nullptr, CSIDL_PROFILE, nullptr, 0, path);
  }
  std::wstring dir = std::wstring(path) + L"\\.剪影\\history";
  EnsureDir(dir);
  return dir;
}

static std::wstring ReadFileText(const std::wstring& path) {
  HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (h == INVALID_HANDLE_VALUE) return L"";
  LARGE_INTEGER sz;
  if (!GetFileSizeEx(h, &sz) || sz.QuadPart > 1024 * 1024) { CloseHandle(h); return L""; }
  std::string data((size_t)sz.QuadPart, '\0');
  DWORD got = 0;
  if (sz.QuadPart > 0) ReadFile(h, data.data(), (DWORD)sz.QuadPart, &got, nullptr);
  CloseHandle(h);
  data.resize(got);
  return Utf8ToWide(data);
}

static bool WriteFileText(const std::wstring& path, const std::string& text) {
  HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (h == INVALID_HANDLE_VALUE) return false;
  DWORD wr = 0;
  BOOL ok = WriteFile(h, text.data(), (DWORD)text.size(), &wr, nullptr);
  CloseHandle(h);
  return ok && wr == text.size();
}

void LoadPrefs() {
  std::wstring text = ReadFileText(AppDataDir() + L"\\prefs.ini");
  if (text.empty()) return;
  size_t pos = 0;
  while (pos < text.size()) {
    size_t nl = text.find(L'\n', pos);
    std::wstring line = Trim(text.substr(pos, nl == std::wstring::npos ? std::wstring::npos : nl - pos));
    pos = nl == std::wstring::npos ? text.size() : nl + 1;
    size_t eq = line.find(L'=');
    if (eq == std::wstring::npos) continue;
    std::wstring k = Trim(line.substr(0, eq)), v = Trim(line.substr(eq + 1));
    int iv = _wtoi(v.c_str());
    if (k == L"loupe") g_prefs.loupe = iv != 0;
    else if (k == L"history") g_prefs.history = iv != 0;
    else if (k == L"pinShadow") g_prefs.pinShadow = iv != 0;
    else if (k == L"mosaicBlock") g_prefs.mosaicBlock = std::max(4, std::min(24, iv));
    else if (k == L"blurRadius") g_prefs.blurRadius = std::max(4, std::min(24, iv));
    else if (k == L"lastX") g_prefs.lastX = iv;
    else if (k == L"lastY") g_prefs.lastY = iv;
    else if (k == L"lastW") g_prefs.lastW = iv;
    else if (k == L"lastH") g_prefs.lastH = iv;
    else if (k == L"trayHintShown") g_prefs.trayHintShown = iv != 0;
  }
}

void SavePrefs() {
  std::wstring ini = AppDataDir() + L"\\prefs.ini";
  std::string text;
  text += "loupe=" + std::to_string(g_prefs.loupe ? 1 : 0) + "\r\n";
  text += "history=" + std::to_string(g_prefs.history ? 1 : 0) + "\r\n";
  text += "pinShadow=" + std::to_string(g_prefs.pinShadow ? 1 : 0) + "\r\n";
  text += "mosaicBlock=" + std::to_string(g_prefs.mosaicBlock) + "\r\n";
  text += "blurRadius=" + std::to_string(g_prefs.blurRadius) + "\r\n";
  text += "lastX=" + std::to_string(g_prefs.lastX) + "\r\n";
  text += "lastY=" + std::to_string(g_prefs.lastY) + "\r\n";
  text += "lastW=" + std::to_string(g_prefs.lastW) + "\r\n";
  text += "lastH=" + std::to_string(g_prefs.lastH) + "\r\n";
  text += "trayHintShown=" + std::to_string(g_prefs.trayHintShown ? 1 : 0) + "\r\n";
  WriteFileText(ini, text);
}

void TrayNotify(const wchar_t* title, const wchar_t* msg) {
  NOTIFYICONDATAW nid = {};
  nid.cbSize = sizeof(nid);
  nid.hWnd = g_hostWnd;
  nid.uID = TRAY_ICON_ID;
  nid.uFlags = NIF_INFO;
  nid.dwInfoFlags = NIIF_INFO;
  wcsncpy_s(nid.szInfoTitle, title, _TRUNCATE);
  wcsncpy_s(nid.szInfo, msg, _TRUNCATE);
  Shell_NotifyIconW(NIM_MODIFY, &nid);
}

void SetLastImage(Bitmap* bmp) {
  if (!bmp) return;
  g_lastImage = CloneBitmap(bmp);
}

std::wstring Utf8ToWide(const std::string& s) {
  if (s.empty()) return L"";
  int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
  std::wstring w(n, L'\0');
  MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), w.data(), n);
  return w;
}
std::string WideToUtf8(const std::wstring& s) {
  if (s.empty()) return "";
  int n = WideCharToMultiByte(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0, nullptr, nullptr);
  std::string out(n, '\0');
  WideCharToMultiByte(CP_UTF8, 0, s.data(), (int)s.size(), out.data(), n, nullptr, nullptr);
  return out;
}
std::wstring Trim(const std::wstring& s) {
  size_t a = 0, b = s.size();
  auto isws = [](wchar_t c) { return c == L' ' || c == L'\t' || c == L'\r' || c == L'\n' || c == 0x3000; };
  while (a < b && isws(s[a])) a++;
  while (b > a && isws(s[b - 1])) b--;
  return s.substr(a, b - a);
}
std::wstring GetWindowTextStr(HWND hwnd) {
  int n = GetWindowTextLengthW(hwnd);
  std::wstring s(n + 1, L'\0');
  GetWindowTextW(hwnd, s.data(), n + 1);
  s.resize(wcslen(s.c_str()));
  return s;
}

// ─────────── GDI+ 编码器 ───────────
static int GetEncoderClsid(const WCHAR* format, CLSID* pClsid) {
  UINT num = 0, size = 0;
  GetImageEncodersSize(&num, &size);
  if (!size) return -1;
  std::vector<BYTE> buf(size);
  ImageCodecInfo* pInfo = (ImageCodecInfo*)buf.data();
  GetImageEncoders(num, size, pInfo);
  for (UINT j = 0; j < num; ++j) {
    if (wcscmp(pInfo[j].MimeType, format) == 0) { *pClsid = pInfo[j].Clsid; return (int)j; }
  }
  return -1;
}

static void CopyBitmapPixels(Bitmap* dst, Bitmap* src) {
  int w = std::min((int)dst->GetWidth(), (int)src->GetWidth());
  int h = std::min((int)dst->GetHeight(), (int)src->GetHeight());
  BitmapData sd, dd;
  Rect r(0, 0, w, h);
  if (src->LockBits(&r, ImageLockModeRead, PixelFormat32bppPARGB, &sd) != Ok) return;
  if (dst->LockBits(&r, ImageLockModeWrite, PixelFormat32bppPARGB, &dd) != Ok) { src->UnlockBits(&sd); return; }
  for (int y = 0; y < h; y++) {
    memcpy((BYTE*)dd.Scan0 + y * dd.Stride, (BYTE*)sd.Scan0 + y * sd.Stride, (size_t)w * 4);
  }
  dst->UnlockBits(&dd);
  src->UnlockBits(&sd);
}

std::unique_ptr<Bitmap> CloneBitmap(Bitmap* b) {
  if (!b) return nullptr;
  int w = (int)b->GetWidth(), h = (int)b->GetHeight();
  auto out = std::make_unique<Bitmap>(w, h, PixelFormat32bppPARGB);
  CopyBitmapPixels(out.get(), b);
  return out;
}

std::unique_ptr<Bitmap> CropBitmap(Bitmap* b, const RECT& r) {
  if (!b) return nullptr;
  int w = (int)b->GetWidth(), h = (int)b->GetHeight();
  RECT c = RcIntersect(r, RcMake(0, 0, w, h));
  if (!RcHasArea(c)) return nullptr;
  auto out = std::make_unique<Bitmap>(RcW(c), RcH(c), PixelFormat32bppPARGB);
  Graphics g(out.get());
  g.SetCompositingMode(CompositingModeSourceCopy);
  g.DrawImage(b, Rect(0, 0, RcW(c), RcH(c)), c.left, c.top, RcW(c), RcH(c), UnitPixel);
  return out;
}

std::vector<uint8_t> BitmapToPixels(Bitmap* b, int* outW, int* outH) {
  int w = (int)b->GetWidth(), h = (int)b->GetHeight();
  if (outW) *outW = w;
  if (outH) *outH = h;
  std::vector<uint8_t> px((size_t)w * h * 4);
  BitmapData bd;
  Rect r(0, 0, w, h);
  if (b->LockBits(&r, ImageLockModeRead, PixelFormat32bppPARGB, &bd) != Ok) return px;
  for (int y = 0; y < h; y++) memcpy(px.data() + (size_t)y * w * 4, (BYTE*)bd.Scan0 + y * bd.Stride, (size_t)w * 4);
  b->UnlockBits(&bd);
  return px;
}

std::unique_ptr<Bitmap> BitmapFromPixels(const uint8_t* px, int w, int h) {
  if (w <= 0 || h <= 0 || !px) return nullptr;
  auto out = std::make_unique<Bitmap>(w, h, PixelFormat32bppPARGB);
  BitmapData bd;
  Rect r(0, 0, w, h);
  if (out->LockBits(&r, ImageLockModeWrite, PixelFormat32bppPARGB, &bd) != Ok) return nullptr;
  for (int y = 0; y < h; y++) memcpy((BYTE*)bd.Scan0 + y * bd.Stride, px + (size_t)y * w * 4, (size_t)w * 4);
  out->UnlockBits(&bd);
  return out;
}

std::unique_ptr<Bitmap> CaptureScreenRect(const RECT& r) {
  int w = RcW(r), h = RcH(r);
  if (w <= 0 || h <= 0) return nullptr;
  HDC sdc = GetDC(nullptr);
  HDC mdc = CreateCompatibleDC(sdc);
  BITMAPINFO bi = {};
  bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
  bi.bmiHeader.biWidth = w;
  bi.bmiHeader.biHeight = -h;
  bi.bmiHeader.biPlanes = 1;
  bi.bmiHeader.biBitCount = 32;
  bi.bmiHeader.biCompression = BI_RGB;
  void* bits = nullptr;
  HBITMAP hbm = CreateDIBSection(mdc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
  HGDIOBJ old = SelectObject(mdc, hbm);
  BOOL ok = BitBlt(mdc, 0, 0, w, h, sdc, r.left, r.top, SRCCOPY | CAPTUREBLT);
  std::unique_ptr<Bitmap> out;
  if (ok && bits) {
    std::vector<uint8_t> px((size_t)w * h * 4);
    for (int y = 0; y < h; y++) {
      const uint8_t* src = (const uint8_t*)bits + (size_t)y * w * 4;
      uint8_t* dst = px.data() + (size_t)y * w * 4;
      for (int x = 0; x < w; x++) {
        dst[x * 4] = src[x * 4];
        dst[x * 4 + 1] = src[x * 4 + 1];
        dst[x * 4 + 2] = src[x * 4 + 2];
        dst[x * 4 + 3] = 255;
      }
    }
    out = BitmapFromPixels(px.data(), w, h);
  }
  SelectObject(mdc, old);
  DeleteObject(hbm);
  DeleteDC(mdc);
  ReleaseDC(nullptr, sdc);
  return out;
}

bool SavePng(Bitmap* bmp, const std::wstring& path) {
  if (!bmp) return false;
  CLSID clsid;
  if (GetEncoderClsid(L"image/png", &clsid) < 0) return false;
  return bmp->Save(path.c_str(), &clsid, nullptr) == Ok;
}

bool SavePngMemory(Bitmap* bmp, std::vector<uint8_t>& out) {
  if (!bmp) return false;
  CLSID clsid;
  if (GetEncoderClsid(L"image/png", &clsid) < 0) return false;
  IStream* stream = nullptr;
  if (FAILED(CreateStreamOnHGlobal(nullptr, TRUE, &stream))) return false;
  bool ok = bmp->Save(stream, &clsid, nullptr) == Ok;
  if (ok) {
    HGLOBAL hg = nullptr;
    GetHGlobalFromStream(stream, &hg);
    SIZE_T sz = GlobalSize(hg);
    void* p = GlobalLock(hg);
    if (p) {
      // GlobalSize 可能包含分配对齐的额外字节，这里用 Seek 得到实际长度
      STATSTG st = {};
      stream->Stat(&st, STATFLAG_NONAME);
      size_t real = (size_t)st.cbSize.QuadPart;
      if (real > 0 && real <= sz) sz = real;
      out.assign((uint8_t*)p, (uint8_t*)p + sz);
      GlobalUnlock(hg);
    }
  }
  stream->Release();
  return ok && !out.empty();
}

std::unique_ptr<Bitmap> LoadBitmapFromMemory(const uint8_t* data, size_t size) {
  if (!data || size < 8) return nullptr;
  HGLOBAL hg = GlobalAlloc(GMEM_MOVEABLE, size);
  if (!hg) return nullptr;
  void* p = GlobalLock(hg);
  memcpy(p, data, size);
  GlobalUnlock(hg);
  IStream* stream = nullptr;
  if (FAILED(CreateStreamOnHGlobal(hg, TRUE, &stream))) { GlobalFree(hg); return nullptr; }
  std::unique_ptr<Bitmap> out;
  {
    Bitmap* tmp = Bitmap::FromStream(stream, FALSE);
    if (tmp && tmp->GetLastStatus() == Ok) out = CloneBitmap(tmp);
    delete tmp;
  }
  stream->Release();
  return out;
}

std::unique_ptr<Bitmap> LoadBitmapFromFile(const std::wstring& path) {
  std::unique_ptr<Bitmap> out;
  Bitmap* tmp = Bitmap::FromFile(path.c_str(), FALSE);
  if (tmp && tmp->GetLastStatus() == Ok) out = CloneBitmap(tmp);
  delete tmp;
  return out;
}

// ─────────── 剪贴板 ───────────
bool CopyBitmapToClipboard(Bitmap* bmp) {
  if (!bmp) return false;
  int w = (int)bmp->GetWidth(), h = (int)bmp->GetHeight();
  auto px = BitmapToPixels(bmp, &w, &h);
  if (w <= 0 || h <= 0) return false;
  std::vector<uint8_t> png;
  SavePngMemory(bmp, png);

  if (!OpenClipboard(nullptr)) return false;
  EmptyClipboard();

  // CF_DIB（32 位，自下而上）
  SIZE_T dibSize = sizeof(BITMAPINFOHEADER) + (SIZE_T)w * h * 4;
  HGLOBAL hDib = GlobalAlloc(GMEM_MOVEABLE, dibSize);
  if (hDib) {
    uint8_t* base = (uint8_t*)GlobalLock(hDib);
    BITMAPINFOHEADER* bi = (BITMAPINFOHEADER*)base;
    *bi = {};
    bi->biSize = sizeof(BITMAPINFOHEADER);
    bi->biWidth = w;
    bi->biHeight = h;
    bi->biPlanes = 1;
    bi->biBitCount = 32;
    bi->biCompression = BI_RGB;
    bi->biSizeImage = w * h * 4;
    uint8_t* dst = base + sizeof(BITMAPINFOHEADER);
    for (int y = 0; y < h; y++) {
      memcpy(dst + (size_t)(h - 1 - y) * w * 4, px.data() + (size_t)y * w * 4, (size_t)w * 4);
    }
    GlobalUnlock(hDib);
    SetClipboardData(CF_DIB, hDib);
  }
  if (!png.empty()) {
    UINT fmt = RegisterClipboardFormatW(L"PNG");
    HGLOBAL hPng = GlobalAlloc(GMEM_MOVEABLE, png.size());
    if (hPng) {
      void* p = GlobalLock(hPng);
      memcpy(p, png.data(), png.size());
      GlobalUnlock(hPng);
      SetClipboardData(fmt, hPng);
    }
  }
  CloseClipboard();
  return true;
}

std::unique_ptr<Bitmap> ClipboardImage() {
  if (!IsClipboardFormatAvailable(CF_DIB) && !IsClipboardFormatAvailable(RegisterClipboardFormatW(L"PNG"))) return nullptr;
  if (!OpenClipboard(nullptr)) return nullptr;
  std::unique_ptr<Bitmap> out;
  UINT pngFmt = RegisterClipboardFormatW(L"PNG");
  if (pngFmt && IsClipboardFormatAvailable(pngFmt)) {
    HANDLE h = GetClipboardData(pngFmt);
    if (h) {
      SIZE_T sz = GlobalSize(h);
      void* p = GlobalLock(h);
      if (p) {
        out = LoadBitmapFromMemory((const uint8_t*)p, sz);
        GlobalUnlock(h);
      }
    }
  }
  if (!out && IsClipboardFormatAvailable(CF_DIB)) {
    HANDLE h = GetClipboardData(CF_DIB);
    if (h) {
      SIZE_T sz = GlobalSize(h);
      const uint8_t* p = (const uint8_t*)GlobalLock(h);
      if (p && sz >= sizeof(BITMAPINFOHEADER)) {
        const BITMAPINFOHEADER* bi = (const BITMAPINFOHEADER*)p;
        if (bi->biBitCount == 32 || bi->biBitCount == 24) {
          int w = bi->biWidth, hh = abs(bi->biHeight);
          bool topDown = bi->biHeight < 0;
          int bpp = bi->biBitCount / 8;
          size_t stride = ((size_t)w * bpp + 3) & ~3u;
          const uint8_t* data = p + bi->biSize;
          if (w > 0 && hh > 0 && sz >= (size_t)bi->biSize + stride * hh) {
            std::vector<uint8_t> px((size_t)w * hh * 4);
            bool hasAlpha = false;
            for (int y = 0; y < hh; y++) {
              int sy = topDown ? y : (hh - 1 - y);
              const uint8_t* src = data + stride * sy;
              uint8_t* dst = px.data() + (size_t)y * w * 4;
              for (int x = 0; x < w; x++) {
                dst[x * 4] = src[x * bpp];
                dst[x * 4 + 1] = src[x * bpp + 1];
                dst[x * 4 + 2] = src[x * bpp + 2];
                uint8_t a = bpp == 4 ? src[x * 4 + 3] : 255;
                if (a) hasAlpha = true;
                dst[x * 4 + 3] = a;
              }
            }
            if (!hasAlpha) for (size_t i = 3; i < px.size(); i += 4) px[i] = 255;
            // CF_DIB 为非预乘 alpha，这里转预乘
            bool anyNonOpaque = false;
            for (size_t i = 3; i < px.size(); i += 4) if (px[i] != 255) { anyNonOpaque = true; break; }
            if (anyNonOpaque) {
              for (size_t i = 0; i < px.size(); i += 4) {
                px[i] = (uint8_t)(px[i] * px[i + 3] / 255);
                px[i + 1] = (uint8_t)(px[i + 1] * px[i + 3] / 255);
                px[i + 2] = (uint8_t)(px[i + 2] * px[i + 3] / 255);
              }
            }
            out = BitmapFromPixels(px.data(), w, hh);
          }
        }
      }
      GlobalUnlock(h);
    }
  }
  CloseClipboard();
  return out;
}

bool CopyTextToClipboard(const std::wstring& text) {
  if (!OpenClipboard(nullptr)) return false;
  EmptyClipboard();
  SIZE_T bytes = (text.size() + 1) * sizeof(wchar_t);
  HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE, bytes);
  if (h) {
    void* p = GlobalLock(h);
    memcpy(p, text.c_str(), bytes);
    GlobalUnlock(h);
    SetClipboardData(CF_UNICODETEXT, h);
  }
  CloseClipboard();
  return true;
}

std::wstring ClipboardText() {
  std::wstring out;
  if (!IsClipboardFormatAvailable(CF_UNICODETEXT)) return out;
  if (!OpenClipboard(nullptr)) return out;
  HANDLE h = GetClipboardData(CF_UNICODETEXT);
  if (h) {
    const wchar_t* p = (const wchar_t*)GlobalLock(h);
    if (p) { out = p; GlobalUnlock(h); }
  }
  CloseClipboard();
  return out;
}

bool SavePngDialog(HWND owner, Bitmap* bmp, const std::wstring& defaultName, std::wstring* savedPath) {
  wchar_t dir[MAX_PATH] = {};
  if (FAILED(SHGetFolderPathW(nullptr, CSIDL_MYPICTURES, nullptr, 0, dir))) {
    SHGetFolderPathW(nullptr, CSIDL_PROFILE, nullptr, 0, dir);
  }
  std::wstring full = std::wstring(dir) + L"\\" + defaultName;
  wchar_t file[MAX_PATH] = {};
  wcsncpy_s(file, full.c_str(), _TRUNCATE);
  OPENFILENAMEW ofn = {};
  ofn.lStructSize = sizeof(ofn);
  ofn.hwndOwner = owner;
  ofn.lpstrFilter = L"PNG 图片 (*.png)\0*.png\0所有文件 (*.*)\0*.*\0";
  ofn.lpstrFile = file;
  ofn.nMaxFile = MAX_PATH;
  ofn.lpstrDefExt = L"png";
  ofn.lpstrTitle = L"保存截图";
  ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_HIDEREADONLY;
  if (!GetSaveFileNameW(&ofn)) return false;
  std::wstring path = file;
  if (path.size() < 4 || _wcsicmp(path.c_str() + path.size() - 4, L".png") != 0) path += L".png";
  bool ok = SavePng(bmp, path);
  if (ok && savedPath) *savedPath = path;
  return ok;
}

bool SaveHistory(Bitmap* bmp, const wchar_t* prefix) {
  if (!bmp) return false;
  std::wstring dir = HistoryDir();
  std::wstring path = dir + L"\\" + (prefix ? prefix : L"") + TimestampTag() + L".png";
  return SavePng(bmp, path);
}

// ─────────── 特效层 ───────────
std::unique_ptr<Bitmap> MakeMosaicLayer(Bitmap* base, int block) {
  int W = (int)base->GetWidth(), H = (int)base->GetHeight();
  int b = std::max(2, block);
  int sw = std::max(1, (W + b - 1) / b), sh = std::max(1, (H + b - 1) / b);
  Bitmap small(sw, sh, PixelFormat32bppPARGB);
  {
    Graphics gs(&small);
    gs.SetInterpolationMode(InterpolationModeHighQualityBilinear);
    gs.SetPixelOffsetMode(PixelOffsetModeHalf);
    gs.DrawImage(base, 0, 0, sw, sh);
  }
  auto layer = std::make_unique<Bitmap>(W, H, PixelFormat32bppPARGB);
  Graphics gl(layer.get());
  gl.SetInterpolationMode(InterpolationModeNearestNeighbor);
  gl.SetPixelOffsetMode(PixelOffsetModeHalf);
  gl.SetCompositingMode(CompositingModeSourceCopy);
  gl.DrawImage(&small, Rect(0, 0, W, H), 0, 0, sw, sh, UnitPixel);
  return layer;
}

static void BoxBlurPass(const std::vector<uint8_t>& src, std::vector<uint8_t>& dst, int w, int h, int r, bool horizontal) {
  int win = 2 * r + 1;
  if (horizontal) {
    for (int y = 0; y < h; y++) {
      const uint8_t* row = src.data() + (size_t)y * w * 4;
      uint8_t* out = dst.data() + (size_t)y * w * 4;
      int sum[4] = { 0, 0, 0, 0 };
      for (int k = -r; k <= r; k++) {
        int x = std::max(0, std::min(w - 1, k));
        for (int c = 0; c < 4; c++) sum[c] += row[x * 4 + c];
      }
      for (int x = 0; x < w; x++) {
        for (int c = 0; c < 4; c++) out[x * 4 + c] = (uint8_t)(sum[c] / win);
        int xa = std::max(0, std::min(w - 1, x - r));
        int xb = std::max(0, std::min(w - 1, x + r + 1));
        for (int c = 0; c < 4; c++) sum[c] += row[xb * 4 + c] - row[xa * 4 + c];
      }
    }
  } else {
    for (int x = 0; x < w; x++) {
      int sum[4] = { 0, 0, 0, 0 };
      for (int k = -r; k <= r; k++) {
        int y = std::max(0, std::min(h - 1, k));
        const uint8_t* p = src.data() + ((size_t)y * w + x) * 4;
        for (int c = 0; c < 4; c++) sum[c] += p[c];
      }
      for (int y = 0; y < h; y++) {
        uint8_t* out = dst.data() + ((size_t)y * w + x) * 4;
        for (int c = 0; c < 4; c++) out[c] = (uint8_t)(sum[c] / win);
        int ya = std::max(0, std::min(h - 1, y - r));
        int yb = std::max(0, std::min(h - 1, y + r + 1));
        const uint8_t* pa = src.data() + ((size_t)ya * w + x) * 4;
        const uint8_t* pb = src.data() + ((size_t)yb * w + x) * 4;
        for (int c = 0; c < 4; c++) sum[c] += pb[c] - pa[c];
      }
    }
  }
}

std::unique_ptr<Bitmap> MakeBlurLayer(Bitmap* base, int radius) {
  int W = (int)base->GetWidth(), H = (int)base->GetHeight();
  auto px = BitmapToPixels(base, &W, &H);
  int r = std::max(1, radius);
  int P = r * 2 + 4;
  int PW = W + 2 * P, PH = H + 2 * P;
  std::vector<uint8_t> pad((size_t)PW * PH * 4);
  for (int y = 0; y < PH; y++) {
    int sy = std::max(0, std::min(H - 1, y - P));
    for (int x = 0; x < PW; x++) {
      int sx = std::max(0, std::min(W - 1, x - P));
      memcpy(pad.data() + ((size_t)y * PW + x) * 4, px.data() + ((size_t)sy * W + sx) * 4, 4);
    }
  }
  std::vector<uint8_t> tmp(pad.size()), blurred(pad.size());
  BoxBlurPass(pad, tmp, PW, PH, r, true);
  BoxBlurPass(tmp, blurred, PW, PH, r, false);
  BoxBlurPass(blurred, tmp, PW, PH, r, true);
  BoxBlurPass(tmp, blurred, PW, PH, r, false);
  std::vector<uint8_t> out((size_t)W * H * 4);
  for (int y = 0; y < H; y++) {
    memcpy(out.data() + (size_t)y * W * 4, blurred.data() + ((size_t)(y + P) * PW + P) * 4, (size_t)W * 4);
  }
  return BitmapFromPixels(out.data(), W, H);
}
