/* 剪影 Windows 版：首选项窗口 */
(async function () {
  'use strict';
  const api = window.jy;
  const boot = await api.invoke('app:get-bootstrap');
  const prefs = { ...boot.prefs };

  const tabs = document.querySelectorAll('.tab');
  const pages = document.querySelectorAll('.page');

  function selectTab(name) {
    tabs.forEach((t) => t.classList.toggle('active', t.dataset.tab === name));
    pages.forEach((p) => p.classList.toggle('active', p.id === 'page-' + name));
  }
  tabs.forEach((t) => t.addEventListener('click', () => selectTab(t.dataset.tab)));
  api.on('prefs:select-tab', (name) => { if (name) selectTab(name); });

  // 版本 / 历史目录
  document.getElementById('about-version').textContent = `版本 ${boot.version} · Windows 版`;
  document.getElementById('history-dir').textContent = boot.historyDir;
  document.getElementById('history-dir-inline').textContent = boot.historyDir;
  document.getElementById('open-history').addEventListener('click', () => { api.invoke('prefs:open-history'); });

  // 复选框
  document.querySelectorAll('input[type="checkbox"][data-pref]').forEach((el) => {
    const key = el.dataset.pref;
    el.checked = !!prefs[key];
    el.addEventListener('change', async () => {
      prefs[key] = el.checked;
      await api.invoke('prefs:set', { key, value: el.checked });
    });
  });

  // 滑块
  const valMosaic = document.getElementById('val-mosaic');
  const valBlur = document.getElementById('val-blur');
  function syncSlider(el) {
    const key = el.dataset.pref;
    el.value = Number(prefs[key]);
    if (key === 'mosaicBlock') valMosaic.textContent = el.value;
    if (key === 'blurRadius') valBlur.textContent = el.value;
  }
  const timers = {};
  document.querySelectorAll('input[type="range"][data-pref]').forEach((el) => {
    const key = el.dataset.pref;
    syncSlider(el);
    el.addEventListener('input', () => {
      const v = Number(el.value);
      if (key === 'mosaicBlock') valMosaic.textContent = v;
      if (key === 'blurRadius') valBlur.textContent = v;
      prefs[key] = v;
      clearTimeout(timers[key]);
      timers[key] = setTimeout(() => { api.invoke('prefs:set', { key, value: v }); }, 60);
    });
  });
})();
