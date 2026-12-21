'use strict';

const path = require('path');
const { BrowserWindow, screen, nativeImage, globalShortcut, clipboard } = require('electron');
const { LongStitcher } = require('./stitch');
const capture = require('./capture');
const { saveHistoryFile } = require('./store');

const BORDER_COLOR = '#2f7cf6';
const HUD_W = 292;
const HUD_H = 252;
const HANDLE_W = 148;
const HANDLE_H = 16;

class LongManager {
  constructor({ preloadPath, rendererDir, store, pinManager, iconPath }) {
    this.preloadPath = preloadPath;
    this.rendererDir = rendererDir;
    this.store = store;
    this.pinManager = pinManager;
    this.iconPath = iconPath;
    this.snip = null;
    this.active = false;
    this.region = null;
    this.displayId = 0;
    this.stitcher = null;
    this.timer = null;
    this.busy = false;
    this.resizing = false;
    this.resizeEdge = null;
    this.resizeAnchor = null;
    this.chrome = [];
    this.topHandle = null;
    this.bottomHandle = null;
    this.hud = null;
    this.lastHudAt = 0;
    this.lastChromeChange = 0;
    this.startedAt = 0;
  }

  setSnip(snip) { this.snip = snip; }

  registerIpc(ipcMain) {
    ipcMain.on('long:resize-start', (_e, { edge }) => this._resizeStart(edge));
    ipcMain.on('long:resize-move', () => this._resizeMove());
    ipcMain.on('long:resize-end', () => this._resizeEnd());
    ipcMain.on('long:finish', () => this.finish());
    ipcMain.on('long:cancel', () => this.cancel());
  }

  _display() {
    return screen.getAllDisplays().find((d) => d.id === this.displayId) || capture.displayContaining({ x: this.region.x + 1, y: this.region.y + 1 });
  }

  start(regionDIP) {
    if (this.active) this.cancel();
    if (!regionDIP || regionDIP.width < 24 || regionDIP.height < 24) return false;
    const disp = capture.displayIntersecting(regionDIP);
    let r = capture.clampRect(regionDIP, disp.bounds);
    if (r.width < 24 || r.height < 24) return false;
    // 最小高度 36，保证拼接算法有足够重叠区
    if (r.height < 36) r = { ...r, height: 36 };
    this.region = r;
    this.displayId = disp.id;
    this.active = true;
    this.stitcher = null;
    this.busy = false;
    this.resizing = false;
    this.lastHudAt = 0;
    this.startedAt = Date.now();
    this._createChrome();
    // 长截屏期间接管 Esc / Enter（HUD 失去焦点后依然可用）
    try {
      this._escRegistered = globalShortcut.register('Esc', () => this.cancel());
      this._enterRegistered = globalShortcut.register('Return', () => this.finish());
    } catch (_) { /* ignore */ }
    this.timer = setInterval(() => { this._tick(); }, 220);
    this._tick();
    return true;
  }

  _strip(bounds) {
    const w = new BrowserWindow({
      ...bounds,
      frame: false,
      transparent: false,
      backgroundColor: BORDER_COLOR,
      resizable: false,
      movable: false,
      minimizable: false,
      maximizable: false,
      fullscreenable: false,
      skipTaskbar: true,
      focusable: false,
      hasShadow: false,
      show: true,
      webPreferences: { contextIsolation: true, nodeIntegration: false },
    });
    w.setIgnoreMouseEvents(true);
    w.setAlwaysOnTop(true, 'screen-saver');
    w.setContentProtection(true);
    w.setMenuBarVisibility(false);
    // 空页面用纯色背景，保证不同 Windows 版本下都是蓝色细边
    w.loadURL('data:text/html;charset=utf-8,' + encodeURIComponent('<body style="margin:0;background:#2f7cf6;overflow:hidden"></body>')).catch(() => {});
    return w;
  }

  _handle(edge) {
    const w = new BrowserWindow({
      x: 0, y: 0, width: HANDLE_W, height: HANDLE_H,
      frame: false,
      transparent: true,
      backgroundColor: '#00000000',
      resizable: false,
      movable: false,
      minimizable: false,
      maximizable: false,
      fullscreenable: false,
      skipTaskbar: true,
      alwaysOnTop: true,
      hasShadow: false,
      show: false,
      webPreferences: {
        preload: this.preloadPath,
        contextIsolation: true,
        nodeIntegration: false,
      },
    });
    w.setAlwaysOnTop(true, 'screen-saver');
    w.setContentProtection(true);
    w.setMenuBarVisibility(false);
    w.loadFile(path.join(this.rendererDir, 'long', 'handle.html'), { query: { edge } });
    w.once('ready-to-show', () => { if (!w.isDestroyed()) w.showInactive(); });
    this.chrome.push(w);
    return w;
  }

  _createChrome() {
    const disp = this._display();
    const b = disp.bounds;
    // 四条 2px 蓝边放在选区外侧，正常不会进入截图；同时开启内容保护，避免被自己抓到
    const top = this._strip({ x: Math.round(this.region.x - 1), y: Math.round(this.region.y - 2), width: Math.round(this.region.width + 2), height: 2 });
    const bottom = this._strip({ x: Math.round(this.region.x - 1), y: Math.round(this.region.y + this.region.height), width: Math.round(this.region.width + 2), height: 2 });
    const left = this._strip({ x: Math.round(this.region.x - 2), y: Math.round(this.region.y), width: 2, height: Math.round(this.region.height) });
    const right = this._strip({ x: Math.round(this.region.x + this.region.width), y: Math.round(this.region.y), width: 2, height: Math.round(this.region.height) });
    this.chrome.push(top, bottom, left, right);

    this.borderTop = top; this.borderBottom = bottom; this.borderLeft = left; this.borderRight = right;
    this.topHandle = this._handle('top');
    this.bottomHandle = this._handle('bottom');

    // HUD
    const hud = new BrowserWindow({
      x: 0, y: 0, width: HUD_W, height: HUD_H,
      frame: false,
      transparent: true,
      backgroundColor: '#00000000',
      resizable: false,
      movable: false,
      minimizable: false,
      maximizable: false,
      fullscreenable: false,
      skipTaskbar: true,
      alwaysOnTop: true,
      hasShadow: true,
      show: false,
      icon: this.iconPath,
      webPreferences: {
        preload: this.preloadPath,
        contextIsolation: true,
        nodeIntegration: false,
        backgroundThrottling: false,
      },
    });
    hud.setAlwaysOnTop(true, 'screen-saver');
    hud.setContentProtection(true);
    hud.setMenuBarVisibility(false);
    hud.loadFile(path.join(this.rendererDir, 'long', 'hud.html'));
    hud.once('ready-to-show', () => { if (!hud.isDestroyed()) hud.showInactive(); });
    hud.webContents.on('did-finish-load', () => { this._pushHud(true); });
    this.hud = hud;
    this.chrome.push(hud);

    this._layoutChrome();
    this.lastChromeChange = Date.now();
  }

  _layoutChrome() {
    if (!this.active || !this.region) return;
    const r = this.region;
    const disp = this._display();
    const b = disp.bounds;
    const rx = Math.round(r.x), ry = Math.round(r.y), rw = Math.round(r.width), rh = Math.round(r.height);
    const setB = (w, x, y, width, height) => {
      if (w && !w.isDestroyed()) w.setBounds({ x: Math.round(x), y: Math.round(y), width: Math.max(1, Math.round(width)), height: Math.max(1, Math.round(height)) }, false);
    };
    setB(this.borderTop, rx - 1, ry - 2, rw + 2, 2);
    setB(this.borderBottom, rx - 1, ry + rh, rw + 2, 2);
    setB(this.borderLeft, rx - 2, ry, 2, rh);
    setB(this.borderRight, rx + rw, ry, 2, rh);

    // 上下拉伸手柄：优先放在选区外，贴边时收到选区内（内容保护保证不会被拍进长图）
    let ty = ry - HANDLE_H - 2;
    if (ty < b.y) ty = ry + 2;
    let by = ry + rh + 2;
    if (by + HANDLE_H > b.y + b.height) by = ry + rh - HANDLE_H - 2;
    const hx = rx + rw / 2 - HANDLE_W / 2;
    setB(this.topHandle, hx, ty, HANDLE_W, HANDLE_H);
    setB(this.bottomHandle, hx, by, HANDLE_W, HANDLE_H);

    // HUD：优先右侧/左侧，再上下，最后放进选区内侧（内容保护）
    let hx2, hy2;
    const gap = 12;
    if (rx + rw + gap + HUD_W <= b.x + b.width - 6) {
      hx2 = rx + rw + gap; hy2 = ry;
    } else if (rx - gap - HUD_W >= b.x + 6) {
      hx2 = rx - gap - HUD_W; hy2 = ry;
    } else if (ry + rh + gap + HUD_H <= b.y + b.height - 6) {
      hx2 = Math.min(Math.max(b.x + 6, rx + rw - HUD_W), b.x + b.width - HUD_W - 6); hy2 = ry + rh + gap;
    } else if (ry - gap - HUD_H >= b.y + 6) {
      hx2 = Math.min(Math.max(b.x + 6, rx + rw - HUD_W), b.x + b.width - HUD_W - 6); hy2 = ry - gap - HUD_H;
    } else {
      hx2 = Math.min(rx + rw - HUD_W - 10, b.x + b.width - HUD_W - 6);
      hx2 = Math.max(b.x + 6, hx2);
      hy2 = Math.min(ry + 10, b.y + b.height - HUD_H - 6);
      hy2 = Math.max(b.y + 6, hy2);
    }
    setB(this.hud, hx2, hy2, HUD_W, HUD_H);
  }

  _captureNative() {
    return capture.captureRegionNative(this._display(), this.region);
  }

  async _tick() {
    if (!this.active || this.busy || this.resizing) return;
    if (!this.stitcher) {
      if (Date.now() - this.lastChromeChange < 320) return;
      this.busy = true;
      try {
        const img = await this._captureNative();
        if (!img || !this.active || this.resizing) return;
        const size = img.getSize();
        const buf = img.toBitmap();
        if (!size.width || !size.height || buf.length < size.width * size.height * 4) return;
        this.stitcher = new LongStitcher({ w: size.width, h: size.height, data: buf });
        this._pushHud(true);
      } catch (err) {
        console.error('[long] first frame failed:', err);
      } finally {
        this.busy = false;
      }
      return;
    }
    this.busy = true;
    try {
      const img = await this._captureNative();
      if (!img || !this.active || this.resizing || !this.stitcher) return;
      const size = img.getSize();
      if (size.width !== this.stitcher.width || size.height !== this.stitcher.viewportH) return;
      const r = this.stitcher.process(img.toBitmap(), 0);
      if (r.changed) this._pushHud(false);
    } catch (err) {
      console.error('[long] tick failed:', err);
    } finally {
      this.busy = false;
    }
  }

  _pushHud(force) {
    if (!this.hud || this.hud.isDestroyed() || !this.stitcher) return;
    const now = Date.now();
    if (!force && now - this.lastHudAt < 180) return;
    this.lastHudAt = now;
    try {
      const acc = this.stitcher.accumulated();
      const img = nativeImage.createFromBitmap(acc.data, { width: acc.w, height: acc.h });
      let previewImg = img;
      const maxPreviewH = 150;
      if (acc.h > maxPreviewH) previewImg = img.resize({ height: maxPreviewH, quality: 'good' });
      const preview = previewImg.toDataURL();
      this.hud.webContents.send('long:update', {
        preview, width: acc.w, height: acc.h, segs: this.stitcher.segs, ready: true,
      });
    } catch (err) {
      console.error('[long] preview failed:', err);
    }
  }

  _resizeStart(edge) {
    if (!this.active || (edge !== 'top' && edge !== 'bottom')) return;
    this.resizing = true;
    this.resizeEdge = edge;
    this.resizeAnchor = { ...this.region };
    this._resizeStartY = screen.getCursorScreenPoint().y;
  }

  _resizeMove() {
    if (!this.active || !this.resizing || !this.resizeAnchor) return;
    const disp = this._display();
    const b = disp.bounds;
    const a = this.resizeAnchor;
    const curY = screen.getCursorScreenPoint().y;
    if (this._resizeStartY == null) this._resizeStartY = curY;
    const dy = curY - this._resizeStartY;
    const minH = 36;
    if (this.resizeEdge === 'bottom') {
      let bottom = Math.min(b.y + b.height, Math.max(a.y + minH, a.y + a.height + dy));
      this.region = { x: a.x, y: a.y, width: a.width, height: bottom - a.y };
    } else {
      let top = Math.max(b.y, Math.min(a.y + a.height - minH, a.y + dy));
      this.region = { x: a.x, y: top, width: a.width, height: a.y + a.height - top };
    }
    this._layoutChrome();
  }

  _resizeEnd() {
    if (!this.resizing) return;
    this.resizing = false;
    this._resizeStartY = null;
    this.resizeEdge = null;
    this.resizeAnchor = null;
    // 高度变化后重新开始拼接（从新视口第一帧起）
    this.stitcher = null;
    this.lastChromeChange = 0;
    this._pushHudMessage('选区已调整，等待新画面…');
  }

  _pushHudMessage(msg) {
    if (this.hud && !this.hud.isDestroyed()) {
      this.hud.webContents.send('long:update', { message: msg, ready: false });
    }
  }

  _destroyChrome() {
    if (this.timer) { clearInterval(this.timer); this.timer = null; }
    try {
      if (this._escRegistered) { globalShortcut.unregister('Esc'); this._escRegistered = false; }
      if (this._enterRegistered) { globalShortcut.unregister('Return'); this._enterRegistered = false; }
    } catch (_) { /* ignore */ }
    for (const w of this.chrome) {
      if (w && !w.isDestroyed()) { try { w.close(); } catch (_) { /* ignore */ } }
    }
    this.chrome = [];
    this.topHandle = this.bottomHandle = this.hud = null;
    this.borderTop = this.borderBottom = this.borderLeft = this.borderRight = null;
  }

  async finish() {
    if (!this.active || this._finishing) return;
    this._finishing = true;
    // 收尾再抓一帧
    if (this.stitcher && !this.resizing) {
      try {
        const img = await this._captureNative();
        if (img) {
          const size = img.getSize();
          if (size.width === this.stitcher.width && size.height === this.stitcher.viewportH) {
            this.stitcher.process(img.toBitmap(), 0);
          }
        }
      } catch (_) { /* ignore */ }
    }
    const st = this.stitcher;
    const disp = this._display();
    this.active = false;
    this._finishing = false;
    this._destroyChrome();
    this.stitcher = null;
    this.region = null;
    if (!st) return;
    try {
      const acc = st.accumulated();
      const out = nativeImage.createFromBitmap(acc.data, { width: acc.w, height: acc.h });
      const dataUrl = out.toDataURL();
      // 与 macOS 版一致：长图拼接完成后先放入剪贴板，再进入标注界面
      try { clipboard.writeImage(out); } catch (err) { console.error('[long] clipboard failed:', err); }
      this.pinManager.setLastImage(dataUrl);
      if (this.store.get('history')) saveHistoryFile(this.store, dataUrl, 'Long_');
      if (this.snip) {
        setTimeout(() => {
          this.snip.editLong({ dataUrl, width: acc.w, height: acc.h, displayId: disp.id });
        }, 80);
      }
    } catch (err) {
      console.error('[long] finish failed:', err);
    }
  }

  cancel() {
    if (!this.active) return;
    this.active = false;
    this._finishing = false;
    this._destroyChrome();
    this.stitcher = null;
    this.region = null;
    this.resizing = false;
    this.busy = false;
  }
}

module.exports = { LongManager };
