/* 剪影 Windows 版：OCR 结果窗口 */
(function () {
  'use strict';
  const api = window.jy;
  const sub = document.getElementById('sub');
  const loading = document.getElementById('loading');
  const progress = document.getElementById('progress');
  const textEl = document.getElementById('text');
  const copyBtn = document.getElementById('copy');
  const closeBtn = document.getElementById('close');
  const hint = document.getElementById('hint');

  let currentText = '';

  function render(state) {
    if (!state) return;
    if (state.status === 'running') {
      sub.textContent = '正在识别…';
      loading.classList.remove('hidden');
      textEl.classList.add('hidden');
      progress.textContent = state.progress || '正在识别文字…';
      copyBtn.disabled = true;
      hint.textContent = '首次识别需要加载离线模型，请稍候';
      return;
    }
    loading.classList.add('hidden');
    textEl.classList.remove('hidden');
    if (state.status === 'error') {
      sub.textContent = '识别失败';
      currentText = '';
      textEl.value = '';
      textEl.placeholder = `识别失败：${state.error || '未知错误'}`;
      copyBtn.disabled = true;
      hint.textContent = '可关闭本窗口后重试';
      return;
    }
    currentText = state.text || '';
    textEl.value = currentText;
    if (currentText) {
      sub.textContent = `识别完成 · 共 ${currentText.length} 个字符 · 已自动复制到剪贴板`;
      hint.textContent = '可继续编辑或全选复制（Ctrl+A / Ctrl+C）';
      copyBtn.disabled = false;
      textEl.placeholder = '';
    } else {
      sub.textContent = '识别完成，但没有发现文字';
      hint.textContent = '换一张更清晰的图片再试试';
      copyBtn.disabled = true;
      textEl.placeholder = '未识别到文字';
    }
  }

  api.on('ocr:progress', render);
  api.invoke('ocr:get-result').then(render);

  copyBtn.addEventListener('click', async () => {
    const t = textEl.value || currentText;
    if (!t) return;
    await api.invoke('ocr:copy', { text: t });
    hint.textContent = '已复制到剪贴板';
    copyBtn.textContent = '已复制';
    setTimeout(() => { copyBtn.textContent = '复制文字'; }, 1200);
  });
  closeBtn.addEventListener('click', () => { api.invoke('ocr:close'); });
  window.addEventListener('keydown', (e) => {
    if (e.key === 'Escape') api.invoke('ocr:close');
  });
})();
