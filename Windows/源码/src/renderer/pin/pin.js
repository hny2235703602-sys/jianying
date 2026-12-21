/* 剪影 Windows 版：贴图窗口 */
(async function () {
  'use strict';
  const api = window.jy;
  const canvas = document.getElementById('pin-canvas');
  const ctx = canvas.getContext('2d');
  const toastEl = document.getElementById('toast');

  const data = await api.invoke('pin:get-data');
  if (!data) return;

  let curW = window.innerWidth;
  let curH = window.innerHeight;
  let curX = window.screenX;
  let curY = window.screenY;
  let opacity = 1;
  let dragging = null;
  let resizing = null;
  let toastTimer = null;

  function showToast(text, ms = 1100) {
    toastEl.textContent = text;
    toastEl.classList.remove('hidden');
    if (toastTimer) clearTimeout(toastTimer);
    toastTimer = setTimeout(() => toastEl.classList.add('hidden'), ms);
  }

  function loadImage(src) {
    return new Promise((resolve, reject) => {
      const img = new Image();
      img.onload = () => resolve(img);
      img.onerror = reject;
      img.src = src;
    });
  }

  // ─────────── 内容绘制 ───────────
  async function initContent() {
    if (data.type === 'text') {
      await renderTextCard(data.text || '');
    } else {
      const img = await loadImage(data.dataUrl);
      canvas.width = img.naturalWidth;
      canvas.height = img.naturalHeight;
      ctx.drawImage(img, 0, 0);
    }
    curW = window.innerWidth;
    curH = window.innerHeight;
    curX = window.screenX;
    curY = window.screenY;
  }

  function wrapText(text, maxWidth, font) {
    const m = document.createElement('canvas').getContext('2d');
    m.font = font;
    const lines = [];
    for (const para of String(text).split('\n')) {
      let line = '';
      for (const ch of para) {
        const test = line + ch;
        if (line && m.measureText(test).width > maxWidth) {
          lines.push(line);
          line = ch;
        } else {
          line = test;
        }
      }
      lines.push(line);
    }
    return lines;
  }

  async function renderTextCard(text) {
    const dpr = window.devicePixelRatio || 1;
    const font = '14px "Microsoft YaHei UI","Microsoft YaHei","Segoe UI",sans-serif';
    const padX = 14, padY = 14, lineH = 22;
    const boxW = 300;
    const lines = wrapText(text, boxW - padX * 2, font);
    const needH = Math.max(72, lines.length * lineH + padY * 2);
    if (Math.abs(needH - curH) > 1 || curW !== boxW) {
      curW = boxW; curH = needH;
      await api.invoke('pin:set-bounds', { x: curX, y: curY, width: boxW, height: needH });
    }
    const w = curW, h = curH;
    canvas.width = Math.round(w * dpr);
    canvas.height = Math.round(h * dpr);
    ctx.setTransform(dpr, 0, 0, dpr, 0, 0);
    ctx.clearRect(0, 0, w, h);
    // 深色圆角卡片
    const r = 10;
    ctx.beginPath();
    ctx.moveTo(r + 1, 1);
    ctx.arcTo(w - 1, 1, w - 1, h - 1, r);
    ctx.arcTo(w - 1, h - 1, 1, h - 1, r);
    ctx.arcTo(1, h - 1, 1, 1, r);
    ctx.arcTo(1, 1, w - 1, 1, r);
    ctx.closePath();
    ctx.fillStyle = 'rgba(28, 31, 37, 0.94)';
    ctx.fill();
    ctx.strokeStyle = 'rgba(255, 255, 255, 0.14)';
    ctx.lineWidth = 1;
    ctx.stroke();
    ctx.font = font;
    ctx.fillStyle = '#f4f6fa';
    ctx.textBaseline = 'middle';
    ctx.textAlign = 'left';
    lines.forEach((line, i) => {
      ctx.fillText(line, padX, padY + lineH * i + lineH / 2);
    });
  }

  // ─────────── 变换 ───────────
  function replaceCanvas(next) {
    canvas.width = next.width;
    canvas.height = next.height;
    ctx.drawImage(next, 0, 0);
  }

  function rotateCW() {
    const next = document.createElement('canvas');
    next.width = canvas.height; next.height = canvas.width;
    const c = next.getContext('2d');
    c.translate(next.width, 0);
    c.rotate(Math.PI / 2);
    c.drawImage(canvas, 0, 0);
    replaceCanvas(next);
    // 窗口宽高互换，保持中心不变
    const cx = curX + curW / 2, cy = curY + curH / 2;
    const nw = curH, nh = curW;
    curX = Math.round(cx - nw / 2); curY = Math.round(cy - nh / 2);
    curW = nw; curH = nh;
    api.invoke('pin:set-bounds', { x: curX, y: curY, width: curW, height: curH }).catch(() => {});
  }

  function flipH() {
    const next = document.createElement('canvas');
    next.width = canvas.width; next.height = canvas.height;
    const c = next.getContext('2d');
    c.translate(next.width, 0);
    c.scale(-1, 1);
    c.drawImage(canvas, 0, 0);
    replaceCanvas(next);
  }

  function toGray() {
    const next = document.createElement('canvas');
    next.width = canvas.width; next.height = canvas.height;
    const c = next.getContext('2d');
    c.filter = 'grayscale(1)';
    c.drawImage(canvas, 0, 0);
    c.filter = 'none';
    replaceCanvas(next);
  }

  // ─────────── 菜单动作 ───────────
  function dataUrl() {
    return canvas.toDataURL('image/png');
  }

  async function handleAction(action) {
    if (!action) return;
    switch (action) {
      case 'copy':
        await api.invoke('pin:copy', { dataUrl: dataUrl() });
        showToast('已复制到剪贴板');
        break;
      case 'save':
        await api.invoke('pin:save', { dataUrl: dataUrl() });
        break;
      case 'rotate': rotateCW(); break;
      case 'flip': flipH(); break;
      case 'gray': toGray(); break;
      case 'close': api.invoke('pin:close'); break;
      case 'closeAll': api.invoke('pin:close-all'); break;
      default: break;
    }
  }

  window.addEventListener('contextmenu', async (e) => {
    e.preventDefault();
    if (dragging || resizing) return;
    const action = await api.invoke('pin:menu');
    handleAction(action);
  });

  // ─────────── 拖动 / 双击关闭 ───────────
  canvas.addEventListener('pointerdown', (e) => {
    if (e.button !== 0) return;
    if (e.detail >= 2) {
      api.invoke('pin:close');
      return;
    }
    e.preventDefault();
    dragging = { sx: e.screenX, sy: e.screenY, x: curX, y: curY, moved: false };
    try { canvas.setPointerCapture(e.pointerId); } catch (_) { /* ignore */ }
  });
  canvas.addEventListener('pointermove', (e) => {
    if (!dragging) return;
    const dx = e.screenX - dragging.sx, dy = e.screenY - dragging.sy;
    if (Math.abs(dx) + Math.abs(dy) > 1) dragging.moved = true;
    curX = Math.round(dragging.x + dx);
    curY = Math.round(dragging.y + dy);
    api.invoke('pin:set-bounds', { x: curX, y: curY, width: curW, height: curH }).catch(() => {});
  });
  const endDrag = (e) => {
    if (dragging) { try { canvas.releasePointerCapture(e.pointerId); } catch (_) { /* ignore */ } }
    dragging = null;
  };
  canvas.addEventListener('pointerup', endDrag);
  canvas.addEventListener('pointercancel', endDrag);

  // ─────────── 缩放 ───────────
  document.querySelectorAll('.handle').forEach((h) => {
    h.addEventListener('pointerdown', (e) => {
      if (e.button !== 0) return;
      e.preventDefault();
      e.stopPropagation();
      resizing = {
        edge: h.dataset.edge,
        sx: e.screenX, sy: e.screenY,
        x: curX, y: curY, w: curW, h: curH,
      };
      try { h.setPointerCapture(e.pointerId); } catch (_) { /* ignore */ }
    });
    h.addEventListener('pointermove', (e) => {
      if (!resizing) return;
      const { edge } = resizing;
      const dx = e.screenX - resizing.sx, dy = e.screenY - resizing.sy;
      const minS = 24;
      let x = resizing.x, y = resizing.y, w = resizing.w, hgt = resizing.h;
      if (edge.includes('e')) w = Math.max(minS, resizing.w + dx);
      if (edge.includes('s')) hgt = Math.max(minS, resizing.h + dy);
      if (edge.includes('w')) {
        w = Math.max(minS, resizing.w - dx);
        x = resizing.x + resizing.w - w;
      }
      if (edge.includes('n')) {
        hgt = Math.max(minS, resizing.h - dy);
        y = resizing.y + resizing.h - hgt;
      }
      curX = Math.round(x); curY = Math.round(y); curW = Math.round(w); curH = Math.round(hgt);
      api.invoke('pin:set-bounds', { x: curX, y: curY, width: curW, height: curH }).catch(() => {});
    });
    const endResize = (e) => {
      if (resizing) { try { h.releasePointerCapture(e.pointerId); } catch (_) { /* ignore */ } }
      resizing = null;
    };
    h.addEventListener('pointerup', endResize);
    h.addEventListener('pointercancel', endResize);
  });

  // ─────────── 滚轮：Ctrl 缩放 / Alt 调透明度 ───────────
  window.addEventListener('wheel', (e) => {
    if (e.ctrlKey) {
      e.preventDefault();
      const factor = e.deltaY < 0 ? 1.08 : 0.92;
      const cx = curX + curW / 2, cy = curY + curH / 2;
      const nw = Math.max(24, Math.min(12000, curW * factor));
      const nh = Math.max(24, Math.min(12000, curH * factor));
      curW = Math.round(nw); curH = Math.round(nh);
      curX = Math.round(cx - curW / 2); curY = Math.round(cy - curH / 2);
      api.invoke('pin:set-bounds', { x: curX, y: curY, width: curW, height: curH }).catch(() => {});
    } else if (e.altKey) {
      e.preventDefault();
      opacity = Math.max(0.15, Math.min(1, opacity + (e.deltaY < 0 ? 0.08 : -0.08)));
      api.invoke('pin:set-opacity', { opacity }).catch(() => {});
      showToast(`不透明度 ${Math.round(opacity * 100)}%`);
    }
  }, { passive: false });

  // ─────────── 键盘 ───────────
  window.addEventListener('keydown', (e) => {
    if (e.key === 'Escape') { api.invoke('pin:close'); return; }
    if ((e.ctrlKey || e.metaKey) && e.key.toLowerCase() === 'c') { e.preventDefault(); handleAction('copy'); return; }
    if ((e.ctrlKey || e.metaKey) && e.key.toLowerCase() === 's') { e.preventDefault(); handleAction('save'); return; }
    if (e.key === 'Delete' || e.key === 'Backspace') { api.invoke('pin:close'); }
  });

  await initContent();
})();
