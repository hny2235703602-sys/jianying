// 由 assets/icon.png 生成 Windows 用的多尺寸 icon.ico
const fs = require('fs');
const path = require('path');
const pngToIcoMod = require('png-to-ico');
const pngToIco = pngToIcoMod.default || pngToIcoMod;

(async () => {
  const assets = path.join(__dirname, '..', 'assets');
  const src = path.join(assets, 'icon.png');
  const ico = await pngToIco(src);
  fs.writeFileSync(path.join(assets, 'icon.ico'), ico);
  console.log('icon.ico generated:', ico.length, 'bytes');
})();
