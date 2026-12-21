(function () {
  'use strict';
  const api = window.jy;
  const w = document.getElementById('w');
  const h = document.getElementById('h');
  const ok = document.getElementById('ok');
  const cancel = document.getElementById('cancel');

  function submit() {
    const width = Math.max(20, Math.min(10000, Math.round(Number(w.value) || 800)));
    const height = Math.max(20, Math.min(10000, Math.round(Number(h.value) || 500)));
    api.invoke('dialog:custom-size-submit', { width, height });
  }
  function close() { api.invoke('dialog:custom-size-cancel'); }

  ok.addEventListener('click', submit);
  cancel.addEventListener('click', close);
  window.addEventListener('keydown', (e) => {
    if (e.key === 'Enter') { e.preventDefault(); submit(); }
    else if (e.key === 'Escape') { e.preventDefault(); close(); }
  });
  w.focus();
  w.select();
})();
