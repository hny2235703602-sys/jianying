'use strict';

const { contextBridge, ipcRenderer } = require('electron');

const INVOKE_CHANNELS = new Set([
  'app:get-bootstrap',
  'app:copy-text',
  'prefs:set',
  'prefs:open-history',
  'prefs:open-about-tab',
  'dialog:custom-size-submit',
  'dialog:custom-size-cancel',
  'dialog:pick-save-path',
  'snip:get-session',
  'snip:editing',
  'snip:finish',
  'snip:commit',
  'snip:save-dialog',
  'snip:ocr',
  'snip:refresh',
  'snip:start-long',
  'snip:get-ocr-state',
  'pin:get-data',
  'pin:menu',
  'pin:copy',
  'pin:save',
  'pin:set-bounds',
  'pin:set-opacity',
  'pin:close',
  'pin:close-all',
  'ocr:get-result',
  'ocr:copy',
  'ocr:close',
]);

const SEND_CHANNELS = new Set([
  'long:resize-start',
  'long:resize-move',
  'long:resize-end',
  'long:finish',
  'long:cancel',
]);

const ON_CHANNELS = new Set([
  'long:update',
  'long:state',
  'ocr:progress',
  'prefs:select-tab',
]);

contextBridge.exposeInMainWorld('jy', {
  platform: process.platform,
  invoke(channel, payload) {
    if (!INVOKE_CHANNELS.has(channel)) return Promise.reject(new Error(`channel not allowed: ${channel}`));
    return ipcRenderer.invoke(channel, payload);
  },
  send(channel, payload) {
    if (!SEND_CHANNELS.has(channel)) return;
    ipcRenderer.send(channel, payload);
  },
  on(channel, listener) {
    if (!ON_CHANNELS.has(channel)) return () => {};
    const wrapped = (_event, ...args) => listener(...args);
    ipcRenderer.on(channel, wrapped);
    return () => ipcRenderer.removeListener(channel, wrapped);
  },
});
