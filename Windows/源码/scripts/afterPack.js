'use strict';

/**
 * electron-builder afterPack 钩子：
 * 在 macOS 上交叉打包 Windows 版时无法运行 rcedit，这里用纯 JS 的 resedit
 * 给 剪影.exe 写入图标与版本信息（ProductName / FileVersion / 公司名等）。
 */
const fs = require('fs');
const path = require('path');

module.exports = async function afterPack(context) {
  if (context.electronPlatformName !== 'win32') return;
  const { load } = require('resedit/cjs');
  const RE = await load();

  const exeName = `${context.packager.appInfo.productFilename}.exe`;
  const exePath = path.join(context.appOutDir, exeName);
  if (!fs.existsSync(exePath)) {
    console.warn('[afterPack] exe not found:', exePath);
    return;
  }

  const pkg = require('../package.json');
  const parts = String(pkg.version).split('.').map((n) => parseInt(n, 10) || 0);
  while (parts.length < 4) parts.push(0);

  const icoPath = path.join(__dirname, '..', 'assets', 'icon.ico');
  const ico = RE.Data.IconFile.from(fs.readFileSync(icoPath));

  const data = fs.readFileSync(exePath);
  const exe = RE.NtExecutable.from(data, { ignoreCert: true });
  const res = RE.NtExecutableResource.from(exe);

  // 替换所有图标组（Electron 默认 exe 通常只有一个图标组）
  const groups = RE.Resource.IconGroupEntry.fromEntries(res.entries);
  if (groups.length) {
    for (const g of groups) {
      RE.Resource.IconGroupEntry.replaceIconsForResource(
        res.entries, g.id, g.lang, ico.icons.map((item) => item.data),
      );
    }
  } else {
    RE.Resource.IconGroupEntry.replaceIconsForResource(res.entries, 1, 1033, ico.icons.map((item) => item.data));
  }

  // 版本信息
  const viList = RE.Resource.VersionInfo.fromEntries(res.entries);
  let vi = viList[0];
  if (!vi) vi = RE.Resource.VersionInfo.create(1033, {}, []);
  const lang = { lang: 1033, codepage: 1200 };
  try {
    vi.setFileVersion(parts[0], parts[1], parts[2], parts[3], 1033);
    vi.setProductVersion(parts[0], parts[1], parts[2], parts[3], 1033);
  } catch (err) {
    console.warn('[afterPack] set version failed:', err.message);
  }
  vi.setStringValues(lang, {
    FileDescription: '剪影 - 本地截图、标注、贴图与长截屏工具',
    ProductName: '剪影',
    CompanyName: '剪影',
    LegalCopyright: '剪影',
    OriginalFilename: exeName,
    InternalName: 'Jianying',
    FileVersion: pkg.version,
    ProductVersion: pkg.version,
  });
  vi.outputToResourceEntries(res.entries);

  res.outputResource(exe);
  const out = Buffer.from(exe.generate());
  fs.writeFileSync(exePath, out);
  console.log(`[afterPack] patched icon & version info: ${exePath} (${out.length} bytes)`);
};
