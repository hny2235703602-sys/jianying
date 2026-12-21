#!/bin/bash
# 构建并安装「剪影」。必须使用固定签名身份，否则屏幕录制授权会失效。
set -e
cd "$(dirname "$0")"
# -whole-module-optimization + 死代码裁剪 + strip -x：二进制从 ~600KB 降到 ~370KB，运行速度不变。
swiftc -swift-version 5 -O -whole-module-optimization -Xlinker -dead_strip -o /tmp/Jianying main.swift part1.swift part2.swift part3.swift part4.swift prefs.swift part6.swift \
  -framework Cocoa -framework Vision -framework CoreImage -framework ApplicationServices
strip -x /tmp/Jianying
APP="/tmp/剪影-rebuild.app"
rm -rf "$APP"
mkdir -p "$APP/Contents/MacOS" "$APP/Contents/Resources"
cp /tmp/Jianying "$APP/Contents/MacOS/Jianying"
cp Info.plist "$APP/Contents/Info.plist"
# 图标只放一份（以前同时拷成 AppIcon.icns，凭空白占 180KB）
cp snipaste.icns "$APP/Contents/Resources/snipaste.icns"
/usr/libexec/PlistBuddy -c "Set :CFBundleIconFile snipaste" "$APP/Contents/Info.plist" 2>/dev/null || true
codesign --force --deep --keychain "$HOME/Library/Keychains/login.keychain-db" --sign "Jianying Local Signer" "$APP"
codesign --verify --deep --strict "$APP"
pkill -x Jianying 2>/dev/null || true
sleep 1
DEST="/Applications/剪影.app"
if [ -w /Applications ]; then
  if [ -d "$DEST" ] && ! rm -rf "$DEST" 2>/dev/null; then
    # 旧 app 属于 root（pkg 安装）：目录内容删不动，但能改名挪开（放到隐藏名里，避免出现两个「剪影」）
    mv "$DEST" "/Applications/.剪影-old-$(date +%s).app" 2>/dev/null || true
  fi
  cp -R "$APP" "$DEST"
else
  # 没有 /Applications 写权限时需要一次管理员授权
  osascript -e "do shell script \"rm -rf '$DEST' && cp -R '$APP' '$DEST'\" with administrator privileges"
fi
echo "built at $APP → installed $DEST"
