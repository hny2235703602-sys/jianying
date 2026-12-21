'use strict';

const fs = require('fs');
const path = require('path');
const {
  BrowserWindow, screen, dialog, clipboard, nativeImage, app,
} = require('electron');
const capture = require('./capture');
const { timestampTag, saveHistoryFile, dataUrlToBuffer } = require('./store');

class SnipSession {
  constructor({ preloadPath, rendererDir, store, pinManager, ocr, getLong, iconPath }) {
    this.preloadPath = preloadPath;
    this.rendererDir = rendererDir;
    this.store = store;
    this.pinManager = pinManager;
    this.ocr = ocr;
    this.getLong = getLong;
    this.iconPath = iconPath;
    this.active = false;
    this.mode = null;
    this.autoLong = false;
    this.overlays = new Map(); // displayId -> { win, display, displayId, shot, initialRegion, freeImage }
    this.editData = null;
    this.token = 0;
    this.delayedTimer = null;
    this._ipcRegistered = false;
  }

  registerIpc(ipcMain) {
    if (this._ipcRegistered) return;
    this._ipcRegistered = true;

    const overlayOf = (event) => {
      for (const o of this.overlays.values()) {
        if (o.win && !o.win.isDestroyed() && o.win.webContents.id === event.sender.id) return o;
      }
      return null;
    };

    ipcMain.handle('snip:get-session', (event) => {
      const o = overlayOf(event);
      if (!o) return null;
      return {
        token: this.token,
        mode: this.mode,
        autoLong: this.autoLong,
        display: {
          id: o.display.id,
          bounds: o.display.bounds,
          size: o.display.size,
          scaleFactor: o.display.scaleFactor,
        },
        shot: o.shot ? { dataURL: o.shot.dataUrl, w: o.shot.w, h: o.shot.h } : null,
        editData: this.mode === 'long-edit' ? this.editData : null,
        regionGlobal: o.initialRegion || null,
        freeImage: !!o.freeImage,
        prefs: this.store.all,
        historyDir: this.store.historyDir(),
        version: app.getVersion(),
      };
    });

    ipcMain.handle('snip:editing', (event, displayId) => {
      const key = overlayOf(event);
      if (!key) return false;
      for (const [id, o] of [...this.overlays.entries()]) {
        if (o !== key) {
          this.overlays.delete(id);
          if (o.win && !o.win.isDestroyed()) o.win.close();
        }
      }
      this.modeKey = key.displayId;
      return true;
    });

    ipcMain.handle('snip:finish', () => {
      this.finish();
      return true;
    });

    ipcMain.handle('snip:commit', async (_event, payload) => {
      if (!payload || !payload.dataUrl) return { ok: false };
      const { action, dataUrl, region, mode } = payload;
      this.pinManager.setLastImage(dataUrl);
      if (region && mode === 'snip') this.store.setLastRegion(region);
      if (this.store.get('history') && mode !== 'long-edit') {
        const prefix = (mode === 'whiteboard' || mode === 'clearboard') ? 'Board_' : '';
        saveHistoryFile(this.store, dataUrl, prefix);
      }
      this.finish();
      if (action === 'copy') {
        try {
          const img = nativeImage.createFromDataURL(dataUrl);
          if (!img.isEmpty()) clipboard.writeImage(img);
          return { ok: true };
        } catch (err) {
          console.error('[snip] copy failed:', err);
          return { ok: false, error: String(err) };
        }
      }
      if (action === 'pin') {
        this.pinManager.createFromDataUrl(dataUrl);
        return { ok: true };
      }
      if (action === 'save') {
        const res = await dialog.showSaveDialog({
          title: '保存截图',
          defaultPath: path.join(app.getPath('pictures'), `剪影_${timestampTag()}.png`),
          filters: [{ name: 'PNG 图片', extensions: ['png'] }],
        });
        if (res.canceled || !res.filePath) return { ok: true, canceled: true };
        try {
          fs.writeFileSync(res.filePath, dataUrlToBuffer(dataUrl));
          return { ok: true, path: res.filePath };
        } catch (err) {
          console.error('[snip] save failed:', err);
          return { ok: false, error: String(err) };
        }
      }
      return { ok: false };
    });

    ipcMain.handle('snip:ocr', (_event, { dataUrl }) => {
      this.ocr.recognize(dataUrl).catch((err) => console.error('[snip] ocr failed:', err));
      return { started: true };
    });

    ipcMain.handle('snip:refresh', async (event) => {
      const o = overlayOf(event);
      if (!o) return null;
      if (this.mode === 'long-edit' || this.mode === 'whiteboard' || this.mode === 'clearboard') return null;
      try {
        const img = await capture.captureDisplayNative(o.display);
        if (!img || img.isEmpty()) return null;
        const size = img.getSize();
        o.shot = { dataUrl: img.toDataURL(), w: size.width, h: size.height };
        return { dataURL: o.shot.dataUrl, w: o.shot.w, h: o.shot.h };
      } catch (err) {
        console.error('[snip] refresh failed:', err);
        return null;
      }
    });

    ipcMain.handle('snip:start-long', (_event, { region }) => {
      this.finish();
      const long = this.getLong();
      if (long) long.start(region);
      return true;
    });
  }

  _createOverlay(entry, isKey = false) {
    const { display, displayId, shot, freeImage } = entry;
    const transparent = this.mode === 'clearboard';
    const win = new BrowserWindow({
      x: Math.round(display.bounds.x),
      y: Math.round(display.bounds.y),
      width: Math.round(display.bounds.width),
      height: Math.round(display.bounds.height),
      frame: false,
      transparent,
      backgroundColor: transparent ? '#00000000' : (this.mode === 'long-edit' ? '#14161b' : '#000000'),
      resizable: false,
      movable: false,
      minimizable: false,
      maximizable: false,
      fullscreenable: false,
      skipTaskbar: true,
      alwaysOnTop: true,
      hasShadow: false,
      show: false,
      enableLargerThanScreen: true,
      roundedCorners: false,
      icon: this.iconPath,
      webPreferences: {
        preload: this.preloadPath,
        contextIsolation: true,
        nodeIntegration: false,
        backgroundThrottling: false,
      },
    });
    win.setAlwaysOnTop(true, 'screen-saver');
    win.setMenuBarVisibility(false);
    win.setSkipTaskbar(true);
    try { win.setVisibleOnAllWorkspaces(true, { visibleOnFullScreen: true }); } catch (_) { /* ignore */ }
    entry.win = win;
    this.overlays.set(displayId, entry);
    win.on('closed', () => {
      if (this.overlays.get(displayId) === entry) this.overlays.delete(displayId);
      if (this.overlays.size === 0) {
        // 所有覆盖层都关闭后复位会话状态
        if (!this._closingAll) {
          this.active = false;
          this.mode = null;
          this.editData = null;
          this.autoLong = false;
        }
      }
    });
    win.loadFile(path.join(this.rendererDir, 'snip', 'index.html'), { query: { displayId: String(displayId) } });
    let shown = false;
    const show = () => {
      if (shown || win.isDestroyed()) return;
      shown = true;
      if (isKey) {
        win.show();
        win.moveTop();
        win.focus();
        try { app.focus(); } catch (_) { /* ignore */ }
      } else {
        win.showInactive();
      }
    };
    win.once('ready-to-show', show);
    setTimeout(show, 500);
    return win;
  }

  async start({ mode = 'snip', autoLong = false, region = null } = {}) {
    if (this.active) this.finish();
    if (this.delayedTimer) { clearTimeout(this.delayedTimer); this.delayedTimer = null; }
    const long = this.getLong();
    if (long && long.active) long.cancel();

    this.mode = mode === 'whiteboard' ? 'whiteboard' : mode === 'clearboard' ? 'clearboard' : 'snip';
    this.autoLong = !!autoLong && this.mode === 'snip';
    this.editData = null;
    this.token++;
    this.overlays = new Map();
    this._closingAll = false;

    const cursor = screen.getCursorScreenPoint();
    const cursorDisp = capture.displayContaining(cursor);
    const targets = [];

    if (this.mode === 'whiteboard' || this.mode === 'clearboard') {
      targets.push({ display: cursorDisp, displayId: cursorDisp.id, shot: null, freeImage: false });
    } else if (region) {
      const disp = capture.displayIntersecting(region);
      const clipped = capture.clampRect(region, disp.bounds);
      if (clipped.width < 8 || clipped.height < 8) {
        // 上一次区域已不在当前屏幕范围内：退回普通整屏选区
        return this.start({ mode: 'snip', autoLong: false });
      }
      let img;
      try { img = await capture.captureDisplayNative(disp); } catch (err) { console.error('[snip] capture failed:', err); }
      if (img && !img.isEmpty()) {
        const size = img.getSize();
        targets.push({ display: disp, displayId: disp.id, shot: { dataUrl: img.toDataURL(), w: size.width, h: size.height }, initialRegion: clipped, freeImage: false });
      }
    } else {
      const displays = screen.getAllDisplays();
      for (const d of displays) {
        let img;
        try { img = await capture.captureDisplayNative(d); } catch (err) { console.error('[snip] capture display failed:', err); }
        if (img && !img.isEmpty()) {
          const size = img.getSize();
          targets.push({ display: d, displayId: d.id, shot: { dataUrl: img.toDataURL(), w: size.width, h: size.height }, freeImage: false });
        }
      }
    }

    if (!targets.length) {
      this.mode = null;
      dialog.showMessageBox({
        type: 'warning', title: '剪影', message: '无法截取屏幕',
        detail: '没有拿到屏幕画面。请确认系统允许剪影捕获屏幕后重试。', buttons: ['确定'],
      });
      return;
    }

    this.active = true;
    const keyId = cursorDisp.id;
    let anyKey = false;
    for (const t of targets) {
      const isKey = t.displayId === keyId && !anyKey;
      if (isKey) anyKey = true;
      this._createOverlay(t, isKey);
    }
    if (!anyKey) {
      const first = this.overlays.values().next().value;
      if (first && first.win && !first.win.isDestroyed()) {
        setTimeout(() => { if (first.win && !first.win.isDestroyed()) { first.win.moveTop(); first.win.focus(); } }, 60);
      }
    }
  }

  startAtRegion(region) {
    if (!region) return this.start();
    return this.start({ mode: 'snip', region });
  }

  startLastRegion() {
    const r = this.store.lastRegion();
    if (r) return this.startAtRegion(r);
    return this.start();
  }

  async startActiveWindow() {
    const r = await capture.activeWindowRect();
    if (r) return this.startAtRegion(r);
    return this.start();
  }

  startDelayed(seconds = 3) {
    if (this.delayedTimer) clearTimeout(this.delayedTimer);
    this.delayedTimer = setTimeout(() => {
      this.delayedTimer = null;
      if (!this.active && !(this.getLong() && this.getLong().active)) this.start();
    }, seconds * 1000);
  }

  /** 长截屏完成后，用同一套标注工具编辑长图。 */
  editLong({ dataUrl, width, height, displayId }) {
    if (this.active) this.finish();
    const disp = screen.getAllDisplays().find((d) => d.id === displayId) || screen.getPrimaryDisplay();
    this.mode = 'long-edit';
    this.autoLong = false;
    this.editData = { dataURL: dataUrl, w: width, h: height };
    this.token++;
    this.overlays = new Map();
    this._closingAll = false;
    this.active = true;
    const entry = { display: disp, displayId: disp.id, shot: null, freeImage: true };
    const win = this._createOverlay(entry, true);
    if (win) win.setBackgroundColor('#14161b');
  }

  finish() {
    this._closingAll = true;
    if (this.delayedTimer) { clearTimeout(this.delayedTimer); this.delayedTimer = null; }
    const list = [...this.overlays.values()];
    this.overlays.clear();
    for (const o of list) {
      if (o.win && !o.win.isDestroyed()) {
        try { o.win.close(); } catch (_) { /* ignore */ }
      }
    }
    this.active = false;
    this.mode = null;
    this.autoLong = false;
    this.editData = null;
    this._closingAll = false;
  }
}

module.exports = { SnipSession };
