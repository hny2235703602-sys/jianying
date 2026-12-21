// 剪影 Windows 原生版：调用 Windows 10/11 内置 OCR（Windows.Media.Ocr），不随包携带模型
#include "app.h"
#include <thread>
#include <cstdio>

using namespace Gdiplus;

static const char* kOcrScript =
  "param([string]$In,[string]$Out)\n"
  "$ErrorActionPreference='Stop'\n"
  "Add-Type -AssemblyName System.Runtime.WindowsRuntime\n"
  "$asTaskGeneric = ([System.WindowsRuntimeSystemExtensions].GetMethods() | Where-Object { $_.Name -eq 'AsTask' -and $_.GetParameters().Count -eq 1 -and $_.GetParameters()[0].ParameterType.Name -eq 'IAsyncOperation`1' })[0]\n"
  "function Await($op, $type) { $m = $asTaskGeneric.MakeGenericMethod($type); $t = $m.Invoke($null, @($op)); $t.Wait(-1) | Out-Null; $t.Result }\n"
  "[Windows.Storage.StorageFile, Windows.Storage, ContentType=WindowsRuntime] | Out-Null\n"
  "[Windows.Storage.Streams.IRandomAccessStream, Windows.Storage.Streams, ContentType=WindowsRuntime] | Out-Null\n"
  "[Windows.Graphics.Imaging.BitmapDecoder, Windows.Graphics.Imaging, ContentType=WindowsRuntime] | Out-Null\n"
  "[Windows.Graphics.Imaging.SoftwareBitmap, Windows.Graphics.Imaging, ContentType=WindowsRuntime] | Out-Null\n"
  "[Windows.Media.Ocr.OcrEngine, Windows.Foundation, ContentType=WindowsRuntime] | Out-Null\n"
  "[Windows.Media.Ocr.OcrResult, Windows.Foundation, ContentType=WindowsRuntime] | Out-Null\n"
  "$file = Await ([Windows.Storage.StorageFile]::GetFileFromPathAsync($In)) ([Windows.Storage.StorageFile])\n"
  "$stream = Await ($file.OpenAsync([Windows.Storage.FileAccessMode]::Read)) ([Windows.Storage.Streams.IRandomAccessStream])\n"
  "$decoder = Await ([Windows.Graphics.Imaging.BitmapDecoder]::CreateAsync($stream)) ([Windows.Graphics.Imaging.BitmapDecoder])\n"
  "$bmp = Await ($decoder.GetSoftwareBitmapAsync()) ([Windows.Graphics.Imaging.SoftwareBitmap])\n"
  "$engine = [Windows.Media.Ocr.OcrEngine]::TryCreateFromUserProfileLanguages()\n"
  "if ($null -eq $engine) { throw 'No OCR language pack is installed' }\n"
  "$res = Await ($engine.RecognizeAsync($bmp)) ([Windows.Media.Ocr.OcrResult])\n"
  "[IO.File]::WriteAllText($Out, $res.Text, (New-Object System.Text.UTF8Encoding($false)))\n";

static std::wstring TempFile(const std::wstring& name) {
  wchar_t dir[MAX_PATH] = {};
  GetTempPathW(MAX_PATH, dir);
  return std::wstring(dir) + name;
}

static bool RunProcessHidden(const std::wstring& cmd, DWORD timeoutMs, DWORD* exitCode) {
  STARTUPINFOW si = {};
  si.cb = sizeof(si);
  PROCESS_INFORMATION pi = {};
  std::wstring mutableCmd = cmd;
  if (!CreateProcessW(nullptr, mutableCmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) return false;
  DWORD wr = WaitForSingleObject(pi.hProcess, timeoutMs);
  if (wr == WAIT_TIMEOUT) TerminateProcess(pi.hProcess, 1);
  DWORD code = 1;
  GetExitCodeProcess(pi.hProcess, &code);
  if (exitCode) *exitCode = code;
  CloseHandle(pi.hThread);
  CloseHandle(pi.hProcess);
  return wr == WAIT_OBJECT_0;
}

static bool ReadFileUtf8(const std::wstring& path, std::wstring* out) {
  HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (h == INVALID_HANDLE_VALUE) return false;
  LARGE_INTEGER sz;
  if (!GetFileSizeEx(h, &sz) || sz.QuadPart > 4 * 1024 * 1024) { CloseHandle(h); return false; }
  std::string data((size_t)sz.QuadPart, '\0');
  DWORD got = 0;
  if (sz.QuadPart > 0) ReadFile(h, data.data(), (DWORD)sz.QuadPart, &got, nullptr);
  CloseHandle(h);
  data.resize(got);
  *out = Utf8ToWide(data);
  return true;
}

void OcrRecognizeAsync(Bitmap* bmp) {
  if (!bmp) return;
  static volatile LONG seq = 0;
  LONG id = InterlockedIncrement(&seq);
  std::wstring inPng = TempFile(L"jianying_ocr_" + std::to_wstring(GetCurrentProcessId()) + L"_" + std::to_wstring(id) + L".png");
  std::wstring outTxt = TempFile(L"jianying_ocr_" + std::to_wstring(GetCurrentProcessId()) + L"_" + std::to_wstring(id) + L".txt");
  std::wstring script = TempFile(L"jianying_ocr_" + std::to_wstring(GetCurrentProcessId()) + L"_" + std::to_wstring(id) + L".ps1");
  if (!SavePng(bmp, inPng)) {
    auto* res = new OcrResult();
    res->error = L"无法生成临时图片";
    PostMessageW(g_hostWnd, WM_APP_OCR_DONE, 0, (LPARAM)res);
    return;
  }
  {
    HANDLE h = CreateFileW(script.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h != INVALID_HANDLE_VALUE) {
      DWORD wr = 0;
      WriteFile(h, kOcrScript, (DWORD)strlen(kOcrScript), &wr, nullptr);
      CloseHandle(h);
    }
  }
  std::thread([inPng, outTxt, script]() {
    auto* res = new OcrResult();
    std::wstring cmd = L"powershell.exe -NoProfile -ExecutionPolicy Bypass -WindowStyle Hidden -File \"" + script + L"\" \"" + inPng + L"\" \"" + outTxt + L"\"";
    DWORD code = 1;
    bool ran = RunProcessHidden(cmd, 25000, &code);
    if (ran && code == 0) {
      std::wstring text;
      if (ReadFileUtf8(outTxt, &text)) {
        res->ok = true;
        res->text = Trim(text);
      } else {
        res->error = L"读取识别结果失败";
      }
    } else {
      res->error = Format(L"Windows 内置 OCR 调用失败（退出码 %lu）。需要 Windows 10/11 并安装对应语言的 OCR 语言包。", (unsigned long)code);
    }
    DeleteFileW(inPng.c_str());
    DeleteFileW(outTxt.c_str());
    DeleteFileW(script.c_str());
    PostMessageW(g_hostWnd, WM_APP_OCR_DONE, 0, (LPARAM)res);
  }).detach();
}

void OcrOnDone(OcrResult* res) {
  if (!res) return;
  if (res->ok && !res->text.empty()) CopyTextToClipboard(res->text);
  ShowOcrWindow(res->text, res->error, res->ok && !res->text.empty());
  delete res;
}
