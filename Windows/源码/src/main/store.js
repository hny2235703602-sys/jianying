'use strict';

const fs = require('fs');
const os = require('os');
const path = require('path');
const { app } = require('electron');

const DEFAULT_PREFS = {
  // 与 macOS 版保持同一套偏好键名，方便迁移设置
  loupe: true,
  history: true,
  mosaicBlock: 8,
  blurRadius: 10,
  pinShadow: true,
};

class Store {
  constructor() {
    this.userData = app.getPath('userData');
    this.file = path.join(this.userData, 'prefs.json');
    this.data = { ...DEFAULT_PREFS };
    this.load();
  }

  load() {
    try {
      const raw = JSON.parse(fs.readFileSync(this.file, 'utf8'));
      if (raw && typeof raw === 'object') {
        this.data = { ...DEFAULT_PREFS, ...raw };
      }
    } catch (_) {
      this.data = { ...DEFAULT_PREFS };
    }
  }

  save() {
    try {
      fs.mkdirSync(this.userData, { recursive: true });
      fs.writeFileSync(this.file, JSON.stringify(this.data, null, 2), 'utf8');
    } catch (err) {
      console.error('[store] save failed:', err);
    }
  }

  get(key) {
    if (key in this.data) return this.data[key];
    return DEFAULT_PREFS[key];
  }

  set(key, value) {
    this.data[key] = value;
    this.save();
  }

  get all() {
    const out = {};
    for (const k of Object.keys(DEFAULT_PREFS)) out[k] = this.get(k);
    return out;
  }

  /** 历史截图目录：%USERPROFILE%\.剪影\history（与 macOS 版路径一致） */
  historyDir() {
    const dir = path.join(os.homedir(), '.剪影', 'history');
    try {
      fs.mkdirSync(dir, { recursive: true });
    } catch (_) { /* ignore */ }
    return dir;
  }

  lastRegion() {
    const w = Number(this.data.lastRegionW || 0);
    const h = Number(this.data.lastRegionH || 0);
    if (w < 4 || h < 4) return null;
    return {
      x: Number(this.data.lastRegionX || 0),
      y: Number(this.data.lastRegionY || 0),
      width: w,
      height: h,
    };
  }

  setLastRegion(r) {
    if (!r) return;
    this.data.lastRegionX = r.x;
    this.data.lastRegionY = r.y;
    this.data.lastRegionW = r.width;
    this.data.lastRegionH = r.height;
    this.save();
  }
}

function timestampTag(d = new Date()) {
  const p = (n, l = 2) => String(n).padStart(l, '0');
  return `${d.getFullYear()}${p(d.getMonth() + 1)}${p(d.getDate())}_${p(d.getHours())}${p(d.getMinutes())}${p(d.getSeconds())}_${p(d.getMilliseconds(), 3)}`;
}

function dataUrlToBuffer(dataUrl) {
  const m = /^data:([^;,]+)?(;base64)?,(.*)$/s.exec(dataUrl || '');
  if (!m) return Buffer.alloc(0);
  if (m[2]) return Buffer.from(m[3], 'base64');
  return Buffer.from(decodeURIComponent(m[3]), 'utf8');
}

function savePngDataUrl(dataUrl, filePath) {
  fs.writeFileSync(filePath, dataUrlToBuffer(dataUrl));
}

function saveHistoryFile(store, dataUrl, prefix = '') {
  try {
    const dir = store.historyDir();
    const name = `${prefix}${timestampTag()}.png`;
    const p = path.join(dir, name);
    savePngDataUrl(dataUrl, p);
    return p;
  } catch (err) {
    console.error('[store] save history failed:', err);
    return null;
  }
}

module.exports = { Store, DEFAULT_PREFS, timestampTag, dataUrlToBuffer, savePngDataUrl, saveHistoryFile };
