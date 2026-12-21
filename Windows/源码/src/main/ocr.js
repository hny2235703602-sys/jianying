'use strict';

const fs = require('fs');
const path = require('path');
const { BrowserWindow, clipboard, app, nativeImage } = require('electron');
const { dataUrlToBuffer } = require('./store');

class OcrManager {
  constructor({ preloadPath, rendererDir, appRoot, iconPath }) {
    this.preloadPath = preloadPath;
    this.rendererDir = rendererDir;
    this.appRoot = appRoot;
    this.iconPath = iconPath;
    this.worker = null;
    this.workerPromise = null;
    this.win = null;
    this.result = { status: 'idle', text: '', error: '', progress: '' };
  }

  _unpacked(p) {
    return app.isPackaged ? p.replace('app.asar', 'app.asar.unpacked') : p;
  }

  registerIpc(ipcMain) {
    ipcMain.handle('ocr:get-result', () => this.result);
    ipcMain.handle('ocr:copy', (_e, { text }) => {
      if (text) clipboard.writeText(text);
      return true;
    });
    ipcMain.handle('ocr:close', () => {
      if (this.win && !this.win.isDestroyed()) this.win.close();
      return true;
    });
  }

  _ensureWindow() {
    if (this.win && !this.win.isDestroyed()) return this.win;
    const win = new BrowserWindow({
      width: 560, height: 460,
      minWidth: 420, minHeight: 320,
      title: '文字识别结果 - 剪影',
      icon: this.iconPath,
      backgroundColor: '#f7f8fa',
      show: false,
      alwaysOnTop: true,
      webPreferences: {
        preload: this.preloadPath,
        contextIsolation: true,
        nodeIntegration: false,
      },
    });
    win.setMenuBarVisibility(false);
    win.setAlwaysOnTop(true, 'screen-saver');
    this.win = win;
    win.on('closed', () => { if (this.win === win) this.win = null; });
    win.loadFile(path.join(this.rendererDir, 'ocr', 'index.html'));
    win.once('ready-to-show', () => {
      if (!win.isDestroyed()) {
        win.show();
        win.focus();
      }
    });
    return win;
  }

  _push() {
    if (this.win && !this.win.isDestroyed()) {
      this.win.webContents.send('ocr:progress', this.result);
    }
  }

  async _ensureWorker() {
    if (this.worker) return this.worker;
    if (this.workerPromise) return this.workerPromise;
    this.workerPromise = (async () => {
      const Tesseract = require('tesseract.js');
      const base = this.appRoot;
      const workerPath = this._unpacked(path.join(base, 'node_modules', 'tesseract.js', 'src', 'worker-script', 'node', 'index.js'));
      const corePath = this._unpacked(path.join(base, 'node_modules', 'tesseract.js-core'));
      const langPath = this._unpacked(path.join(base, 'assets', 'tessdata'));
      const worker = await Tesseract.createWorker(['chi_sim', 'eng'], 1, {
        workerPath,
        corePath,
        langPath,
        gzip: false,
        cacheMethod: 'none',
        logger: (m) => {
          if (!m) return;
          if (m.status === 'recognizing text') {
            const p = Math.round((m.progress || 0) * 100);
            this.result = { ...this.result, progress: `正在识别文字… ${p}%` };
          } else if (m.status) {
            this.result = { ...this.result, progress: '正在准备识别引擎…' };
          }
          this._push();
        },
        errorHandler: (e) => console.error('[ocr worker]', e),
      });
      this.worker = worker;
      return worker;
    })();
    try {
      return await this.workerPromise;
    } catch (err) {
      this.workerPromise = null;
      throw err;
    }
  }

  async recognize(dataUrl) {
    this.result = { status: 'running', text: '', error: '', progress: '正在准备识别引擎…' };
    this._ensureWindow();
    // 等窗口加载完成后推送状态
    setTimeout(() => this._push(), 300);
    try {
      const buf = dataUrlToBuffer(dataUrl);
      if (!buf.length) throw new Error('空图片');
      const worker = await this._ensureWorker();
      this.result = { ...this.result, progress: '正在识别文字…' };
      this._push();
      const { data } = await worker.recognize(buf);
      let text = String((data && data.text) || '').replace(/\r\n/g, '\n').replace(/\n{3,}/g, '\n\n').trim();
      if (text) clipboard.writeText(text);
      this.result = { status: 'done', text, error: '', progress: '' };
    } catch (err) {
      console.error('[ocr] failed:', err);
      this.result = { status: 'error', text: '', error: String((err && err.message) || err), progress: '' };
    }
    this._push();
    if (this.win && !this.win.isDestroyed()) {
      if (this.win.isMinimized()) this.win.restore();
      this.win.show();
      this.win.focus();
    }
    return this.result;
  }

  async terminate() {
    if (this.worker) {
      try { await this.worker.terminate(); } catch (_) { /* ignore */ }
      this.worker = null;
      this.workerPromise = null;
    }
  }
}

module.exports = { OcrManager };
