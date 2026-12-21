'use strict';

const path = require('path');
const {
  app, BrowserWindow, Tray, Menu, globalShortcut, ipcMain, nativeImage, screen, shell, dialog, clipboard,
} = require('electron');

const { Store } = require('./store');
const { PinManager } = require('./pins');
const { OcrManager } = require('./ocr');
const { LongManager } = require('./long');
const { SnipSession } = require('./snip');
const capture = require('./capture');

const APP_NAME = '剪影';
const APP_ID = 'com.local.jianying.windows';

let store = null;
let tray = null;
let pinManager = null;
let ocrManager = null;
let longManager = null;
let snipSession = null;
let prefsWin = null;
let prefsTab = 'general';
let customWin = null;
let customResolve = null;
let quitting = false;

const paths = {
  appRoot: null,
  preload: null,
  renderer: null,
  assets: null,
  iconIco: null,
  iconPng: null,
  trayPng: null,
};

function initPaths() {
  paths.appRoot = app.getAppPath();
  paths.preload = path.join(__dirname, '..', 'preload', 'preload.js');
  paths.renderer = path.join(__dirname, '..', 'renderer');
  paths.assets = path.join(paths.appRoot, 'assets');
  // 打包后图标与 OCR 模型在 app.asar.unpacked 中，使用真实磁盘路径更稳妥
  const runtimeRoot = app.isPackaged ? paths.appRoot.replace(/app\.asar$/, 'app.asar.unpacked') : paths.appRoot;
  paths.runtimeAssets = path.join(runtimeRoot, 'assets');
  paths.iconIco = path.join(paths.runtimeAssets, 'icon.ico');
  paths.iconPng = path.join(paths.runtimeAssets, 'icon.png');
  paths.trayPng = path.join(paths.runtimeAssets, 'tray-icon.png');
}

// ─────────── 首选项窗口 ───────────

function openPrefs(tab) {
  if (tab) prefsTab = tab;
  if (prefsWin && !prefsWin.isDestroyed()) {
    prefsWin.show();
    prefsWin.focus();
    if (tab) prefsWin.webContents.send('prefs:select-tab', tab);
    return;
  }
  prefsWin = new BrowserWindow({
    width: 580, height: 600,
    resizable: false,
    maximizable: false,
    fullscreenable: false,
    title: '剪影 首选项',
    icon: paths.iconIco,
    backgroundColor: '#f5f6f8',
    show: false,
    webPreferences: {
      preload: paths.preload,
      contextIsolation: true,
      nodeIntegration: false,
    },
  });
  prefsWin.setMenuBarVisibility(false);
  prefsWin.loadFile(path.join(paths.renderer, 'prefs', 'index.html'));
  prefsWin.once('ready-to-show', () => {
    if (!prefsWin || prefsWin.isDestroyed()) return;
    prefsWin.show();
    prefsWin.focus();
    if (prefsTab && prefsTab !== 'general') prefsWin.webContents.send('prefs:select-tab', prefsTab);
  });
  prefsWin.on('closed', () => { prefsWin = null; });
}

// ─────────── 自定义尺寸截屏对话框 ───────────

function askCustomSize() {
  return new Promise((resolve) => {
    if (customWin && !customWin.isDestroyed()) {
      customWin.show();
      customWin.focus();
      resolve(null);
      return;
    }
    customResolve = resolve;
    customWin = new BrowserWindow({
      width: 330, height: 230,
      resizable: false,
      maximizable: false,
      minimizable: false,
      fullscreenable: false,
      title: '自定义尺寸截屏',
      icon: paths.iconIco,
      backgroundColor: '#f5f6f8',
      show: false,
      alwaysOnTop: true,
      webPreferences: {
        preload: paths.preload,
        contextIsolation: true,
        nodeIntegration: false,
      },
    });
    customWin.setMenuBarVisibility(false);
    customWin.loadFile(path.join(paths.renderer, 'customsize', 'index.html'));
    customWin.once('ready-to-show', () => {
      if (customWin && !customWin.isDestroyed()) { customWin.show(); customWin.focus(); }
    });
    customWin.on('closed', () => {
      customWin = null;
      if (customResolve) { customResolve(null); customResolve = null; }
    });
  });
}

function finishCustomSize(result) {
  const resolve = customResolve;
  customResolve = null;
  if (customWin && !customWin.isDestroyed()) customWin.close();
  if (resolve) resolve(result);
}

// ─────────── 托盘 ───────────

function buildTrayMenu() {
  const template = [
    { label: '截屏', accelerator: 'F1', click: () => snipSession.start() },
    { label: '重复上一次区域', click: () => snipSession.startLastRegion() },
    { label: '活动窗口截屏', click: () => { snipSession.startActiveWindow(); } },
    { label: '延时 3 秒截屏', click: () => snipSession.startDelayed(3) },
    { label: '自定义尺寸截屏…', click: async () => {
      const size = await askCustomSize();
      if (!size) return;
      const p = screen.getCursorScreenPoint();
      // 等对话框完全消失再抓屏，避免把对话框截进画面
      await new Promise((r) => setTimeout(r, 260));
      snipSession.startAtRegion({ x: p.x - size.width / 2, y: p.y - size.height / 2, width: size.width, height: size.height });
    } },
    { label: '长截屏', click: () => snipSession.start({ autoLong: true }) },
    { label: '白板模式', click: () => snipSession.start({ mode: 'whiteboard' }) },
    { label: '透明白板', click: () => snipSession.start({ mode: 'clearboard' }) },
    { type: 'separator' },
    { label: '贴图（剪贴板）', accelerator: 'F3', click: () => pinClipboard() },
    { label: '最近一次截图贴图', click: () => { if (!pinManager.pinLast()) notifyEmpty('还没有可贴图的截图'); } },
    { label: '显示全部贴图', click: () => pinManager.showAll() },
    { label: '隐藏全部贴图', click: () => pinManager.hideAll() },
    { label: '截图历史目录', click: () => { shell.openPath(store.historyDir()); } },
    { type: 'separator' },
    { label: '首选项…', click: () => openPrefs('general') },
    { label: '关于剪影', click: () => openPrefs('about') },
    { type: 'separator' },
    { label: '退出', click: () => { quitting = true; app.quit(); } },
  ];
  return Menu.buildFromTemplate(template);
}

function notifyEmpty(content) {
  try {
    if (tray) tray.displayBalloon({ iconType: 'info', title: APP_NAME, content });
  } catch (_) { /* ignore */ }
}

function pinClipboard() {
  if (!pinManager.pinClipboard()) notifyEmpty('剪贴板里没有图片或文字');
}

function createTray() {
  const icon = nativeImage.createFromPath(paths.trayPng);
  tray = new Tray(icon);
  tray.setToolTip('剪影 - 截图 · 标注 · 贴图');
  tray.setContextMenu(buildTrayMenu());
  tray.on('click', () => { snipSession.start(); });
  if (!store.get('trayHintShown')) {
    store.set('trayHintShown', true);
    setTimeout(() => {
      notifyEmpty('剪影已启动：按 F1 截屏，F3 贴图，右键托盘图标打开菜单');
    }, 1500);
  }
}

// ─────────── 全局 IPC ───────────

function registerIpc() {
  ipcMain.handle('app:get-bootstrap', () => ({
    prefs: store.all,
    version: app.getVersion(),
    historyDir: store.historyDir(),
    platform: process.platform,
    appName: APP_NAME,
  }));

  ipcMain.handle('app:copy-text', (_e, { text }) => {
    if (text) clipboard.writeText(String(text));
    return true;
  });

  ipcMain.handle('prefs:set', (_e, { key, value }) => {
    if (!key) return store.all;
    if (key === 'mosaicBlock' || key === 'blurRadius') {
      const n = Math.round(Number(value));
      store.set(key, Math.max(4, Math.min(24, Number.isFinite(n) ? n : (key === 'mosaicBlock' ? 8 : 10))));
    } else {
      store.set(key, value);
    }
    return store.all;
  });

  ipcMain.handle('prefs:open-history', () => { shell.openPath(store.historyDir()); return true; });

  ipcMain.handle('dialog:custom-size-submit', (_e, { width, height }) => {
    const w = Math.max(20, Math.min(10000, Math.round(Number(width) || 800)));
    const h = Math.max(20, Math.min(10000, Math.round(Number(height) || 500)));
    finishCustomSize({ width: w, height: h });
    return true;
  });
  ipcMain.handle('dialog:custom-size-cancel', () => { finishCustomSize(null); return true; });
  ipcMain.handle('dialog:pick-save-path', () => null);
}

// ─────────── 应用生命周期 ───────────

const gotLock = app.requestSingleInstanceLock();
if (!gotLock) {
  app.quit();
} else {
  app.on('second-instance', () => {
    if (snipSession) snipSession.start();
  });

  app.whenReady().then(() => {
    app.setAppUserModelId(APP_ID);
    if (app.dock) app.dock.hide();
    initPaths();

    store = new Store();
    pinManager = new PinManager({ preloadPath: paths.preload, store, rendererDir: paths.renderer });
    ocrManager = new OcrManager({ preloadPath: paths.preload, rendererDir: paths.renderer, appRoot: paths.appRoot, iconPath: paths.iconIco });
    longManager = new LongManager({ preloadPath: paths.preload, rendererDir: paths.renderer, store, pinManager, iconPath: paths.iconIco });
    snipSession = new SnipSession({
      preloadPath: paths.preload, rendererDir: paths.renderer, store, pinManager, ocr: ocrManager,
      getLong: () => longManager, iconPath: paths.iconIco,
    });
    longManager.setSnip(snipSession);

    registerIpc();
    pinManager.registerIpc(ipcMain);
    ocrManager.registerIpc(ipcMain);
    longManager.registerIpc(ipcMain);
    snipSession.registerIpc(ipcMain);

    createTray();

    const ok1 = globalShortcut.register('F1', () => snipSession.start());
    const ok3 = globalShortcut.register('F3', () => pinClipboard());
    if (!ok1) console.warn('[shortcut] F1 register failed');
    if (!ok3) console.warn('[shortcut] F3 register failed');

    // 限制页面跳转 / 新开窗口
    app.on('web-contents-created', (_e, contents) => {
      contents.setWindowOpenHandler(() => ({ action: 'deny' }));
      contents.on('will-navigate', (ev) => { ev.preventDefault(); });
    });

    if (process.argv.includes('--snip')) {
      setTimeout(() => snipSession.start(), 400);
    }
  });

  // 托盘常驻应用：关闭所有窗口不退出
  app.on('window-all-closed', () => { /* keep alive */ });

  app.on('will-quit', () => {
    globalShortcut.unregisterAll();
    if (ocrManager) ocrManager.terminate();
  });

  app.on('before-quit', () => {
    quitting = true;
    if (longManager) longManager.cancel();
    if (snipSession) snipSession.finish();
    pinManager && pinManager.closeAll();
  });
}
