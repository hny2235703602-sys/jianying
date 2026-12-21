#!/bin/bash
# 剪影 Windows 原生版：交叉编译 + 打包 NSIS 安装包
# 依赖：llvm-mingw（或 MSYS2/MinGW-w64）的 x86_64-w64-mingw32-clang++ / windres，以及 makensis（NSIS 3.x）
set -e
cd "$(dirname "$0")"

# 1. 找到交叉编译器前缀
PREFIX="${MINGW_PREFIX:-}"
if [ -z "$PREFIX" ]; then
  for cand in x86_64-w64-mingw32-clang++ x86_64-w64-mingw32-g++; do
    if command -v "$cand" >/dev/null 2>&1; then PREFIX="${cand%clang++}"; PREFIX="${PREFIX%g++}"; break; fi
  done
fi
if [ -z "$PREFIX" ]; then
  # 本机调试时使用的 llvm-mingw 目录
  for d in /tmp/jy-tools/llvm-mingw-*/bin; do
    if [ -x "$d/x86_64-w64-mingw32-clang++" ]; then PREFIX="$d/x86_64-w64-mingw32-"; break; fi
  done
fi
if [ -z "$PREFIX" ]; then
  echo "找不到 x86_64-w64-mingw32-clang++ 或 x86_64-w64-mingw32-g++。请安装 llvm-mingw / MSYS2 MinGW-w64，或设置 MINGW_PREFIX（含末尾连字符，如 x86_64-w64-mingw32-）。" >&2
  exit 1
fi
CXX="${PREFIX}clang++"
[ -x "$CXX" ] || CXX="${PREFIX}g++"
WINDRES="${PREFIX}windres"
echo "[1/4] 编译器：$CXX"

# 2. 资源（图标 / 清单 / 版本信息）
mkdir -p build ../安装包
"$WINDRES" -I res res/app.rc -O coff -o build/app.res

# 3. 编译单文件 exe（静态链接，不依赖任何运行库）
echo "[2/4] 编译 剪影.exe …"
"$CXX" -std=c++17 -O2 -ffunction-sections -fdata-sections -DUNICODE -D_UNICODE \
  -municode -mwindows -static -s -Wl,--gc-sections \
  -o build/剪影.exe \
  src/main.cpp src/gfx.cpp src/snip.cpp src/pins.cpp src/long.cpp src/stitch.cpp src/ocr.cpp src/ui.cpp \
  build/app.res \
  -lgdiplus -lole32 -luuid -lcomctl32 -lcomdlg32 -lshell32 -lshlwapi -luser32 -lgdi32 -ladvapi32 -ldwmapi -lmsimg32
ls -lh build/剪影.exe

# 4. 长截屏算法自测（用本机 C++ 编译器即可）
if command -v c++ >/dev/null 2>&1; then
  echo "[3/4] 运行长截屏拼接算法自测 …"
  c++ -std=c++17 -O2 -o build/test_stitch scripts/test_stitch.cpp src/stitch.cpp
  ./build/test_stitch
fi

# 5. NSIS 安装包
echo "[4/4] 打包安装包 …"
MAKENSIS_BIN="${MAKENSIS:-}"
if [ -z "$MAKENSIS_BIN" ]; then
  if command -v makensis >/dev/null 2>&1; then
    MAKENSIS_BIN="$(command -v makensis)"
  else
    for d in "$HOME/Library/Caches/electron-builder/nsis@1.2.1"/nsis-bundle-*/makensis; do
      if [ -x "$d" ]; then MAKENSIS_BIN="$d"; break; fi
    done
  fi
fi
if [ -z "$MAKENSIS_BIN" ]; then
  echo "找不到 makensis，请安装 NSIS 3.x 或设置 MAKENSIS 环境变量。" >&2
  exit 1
fi
(cd installer && "$MAKENSIS_BIN" installer.nsi | tail -8)
echo "完成：$(cd ../安装包 && pwd)/剪影-3.3.0-Windows-Setup.exe"
ls -l ../安装包/剪影-3.3.0-Windows-Setup.exe
