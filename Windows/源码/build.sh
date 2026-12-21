#!/bin/bash
# 剪影 Windows 版：一键测试并构建 NSIS 安装包
# 产物输出到 ../安装包/剪影-<版本>-Windows-Setup.exe
set -e
cd "$(dirname "$0")"

if [ ! -d node_modules ]; then
  echo "[1/3] 安装依赖…"
  npm install --no-audit --no-fund
else
  echo "[1/3] 依赖已存在，跳过 npm install"
fi

echo "[2/3] 运行算法自测…"
npm test

echo "[3/3] 打包 Windows 安装包…"
npm run dist

echo "完成，安装包目录：$(cd ../安装包 && pwd)"
ls -lh ../安装包/*Setup.exe
