(function () {
  'use strict';
  const api = window.jy;
  const qs = new URLSearchParams(location.search);
  const edge = qs.get('edge') || 'bottom';
  document.body.dataset.edge = edge;
  let active = false;

  window.addEventListener('pointerdown', (e) => {
    if (e.button !== 0) return;
    e.preventDefault();
    active = true;
    try { document.body.setPointerCapture(e.pointerId); } catch (_) { /* ignore */ }
    api.send('long:resize-start', { edge });
  });
  window.addEventListener('pointermove', (e) => {
    if (!active) return;
    api.send('long:resize-move', {});
  });
  function end(e) {
    if (!active) return;
    active = false;
    try { document.body.releasePointerCapture(e.pointerId); } catch (_) { /* ignore */ }
    api.send('long:resize-end', {});
  }
  window.addEventListener('pointerup', end);
  window.addEventListener('pointercancel', end);
})();
