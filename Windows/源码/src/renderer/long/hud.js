(function () {
  'use strict';
  const api = window.jy;
  const preview = document.getElementById('preview');
  const info = document.getElementById('info');
  const sub = document.getElementById('sub');

  api.on('long:update', (u) => {
    if (!u) return;
    if (u.preview) preview.src = u.preview;
    if (u.ready) {
      info.textContent = `${u.width} × ${u.height} 像素 · ${u.segs} 段`;
      sub.textContent = '拼接中…';
    } else if (u.message) {
      info.textContent = u.message;
      sub.textContent = '等待画面…';
    }
  });

  document.getElementById('done').addEventListener('click', () => api.send('long:finish'));
  document.getElementById('cancel').addEventListener('click', () => api.send('long:cancel'));
  window.addEventListener('keydown', (e) => {
    if (e.key === 'Escape') api.send('long:cancel');
    else if (e.key === 'Enter') api.send('long:finish');
  });
})();
