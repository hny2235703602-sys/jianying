'use strict';

const path = require('path');
const { execFile } = require('child_process');
const { app, screen, desktopCapturer } = require('electron');

function physicalSize(display) {
  return {
    width: Math.max(1, Math.round(display.size.width * display.scaleFactor)),
    height: Math.max(1, Math.round(display.size.height * display.scaleFactor)),
  };
}

function clampRect(r, bounds) {
  const x1 = Math.max(bounds.x, r.x);
  const y1 = Math.max(bounds.y, r.y);
  const x2 = Math.min(bounds.x + bounds.width, r.x + r.width);
  const y2 = Math.min(bounds.y + bounds.height, r.y + r.height);
  return { x: x1, y: y1, width: Math.max(0, x2 - x1), height: Math.max(0, y2 - y1) };
}

function displayContaining(point) {
  const displays = screen.getAllDisplays();
  let best = displays[0];
  let bestArea = -1;
  for (const d of displays) {
    const b = d.bounds;
    const inside = point.x >= b.x && point.x < b.x + b.width && point.y >= b.y && point.y < b.y + b.height;
    const area = inside ? b.width * b.height : 0;
    if (inside && area > bestArea) { best = d; bestArea = area; }
  }
  return best;
}

function displayIntersecting(rect) {
  const displays = screen.getAllDisplays();
  let best = null;
  let bestArea = 0;
  for (const d of displays) {
    const b = d.bounds;
    const x1 = Math.max(b.x, rect.x);
    const y1 = Math.max(b.y, rect.y);
    const x2 = Math.min(b.x + b.width, rect.x + rect.width);
    const y2 = Math.min(b.y + b.height, rect.y + rect.height);
    const area = Math.max(0, x2 - x1) * Math.max(0, y2 - y1);
    if (area > bestArea) { bestArea = area; best = d; }
  }
  return best || displays[0];
}

/** 抓取一块显示器（返回原始分辨率的 NativeImage）。 */
async function captureDisplayNative(display) {
  const { width, height } = physicalSize(display);
  const sources = await desktopCapturer.getSources({
    types: ['screen'],
    thumbnailSize: { width, height },
    fetchWindowIcons: false,
  });
  if (!sources || !sources.length) return null;
  const displays = screen.getAllDisplays();
  let src = sources.find((s) => String(s.display_id) === String(display.id));
  if (!src) {
    const idx = displays.findIndex((d) => d.id === display.id);
    if (idx >= 0 && sources.length === displays.length) src = sources[idx];
  }
  if (!src) src = sources[0];
  if (!src.thumbnail || src.thumbnail.isEmpty()) return null;
  return src.thumbnail;
}

/** 从显示器截图中裁出区域（region 为全局 DIP 坐标）。 */
async function captureRegionNative(display, region) {
  const thumb = await captureDisplayNative(display);
  if (!thumb) return null;
  const b = display.bounds;
  const size = thumb.getSize();
  const sx = size.width / b.width;
  const sy = size.height / b.height;
  const x = Math.round((region.x - b.x) * sx);
  const y = Math.round((region.y - b.y) * sy);
  const w = Math.max(1, Math.round(region.width * sx));
  const h = Math.max(1, Math.round(region.height * sy));
  const cx = Math.max(0, Math.min(size.width - 1, x));
  const cy = Math.max(0, Math.min(size.height - 1, y));
  const cw = Math.max(1, Math.min(size.width - cx, w));
  const ch = Math.max(1, Math.min(size.height - cy, h));
  try {
    return thumb.crop({ x: cx, y: cy, width: cw, height: ch });
  } catch (err) {
    console.error('[capture] crop failed:', err);
    return null;
  }
}

/** 获取屏幕最上层可见窗口矩形（DIP 坐标，Windows 通过 PowerShell 枚举）。 */
function activeWindowRect() {
  return new Promise((resolve) => {
    if (process.platform !== 'win32') { resolve(null); return; }
    // 打包后 __dirname 位于 app.asar 内，PowerShell 无法读取 asar 中的脚本，
    // 因此 win-active.ps1 通过 asarUnpack 放在 app.asar.unpacked 中。
    let script = path.join(__dirname, 'win-active.ps1');
    if (app.isPackaged) script = script.replace(/app\.asar([\\/])/, 'app.asar.unpacked$1');
    execFile(
      'powershell.exe',
      ['-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', script, String(process.pid)],
      { timeout: 6000, windowsHide: true, maxBuffer: 1024 * 1024 },
      (err, stdout) => {
        if (err) { resolve(null); return; }
        try {
          const line = String(stdout || '').trim().split(/\r?\n/).filter(Boolean).pop() || '{}';
          const o = JSON.parse(line);
          if (!o || !o.width || !o.height) { resolve(null); return; }
          let x = o.x, y = o.y, w = o.width, h = o.height;
          if (typeof screen.screenToDipPoint === 'function') {
            const p1 = screen.screenToDipPoint({ x, y });
            const p2 = screen.screenToDipPoint({ x: x + w, y: y + h });
            x = p1.x; y = p1.y; w = p2.x - p1.x; h = p2.y - p1.y;
          } else {
            const s = screen.getPrimaryDisplay().scaleFactor || 1;
            x /= s; y /= s; w /= s; h /= s;
          }
          const rect = { x, y, width: w, height: h };
          const disp = displayIntersecting(rect);
          const clipped = clampRect(rect, disp.bounds);
          resolve(clipped.width > 8 && clipped.height > 8 ? clipped : null);
        } catch (_) {
          resolve(null);
        }
      },
    );
  });
}

module.exports = {
  physicalSize,
  clampRect,
  displayContaining,
  displayIntersecting,
  captureDisplayNative,
  captureRegionNative,
  activeWindowRect,
};
