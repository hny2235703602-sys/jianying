/* 剪影 Windows 版内置线性图标（SVG，currentColor 着色） */
(function () {
  'use strict';
  const P = {
    select: '<path d="M5 3l6.5 15 2.2-6.3L20 9.5 5 3z"/>',
    rect: '<rect x="4" y="5.5" width="16" height="13" rx="1.2"/>',
    roundedRect: '<rect x="4" y="5.5" width="16" height="13" rx="4"/>',
    ellipse: '<ellipse cx="12" cy="12" rx="8" ry="6.5"/>',
    arrow: '<path d="M5 19L19 5M19 5h-8M19 5v8"/>',
    doubleArrow: '<path d="M4 12h16M4 12l4.5-4M4 12l4.5 4M20 12l-4.5-4M20 12l-4.5 4"/>',
    line: '<path d="M5 19L19 5"/>',
    polyline: '<path d="M4 17l4.5-6 4 4 3-7L20 6"/>',
    pen: '<path d="M4 20l1-4.5L16 4.5l3.5 3.5L8.5 19 4 20zM14 6.5l3.5 3.5"/>',
    highlighter: '<path d="M5 16l7.5-11 4 2.8-7.5 11zM5 16l-1 4 4.5-1.5M11 19.5h9"/>',
    mosaic: '<rect x="4" y="4" width="4.6" height="4.6" rx=".6"/><rect x="9.7" y="4" width="4.6" height="4.6" rx=".6" fill="currentColor" stroke="none"/><rect x="15.4" y="4" width="4.6" height="4.6" rx=".6"/><rect x="4" y="9.7" width="4.6" height="4.6" rx=".6" fill="currentColor" stroke="none"/><rect x="9.7" y="9.7" width="4.6" height="4.6" rx=".6"/><rect x="15.4" y="9.7" width="4.6" height="4.6" rx=".6" fill="currentColor" stroke="none"/><rect x="4" y="15.4" width="4.6" height="4.6" rx=".6"/><rect x="9.7" y="15.4" width="4.6" height="4.6" rx=".6" fill="currentColor" stroke="none"/><rect x="15.4" y="15.4" width="4.6" height="4.6" rx=".6"/>',
    blur: '<circle cx="12" cy="12" r="8"/><circle cx="12" cy="12" r="4.6"/><circle cx="12" cy="12" r="1.4" fill="currentColor" stroke="none"/>',
    text: '<path d="M5 6.5V5h14v1.5M12 5v14M8.5 19h7"/>',
    number: '<circle cx="12" cy="12" r="8.2"/><path d="M10.3 9.8l2-1.4v7.2M9.8 15.6h4.6"/>',
    magnifier: '<circle cx="10.5" cy="10.5" r="6.2"/><path d="M15.2 15.2L20 20M10.5 7.8v5.4M7.8 10.5h5.4"/>',
    eraser: '<path d="M8.5 19H5.2l-1.7-3.4L14 5l5 5-9.5 9zM9.5 9.5l5 5M8.5 19H20"/>',
    long: '<path d="M12 3v18M8 7l4-4 4 4M8 17l4 4 4-4"/>',
    undo: '<path d="M8 7L4 11l4 4M4 11h10a5 5 0 010 10h-2"/>',
    redo: '<path d="M16 7l4 4-4 4M20 11H10a5 5 0 000 10h2"/>',
    save: '<path d="M12 4v10M8 10l4 4 4-4M5 18.5v1.5h14v-1.5"/>',
    copy: '<rect x="8" y="8" width="11" height="11" rx="1.6"/><path d="M16 8V6.2A1.2 1.2 0 0014.8 5H6.2A1.2 1.2 0 005 6.2v8.6A1.2 1.2 0 006.2 16H8"/>',
    pin: '<path d="M9 4h6l-1 6 3 3H7l3-3-1-6zM12 13v7"/>',
    ocr: '<path d="M4 8V5h3M20 8V5h-3M4 16v3h3M20 16v3h-3M7 9h10M7 12h10M7 15h6"/>',
    close: '<path d="M6 6l12 12M18 6L6 18"/>',
    check: '<path d="M5 12.5l4.5 4.5L19 7"/>',
    history: '<path d="M4 12a8 8 0 108-8 8 8 0 00-6 2.7M4 4v4h4M12 8v4.5l3 1.8"/>',
    settings: '<circle cx="12" cy="12" r="3"/><path d="M12 3v2.2M12 18.8V21M3 12h2.2M18.8 12H21M5.6 5.6l1.6 1.6M16.8 16.8l1.6 1.6M18.4 5.6l-1.6 1.6M7.2 16.8l-1.6 1.6"/>',
    info: '<circle cx="12" cy="12" r="8.5"/><path d="M12 11v5M12 7.8v.4"/>',
    snipping: '<path d="M4 8V5h3M20 8V5h-3M4 16v3h3M20 16v3h-3"/><rect x="8.5" y="8.5" width="7" height="7" rx="1"/>',
  };

  window.JyIcons = {
    svg(name, size) {
      const s = size || 18;
      return `<svg class="ic" width="${s}" height="${s}" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.8" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true">${P[name] || P.rect}</svg>`;
    },
    has(name) { return !!P[name]; },
  };
})();
