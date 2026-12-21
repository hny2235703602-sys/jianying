'use strict';

const fs = require('fs');
const path = require('path');
const {
  BrowserWindow, nativeImage, clipboard, dialog, Menu, screen, app,
} = require('electron');
const { timestampTag, dataUrlToBuffer } = require('./store');

class PinManager {
  constructor({ preloadPath, store, rendererDir }) {
    this.preloadPath = preloadPath;
    this.store = store;
    this.rendererDir = rendererDir;
    this.pins = new Map(); // id -> { win, data, scale }
    this.nextId = 1;
    this.lastImageDataUrl = null;
  }

  setLastImage(dataUrl) {
    if (dataUrl) this.lastImageDataUrl = dataUrl;
  }

  registerIpc(ipcMain) {
    const pinOf = (event) => {
      for (const [id, p] of this.pins) {
        if (p.win && !p.win.isDestroyed() && p.win.webContents.id === event.sender.id) return { id, ...p };
      }
      return null;
    };

    ipcMain.handle('pin:get-data', (event) => {
      const p = pinOf(event);
      return p ? p.data : null;
    });

    ipcMain.handle('pin:menu', async (event) => {
      const p = pinOf(event);
      if (!p) return null;
      return await new Promise((resolve) => {
        let done = false;
        const finish = (v) => { if (!done) { done = true; resolve(v); } };
        const items = [
          { label: '复制', click: () => finish('copy') },
          { label: '另存为…', click: () => finish('save') },
          { type: 'separator' },
          { label: '顺时针旋转 90°', click: () => finish('rotate') },
          { label: '水平翻转', click: () => finish('flip') },
          { label: '灰度', click: () => finish('gray') },
          { type: 'separator' },
          { label: '关闭', click: () => finish('close') },
        ];
        if (this.pins.size > 1) items.push({ label: '关闭全部贴图', click: () => finish('closeAll') });
        const menu = Menu.buildFromTemplate(items);
        menu.popup({ window: p.win, callback: () => finish(null) });
      });
    });

    ipcMain.handle('pin:copy', (event, { dataUrl }) => {
      try {
        const img = nativeImage.createFromDataURL(dataUrl);
        if (img.isEmpty()) return false;
        clipboard.writeImage(img);
        return true;
      } catch (err) {
        console.error('[pin] copy failed:', err);
        return false;
      }
    });

    ipcMain.handle('pin:save', async (event, { dataUrl }) => {
      const win = BrowserWindow.fromWebContents(event.sender);
      const res = await dialog.showSaveDialog(win, {
        title: '贴图另存为',
        defaultPath: path.join(app.getPath('pictures'), `剪影_贴图_${timestampTag()}.png`),
        filters: [{ name: 'PNG 图片', extensions: ['png'] }],
      });
      if (res.canceled || !res.filePath) return null;
      try {
        fs.writeFileSync(res.filePath, dataUrlToBuffer(dataUrl));
        return res.filePath;
      } catch (err) {
        console.error('[pin] save failed:', err);
        return null;
      }
    });

    ipcMain.handle('pin:set-bounds', (event, b) => {
      const win = BrowserWindow.fromWebContents(event.sender);
      if (!win || win.isDestroyed() || !b) return false;
      const width = Math.max(24, Math.min(12000, Math.round(b.width)));
      const height = Math.max(24, Math.min(12000, Math.round(b.height)));
      win.setBounds({ x: Math.round(b.x), y: Math.round(b.y), width, height }, false);
      return true;
    });

    ipcMain.handle('pin:set-opacity', (event, { opacity }) => {
      const win = BrowserWindow.fromWebContents(event.sender);
      if (!win || win.isDestroyed()) return false;
      win.setOpacity(Math.max(0.15, Math.min(1, Number(opacity) || 1)));
      return true;
    });

    ipcMain.handle('pin:close', (event) => {
      const win = BrowserWindow.fromWebContents(event.sender);
      if (win && !win.isDestroyed()) win.close();
      return true;
    });

    ipcMain.handle('pin:close-all', () => {
      this.closeAll();
      return true;
    });
  }

  _workAreaForCursor() {
    const pt = screen.getCursorScreenPoint();
    const disp = screen.getDisplayNearestPoint(pt);
    return { disp, area: disp.workArea };
  }

  _createWindow(data, opts = {}) {
    const { disp, area } = this._workAreaForCursor();
    const scale = opts.scale || disp.scaleFactor || 1;
    let w = opts.width || Math.round((data.width || 300) / scale);
    let h = opts.height || Math.round((data.height || 200) / scale);
    const maxW = Math.max(160, Math.round(area.width * 0.9));
    const maxH = Math.max(120, Math.round(area.height * 0.9));
    if (w > maxW || h > maxH) {
      const s = Math.min(maxW / w, maxH / h);
      w = Math.max(40, Math.round(w * s));
      h = Math.max(40, Math.round(h * s));
    }
    const x = opts.x != null ? Math.round(opts.x) : Math.round(area.x + (area.width - w) / 2);
    const y = opts.y != null ? Math.round(opts.y) : Math.round(area.y + (area.height - h) / 2);
    const win = new BrowserWindow({
      x, y, width: w, height: h,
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
      hasShadow: this.store.get('pinShadow') !== false,
      show: false,
      webPreferences: {
        preload: this.preloadPath,
        contextIsolation: true,
        nodeIntegration: false,
        backgroundThrottling: false,
      },
    });
    win.setAlwaysOnTop(true, 'floating');
    win.setMenuBarVisibility(false);
    const id = this.nextId++;
    const entry = { id, win, data, scale };
    this.pins.set(id, entry);
    win.on('closed', () => { this.pins.delete(id); });
    win.loadFile(path.join(this.rendererDir, 'pin', 'index.html'));
    let shown = false;
    const show = () => {
      if (shown || win.isDestroyed()) return;
      shown = true;
      win.showInactive();
    };
    win.once('ready-to-show', show);
    setTimeout(show, 600);
    return entry;
  }

  createFromDataUrl(dataUrl, opts = {}) {
    if (!dataUrl) return null;
    let img;
    try { img = nativeImage.createFromDataURL(dataUrl); } catch (_) { return null; }
    if (!img || img.isEmpty()) return null;
    const size = img.getSize();
    return this._createWindow({ type: 'image', dataUrl, width: size.width, height: size.height }, opts);
  }

  createTextPin(text) {
    const clean = String(text || '').replace(/\r\n/g, '\n');
    const lines = clean.split('\n');
    let lineCount = 0;
    for (const line of lines) {
      // 粗略估算中文 16 字/行（300px 宽，14px 字号）
      lineCount += Math.max(1, Math.ceil([...line].reduce((n, ch) => n + (/[\u2e80-\u9fff\uff00-\uffef]/.test(ch) ? 1 : 0.55), 0) / 17));
    }
    const height = Math.max(80, 30 + lineCount * 22);
    return this._createWindow({ type: 'text', text: clean, width: 300, height });
  }

  pinClipboard() {
    const img = clipboard.readImage();
    if (img && !img.isEmpty()) {
      const url = img.toDataURL();
      this.setLastImage(url);
      return !!this.createFromDataUrl(url);
    }
    const text = clipboard.readText();
    if (text && text.trim()) {
      return !!this.createTextPin(text);
    }
    return false;
  }

  pinLast() {
    if (!this.lastImageDataUrl) return false;
    return !!this.createFromDataUrl(this.lastImageDataUrl);
  }

  showAll() {
    for (const p of this.pins.values()) if (p.win && !p.win.isDestroyed()) { p.win.showInactive(); p.win.setAlwaysOnTop(true, 'floating'); }
  }

  hideAll() {
    for (const p of this.pins.values()) if (p.win && !p.win.isDestroyed()) p.win.hide();
  }

  closeAll() {
    for (const p of [...this.pins.values()]) {
      if (p.win && !p.win.isDestroyed()) p.win.close();
    }
  }

  get count() { return this.pins.size; }
}

module.exports = { PinManager };
