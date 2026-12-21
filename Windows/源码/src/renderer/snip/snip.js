/* 剪影 Windows 版：截图选区与标注编辑器 */
(async function () {
  'use strict';

  const api = window.jy;
  const R = window.JyRender;
  const Icons = window.JyIcons;

  const qs = new URLSearchParams(location.search);
  const displayIdParam = Number(qs.get('displayId') || 0);

  const session = await api.invoke('snip:get-session', displayIdParam);
  if (!session) return;

  // ─────────── 元素 ───────────
  const stage = document.getElementById('stage');
  const sctx = stage.getContext('2d');
  const toolbar = document.getElementById('toolbar');
  const popup = document.getElementById('popup');
  const loupeEl = document.getElementById('loupe');
  const loupeCanvas = document.getElementById('loupe-canvas');
  const loupeCtx = loupeCanvas.getContext('2d');
  const loupePos = document.getElementById('loupe-pos');
  const loupeSwatch = document.getElementById('loupe-swatch');
  const loupeColor = document.getElementById('loupe-color');
  const textEditor = document.getElementById('text-editor');
  const textInput = document.getElementById('text-input');
  const sizeTip = document.getElementById('size-tip');
  const toastEl = document.getElementById('toast');
  const hintEl = document.getElementById('hint');

  // ─────────── 会话状态 ───────────
  const mode = session.mode || 'snip';
  const prefs = { ...session.prefs };
  const freeImage = mode === 'long-edit';
  const display = session.display;
  const dispW = display.size.width;
  const dispH = display.size.height;
  const autoLong = !!session.autoLong;

  let W = 1, H = 1;                 // 原图像素尺寸（模型坐标系）
  let view = { x: 0, y: 0, w: dispW, h: dispH }; // 画布在窗口中的 DIP 位置
  let ux = 1, uy = 1, unit = 1;     // 原图像素 / DIP

  const baseCanvas = document.createElement('canvas');
  const baseCtx = baseCanvas.getContext('2d', { willReadFrequently: true });

  let phase = mode === 'long-edit' ? 'editing' : 'selecting';
  let sel = { x: 0, y: 0, w: 0, h: 0 };
  let tool = 'rect';
  let colorIndex = 0;
  let lineWidth = 3;
  let dash = 'solid';
  let arrowStyle = 'classic';
  let shapes = [];
  let cur = null;
  let undoStack = [];
  let redoStack = [];
  let selectedShape = -1;
  let dragOrigin = null;
  let selEdge = null;
  let resizeAnchor = null;
  let moving = null;
  let popupTool = null;
  let textEdit = null;
  let toastTimer = null;

  const loupe = { valid: false, hex: false, cx: 0, cy: 0, color: [0, 0, 0, 0], data: null };

  // ─────────── 工具函数 ───────────
  const clamp = (v, a, b) => Math.max(a, Math.min(b, v));
  const cloneShape = (s) => ({
    ...s,
    start: { x: s.start.x, y: s.start.y },
    end: { x: s.end.x, y: s.end.y },
    points: (s.points || []).map((p) => ({ x: p.x, y: p.y })),
  });
  const cloneShapes = (arr) => arr.map(cloneShape);

  function toImg(clientX, clientY) {
    return { x: (clientX - view.x) * ux, y: (clientY - view.y) * uy };
  }
  function toDipPoint(px, py) {
    return { x: view.x + px / ux, y: view.y + py / uy };
  }
  function toDipRect(r) {
    return { x: view.x + r.x / ux, y: view.y + r.y / uy, w: r.w / ux, h: r.h / uy };
  }
  function loadImage(src) {
    return new Promise((resolve, reject) => {
      const img = new Image();
      img.onload = () => resolve(img);
      img.onerror = () => reject(new Error('image load failed'));
      img.src = src;
    });
  }
  function intersectRect(a, b) {
    const x1 = Math.max(a.x, b.x), y1 = Math.max(a.y, b.y);
    const x2 = Math.min(a.x + a.w, b.x + b.w), y2 = Math.min(a.y + a.h, b.y + b.h);
    return { x: x1, y: y1, w: Math.max(0, x2 - x1), h: Math.max(0, y2 - y1) };
  }

  function showToast(text, ms = 1600) {
    toastEl.textContent = text;
    toastEl.classList.remove('hidden');
    if (toastTimer) clearTimeout(toastTimer);
    toastTimer = setTimeout(() => toastEl.classList.add('hidden'), ms);
  }

  // ─────────── 初始化画面 ───────────
  const scaleFactor = display.scaleFactor || 1;

  if (mode === 'long-edit') {
    document.body.classList.add('long-edit');
    const ed = session.editData;
    const img = await loadImage(ed.dataURL);
    W = ed.w || img.naturalWidth;
    H = ed.h || img.naturalHeight;
    const availW = dispW - 72, availH = dispH - 144;
    const fit = Math.min(availW / W, availH / H);
    view = { x: (dispW - W * fit) / 2, y: (dispH - H * fit) / 2 + 16, w: W * fit, h: H * fit };
    baseCanvas.width = W; baseCanvas.height = H;
    baseCtx.drawImage(img, 0, 0, W, H);
    sel = { x: 0, y: 0, w: W, h: H };
    phase = 'editing';
  } else if (mode === 'whiteboard' || mode === 'clearboard') {
    if (mode === 'clearboard') document.body.classList.add('clearboard');
    W = Math.max(1, Math.round(dispW * scaleFactor));
    H = Math.max(1, Math.round(dispH * scaleFactor));
    baseCanvas.width = W; baseCanvas.height = H;
    if (mode === 'whiteboard') { baseCtx.fillStyle = '#ffffff'; baseCtx.fillRect(0, 0, W, H); }
    phase = 'selecting';
  } else {
    const shot = session.shot;
    const img = await loadImage(shot.dataURL);
    W = shot.w || img.naturalWidth;
    H = shot.h || img.naturalHeight;
    baseCanvas.width = W; baseCanvas.height = H;
    baseCtx.drawImage(img, 0, 0, W, H);
    if (session.regionGlobal) {
      const rg = session.regionGlobal;
      const b = display.bounds;
      const local = intersectRect(
        { x: rg.x - b.x, y: rg.y - b.y, w: rg.width, h: rg.height },
        { x: 0, y: 0, w: dispW, h: dispH },
      );
      if (local.w > 4 && local.h > 4) {
        ux = W / dispW; uy = H / dispH; unit = ux;
        sel = { x: local.x * ux, y: local.y * uy, w: local.w * ux, h: local.h * uy };
        phase = 'editing';
      }
    }
    if (phase === 'selecting') { /* normal */ }
  }

  ux = W / view.w;
  uy = H / view.h;
  unit = ux;

  stage.width = W;
  stage.height = H;
  stage.style.left = view.x + 'px';
  stage.style.top = view.y + 'px';
  stage.style.width = view.w + 'px';
  stage.style.height = view.h + 'px';

  const drawOpts = () => ({ unit, baseCanvas, prefs });

  // ─────────── 绘制 ───────────
  const HANDLE_DEFS = [
    ['nw', -1, -1], ['n', 0, -1], ['ne', 1, -1], ['e', 1, 0],
    ['se', 1, 1], ['s', 0, 1], ['sw', -1, 1], ['w', -1, 0],
  ];

  function handlePoints() {
    const r = sel;
    return HANDLE_DEFS.map(([id, dx, dy]) => ({
      id,
      x: r.x + (dx > 0 ? r.w : dx < 0 ? 0 : r.w / 2),
      y: r.y + (dy > 0 ? r.h : dy < 0 ? 0 : r.h / 2),
    }));
  }

  function handleCursor(id) {
    if (id === 'nw' || id === 'se') return 'nwse-resize';
    if (id === 'ne' || id === 'sw') return 'nesw-resize';
    if (id === 'n' || id === 's') return 'ns-resize';
    return 'ew-resize';
  }

  function hitHandle(p) {
    const tol = 9 * unit;
    let best = null, bestD = tol;
    for (const hp of handlePoints()) {
      const d = Math.hypot(p.x - hp.x, p.y - hp.y);
      if (d <= bestD) { bestD = d; best = hp.id; }
    }
    return best;
  }

  function dimOutside(ctx, r, alpha) {
    ctx.save();
    ctx.fillStyle = `rgba(0,0,0,${alpha})`;
    if (!r || r.w <= 0.5 || r.h <= 0.5) {
      ctx.fillRect(0, 0, W, H);
      ctx.restore();
      return;
    }
    const x1 = Math.max(0, r.x), y1 = Math.max(0, r.y);
    const x2 = Math.min(W, r.x + r.w), y2 = Math.min(H, r.y + r.h);
    ctx.fillRect(0, 0, W, y1);
    ctx.fillRect(0, y2, W, H - y2);
    ctx.fillRect(0, y1, x1, y2 - y1);
    ctx.fillRect(x2, y1, W - x2, y2 - y1);
    ctx.restore();
  }

  function strokeSelection(ctx) {
    if (sel.w < 1 || sel.h < 1) return;
    ctx.save();
    ctx.strokeStyle = '#2f7cf6';
    ctx.lineWidth = Math.max(1, 1.5 * unit);
    ctx.strokeRect(sel.x, sel.y, sel.w, sel.h);
    ctx.restore();
  }

  function drawHandles(ctx) {
    const rad = 4.5 * unit;
    ctx.save();
    for (const hp of handlePoints()) {
      ctx.beginPath();
      ctx.arc(hp.x, hp.y, rad, 0, Math.PI * 2);
      ctx.fillStyle = '#ffffff';
      ctx.fill();
      ctx.strokeStyle = '#2f7cf6';
      ctx.lineWidth = Math.max(1, 1.5 * unit);
      ctx.stroke();
    }
    ctx.restore();
  }

  function drawSelectedOutline(ctx) {
    if (selectedShape < 0 || !shapes[selectedShape]) return;
    const b = R.shapeBounds(shapes[selectedShape], unit);
    const pad = 4 * unit;
    ctx.save();
    ctx.strokeStyle = '#2f7cf6';
    ctx.lineWidth = Math.max(1, 1.3 * unit);
    ctx.setLineDash([5 * unit, 4 * unit]);
    ctx.strokeRect(b.x - pad, b.y - pad, b.w + pad * 2, b.h + pad * 2);
    ctx.restore();
  }

  function draw() {
    const ctx = sctx;
    ctx.setTransform(1, 0, 0, 1, 0, 0);
    ctx.clearRect(0, 0, W, H);
    ctx.drawImage(baseCanvas, 0, 0);

    if (phase === 'selecting') {
      if (sel.w > 1 && sel.h > 1) {
        dimOutside(ctx, sel, 0.36);
        ctx.save();
        ctx.beginPath();
        ctx.rect(sel.x, sel.y, sel.w, sel.h);
        ctx.clip();
        ctx.clearRect(sel.x, sel.y, sel.w, sel.h);
        ctx.drawImage(baseCanvas, 0, 0);
        ctx.restore();
        ctx.save();
        ctx.strokeStyle = '#ffffff';
        ctx.lineWidth = Math.max(1, 2 * unit);
        ctx.strokeRect(sel.x, sel.y, sel.w, sel.h);
        ctx.restore();
      } else {
        dimOutside(ctx, null, 0.34);
      }
    } else {
      if (mode !== 'long-edit') dimOutside(ctx, sel, 0.38);
      ctx.save();
      ctx.beginPath();
      ctx.rect(sel.x, sel.y, sel.w, sel.h);
      ctx.clip();
      R.renderShapes(ctx, shapes, drawOpts());
      if (cur) R.renderShape(ctx, cur, drawOpts());
      ctx.restore();
      drawSelectedOutline(ctx);
      strokeSelection(ctx);
      drawHandles(ctx);
    }
  }

  // ─────────── 工具栏 ───────────
  const toolButtons = new Map();
  const colorButtons = [];
  const actionButtons = new Map();

  function buildToolbar() {
    toolbar.innerHTML = '';
    for (const t of R.TOOLS) {
      const b = document.createElement('button');
      b.className = 'tb-btn';
      b.dataset.tool = t.id;
      b.title = `${t.name} (${t.key})`;
      b.innerHTML = Icons.svg(t.icon, 18);
      b.addEventListener('click', () => onToolClick(t.id));
      toolbar.appendChild(b);
      toolButtons.set(t.id, b);
    }
    const sep1 = document.createElement('div'); sep1.className = 'tb-sep'; toolbar.appendChild(sep1);
    R.PALETTE.forEach((c, i) => {
      const b = document.createElement('button');
      b.className = 'tb-color';
      b.title = '标注颜色';
      b.innerHTML = `<i style="background:${c}"></i>`;
      b.addEventListener('click', () => {
        colorIndex = i;
        updateToolbar();
      });
      toolbar.appendChild(b);
      colorButtons.push(b);
    });
    const sep2 = document.createElement('div'); sep2.className = 'tb-sep'; toolbar.appendChild(sep2);

    const actions = [];
    if (mode === 'snip') actions.push(['long', 'long', '长截屏']);
    actions.push(
      ['undo', 'undo', '撤销 (Ctrl+Z)'],
      ['redo', 'redo', '重做 (Ctrl+Shift+Z)'],
      ['save', 'save', '保存 (Ctrl+S)'],
      ['copy', 'copy', '复制并关闭 (Enter / Ctrl+C)'],
      ['pin', 'pin', '贴图并关闭 (Ctrl+T)'],
      ['ocr', 'ocr', '提取文字 (OCR)'],
      ['close', 'close', '关闭 (Esc)'],
    );
    for (const [id, icon, title] of actions) {
      const b = document.createElement('button');
      b.className = 'tb-btn';
      b.dataset.action = id;
      b.title = title;
      b.innerHTML = Icons.svg(icon, 18);
      b.addEventListener('click', () => onActionClick(id));
      toolbar.appendChild(b);
      actionButtons.set(id, b);
    }
  }

  function updateToolbar() {
    for (const [id, b] of toolButtons) b.classList.toggle('active', id === tool);
    colorButtons.forEach((b, i) => b.classList.toggle('active', i === colorIndex));
    actionButtons.get('undo')?.classList.toggle('disabled', undoStack.length === 0);
    actionButtons.get('redo')?.classList.toggle('disabled', redoStack.length === 0);
  }

  function onToolClick(id) {
    const t = R.TOOL_MAP[id];
    if (!t) return;
    if (t.hasStyleMenu && tool === id) {
      if (popupTool === id) closePopup(); else openPopup(id);
      return;
    }
    tool = id;
    selectedShape = -1;
    if (t.hasStyleMenu) openPopup(id); else closePopup();
    updateToolbar();
    draw();
  }

  function selectToolByKey(id) {
    tool = id;
    popupTool = null;
    popup.classList.add('hidden');
    selectedShape = -1;
    updateToolbar();
    draw();
  }

  function positionToolbar() {
    if (phase !== 'editing') {
      toolbar.classList.add('hidden');
      popup.classList.add('hidden');
      return;
    }
    toolbar.classList.remove('hidden');
    const tw = toolbar.offsetWidth || 800;
    const th = 40;
    const sd = toDipRect(sel);
    let x = sd.x + sd.w / 2 - tw / 2;
    let y = sd.y + sd.h + 10;
    if (y + th > dispH - 8) y = sd.y - th - 10;
    if (y < 8) y = Math.min(Math.max(sd.y + 8, 8), Math.max(8, dispH - th - 8));
    if (dispW > tw + 16) x = clamp(x, 8, dispW - tw - 8); else x = 8;
    toolbar.style.left = Math.round(x) + 'px';
    toolbar.style.top = Math.round(y) + 'px';
    if (popupTool) positionPopup();
  }

  // ─────────── 样式弹出层 ───────────
  function arrowSampleSvg(style) {
    const ink = 'currentColor';
    if (style === 'taper') {
      return `<svg width="46" height="18" viewBox="0 0 46 18"><polygon points="3,13 17,10 17,7 42,3 18,12 18,16" fill="${ink}"/></svg>`;
    }
    if (style === 'thick') {
      return `<svg width="46" height="18" viewBox="0 0 46 18"><line x1="3" y1="13" x2="34" y2="6" stroke="${ink}" stroke-width="4.2" stroke-linecap="round"/><polygon points="43,4 28,4 32,15" fill="${ink}"/></svg>`;
    }
    return `<svg width="46" height="18" viewBox="0 0 46 18"><line x1="3" y1="13" x2="36" y2="6" stroke="${ink}" stroke-width="2" stroke-linecap="round"/><polygon points="43,4 30,4.5 34,14.5" fill="${ink}"/></svg>`;
  }
  function dashSampleSvg(pattern) {
    const ink = 'currentColor';
    if (pattern === 'dashed') return `<svg width="46" height="18" viewBox="0 0 46 18"><line x1="3" y1="9" x2="43" y2="9" stroke="${ink}" stroke-width="2.2" stroke-dasharray="7 4.5" stroke-linecap="round"/></svg>`;
    if (pattern === 'dotted') return `<svg width="46" height="18" viewBox="0 0 46 18"><line x1="3" y1="9" x2="43" y2="9" stroke="${ink}" stroke-width="2.4" stroke-dasharray="1.6 4.2" stroke-linecap="round"/></svg>`;
    return `<svg width="46" height="18" viewBox="0 0 46 18"><line x1="3" y1="9" x2="43" y2="9" stroke="${ink}" stroke-width="2.2" stroke-linecap="round"/></svg>`;
  }

  function openPopup(t) {
    const def = R.TOOL_MAP[t];
    const showsArrow = t === 'arrow' || t === 'doubleArrow';
    popup.innerHTML = '';
    if (showsArrow) {
      for (const st of R.ARROW_STYLES) {
        const row = document.createElement('div');
        row.className = 'pop-row' + (arrowStyle === st.id ? ' active' : '');
        row.dataset.kind = 'arrow'; row.dataset.value = st.id;
        row.innerHTML = `${arrowSampleSvg(st.id)}<span>${st.name}</span>`;
        row.addEventListener('click', () => { arrowStyle = st.id; refreshPopup(); draw(); });
        popup.appendChild(row);
      }
      const sep = document.createElement('div'); sep.className = 'pop-sep'; popup.appendChild(sep);
    }
    for (const ds of R.DASH_STYLES) {
      const row = document.createElement('div');
      row.className = 'pop-row' + (dash === ds.id ? ' active' : '');
      row.dataset.kind = 'dash'; row.dataset.value = ds.id;
      row.innerHTML = `${dashSampleSvg(ds.id)}<span>${ds.name}</span>`;
      row.addEventListener('click', () => { dash = ds.id; refreshPopup(); draw(); });
      popup.appendChild(row);
    }
    popupTool = t;
    popup.classList.remove('hidden');
    positionPopup();
  }

  function refreshPopup() {
    if (!popupTool) return;
    for (const row of popup.querySelectorAll('.pop-row')) {
      const k = row.dataset.kind, v = row.dataset.value;
      const on = (k === 'arrow' && v === arrowStyle) || (k === 'dash' && v === dash);
      row.classList.toggle('active', on);
    }
  }

  function positionPopup() {
    if (!popupTool) return;
    const btn = toolButtons.get(popupTool);
    if (!btn) return;
    const br = btn.getBoundingClientRect();
    const tr = toolbar.getBoundingClientRect();
    const pw = popup.offsetWidth || 184;
    const ph = popup.offsetHeight || 100;
    let x = br.left;
    let y = tr.bottom + 6;
    if (y + ph > dispH - 8) y = tr.top - ph - 6;
    if (y < 8) y = 8;
    x = clamp(x, 8, Math.max(8, dispW - pw - 8));
    popup.style.left = Math.round(x) + 'px';
    popup.style.top = Math.round(y) + 'px';
  }

  function closePopup() {
    popupTool = null;
    popup.classList.add('hidden');
  }

  // ─────────── 尺寸提示 ───────────
  function updateSizeTip(show) {
    if (!show || sel.w < 2 || sel.h < 2) {
      sizeTip.classList.add('hidden');
      return;
    }
    const sd = toDipRect(sel);
    const text = `${Math.round(sd.w)} × ${Math.round(sd.h)}`;
    sizeTip.textContent = text;
    sizeTip.classList.remove('hidden');
    const tw = sizeTip.offsetWidth || 80;
    const th = sizeTip.offsetHeight || 22;
    let x = sd.x + sd.w - tw;
    x = clamp(x, 8, Math.max(8, dispW - tw - 8));
    let y = sd.y + sd.h + 6;
    if (y + th > dispH - 8) y = sd.y + sd.h - th - 6;
    if (y < 8) y = sd.y + 6;
    sizeTip.style.left = Math.round(x) + 'px';
    sizeTip.style.top = Math.round(y) + 'px';
  }

  // ─────────── 放大镜 ───────────
  function hideLoupe() {
    loupe.valid = false;
    loupeEl.classList.add('hidden');
  }

  function loupeColorText() {
    const [r, g, b, a] = loupe.color;
    if (loupe.hex) {
      const h = (n) => n.toString(16).padStart(2, '0').toUpperCase();
      return a < 255 ? `#${h(r)}${h(g)}${h(b)}${h(a)}` : `#${h(r)}${h(g)}${h(b)}`;
    }
    return a < 255 ? `rgba(${r}, ${g}, ${b}, ${(a / 255).toFixed(2)})` : `rgb(${r}, ${g}, ${b})`;
  }

  function updateLoupeInfo() {
    loupePos.textContent = `${loupe.cx}, ${loupe.cy}`;
    const [r, g, b, a] = loupe.color;
    loupeSwatch.style.background = a === 0 ? 'repeating-conic-gradient(#888 0% 25%, #444 0% 50%) 50% / 8px 8px' : `rgba(${r},${g},${b},${a / 255})`;
    loupeColor.textContent = loupeColorText();
  }

  function updateLoupeAt(clientX, clientY) {
    if (phase !== 'selecting' || !prefs.loupe) { hideLoupe(); return; }
    const p = toImg(clientX, clientY);
    if (p.x < 0 || p.y < 0 || p.x >= W || p.y >= H) { hideLoupe(); return; }
    const cx = clamp(Math.floor(p.x), 0, W - 1);
    const cy = clamp(Math.floor(p.y), 0, H - 1);
    let data;
    try { data = baseCtx.getImageData(cx - 5, cy - 5, 10, 10); } catch (_) { hideLoupe(); return; }
    loupe.valid = true;
    loupe.cx = cx; loupe.cy = cy; loupe.data = data;
    const ci = (5 * 10 + 5) * 4;
    loupe.color = [data.data[ci], data.data[ci + 1], data.data[ci + 2], data.data[ci + 3]];

    // 绘制 10×10 像素格
    loupeCtx.clearRect(0, 0, 110, 110);
    loupeCtx.fillStyle = '#22252b';
    loupeCtx.fillRect(0, 0, 110, 110);
    for (let j = 0; j < 10; j++) {
      for (let i = 0; i < 10; i++) {
        const k = (j * 10 + i) * 4;
        loupeCtx.fillStyle = `rgba(${data.data[k]},${data.data[k + 1]},${data.data[k + 2]},${data.data[k + 3] / 255})`;
        loupeCtx.fillRect(i * 11, j * 11, 11, 11);
      }
    }
    loupeCtx.strokeStyle = 'rgba(255,255,255,0.16)';
    loupeCtx.lineWidth = 1;
    for (let i = 1; i < 10; i++) {
      loupeCtx.beginPath(); loupeCtx.moveTo(i * 11 + 0.5, 0); loupeCtx.lineTo(i * 11 + 0.5, 110); loupeCtx.stroke();
      loupeCtx.beginPath(); loupeCtx.moveTo(0, i * 11 + 0.5); loupeCtx.lineTo(110, i * 11 + 0.5); loupeCtx.stroke();
    }
    loupeCtx.strokeStyle = '#2f7cf6';
    loupeCtx.lineWidth = 2;
    loupeCtx.strokeRect(5 * 11 + 1, 5 * 11 + 1, 9, 9);
    updateLoupeInfo();

    loupeEl.classList.remove('hidden');
    const lw = loupeEl.offsetWidth || 220;
    const lh = loupeEl.offsetHeight || 130;
    let lx = clientX + 22;
    let ly = clientY + 22;
    if (lx + lw > dispW - 8) lx = clientX - lw - 22;
    if (ly + lh > dispH - 8) ly = clientY - lh - 22;
    loupeEl.style.left = Math.round(clamp(lx, 8, Math.max(8, dispW - lw - 8))) + 'px';
    loupeEl.style.top = Math.round(clamp(ly, 8, Math.max(8, dispH - lh - 8))) + 'px';
  }

  function copyLoupeColor() {
    if (!loupe.valid) return;
    const text = loupeColorText();
    api.invoke('app:copy-text', { text }).catch(() => {});
    showToast(`已复制颜色 ${text}`);
  }

  // ─────────── 文字输入 ───────────
  function beginText(origin, editingIndex = -1) {
    if (textEdit && textEdit.active) commitText();
    let colorIdx = colorIndex;
    let widthDip = lineWidth;
    let initial = '';
    let snapshot = null;
    if (editingIndex >= 0 && shapes[editingIndex] && shapes[editingIndex].tool === 'text') {
      const old = shapes[editingIndex];
      colorIdx = old.colorIndex;
      widthDip = old.width;
      initial = old.text || '';
      snapshot = cloneShapes(shapes);
      colorIndex = colorIdx;
      lineWidth = widthDip;
      pushUndo();
      shapes.splice(editingIndex, 1);
      selectedShape = -1;
      updateToolbar();
    }
    textEdit = { active: true, editingIndex, snapshot, origin: { x: origin.x, y: origin.y }, colorIndex: colorIdx, width: widthDip };
    const dp = toDipPoint(origin.x, origin.y);
    const fs = R.fontForWidth(widthDip);
    textInput.value = initial;
    textInput.style.fontSize = fs + 'px';
    textInput.style.color = R.PALETTE[colorIdx];
    textInput.style.width = Math.max(220, Math.min(dispW - 20, 300)) + 'px';
    textEditor.classList.remove('hidden');
    textEditor.style.left = Math.round(dp.x - 4) + 'px';
    textEditor.style.top = Math.round(dp.y - fs * 0.28) + 'px';
    requestAnimationFrame(() => {
      textInput.focus();
      if (initial) textInput.select();
    });
    draw();
  }

  function commitText() {
    if (!textEdit || !textEdit.active) return;
    const te = textEdit;
    textEdit = null;
    const text = textInput.value.trim();
    textEditor.classList.add('hidden');
    if (text) {
      if (te.editingIndex < 0) pushUndo();
      const old = te.editingIndex >= 0 && te.snapshot && te.snapshot[te.editingIndex] ? te.snapshot[te.editingIndex] : null;
      shapes.push({
        tool: 'text',
        start: { x: te.origin.x, y: te.origin.y },
        end: { x: te.origin.x, y: te.origin.y },
        points: [],
        colorIndex: te.colorIndex,
        width: te.width,
        text,
        dash: old ? old.dash : 'solid',
        arrowStyle: old ? old.arrowStyle : 'classic',
        number: 1,
      });
    } else if (te.editingIndex >= 0) {
      // 清空已有文字 = 删除该条文字；撤销栈弹回，不把这次编辑算作一步
      if (te.snapshot) shapes = te.snapshot;
      if (undoStack.length) undoStack.pop();
    }
    updateToolbar();
    positionToolbar();
    draw();
  }

  function cancelTextEditing() {
    if (!textEdit || !textEdit.active) return;
    const te = textEdit;
    textEdit = null;
    textEditor.classList.add('hidden');
    if (te.snapshot) {
      shapes = te.snapshot;
      if (undoStack.length) undoStack.pop();
    }
    updateToolbar();
    positionToolbar();
    draw();
  }

  textInput.addEventListener('keydown', (e) => {
    e.stopPropagation();
    if (e.isComposing || e.keyCode === 229) return;
    if (e.key === 'Enter') { e.preventDefault(); commitText(); }
    else if (e.key === 'Escape') { e.preventDefault(); cancelTextEditing(); }
  });
  textInput.addEventListener('input', (e) => e.stopPropagation());
  textInput.addEventListener('blur', () => {
    if (textEdit && textEdit.active) commitText();
  });
  textEditor.addEventListener('pointerdown', (e) => e.stopPropagation());
  document.addEventListener('pointerdown', (e) => {
    if (textEdit && textEdit.active && !textEditor.contains(e.target)) commitText();
  }, true);

  // ─────────── 撤销 / 重做 ───────────
  function pushUndo() {
    undoStack.push(cloneShapes(shapes));
    if (undoStack.length > 80) undoStack.shift();
    redoStack = [];
    updateToolbar();
  }
  function undo() {
    if (!undoStack.length) return;
    redoStack.push(cloneShapes(shapes));
    shapes = undoStack.pop();
    selectedShape = -1;
    cur = null;
    updateToolbar();
    draw();
  }
  function redo() {
    if (!redoStack.length) return;
    undoStack.push(cloneShapes(shapes));
    shapes = redoStack.pop();
    selectedShape = -1;
    cur = null;
    updateToolbar();
    draw();
  }

  // ─────────── 导出与动作 ───────────
  function validSelect() {
    return sel.w > 2 && sel.h > 2;
  }

  function buildExportDataUrl() {
    const x = Math.max(0, Math.floor(sel.x));
    const y = Math.max(0, Math.floor(sel.y));
    const x2 = Math.min(W, Math.ceil(sel.x + sel.w));
    const y2 = Math.min(H, Math.ceil(sel.y + sel.h));
    const cw = Math.max(1, x2 - x), ch = Math.max(1, y2 - y);
    const c = document.createElement('canvas');
    c.width = cw; c.height = ch;
    const cx = c.getContext('2d');
    cx.translate(-x, -y);
    cx.drawImage(baseCanvas, 0, 0);
    cx.save();
    cx.beginPath();
    cx.rect(x, y, cw, ch);
    cx.clip();
    R.renderShapes(cx, shapes, drawOpts());
    cx.restore();
    return c.toDataURL('image/png');
  }

  function globalRegion() {
    const sd = toDipRect(sel);
    const b = display.bounds;
    return {
      x: Math.round(b.x + sd.x),
      y: Math.round(b.y + sd.y),
      width: Math.max(1, Math.round(sd.w)),
      height: Math.max(1, Math.round(sd.h)),
    };
  }

  function commit(action) {
    if (!validSelect()) { showToast('请先选择区域'); return; }
    const dataUrl = buildExportDataUrl();
    const region = mode === 'snip' ? globalRegion() : null;
    api.invoke('snip:commit', { action, dataUrl, region, mode }).catch(() => {});
  }

  function startLongFromSelection() {
    if (mode !== 'snip' || !validSelect()) return;
    const region = globalRegion();
    hideLoupe();
    api.invoke('snip:start-long', { region }).catch(() => {});
  }

  function doOcr() {
    if (!validSelect()) { showToast('请先选择区域'); return; }
    const dataUrl = buildExportDataUrl();
    api.invoke('snip:ocr', { dataUrl }).catch(() => {});
    showToast('正在识别文字，请稍候…', 2200);
  }

  function onActionClick(id) {
    if (textEdit && textEdit.active) commitText();
    switch (id) {
      case 'long': startLongFromSelection(); break;
      case 'undo': undo(); break;
      case 'redo': redo(); break;
      case 'save': commit('save'); break;
      case 'copy': commit('copy'); break;
      case 'pin': commit('pin'); break;
      case 'ocr': doOcr(); break;
      case 'close': api.invoke('snip:finish').catch(() => {}); break;
      default: break;
    }
  }

  async function refreshShot() {
    if (mode !== 'snip') return;
    try {
      const res = await api.invoke('snip:refresh');
      if (!res) return;
      const img = await loadImage(res.dataURL);
      if (img.naturalWidth !== W || img.naturalHeight !== H) return;
      baseCtx.clearRect(0, 0, W, H);
      baseCtx.drawImage(img, 0, 0);
      R.clearEffectCache(baseCanvas);
      draw();
      showToast('已刷新画面');
    } catch (_) { /* ignore */ }
  }

  // ─────────── 选区完成 ───────────
  function endSelecting() {
    dragOrigin = null;
    if (!(sel.w > 4 * unit && sel.h > 4 * unit)) {
      sel = { x: 0, y: 0, w: 0, h: 0 };
      updateSizeTip(false);
      draw();
      return;
    }
    phase = 'editing';
    hideLoupe();
    hintEl.classList.add('hidden');
    api.invoke('snip:editing', displayIdParam).catch(() => {});
    updateSizeTip(false);
    updateToolbar();
    positionToolbar();
    draw();
    stage.style.cursor = 'crosshair';
    if (autoLong && mode === 'snip') {
      startLongFromSelection();
    }
  }

  // ─────────── 指针交互 ───────────
  function selectionFromDrag(o, p, shift, alt) {
    let dx = p.x - o.x, dy = p.y - o.y;
    if (shift) {
      const side = Math.max(Math.abs(dx), Math.abs(dy));
      dx = (dx >= 0 ? 1 : -1) * side;
      dy = (dy >= 0 ? 1 : -1) * side;
    }
    let r;
    if (alt) {
      r = { x: o.x - Math.abs(dx), y: o.y - Math.abs(dy), w: Math.abs(dx) * 2, h: Math.abs(dy) * 2 };
    } else {
      r = { x: Math.min(o.x, o.x + dx), y: Math.min(o.y, o.y + dy), w: Math.abs(dx), h: Math.abs(dy) };
    }
    return intersectRect(r, { x: 0, y: 0, w: W, h: H });
  }

  function resizeSelection(p, anchor, edge) {
    const minS = 8 * unit;
    let l = anchor.x, t = anchor.y, r = anchor.x + anchor.w, b = anchor.y + anchor.h;
    if (edge.includes('w')) l = clamp(p.x, 0, r - minS);
    if (edge.includes('e')) r = clamp(p.x, l + minS, W);
    if (edge.includes('n')) t = clamp(p.y, 0, b - minS);
    if (edge.includes('s')) b = clamp(p.y, t + minS, H);
    // 二次校准，保证最小尺寸
    if (r - l < minS) { if (edge.includes('w')) l = r - minS; else r = l + minS; }
    if (b - t < minS) { if (edge.includes('n')) t = b - minS; else b = t + minS; }
    l = clamp(l, 0, W); r = clamp(r, 0, W); t = clamp(t, 0, H); b = clamp(b, 0, H);
    if (r - l >= 2 && b - t >= 2) sel = { x: l, y: t, w: r - l, h: b - t };
  }

  function updateHoverCursor(p, clientX, clientY) {
    if (phase === 'selecting') {
      stage.style.cursor = 'crosshair';
      updateLoupeAt(clientX, clientY);
      return;
    }
    const edge = hitHandle(p);
    if (edge) { stage.style.cursor = handleCursor(edge); return; }
    if (tool === 'select') {
      const idx = R.topShapeAt(shapes, p, unit, 8);
      stage.style.cursor = idx >= 0 ? 'move' : 'default';
    } else if (tool === 'text') {
      stage.style.cursor = 'text';
    } else if (tool === 'eraser') {
      const idx = R.topShapeAt(shapes, p, unit, 8);
      stage.style.cursor = idx >= 0 ? 'pointer' : 'default';
    } else {
      stage.style.cursor = 'crosshair';
    }
  }

  stage.addEventListener('contextmenu', (e) => e.preventDefault());
  document.addEventListener('contextmenu', (e) => e.preventDefault());

  stage.addEventListener('pointerdown', (e) => {
    if (e.button !== 0) return;
    e.preventDefault();
    if (textEdit && textEdit.active) commitText();
    const p = toImg(e.clientX, e.clientY);

    if (phase === 'selecting') {
      closePopup();
      dragOrigin = p;
      sel = { x: p.x, y: p.y, w: 0, h: 0 };
      hideLoupe();
      try { stage.setPointerCapture(e.pointerId); } catch (_) { /* ignore */ }
      draw();
      return;
    }

    // editing
    closePopup();
    const edge = hitHandle(p);
    if (edge) {
      selEdge = edge;
      resizeAnchor = { ...sel };
      try { stage.setPointerCapture(e.pointerId); } catch (_) { /* ignore */ }
      return;
    }

    if (tool === 'select') {
      const idx = R.topShapeAt(shapes, p, unit, 8);
      if (e.detail >= 2 && idx >= 0 && shapes[idx].tool === 'text') {
        beginText(shapes[idx].start, idx);
        return;
      }
      if (idx >= 0) {
        selectedShape = idx;
        moving = { idx, anchor: p, snapshot: cloneShape(shapes[idx]), undoPushed: false };
        try { stage.setPointerCapture(e.pointerId); } catch (_) { /* ignore */ }
      } else {
        selectedShape = -1;
      }
      draw();
      return;
    }

    if (tool === 'eraser') {
      const idx = R.topShapeAt(shapes, p, unit, 8);
      if (idx >= 0) {
        pushUndo();
        shapes.splice(idx, 1);
        selectedShape = -1;
        draw();
      }
      return;
    }

    if (tool === 'text') {
      beginText(p);
      return;
    }

    if (tool === 'number') {
      pushUndo();
      const next = (shapes.filter((s) => s.tool === 'number').reduce((m, s) => Math.max(m, s.number || 0), 0)) + 1;
      shapes.push({
        tool: 'number', start: { x: p.x, y: p.y }, end: { x: p.x, y: p.y }, points: [],
        colorIndex, width: lineWidth, text: '', dash: 'solid', arrowStyle: 'classic', number: next,
      });
      selectedShape = -1;
      draw();
      return;
    }

    const freehand = tool === 'pen' || tool === 'highlighter' || tool === 'polyline';
    cur = {
      tool, start: { x: p.x, y: p.y }, end: { x: p.x, y: p.y },
      points: freehand ? [{ x: p.x, y: p.y }] : [],
      colorIndex, width: lineWidth, text: '', dash, arrowStyle, number: 1,
    };
    selectedShape = -1;
    try { stage.setPointerCapture(e.pointerId); } catch (_) { /* ignore */ }
    draw();
  });

  stage.addEventListener('pointermove', (e) => {
    const p = toImg(e.clientX, e.clientY);

    if (selEdge) {
      resizeSelection(p, resizeAnchor, selEdge);
      updateSizeTip(true);
      draw();
      return;
    }

    if (phase === 'selecting' && dragOrigin) {
      sel = selectionFromDrag(dragOrigin, p, e.shiftKey, e.altKey);
      updateSizeTip(true);
      draw();
      return;
    }

    if (moving) {
      if (!moving.undoPushed) {
        pushUndo();
        moving.undoPushed = true;
      }
      const dx = p.x - moving.anchor.x, dy = p.y - moving.anchor.y;
      const ns = cloneShape(moving.snapshot);
      R.moveShape(ns, dx, dy);
      shapes[moving.idx] = ns;
      draw();
      return;
    }

    if (cur) {
      cur.end = { x: p.x, y: p.y };
      if (cur.points) {
        const last = cur.points[cur.points.length - 1];
        if (Math.hypot(p.x - last.x, p.y - last.y) >= Math.max(1, 0.8 * unit)) {
          cur.points.push({ x: p.x, y: p.y });
        }
      }
      draw();
      return;
    }

    updateHoverCursor(p, e.clientX, e.clientY);
  });

  function finishPointer(e, cancelled) {
    if (selEdge) { selEdge = null; resizeAnchor = null; updateSizeTip(false); draw(); return; }
    if (moving) { moving = null; draw(); return; }
    if (phase === 'selecting' && dragOrigin) {
      const p = cancelled ? dragOrigin : toImg(e.clientX, e.clientY);
      const moved = Math.hypot(p.x - dragOrigin.x, p.y - dragOrigin.y);
      if (cancelled || moved < 4 * unit) {
        sel = { x: 0, y: 0, w: 0, h: 0 };
        dragOrigin = null;
        updateSizeTip(false);
        draw();
        return;
      }
      sel = selectionFromDrag(dragOrigin, p, e.shiftKey, e.altKey);
      endSelecting();
      return;
    }
    if (cur) {
      const s = cur;
      if (s.tool === 'magnifier') {
        if (Math.hypot(s.end.x - s.start.x, s.end.y - s.start.y) < 36 * unit) {
          s.end = { x: s.start.x + 36 * unit, y: s.start.y };
        }
        pushUndo();
        shapes.push(s);
        cur = null;
      } else if (Math.hypot(s.end.x - s.start.x, s.end.y - s.start.y) > 3 * unit || (s.points && s.points.length > 2)) {
        pushUndo();
        shapes.push(s);
        cur = null;
      } else {
        cur = null;
      }
      draw();
    }
  }

  stage.addEventListener('pointerup', (e) => {
    try { stage.releasePointerCapture(e.pointerId); } catch (_) { /* ignore */ }
    updateSizeTip(false);
    finishPointer(e, false);
  });
  stage.addEventListener('pointercancel', (e) => {
    try { stage.releasePointerCapture(e.pointerId); } catch (_) { /* ignore */ }
    updateSizeTip(false);
    finishPointer(e, true);
  });

  stage.addEventListener('wheel', (e) => {
    if (phase !== 'editing') return;
    if (tool === 'magnifier') {
      e.preventDefault();
      const step = e.deltaY < 0 ? 1 : -1;
      lineWidth = clamp(lineWidth + step, 2, 8);
      if (shapes.length && shapes[shapes.length - 1].tool === 'magnifier') {
        const last = shapes[shapes.length - 1];
        shapes[shapes.length - 1] = { ...last, width: lineWidth };
      }
      if (cur && cur.tool === 'magnifier') cur.width = lineWidth;
      draw();
    }
  }, { passive: false });

  // ─────────── 键盘 ───────────
  const TOOL_KEY_MAP = {};
  for (const t of R.TOOLS) TOOL_KEY_MAP[t.key] = t.id;

  window.addEventListener('keydown', (e) => {
    if (e.target === textInput) return;

    if (phase === 'selecting') {
      if (e.key === 'Shift') {
        if (prefs.loupe && loupe.valid) { loupe.hex = !loupe.hex; updateLoupeInfo(); }
        return;
      }
      if (e.key === 'c' || e.key === 'C') {
        if (!e.ctrlKey && !e.altKey && !e.metaKey) { e.preventDefault(); copyLoupeColor(); }
        return;
      }
      if (e.key === 'Escape') { e.preventDefault(); api.invoke('snip:finish').catch(() => {}); return; }
      if (e.key === 'F5') { e.preventDefault(); refreshShot(); return; }
      return;
    }

    const mod = e.ctrlKey || e.metaKey;
    const k = e.key.toLowerCase();

    if (e.key === 'Escape') {
      e.preventDefault();
      if (popupTool) { closePopup(); return; }
      api.invoke('snip:finish').catch(() => {});
      return;
    }
    if (mod && k === 'z') {
      e.preventDefault();
      if (e.shiftKey) redo(); else undo();
      return;
    }
    if (mod && k === 'y') { e.preventDefault(); redo(); return; }
    if (mod && k === 'c') { e.preventDefault(); commit('copy'); return; }
    if (mod && k === 's') { e.preventDefault(); commit('save'); return; }
    if (mod && k === 't') { e.preventDefault(); commit('pin'); return; }
    if (mod && k === 'w') { e.preventDefault(); api.invoke('snip:finish').catch(() => {}); return; }
    if (mod || e.altKey) return;

    if (e.key === 'Enter') { e.preventDefault(); commit('copy'); return; }
    if (e.key === 'Delete' || e.key === 'Backspace') {
      e.preventDefault();
      if (selectedShape >= 0 && shapes[selectedShape]) {
        pushUndo();
        shapes.splice(selectedShape, 1);
        selectedShape = -1;
        draw();
      } else if (e.key === 'Backspace') {
        undo();
      }
      return;
    }
    if (e.key === 'F5') { e.preventDefault(); refreshShot(); return; }
    if (e.key >= '1' && e.key <= '5') {
      lineWidth = R.LINE_WIDTHS[Number(e.key) - 1];
      showToast(`线条粗细 ${lineWidth}`, 700);
      return;
    }
    const tip = TOOL_KEY_MAP[e.key.toUpperCase()];
    if (tip) {
      e.preventDefault();
      selectToolByKey(tip);
    }
  });

  document.addEventListener('keydown', (e) => {
    // 兜底：避免浏览器默认的 Ctrl+P 等
    if ((e.ctrlKey || e.metaKey) && ['p', 'f', 'g', 'r', 'o', 'u'].includes(e.key.toLowerCase())) e.preventDefault();
  });

  // ─────────── 启动 ───────────
  buildToolbar();
  updateToolbar();

  if (phase === 'editing') {
    // 从托盘菜单“重复上一次区域 / 活动窗口 / 长截屏”直接进入编辑
    api.invoke('snip:editing', displayIdParam).catch(() => {});
    hintEl.classList.add('hidden');
    positionToolbar();
  } else {
    let hintText = '';
    if (autoLong) hintText = '拖拽选择要长截屏的区域 · 选好后自动开始滚动拼接';
    else if (mode === 'whiteboard') hintText = '白板模式 · 拖拽选择要标注的区域 · Esc 取消';
    else if (mode === 'clearboard') hintText = '透明白板 · 拖拽选择要标注的区域 · Esc 取消';
    if (hintText) { hintEl.textContent = hintText; hintEl.classList.remove('hidden'); }
  }
  draw();
})();
