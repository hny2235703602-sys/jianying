/*
 * 剪影标注渲染核心（浏览器与 Node 均可加载）。
 * 坐标约定：所有几何数据都保存在截图原始像素坐标系（左上角原点，单位=原图像素）。
 * unit = 原图像素 / DIP（屏幕逻辑像素），用于把线宽、字号等视觉尺寸换算成原图像素。
 */
(function (root, factory) {
  if (typeof module === 'object' && module.exports) module.exports = factory();
  else root.JyRender = factory();
})(typeof self !== 'undefined' ? self : this, function () {
  'use strict';

  const PALETTE = [
    '#f04545', // 红
    '#fa8c2e', // 橙
    '#fad12e', // 黄
    '#38bf6b', // 绿
    '#3885fa', // 蓝
    '#8f5cf0', // 紫
    '#ffffff', // 白
  ];

  const LINE_WIDTHS = [1, 2, 3, 5, 8];

  const TOOLS = [
    { id: 'select', name: '选择', key: 'V', icon: 'select' },
    { id: 'rect', name: '矩形', key: 'R', icon: 'rect', hasStyleMenu: true },
    { id: 'roundedRect', name: '圆角矩形', key: 'U', icon: 'roundedRect', hasStyleMenu: true },
    { id: 'ellipse', name: '椭圆', key: 'O', icon: 'ellipse', hasStyleMenu: true },
    { id: 'arrow', name: '箭头', key: 'A', icon: 'arrow', hasStyleMenu: true },
    { id: 'doubleArrow', name: '双箭头', key: 'D', icon: 'doubleArrow', hasStyleMenu: true },
    { id: 'line', name: '直线', key: 'L', icon: 'line', hasStyleMenu: true },
    { id: 'polyline', name: '折线', key: 'P', icon: 'polyline' },
    { id: 'pen', name: '画笔', key: 'B', icon: 'pen' },
    { id: 'highlighter', name: '荧光笔', key: 'H', icon: 'highlighter' },
    { id: 'mosaic', name: '马赛克', key: 'M', icon: 'mosaic' },
    { id: 'blur', name: '模糊', key: 'F', icon: 'blur' },
    { id: 'text', name: '文字', key: 'T', icon: 'text' },
    { id: 'number', name: '序号', key: 'N', icon: 'number' },
    { id: 'magnifier', name: '放大镜', key: 'G', icon: 'magnifier' },
    { id: 'eraser', name: '橡皮擦', key: 'E', icon: 'eraser' },
  ];

  const TOOL_MAP = {};
  for (const t of TOOLS) TOOL_MAP[t.id] = t;

  const DASH_STYLES = [
    { id: 'solid', name: '实线', pattern: null },
    { id: 'dashed', name: '虚线', pattern: [8, 5] },
    { id: 'dotted', name: '点线', pattern: [2, 3] },
  ];

  const ARROW_STYLES = [
    { id: 'classic', name: '经典箭头' },
    { id: 'taper', name: '渐细箭头' },
    { id: 'thick', name: '粗箭头' },
  ];

  function fontForWidth(widthDip) {
    return Math.max(14, widthDip * 6);
  }

  function normRect(a, b) {
    return {
      x: Math.min(a.x, b.x),
      y: Math.min(a.y, b.y),
      w: Math.abs(b.x - a.x),
      h: Math.abs(b.y - a.y),
    };
  }

  function hexToRgba(hex, alpha) {
    const h = String(hex || '#ffffff').replace('#', '');
    const n = parseInt(h.length === 3 ? h.split('').map((c) => c + c).join('') : h, 16);
    const r = (n >> 16) & 255, g = (n >> 8) & 255, b = n & 255;
    return `rgba(${r},${g},${b},${alpha == null ? 1 : alpha})`;
  }

  function colorOf(shape, alpha) {
    return hexToRgba(PALETTE[Math.max(0, Math.min(PALETTE.length - 1, shape.colorIndex || 0))], alpha);
  }

  // ─────────── 文本测量 ───────────

  let _measureCtx = null;
  function fontString(fontPx) {
    return `600 ${fontPx}px "Microsoft YaHei UI","Microsoft YaHei","Segoe UI","PingFang SC",sans-serif`;
  }

  function defaultMeasureText(text, widthDip, unit) {
    const fontPx = fontForWidth(widthDip) * unit;
    if (typeof document !== 'undefined') {
      if (!_measureCtx) {
        const c = document.createElement('canvas');
        _measureCtx = c.getContext('2d');
      }
      _measureCtx.font = fontString(fontPx);
      return _measureCtx.measureText(text || '').width;
    }
    // Node 环境下的近似值（只用于自测）
    let w = 0;
    for (const ch of String(text || '')) w += /[\u2e80-\u9fff\uff00-\uffef]/.test(ch) ? fontPx : fontPx * 0.58;
    return w;
  }

  function shapeTextSize(text, widthDip, unit, measureText) {
    const fn = measureText || defaultMeasureText;
    const fontPx = fontForWidth(widthDip) * unit;
    return { w: fn(text || '', widthDip, unit), h: fontPx * 1.32 };
  }

  // ─────────── 几何 ───────────

  function shapeBounds(s, unit, measureText) {
    const u = unit || 1;
    if (s.tool === 'magnifier') {
      const r = Math.max(36 * u, Math.hypot(s.end.x - s.start.x, s.end.y - s.start.y));
      return { x: s.start.x - r, y: s.start.y - r, w: r * 2, h: r * 2 };
    }
    if (s.tool === 'number') {
      const d = Math.max(18, s.width * 6) * u;
      return { x: s.start.x - d / 2 - 3 * u, y: s.start.y - d / 2 - 3 * u, w: d + 6 * u, h: d + 6 * u };
    }
    if (s.tool === 'text') {
      const sz = shapeTextSize(s.text, s.width, u, measureText);
      return { x: s.start.x - 4 * u, y: s.start.y - 4 * u, w: Math.max(24 * u, sz.w) + 8 * u, h: Math.max(20 * u, sz.h) + 8 * u };
    }
    if ((s.tool === 'pen' || s.tool === 'highlighter' || s.tool === 'polyline') && s.points && s.points.length) {
      let minX = Infinity, minY = Infinity, maxX = -Infinity, maxY = -Infinity;
      for (const p of s.points) {
        if (p.x < minX) minX = p.x;
        if (p.y < minY) minY = p.y;
        if (p.x > maxX) maxX = p.x;
        if (p.y > maxY) maxY = p.y;
      }
      const pad = Math.max(6 * u, (s.tool === 'highlighter' ? s.width * 3 : s.width) * u);
      return { x: minX - pad, y: minY - pad, w: maxX - minX + pad * 2, h: maxY - minY + pad * 2 };
    }
    const r = normRect(s.start, s.end);
    return { x: r.x, y: r.y, w: r.w, h: r.h };
  }

  function pointInRect(p, r) {
    return p.x >= r.x && p.x <= r.x + r.w && p.y >= r.y && p.y <= r.y + r.h;
  }

  function hitShape(s, p, unit, toleranceDip, measureText) {
    const b = shapeBounds(s, unit, measureText);
    const tol = (toleranceDip == null ? 8 : toleranceDip) * (unit || 1);
    return pointInRect(p, { x: b.x - tol, y: b.y - tol, w: b.w + tol * 2, h: b.h + tol * 2 });
  }

  function topShapeAt(shapes, p, unit, toleranceDip, measureText) {
    for (let i = shapes.length - 1; i >= 0; i--) {
      if (hitShape(shapes[i], p, unit, toleranceDip, measureText)) return i;
    }
    return -1;
  }

  function moveShape(s, dx, dy) {
    s.start = { x: s.start.x + dx, y: s.start.y + dy };
    s.end = { x: s.end.x + dx, y: s.end.y + dy };
    if (s.points && s.points.length) s.points = s.points.map((p) => ({ x: p.x + dx, y: p.y + dy }));
  }

  // ─────────── 像素特效缓存 ───────────

  const effectCache = typeof WeakMap !== 'undefined' ? new WeakMap() : null;

  function clearEffectCache(base) {
    if (effectCache && base) effectCache.delete(base);
  }

  function getLayerCache(base) {
    if (!effectCache) return null;
    let m = effectCache.get(base);
    if (!m) { m = new Map(); effectCache.set(base, m); }
    return m;
  }

  function getMosaicLayer(base, block) {
    const key = `m:${block}`;
    const cache = getLayerCache(base);
    if (cache && cache.has(key)) return cache.get(key);
    const W = base.width, H = base.height;
    const b = Math.max(2, Math.round(block));
    const small = document.createElement('canvas');
    small.width = Math.max(1, Math.ceil(W / b));
    small.height = Math.max(1, Math.ceil(H / b));
    const sc = small.getContext('2d');
    sc.imageSmoothingEnabled = true;
    sc.drawImage(base, 0, 0, small.width, small.height);
    const out = document.createElement('canvas');
    out.width = W; out.height = H;
    const oc = out.getContext('2d');
    oc.imageSmoothingEnabled = false;
    oc.drawImage(small, 0, 0, small.width, small.height, 0, 0, small.width * b, small.height * b);
    if (cache) cache.set(key, out);
    return out;
  }

  function getBlurLayer(base, radius) {
    const key = `b:${radius}`;
    const cache = getLayerCache(base);
    if (cache && cache.has(key)) return cache.get(key);
    const r = Math.max(1, radius);
    const W = base.width, H = base.height;
    // 四周用边缘像素向外延展后再模糊，避免贴近截图边缘的模糊区域发暗 / 变透明
    const pad = Math.ceil(r * 2) + 4;
    const PW = W + pad * 2, PH = H + pad * 2;
    const padded = document.createElement('canvas');
    padded.width = PW; padded.height = PH;
    const pc = padded.getContext('2d');
    pc.drawImage(base, 0, 0, W, H, pad, pad, W, H);
    if (W > 0 && H > 0) {
      // 上下边
      pc.drawImage(base, 0, 0, W, 1, pad, 0, W, pad);
      pc.drawImage(base, 0, H - 1, W, 1, pad, pad + H, W, pad);
      // 左右边
      pc.drawImage(base, 0, 0, 1, H, 0, pad, pad, H);
      pc.drawImage(base, W - 1, 0, 1, H, pad + W, pad, pad, H);
      // 四角
      pc.drawImage(base, 0, 0, 1, 1, 0, 0, pad, pad);
      pc.drawImage(base, W - 1, 0, 1, 1, pad + W, 0, pad, pad);
      pc.drawImage(base, 0, H - 1, 1, 1, 0, pad + H, pad, pad);
      pc.drawImage(base, W - 1, H - 1, 1, 1, pad + W, pad + H, pad, pad);
    }
    const blurred = document.createElement('canvas');
    blurred.width = PW; blurred.height = PH;
    const bc = blurred.getContext('2d');
    bc.filter = `blur(${r}px)`;
    bc.drawImage(padded, 0, 0);
    bc.filter = 'none';
    const out = document.createElement('canvas');
    out.width = W; out.height = H;
    out.getContext('2d').drawImage(blurred, pad, pad, W, H, 0, 0, W, H);
    if (cache) cache.set(key, out);
    return out;
  }

  // ─────────── 形状绘制 ───────────

  function roundRectPath(ctx, x, y, w, h, r) {
    const rr = Math.max(0, Math.min(r, w / 2, h / 2));
    ctx.beginPath();
    ctx.moveTo(x + rr, y);
    ctx.lineTo(x + w - rr, y);
    ctx.arcTo(x + w, y, x + w, y + rr, rr);
    ctx.lineTo(x + w, y + h - rr);
    ctx.arcTo(x + w, y + h, x + w - rr, y + h, rr);
    ctx.lineTo(x + rr, y + h);
    ctx.arcTo(x, y + h, x, y + h - rr, rr);
    ctx.lineTo(x, y + rr);
    ctx.arcTo(x, y, x + rr, y, rr);
    ctx.closePath();
  }

  function drawArrowHead(ctx, from, to, widthPx, style, color) {
    const ang = Math.atan2(to.y - from.y, to.x - from.x);
    const len = (style === 'thick' ? 16 + widthPx : 12 + widthPx);
    const spread = style === 'taper' ? 0.28 : 0.45;
    const p1 = { x: to.x - len * Math.cos(ang - spread), y: to.y - len * Math.sin(ang - spread) };
    const p2 = { x: to.x - len * Math.cos(ang + spread), y: to.y - len * Math.sin(ang + spread) };
    ctx.fillStyle = color;
    ctx.beginPath();
    ctx.moveTo(to.x, to.y);
    ctx.lineTo(p1.x, p1.y);
    ctx.lineTo(p2.x, p2.y);
    ctx.closePath();
    ctx.fill();
  }

  function drawTaperedArrow(ctx, a, b, widthPx, color, both) {
    const dx = b.x - a.x, dy = b.y - a.y;
    const len = Math.hypot(dx, dy);
    if (len <= 2) return;
    const ux = dx / len, uy = dy / len;
    const px = -uy, py = ux;
    const at = (along, side) => ({ x: a.x + ux * along + px * side, y: a.y + uy * along + py * side });
    ctx.fillStyle = color;
    ctx.beginPath();
    if (both) {
      const midW = Math.max(2.2, widthPx * 1.15);
      const m1 = at(len / 2, midW), m2 = at(len / 2, -midW);
      ctx.moveTo(a.x, a.y);
      ctx.lineTo(m1.x, m1.y);
      ctx.lineTo(b.x, b.y);
      ctx.lineTo(m2.x, m2.y);
    } else {
      const headLen = Math.min(len * 0.34, 12 + widthPx * 2.4);
      const neck = Math.max(len * 0.12, len - headLen);
      const tailW = Math.max(0.35, widthPx * 0.08);
      const neckW = Math.max(tailW + 1.2, widthPx * 0.72);
      const headW = neckW + 4 + widthPx;
      const pts = [at(0, tailW), at(neck, neckW), at(neck, headW), b, at(neck, -headW), at(neck, -neckW)];
      ctx.moveTo(pts[0].x, pts[0].y);
      for (let i = 1; i < pts.length; i++) ctx.lineTo(pts[i].x, pts[i].y);
    }
    ctx.closePath();
    ctx.fill();
  }

  function renderShape(ctx, s, opts) {
    const unit = opts.unit || 1;
    const base = opts.baseCanvas;
    const prefs = opts.prefs || {};
    const color = colorOf(s, 1);
    const widthPx = Math.max(1, s.width * unit);
    const a = s.start, b = s.end;

    if (s.tool === 'mosaic' || s.tool === 'blur') {
      const r = normRect(a, b);
      if (r.w < 1 || r.h < 1) return;
      const block = Math.max(2, Math.min(48, Number(prefs.mosaicBlock) || 8));
      const radius = Math.max(2, Math.min(48, Number(prefs.blurRadius) || 10));
      const layer = s.tool === 'mosaic' ? getMosaicLayer(base, block) : getBlurLayer(base, radius);
      ctx.save();
      ctx.beginPath();
      ctx.rect(r.x, r.y, r.w, r.h);
      ctx.clip();
      ctx.imageSmoothingEnabled = s.tool === 'blur';
      ctx.drawImage(layer, 0, 0);
      ctx.restore();
      return;
    }

    if (s.tool === 'magnifier') {
      const radius = Math.max(36 * unit, Math.hypot(b.x - a.x, b.y - a.y));
      const zoom = Math.max(2, s.width);
      const srcR = radius / zoom;
      ctx.save();
      ctx.beginPath();
      ctx.arc(a.x, a.y, radius, 0, Math.PI * 2);
      ctx.closePath();
      ctx.clip();
      // 背景填白，避免源区域越界时透明
      ctx.fillStyle = '#ffffff';
      ctx.fillRect(a.x - radius, a.y - radius, radius * 2, radius * 2);
      ctx.imageSmoothingEnabled = false;
      ctx.drawImage(base, a.x - srcR, a.y - srcR, srcR * 2, srcR * 2, a.x - radius, a.y - radius, radius * 2, radius * 2);
      ctx.restore();
      ctx.strokeStyle = color;
      ctx.lineWidth = 2.5 * unit;
      ctx.beginPath();
      ctx.arc(a.x, a.y, Math.max(1, radius - 1.25 * unit), 0, Math.PI * 2);
      ctx.stroke();
      const arm = Math.min(10 * unit, radius * 0.18);
      ctx.strokeStyle = '#ffffff';
      ctx.lineWidth = Math.max(1, 1 * unit);
      ctx.beginPath();
      ctx.moveTo(a.x - arm, a.y); ctx.lineTo(a.x + arm, a.y);
      ctx.moveTo(a.x, a.y - arm); ctx.lineTo(a.x, a.y + arm);
      ctx.stroke();
      return;
    }

    ctx.save();
    ctx.lineCap = 'round';
    ctx.lineJoin = 'round';
    ctx.strokeStyle = color;
    ctx.fillStyle = color;
    ctx.lineWidth = widthPx;

    const dash = s.dash && s.dash !== 'solid'
      ? (DASH_STYLES.find((d) => d.id === s.dash) || DASH_STYLES[0]).pattern
      : null;
    if (dash) ctx.setLineDash(dash.map((v) => v * unit));

    switch (s.tool) {
      case 'rect': {
        const r = normRect(a, b);
        ctx.strokeRect(r.x, r.y, r.w, r.h);
        break;
      }
      case 'roundedRect': {
        const r = normRect(a, b);
        roundRectPath(ctx, r.x, r.y, r.w, r.h, 10 * unit);
        ctx.stroke();
        break;
      }
      case 'ellipse': {
        const r = normRect(a, b);
        ctx.beginPath();
        ctx.ellipse(r.x + r.w / 2, r.y + r.h / 2, Math.max(0.5, r.w / 2), Math.max(0.5, r.h / 2), 0, 0, Math.PI * 2);
        ctx.stroke();
        break;
      }
      case 'line':
        ctx.beginPath();
        ctx.moveTo(a.x, a.y);
        ctx.lineTo(b.x, b.y);
        ctx.stroke();
        break;
      case 'arrow':
      case 'doubleArrow': {
        const style = s.arrowStyle || 'classic';
        const both = s.tool === 'doubleArrow';
        if (style === 'taper') {
          drawTaperedArrow(ctx, a, b, widthPx, color, both);
        } else {
          ctx.lineWidth = style === 'thick' ? widthPx * 2.4 : widthPx;
          ctx.beginPath();
          ctx.moveTo(a.x, a.y);
          ctx.lineTo(b.x, b.y);
          ctx.stroke();
          drawArrowHead(ctx, a, b, widthPx, style, color);
          if (both) drawArrowHead(ctx, b, a, widthPx, style, color);
        }
        break;
      }
      case 'polyline':
      case 'pen':
      case 'highlighter': {
        const pts = s.points || [];
        if (pts.length < 2) break;
        if (s.tool === 'highlighter') {
          ctx.strokeStyle = colorOf(s, 0.35);
          ctx.lineWidth = widthPx * 3;
        }
        ctx.beginPath();
        ctx.moveTo(pts[0].x, pts[0].y);
        for (let i = 1; i < pts.length; i++) ctx.lineTo(pts[i].x, pts[i].y);
        ctx.stroke();
        break;
      }
      case 'text': {
        const fontPx = fontForWidth(s.width) * unit;
        ctx.font = fontString(fontPx);
        ctx.textBaseline = 'top';
        ctx.textAlign = 'left';
        ctx.fillStyle = color;
        ctx.fillText(s.text || '', a.x, a.y);
        break;
      }
      case 'number': {
        const d = Math.max(18, s.width * 6) * unit;
        const r = d / 2;
        ctx.beginPath();
        ctx.arc(a.x, a.y, r, 0, Math.PI * 2);
        ctx.fillStyle = color;
        ctx.fill();
        ctx.font = `700 ${d * 0.55}px "Segoe UI","Microsoft YaHei UI",sans-serif`;
        ctx.fillStyle = '#ffffff';
        ctx.textAlign = 'center';
        ctx.textBaseline = 'middle';
        ctx.fillText(String(s.number == null ? 1 : s.number), a.x, a.y + d * 0.02);
        break;
      }
      default:
        break;
    }
    ctx.restore();
  }

  function renderShapes(ctx, shapes, opts) {
    for (const s of shapes) renderShape(ctx, s, opts);
  }

  return {
    PALETTE, LINE_WIDTHS, TOOLS, TOOL_MAP, DASH_STYLES, ARROW_STYLES,
    fontForWidth, fontString, normRect, hexToRgba, colorOf,
    shapeTextSize, shapeBounds, hitShape, topShapeAt, moveShape, pointInRect,
    roundRectPath, renderShape, renderShapes, getMosaicLayer, getBlurLayer, clearEffectCache,
  };
});
