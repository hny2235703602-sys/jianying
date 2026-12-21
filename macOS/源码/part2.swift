import Cocoa
import Vision
import CoreImage

final class OverlayWindow: NSWindow {
    override var canBecomeKey: Bool { true }
    override var canBecomeMain: Bool { true }
    // 不收进菜单栏和程序坞之间，否则整张截图会被缩小、错位，看起来像屏幕抖了一下。
    override func constrainFrameRect(_ frameRect: NSRect, to screen: NSScreen?) -> NSRect { frameRect }
    /// 窗口内容视图是「底图 + 标注层」两层，标注层在任意一层里。
    var selectionView: SelectionView? {
        contentView?.subviews.compactMap { $0 as? SelectionView }.first
    }
}

/// 底层：只负责把截图原图铺在窗口里。单独一层后，标注层重绘不会再触发整屏位图重新光栅化。
final class ShotBackView: NSView {
    var image: CGImage? {
        didSet { cached = image.map { NSImage(cgImage: $0, size: NSSize(width: $0.width, height: $0.height)) }; needsDisplay = true }
    }
    private var cached: NSImage?
    private var logged = false
    override func draw(_ dirtyRect: NSRect) {
        guard let cached else { return }
        if !logged { logged = true; dbg("shot back draw \(bounds)") }
        cached.draw(in: bounds, from: .zero, operation: .sourceOver, fraction: 1)
    }
}

struct TBItem { let id: String; let rect: NSRect }

fileprivate enum SelEdge { case n, s, e, w, ne, nw, se, sw }

final class SelectionView: NSView, NSTextFieldDelegate {
    let screen: NSScreen
    var shot: CGImage {
        didSet {
            shotImageCache = nil
            pixelRep = nil
            effectCache.removeAll()
            backView?.image = shot
        }
    }
    var freeImage: Bool
    var imageRect: NSRect = .zero
    var phase: Phase = .selecting
    var sel: NSRect = .zero
    var tool: Tool = .rect
    var colorIndex = 0
    var lineWidth: CGFloat = 3
    var dash: DashStyle = .solid
    var arrowStyle: ArrowStyle = .classic
    var shapes: [Shape] = []
    var cur: Shape?
    var dragOrigin: NSPoint?
    var selectedShape: Int?
    var movingShape: Int?
    var moveAnchor: NSPoint?
    var moveSnapshot: Shape?
    var hoverRect: NSRect?
    var hoverLevel = 0
    var hoverChain: [NSRect] = []
    fileprivate var selEdge: SelEdge?
    var resizeAnchor: NSRect = .zero
    var textField: NSTextField?
    var stylePopupTool: Tool?
    var tbItems: [TBItem] = []
    var loupeHex = false
    var loupeShiftDown = false
    var pixelRep: NSBitmapImageRep?
    var undoStack: [[Shape]] = []
    var redoStack: [[Shape]] = []
    var textEditSnapshot: [Shape]?
    var moveUndoPushed = false
    var skipHistoryOnce = false
    weak var backView: ShotBackView?
    private var shotImageCache: NSImage?
    private var lastHoverPoint: NSPoint?
    private var lastHoverTime: CFAbsoluteTime = 0
    private var cachedWins: [WindowInfo] = []
    private var cachedWinsTime: CFAbsoluteTime = 0
    private var effectCache: [EffectKey: (CGRect, CGImage)] = [:]

    private struct EffectKey: Hashable {
        let tool: Int, x0: Int, y0: Int, x1: Int, y1: Int, amount: Int, shotW: Int, shotH: Int
    }
    private static let ciContext = CIContext(options: [.workingColorSpace: CGColorSpaceCreateDeviceRGB()])

    init(frame: NSRect, screen: NSScreen, shot: CGImage, freeImage: Bool) {
        self.screen = screen
        self.shot = shot
        self.freeImage = freeImage
        super.init(frame: frame)
        if freeImage {
            imageRect = Self.fit(image: CGSize(width: shot.width, height: shot.height), in: bounds)
            sel = imageRect
            phase = .editing
        } else {
            imageRect = bounds
        }
    }
    required init?(coder: NSCoder) { fatalError() }

    static func fit(image: CGSize, in bounds: NSRect) -> NSRect {
        let avail = bounds.insetBy(dx: 36, dy: 72)
        let s = min(avail.width / max(image.width, 1), avail.height / max(image.height, 1))
        let w = image.width * s, h = image.height * s
        return NSRect(x: bounds.midX - w / 2, y: bounds.midY - h / 2 + 16, width: w, height: h)
    }

    var shotNS: NSImage {
        if let c = shotImageCache { return c }
        let img = NSImage(cgImage: shot, size: NSSize(width: shot.width, height: shot.height))
        shotImageCache = img
        return img
    }

    private var loggedDraw = false
    override func draw(_ dirtyRect: NSRect) {
        if !loggedDraw { loggedDraw = true; dbg("snip draw \(bounds)") }
        // 截图原图由底层 ShotBackView 提供，这里只画遮罩 / 标注 / 工具栏 / 放大镜。
        // 以前每次重绘都要把整屏位图重新光栅化两遍（一次铺满、一次裁剪重画），是拖动卡顿的主因。
        let hole: NSRect? = {
            if phase == .editing, sel.width > 2, sel.height > 2 { return sel }
            if sel.width > 2, sel.height > 2 { return sel }
            return hoverRect
        }()
        if let hole {
            dim(outside: hole)
        } else {
            NSColor.black.withAlphaComponent(0.35).setFill()
            bounds.fill()
        }
        if phase == .editing, sel.width > 2, sel.height > 2 {
            drawShapes(shapes + (cur.map { [$0] } ?? []), mapper: { $0 })
            drawSelectedOutline()
            strokeSelection()
            drawHandles()
            drawToolbar()
        } else if let h = hole {
            NSColor.white.setStroke()
            let p = NSBezierPath(rect: h)
            p.lineWidth = 2
            p.stroke()
        }
        if phase == .selecting, Pref.flag("loupe") { drawLoupe() }
    }

    override func resetCursorRects() {
        discardCursorRects()
        addCursorRect(bounds, cursor: phase == .selecting ? .crosshair : .arrow)
    }

    func dim(outside r: NSRect) {
        NSColor.black.withAlphaComponent(0.38).setFill()
        NSRect(x: bounds.minX, y: r.maxY, width: bounds.width, height: bounds.maxY - r.maxY).fill()
        NSRect(x: bounds.minX, y: bounds.minY, width: bounds.width, height: r.minY - bounds.minY).fill()
        NSRect(x: bounds.minX, y: r.minY, width: r.minX - bounds.minX, height: r.height).fill()
        NSRect(x: r.maxX, y: r.minY, width: bounds.maxX - r.maxX, height: r.height).fill()
    }

    func strokeSelection() {
        NSColor.systemBlue.setStroke()
        let p = NSBezierPath(rect: sel)
        p.lineWidth = 1.5
        p.stroke()
    }

    fileprivate func handlePoints() -> [(SelEdge, NSPoint)] {
        let r = sel
        return [
            (.nw, NSPoint(x: r.minX, y: r.maxY)), (.n, NSPoint(x: r.midX, y: r.maxY)), (.ne, NSPoint(x: r.maxX, y: r.maxY)),
            (.w, NSPoint(x: r.minX, y: r.midY)), (.e, NSPoint(x: r.maxX, y: r.midY)),
            (.sw, NSPoint(x: r.minX, y: r.minY)), (.s, NSPoint(x: r.midX, y: r.minY)), (.se, NSPoint(x: r.maxX, y: r.minY))
        ]
    }

    func drawHandles() {
        NSColor.white.setFill()
        NSColor.systemBlue.setStroke()
        for (_, pt) in handlePoints() {
            let r = NSRect(x: pt.x - 4, y: pt.y - 4, width: 8, height: 8)
            NSBezierPath(ovalIn: r).fill()
            NSBezierPath(ovalIn: r).stroke()
        }
    }

    fileprivate func hitEdge(_ p: NSPoint) -> SelEdge? {
        for (e, pt) in handlePoints() where hypot(p.x - pt.x, p.y - pt.y) <= 8 { return e }
        return nil
    }

    func resizeSelection(to p: NSPoint) {
        var r = resizeAnchor
        switch selEdge {
        case .n: r.size.height = max(8, p.y - r.minY)
        case .s:
            let maxY = r.maxY
            r.origin.y = min(p.y, maxY - 8)
            r.size.height = maxY - r.origin.y
        case .e: r.size.width = max(8, p.x - r.minX)
        case .w:
            let maxX = r.maxX
            r.origin.x = min(p.x, maxX - 8)
            r.size.width = maxX - r.origin.x
        case .ne:
            r.size.width = max(8, p.x - r.minX)
            r.size.height = max(8, p.y - r.minY)
        case .nw:
            let maxX = r.maxX
            r.origin.x = min(p.x, maxX - 8)
            r.size.width = maxX - r.origin.x
            r.size.height = max(8, p.y - r.minY)
        case .se:
            let maxY = r.maxY
            r.size.width = max(8, p.x - r.minX)
            r.origin.y = min(p.y, maxY - 8)
            r.size.height = maxY - r.origin.y
        case .sw:
            let maxX = r.maxX, maxY = r.maxY
            r.origin.x = min(p.x, maxX - 8)
            r.size.width = maxX - r.origin.x
            r.origin.y = min(p.y, maxY - 8)
            r.size.height = maxY - r.origin.y
        case nil: break
        }
        if freeImage { r = r.intersection(imageRect) }
        else { r = r.intersection(bounds) }
        if r.width >= 8, r.height >= 8 { sel = r }
    }

    func drawToolbar() {
        tbItems.removeAll()
        let tools = Tool.toolbarOrder
        var actions = [("undo", "arrow.uturn.backward"), ("redo", "arrow.uturn.forward"), ("save", "square.and.arrow.down"),
                       ("copy", "doc.on.doc"), ("pin", "pin"), ("ocr", "text.viewfinder"), ("close", "xmark")]
        if !freeImage { actions.insert(("long", "arrow.up.and.down"), at: 0) }
        let bw: CGFloat = 30
        let gap: CGFloat = 8
        let t = 16 + CGFloat(tools.count) * bw + gap + CGFloat(paletteColors.count) * 18 + gap + CGFloat(actions.count) * bw
        let barH: CGFloat = 40
        var x = sel.midX - t / 2
        var y = sel.minY - barH - 10
        if y < 8 { y = sel.maxY + 8 }
        // 选区占满屏幕上下空间时（例如全屏截图），上方放不下、下方也超出屏幕，
        // 就把工具栏收进屏幕内（选区底部），否则整条工具栏会跑到屏幕外面看不见。
        let maxBarY = bounds.height - barH - 8
        if y > maxBarY { y = min(max(sel.minY + 8, 8), max(8, maxBarY)) }
        if bounds.width > t + 16 { x = min(max(8, x), bounds.width - t - 8) } else { x = 8 }
        let bg = NSRect(x: x, y: y, width: t, height: barH)
        NSColor(calibratedWhite: 0.94, alpha: 0.98).setFill()
        NSBezierPath(roundedRect: bg, xRadius: barH / 2, yRadius: barH / 2).fill()
        NSColor(calibratedWhite: 0.78, alpha: 1).setStroke()
        let edge = NSBezierPath(roundedRect: bg.insetBy(dx: 0.5, dy: 0.5), xRadius: barH / 2, yRadius: barH / 2)
        edge.lineWidth = 1
        edge.stroke()
        let ink = NSColor(calibratedWhite: 0.16, alpha: 1)
        var cx = x + 8
        let cy = y + 5
        for tool in tools {
            let r = NSRect(x: cx, y: cy, width: bw, height: 30)
            tbItems.append(TBItem(id: "tool:\(tool.rawValue)", rect: r))
            let on = tool == self.tool
            if on {
                NSColor.systemBlue.setFill()
                NSBezierPath(roundedRect: r.insetBy(dx: 2, dy: 2), xRadius: 6, yRadius: 6).fill()
            }
            drawSymbol(tool.symbol, in: r, tint: on ? .white : ink)
            cx += bw
        }
        cx += gap
        for (i, c) in paletteColors.enumerated() {
            let r = NSRect(x: cx + 2, y: y + 13, width: 14, height: 14)
            tbItems.append(TBItem(id: "color:\(i)", rect: r.insetBy(dx: -3, dy: -8)))
            c.setFill()
            NSBezierPath(ovalIn: r).fill()
            if i == colorIndex {
                NSColor(calibratedWhite: 0.15, alpha: 1).setStroke()
                let ring = NSBezierPath(ovalIn: r.insetBy(dx: -2, dy: -2))
                ring.lineWidth = 1.4
                ring.stroke()
            }
            cx += 18
        }
        cx += gap
        for (id, sym) in actions {
            let r = NSRect(x: cx, y: cy, width: bw, height: 30)
            tbItems.append(TBItem(id: "action:\(id)", rect: r))
            drawSymbol(sym, in: r, tint: ink)
            cx += bw
        }
        if let pop = stylePopupTool { drawStylePopup(near: pop) }
    }

    func drawSymbol(_ name: String, in r: NSRect, tint: NSColor) {
        if name == "custom:roundrect" {
            tint.setStroke()
            let box = NSRect(x: r.midX - 7, y: r.midY - 5, width: 14, height: 10)
            let p = NSBezierPath(roundedRect: box, xRadius: 3, yRadius: 3)
            p.lineWidth = 1.4
            p.stroke()
            return
        }
        if name == "custom:mosaic" {
            let cell: CGFloat = 3.2
            let origin = NSPoint(x: r.midX - cell * 1.5, y: r.midY - cell * 1.5)
            tint.setFill()
            for row in 0..<3 {
                for col in 0..<3 where (row + col) % 2 == 0 {
                    NSRect(x: origin.x + CGFloat(col) * cell, y: origin.y + CGFloat(row) * cell, width: cell - 0.4, height: cell - 0.4).fill()
                }
            }
            return
        }
        if name == "custom:blur" {
            tint.setStroke()
            for i in 0..<3 {
                let s = 6 + CGFloat(i) * 4
                let p = NSBezierPath(ovalIn: NSRect(x: r.midX - s / 2, y: r.midY - s / 2, width: s, height: s))
                p.lineWidth = 1
                p.stroke()
            }
            return
        }
        let key = "\(name)#\(tint.hash)"
        let tinted: NSImage
        if let c = Self.symbolCache[key] {
            tinted = c
        } else if let img = NSImage(systemSymbolName: name, accessibilityDescription: nil) {
            let made = NSImage(size: img.size, flipped: false) { rect in
                img.draw(in: rect)
                tint.setFill()
                rect.fill(using: .sourceAtop)
                return true
            }
            Self.symbolCache[key] = made
            tinted = made
        } else {
            return
        }
        let side: CGFloat = 16
        tinted.draw(in: NSRect(x: r.midX - side / 2, y: r.midY - side / 2, width: side, height: side))
    }

    /// 系统符号按「名称 + 颜色」缓存，避免每次重绘都重新生成 24 张着色图片。
    private static var symbolCache: [String: NSImage] = [:]

    func drawStylePopup(near tool: Tool) {
        guard let item = tbItems.first(where: { $0.id == "tool:\(tool.rawValue)" }) else { return }
        let showsArrow = tool == .arrow || tool == .doubleArrow
        let rowH: CGFloat = 28
        let arrowRows = showsArrow ? 3 : 0
        let total = arrowRows + DashStyle.allCases.count
        let boxW: CGFloat = 176
        let boxH = rowH * CGFloat(total) + 10
        var box = NSRect(x: item.rect.minX, y: item.rect.maxY + 6, width: boxW, height: boxH)
        if box.maxY > bounds.height - 8 { box.origin.y = item.rect.minY - 6 - boxH }
        if box.origin.y < 8 { box.origin.y = 8 }
        if box.maxX > bounds.width - 8 { box.origin.x = bounds.width - 8 - boxW }
        if box.origin.x < 8 { box.origin.x = 8 }
        NSColor.white.setFill()
        NSBezierPath(roundedRect: box, xRadius: 8, yRadius: 8).fill()
        NSColor(calibratedWhite: 0.78, alpha: 1).setStroke()
        let edge = NSBezierPath(roundedRect: box.insetBy(dx: 0.5, dy: 0.5), xRadius: 8, yRadius: 8)
        edge.lineWidth = 1
        edge.stroke()
        let ink = NSColor(calibratedWhite: 0.12, alpha: 1)
        func rowRect(_ index: Int) -> NSRect {
            NSRect(x: box.minX + 5, y: box.maxY - 6 - CGFloat(index + 1) * rowH, width: boxW - 10, height: rowH - 2)
        }
        var index = 0
        if showsArrow {
            for i in 0..<3 {
                let r = rowRect(index)
                tbItems.append(TBItem(id: "style:arrow:\(i)", rect: r))
                if arrowStyle.rawValue == i {
                    NSColor.systemBlue.withAlphaComponent(0.16).setFill()
                    NSBezierPath(roundedRect: r, xRadius: 5, yRadius: 5).fill()
                }
                if let style = ArrowStyle(rawValue: i) { drawArrowSample(style, in: r, both: tool == .doubleArrow, ink: ink) }
                index += 1
            }
        }
        for style in DashStyle.allCases {
            let r = rowRect(index)
            tbItems.append(TBItem(id: "style:dash:\(style.rawValue)", rect: r))
            if dash == style {
                NSColor.systemBlue.withAlphaComponent(0.16).setFill()
                NSBezierPath(roundedRect: r, xRadius: 5, yRadius: 5).fill()
            }
            drawDashSample(style, in: r, ink: ink)
            index += 1
        }
    }

    func drawArrowSample(_ style: ArrowStyle, in r: NSRect, both: Bool, ink: NSColor) {
        let y = r.midY
        let a = NSPoint(x: r.minX + 14, y: y)
        let b = NSPoint(x: r.maxX - 16, y: y)
        if style == .taper {
            drawTaperedArrow(from: a, to: b, width: 3.2, color: ink, both: both)
            return
        }
        ink.setStroke()
        ink.setFill()
        let line = NSBezierPath()
        line.lineWidth = style == .thick ? 3.2 : 1.6
        line.lineCapStyle = .round
        line.move(to: a)
        line.line(to: b)
        line.stroke()
        let head = style == .thick ? 3.4 : 1.7
        drawArrowHead(from: a, to: b, width: head, style: style, color: ink)
        if both { drawArrowHead(from: b, to: a, width: head, style: style, color: ink) }
    }

    func drawDashSample(_ style: DashStyle, in r: NSRect, ink: NSColor) {
        ink.setStroke()
        let line = NSBezierPath()
        line.lineWidth = 2
        line.lineCapStyle = .round
        if let pat = style.pattern { line.setLineDash(pat, count: pat.count, phase: 0) }
        line.move(to: NSPoint(x: r.minX + 14, y: r.midY))
        line.line(to: NSPoint(x: r.maxX - 14, y: r.midY))
        line.stroke()
    }

    func drawShapes(_ list: [Shape], mapper: (NSPoint) -> NSPoint) {
        for s in list { drawShape(s, mapper: mapper) }
    }

    func drawShape(_ s: Shape, mapper: (NSPoint) -> NSPoint) {
        let color = paletteColors[min(s.colorIndex, paletteColors.count - 1)]
        color.setStroke()
        color.setFill()
        let a = mapper(s.start), b = mapper(s.end)
        let path = NSBezierPath()
        path.lineWidth = s.width
        path.lineCapStyle = .round
        path.lineJoinStyle = .round
        if let pat = s.dash.pattern { path.setLineDash(pat, count: pat.count, phase: 0) }
        switch s.tool {
        case .rect:
            path.appendRect(rect(a, b))
            path.stroke()
        case .roundedRect:
            path.appendRoundedRect(rect(a, b), xRadius: 10, yRadius: 10)
            path.stroke()
        case .ellipse:
            path.appendOval(in: rect(a, b))
            path.stroke()
        case .line:
            path.move(to: a); path.line(to: b); path.stroke()
        case .arrow:
            if s.arrowStyle == .taper {
                drawTaperedArrow(from: a, to: b, width: s.width, color: color, both: false)
            } else {
                path.lineWidth = s.arrowStyle == .thick ? s.width * 2.4 : s.width
                path.move(to: a); path.line(to: b); path.stroke()
                drawArrowHead(from: a, to: b, width: s.width, style: s.arrowStyle, color: color)
            }
        case .doubleArrow:
            if s.arrowStyle == .taper {
                drawTaperedArrow(from: a, to: b, width: s.width, color: color, both: true)
            } else {
                path.lineWidth = s.arrowStyle == .thick ? s.width * 2.4 : s.width
                path.move(to: a); path.line(to: b); path.stroke()
                drawArrowHead(from: a, to: b, width: s.width, style: s.arrowStyle, color: color)
                drawArrowHead(from: b, to: a, width: s.width, style: s.arrowStyle, color: color)
            }
        case .polyline:
            let pts = s.points.map(mapper)
            guard pts.count > 1 else { return }
            path.move(to: pts[0])
            for p in pts.dropFirst() { path.line(to: p) }
            path.stroke()
        case .magnifier:
            drawMagnifier(s, at: a, to: b, color: color)
        case .pen, .highlighter:
            let pts = s.points.map(mapper)
            guard pts.count > 1 else { return }
            if s.tool == .highlighter { color.withAlphaComponent(0.35).setStroke() }
            path.lineWidth = s.tool == .highlighter ? s.width * 3 : s.width
            path.move(to: pts[0])
            for p in pts.dropFirst() { path.line(to: p) }
            path.stroke()
        case .text:
            let attrs = shapeTextAttributes(width: s.width, color: color)
            (s.text as NSString).draw(at: a, withAttributes: attrs)
        case .number:
            let d: CGFloat = max(18, s.width * 6)
            let r = NSRect(x: a.x - d / 2, y: a.y - d / 2, width: d, height: d)
            NSBezierPath(ovalIn: r).fill()
            let attrs: [NSAttributedString.Key: Any] = [
                .font: NSFont.systemFont(ofSize: d * 0.55, weight: .bold),
                .foregroundColor: NSColor.white
            ]
            let str = "\(s.number)" as NSString
            let sz = str.size(withAttributes: attrs)
            str.draw(at: NSPoint(x: r.midX - sz.width / 2, y: r.midY - sz.height / 2), withAttributes: attrs)
        case .mosaic, .blur:
            drawPixelEffect(s, mapper: mapper)
        default:
            break
        }
    }

    func rect(_ a: NSPoint, _ b: NSPoint) -> NSRect {
        NSRect(x: min(a.x, b.x), y: min(a.y, b.y), width: abs(b.x - a.x), height: abs(b.y - a.y))
    }

    /// 视图坐标 → 截图原始像素坐标（左上原点）。
    func sourcePixelRect(for r: NSRect) -> CGRect {
        let sx = CGFloat(shot.width) / max(imageRect.width, 1)
        let sy = CGFloat(shot.height) / max(imageRect.height, 1)
        return CGRect(x: (r.minX - imageRect.minX) * sx,
                      y: (imageRect.maxY - r.maxY) * sy,
                      width: max(1, r.width * sx), height: max(1, r.height * sy))
    }

    /// 真正的像素化 / 高斯模糊：直接作用于截图原图，因此屏幕预览与导出的图片完全一致。
    /// 结果按「工具 + 几何 + 参数 + 原图尺寸」缓存：选区不动时重绘不再重复跑 Core Image。
    func drawPixelEffect(_ s: Shape, mapper: (NSPoint) -> NSPoint) {
        let dst = rect(mapper(s.start), mapper(s.end))
        guard dst.width > 1, dst.height > 1 else { return }
        let pxPerPtX = CGFloat(shot.width) / max(imageRect.width, 1)
        let pxPerPtY = CGFloat(shot.height) / max(imageRect.height, 1)
        let isBlur = s.tool == .blur
        let radius = CGFloat(max(2, min(48, Pref.intOr("blurRadius", 10))))
        let block = CGFloat(max(2, min(48, Pref.intOr("mosaicBlock", 8))))
        let key = EffectKey(tool: s.tool.rawValue,
                            x0: Int((s.start.x * 2).rounded()), y0: Int((s.start.y * 2).rounded()),
                            x1: Int((s.end.x * 2).rounded()), y1: Int((s.end.y * 2).rounded()),
                            amount: Int(isBlur ? radius : block), shotW: shot.width, shotH: shot.height)

        func present(_ cropRect: CGRect, _ image: CGImage) {
            let dstFull: NSRect
            if isBlur {
                let vx = imageRect.minX + cropRect.minX / pxPerPtX
                let topY = imageRect.maxY - cropRect.minY / pxPerPtY
                dstFull = NSRect(x: vx, y: topY - cropRect.height / pxPerPtY,
                                 width: cropRect.width / pxPerPtX, height: cropRect.height / pxPerPtY)
            } else {
                dstFull = dst
            }
            let img = NSImage(cgImage: image, size: NSSize(width: image.width, height: image.height))
            NSGraphicsContext.saveGraphicsState()
            NSGraphicsContext.current?.imageInterpolation = isBlur ? .high : .none
            NSBezierPath(rect: dst).setClip()
            img.draw(in: dstFull, from: .zero, operation: .sourceOver, fraction: 1, respectFlipped: false, hints: nil)
            NSGraphicsContext.restoreGraphicsState()
        }

        if let hit = effectCache[key] {
            present(hit.0, hit.1)
            return
        }

        let full = CGRect(x: 0, y: 0, width: shot.width, height: shot.height)
        let base = sourcePixelRect(for: rect(s.start, s.end)).integral.intersection(full)
        guard base.width >= 1, base.height >= 1 else { return }
        // 模糊必须连带周围像素一起算再裁回来，否则边缘会向透明黑过渡，在浅色背景上出现一圈发暗的描边。
        let pad: CGFloat = isBlur ? ceil(radius * pxPerPtX) + 2 : 0
        let cropRect = base.insetBy(dx: -pad, dy: -pad).intersection(full)
        guard cropRect.width >= 1, cropRect.height >= 1, let crop = shot.cropping(to: cropRect) else { return }
        let input = CIImage(cgImage: crop)
        let outCI: CIImage?
        if !isBlur {
            guard let f = CIFilter(name: "CIPixellate") else { return }
            f.setValue(input, forKey: kCIInputImageKey)
            f.setValue(max(2, block * pxPerPtX), forKey: kCIInputScaleKey)
            outCI = f.outputImage?.cropped(to: input.extent)
        } else {
            guard let f = CIFilter(name: "CIGaussianBlur") else { return }
            f.setValue(input, forKey: kCIInputImageKey)
            f.setValue(max(1, radius * pxPerPtX), forKey: kCIInputRadiusKey)
            outCI = f.outputImage?.cropped(to: input.extent)
        }
        guard let outCI, let out = Self.ciContext.createCGImage(outCI, from: input.extent) else { return }
        if effectCache.count >= 48 { effectCache.removeAll() }
        effectCache[key] = (cropRect, out)
        present(cropRect, out)
    }

    func pushUndo() {
        undoStack.append(shapes)
        if undoStack.count > 80 { undoStack.removeFirst() }
        redoStack.removeAll()
    }

    func performUndo() {
        guard let prev = undoStack.popLast() else { return }
        redoStack.append(shapes)
        shapes = prev
        selectedShape = nil
        cur = nil
        needsDisplay = true
    }

    func performRedo() {
        guard let next = redoStack.popLast() else { return }
        undoStack.append(shapes)
        shapes = next
        selectedShape = nil
        cur = nil
        needsDisplay = true
    }

    func drawTaperedArrow(from a: NSPoint, to b: NSPoint, width: CGFloat, color: NSColor, both: Bool) {
        let dx = b.x - a.x, dy = b.y - a.y
        let len = hypot(dx, dy)
        guard len > 2 else { return }
        let ux = dx / len, uy = dy / len
        let px = -uy, py = ux
        func at(_ along: CGFloat, _ side: CGFloat) -> NSPoint {
            NSPoint(x: a.x + ux * along + px * side, y: a.y + uy * along + py * side)
        }
        let path = NSBezierPath()
        if both {
            let midW = max(2.2, width * 1.15)
            path.move(to: a)
            path.line(to: at(len / 2, midW))
            path.line(to: b)
            path.line(to: at(len / 2, -midW))
        } else {
            let headLen = min(len * 0.34, 12 + width * 2.4)
            let neck = max(len * 0.12, len - headLen)
            let tailW = max(0.35, width * 0.08)
            let neckW = max(tailW + 1.2, width * 0.72)
            let headW = neckW + 4 + width
            path.move(to: at(0, tailW))
            path.line(to: at(neck, neckW))
            path.line(to: at(neck, headW))
            path.line(to: b)
            path.line(to: at(neck, -headW))
            path.line(to: at(neck, -neckW))
        }
        path.close()
        color.setFill()
        path.fill()
    }

    func drawArrowHead(from a: NSPoint, to b: NSPoint, width: CGFloat, style: ArrowStyle, color: NSColor) {
        let ang = atan2(b.y - a.y, b.x - a.x)
        let len: CGFloat = style == .thick ? 16 + width : 12 + width
        let spread: CGFloat = style == .taper ? 0.28 : 0.45
        let p1 = NSPoint(x: b.x - len * cos(ang - spread), y: b.y - len * sin(ang - spread))
        let p2 = NSPoint(x: b.x - len * cos(ang + spread), y: b.y - len * sin(ang + spread))
        let head = NSBezierPath()
        head.move(to: b); head.line(to: p1); head.line(to: p2); head.close()
        color.setFill()
        head.fill()
    }

    func sample(_ x: Int, _ y: Int) -> NSColor {
        if pixelRep == nil { pixelRep = NSBitmapImageRep(cgImage: shot) }
        guard let rep = pixelRep, x >= 0, y >= 0, x < shot.width, y < shot.height,
              let c = rep.colorAt(x: x, y: y) else { return .gray }
        return c
    }

    func drawMagnifier(_ s: Shape, at a: NSPoint, to b: NSPoint, color: NSColor) {
        let viewRadius = max(36, hypot(s.end.x - s.start.x, s.end.y - s.start.y))
        let drawn = max(viewRadius, hypot(b.x - a.x, b.y - a.y))
        let zoom = max(2, s.width)
        let sx = CGFloat(shot.width) / max(imageRect.width, 1)
        let sy = CGFloat(shot.height) / max(imageRect.height, 1)
        let imgX = (s.start.x - imageRect.minX) * sx
        let imgY = (s.start.y - imageRect.minY) * sy
        let srcR = viewRadius / zoom * sx
        let from = NSRect(x: imgX - srcR, y: imgY - srcR * sy / sx, width: srcR * 2, height: srcR * 2 * sy / sx)
        let dst = NSRect(x: a.x - drawn, y: a.y - drawn, width: drawn * 2, height: drawn * 2)
        NSGraphicsContext.saveGraphicsState()
        NSGraphicsContext.current?.cgContext.interpolationQuality = .none
        NSBezierPath(ovalIn: dst).setClip()
        shotNS.draw(in: dst, from: from, operation: .copy, fraction: 1)
        NSGraphicsContext.restoreGraphicsState()
        color.setStroke()
        let ring = NSBezierPath(ovalIn: dst.insetBy(dx: 1.2, dy: 1.2))
        ring.lineWidth = 2.5
        ring.stroke()
        let arm = min(10, drawn * 0.18)
        let cross = NSBezierPath()
        cross.move(to: NSPoint(x: a.x - arm, y: a.y))
        cross.line(to: NSPoint(x: a.x + arm, y: a.y))
        cross.move(to: NSPoint(x: a.x, y: a.y - arm))
        cross.line(to: NSPoint(x: a.x, y: a.y + arm))
        cross.lineWidth = 1
        NSColor.white.setStroke()
        cross.stroke()
    }

    func drawLoupe() {
        guard let window else { return }
        let p = convert(window.mouseLocationOutsideOfEventStream, from: nil)
        guard bounds.insetBy(dx: -2, dy: -2).contains(p) else { return }
        let sx = CGFloat(shot.width) / max(imageRect.width, 1)
        let sy = CGFloat(shot.height) / max(imageRect.height, 1)
        let ix = Int((p.x - imageRect.minX) * sx)
        let iy = Int((imageRect.maxY - p.y) * sy)
        let cell: CGFloat = 8
        let cols = 19, rows = 13
        let zoom = NSSize(width: cell * CGFloat(cols), height: cell * CGFloat(rows))
        let infoH: CGFloat = 86
        let pad: CGFloat = 6
        let box = NSSize(width: zoom.width + pad * 2, height: zoom.height + infoH + pad)
        var origin = NSPoint(x: p.x + 22, y: p.y - box.height - 22)
        if origin.x + box.width > bounds.width - 6 { origin.x = p.x - box.width - 22 }
        if origin.y < 6 { origin.y = p.y + 22 }
        origin.x = min(max(6, origin.x), bounds.width - box.width - 6)
        origin.y = min(max(6, origin.y), bounds.height - box.height - 6)
        let frame = NSRect(origin: origin, size: box)
        NSColor.black.setFill()
        NSBezierPath(rect: frame).fill()
        let grid = NSRect(x: frame.minX + pad, y: frame.maxY - pad - zoom.height, width: zoom.width, height: zoom.height)
        let halfC = cols / 2, halfR = rows / 2
        for row in 0..<rows {
            for col in 0..<cols {
                let c = sample(ix + col - halfC, iy + row - halfR)
                c.setFill()
                NSRect(x: grid.minX + CGFloat(col) * cell,
                       y: grid.maxY - CGFloat(row + 1) * cell,
                       width: cell, height: cell).fill()
            }
        }
        let blue = NSColor(srgbRed: 0.24, green: 0.50, blue: 0.98, alpha: 1)
        blue.setStroke()
        let hair = NSBezierPath()
        hair.lineWidth = 2
        let midX = grid.midX, midY = grid.midY
        hair.move(to: NSPoint(x: grid.minX, y: midY))
        hair.line(to: NSPoint(x: midX - cell / 2, y: midY))
        hair.move(to: NSPoint(x: midX + cell / 2, y: midY))
        hair.line(to: NSPoint(x: grid.maxX, y: midY))
        hair.move(to: NSPoint(x: midX, y: grid.minY))
        hair.line(to: NSPoint(x: midX, y: midY - cell / 2))
        hair.move(to: NSPoint(x: midX, y: midY + cell / 2))
        hair.line(to: NSPoint(x: midX, y: grid.maxY))
        hair.stroke()
        NSColor.white.setStroke()
        let mark = NSBezierPath(rect: NSRect(x: midX - cell / 2, y: midY - cell / 2, width: cell, height: cell))
        mark.lineWidth = 1
        mark.stroke()
        drawLoupeInfo(in: NSRect(x: frame.minX, y: frame.minY, width: frame.width, height: infoH),
                      x: Int(p.x.rounded()), y: Int((bounds.height - p.y).rounded()), color: sample(ix, iy))
    }

    func drawLoupeInfo(in r: NSRect, x: Int, y: Int, color: NSColor) {
        let rgb = color.usingColorSpace(.sRGB) ?? color
        let ri = Int((rgb.redComponent * 255).rounded())
        let gi = Int((rgb.greenComponent * 255).rounded())
        let bi = Int((rgb.blueComponent * 255).rounded())
        let value = loupeHex ? String(format: "#%02X%02X%02X", ri, gi, bi) : "\(ri), \(gi), \(bi)"
        let coord = "(\(x) , \(y))" as NSString
        let coordAttrs: [NSAttributedString.Key: Any] = [
            .font: NSFont.systemFont(ofSize: 12),
            .foregroundColor: NSColor.white
        ]
        let cw = coord.size(withAttributes: coordAttrs).width
        coord.draw(at: NSPoint(x: r.midX - cw / 2, y: r.maxY - 20), withAttributes: coordAttrs)
        let sw = NSRect(x: r.midX - 46, y: r.maxY - 40, width: 12, height: 12)
        color.setFill()
        NSBezierPath(rect: sw).fill()
        NSColor.white.setStroke()
        let edge = NSBezierPath(rect: sw.insetBy(dx: 0.5, dy: 0.5))
        edge.lineWidth = 1
        edge.stroke()
        let valueAttrs: [NSAttributedString.Key: Any] = [
            .font: NSFont.systemFont(ofSize: 12),
            .foregroundColor: NSColor.white
        ]
        (value as NSString).draw(at: NSPoint(x: sw.maxX + 6, y: sw.minY - 1), withAttributes: valueAttrs)
        drawLoupeHint("按 ", bold: "C", rest: " 复制颜色值", y: r.minY + 28, in: r)
        drawLoupeHint("按 ", bold: "Shift", rest: " 切换 RGB/HEX", y: r.minY + 8, in: r)
    }

    func drawLoupeHint(_ lead: String, bold: String, rest: String, y: CGFloat, in r: NSRect) {
        let font = NSFont.systemFont(ofSize: 11)
        let strong = NSFont.systemFont(ofSize: 11, weight: .bold)
        let text = NSMutableAttributedString(string: lead, attributes: [.font: font, .foregroundColor: NSColor.white])
        text.append(NSAttributedString(string: bold, attributes: [.font: strong, .foregroundColor: NSColor.white]))
        text.append(NSAttributedString(string: rest, attributes: [.font: font, .foregroundColor: NSColor.white]))
        let w = text.size().width
        text.draw(at: NSPoint(x: r.midX - w / 2, y: y))
    }

    func copyLoupeColor() {
        guard let window else { return }
        let p = convert(window.mouseLocationOutsideOfEventStream, from: nil)
        let sx = CGFloat(shot.width) / max(imageRect.width, 1)
        let sy = CGFloat(shot.height) / max(imageRect.height, 1)
        let ix = Int((p.x - imageRect.minX) * sx)
        let iy = Int((imageRect.maxY - p.y) * sy)
        let rgb = (sample(ix, iy).usingColorSpace(.sRGB)) ?? sample(ix, iy)
        let ri = Int((rgb.redComponent * 255).rounded())
        let gi = Int((rgb.greenComponent * 255).rounded())
        let bi = Int((rgb.blueComponent * 255).rounded())
        let text = loupeHex ? String(format: "#%02X%02X%02X", ri, gi, bi) : "\(ri), \(gi), \(bi)"
        NSPasteboard.general.clearContents()
        NSPasteboard.general.setString(text, forType: .string)
    }

    func topShape(at p: NSPoint) -> Int? {
        shapes.lastIndex { $0.bounds.insetBy(dx: -10, dy: -10).contains(p) }
    }

    func moveShape(_ s: inout Shape, by d: NSPoint) {
        s.start.x += d.x
        s.start.y += d.y
        s.end.x += d.x
        s.end.y += d.y
        s.points = s.points.map { NSPoint(x: $0.x + d.x, y: $0.y + d.y) }
    }

    func drawSelectedOutline() {
        guard tool == .select, let i = selectedShape, shapes.indices.contains(i) else { return }
        let r = shapes[i].bounds.insetBy(dx: -5, dy: -5)
        NSColor.systemBlue.setStroke()
        let box = NSBezierPath(rect: r)
        box.lineWidth = 1
        let dash: [CGFloat] = [4, 3]
        box.setLineDash(dash, count: 2, phase: 0)
        box.stroke()
    }

    override func mouseDown(with e: NSEvent) {
        let p = convert(e.locationInWindow, from: nil)
        if textField != nil { commitText() }
        if let id = tbItems.first(where: { $0.rect.contains(p) })?.id {
            handleItem(id)
            return
        }
        stylePopupTool = nil
        if phase == .editing, let edge = hitEdge(p) {
            selEdge = edge
            resizeAnchor = sel
            return
        }
        if phase == .selecting {
            dragOrigin = p
            sel = NSRect(origin: p, size: .zero)
            return
        }
        if tool == .select {
            if e.clickCount == 2, let idx = topShape(at: p), shapes.indices.contains(idx),
               shapes[idx].tool == .text {
                let old = shapes[idx]
                colorIndex = old.colorIndex
                lineWidth = old.width
                beginText(at: old.start, initial: old.text, editing: idx)
                return
            }
            if let idx = topShape(at: p) {
                selectedShape = idx
                movingShape = idx
                moveAnchor = p
                moveSnapshot = shapes[idx]
                moveUndoPushed = false
            } else {
                selectedShape = nil
            }
            needsDisplay = true
            return
        }
        if tool == .eraser {
            if let idx = shapes.lastIndex(where: { $0.bounds.insetBy(dx: -8, dy: -8).contains(p) }) {
                pushUndo()
                shapes.remove(at: idx)
                selectedShape = nil
                needsDisplay = true
            }
            return
        }
        if tool == .text {
            beginText(at: p)
            return
        }
        if tool == .number {
            pushUndo()
            // 撤销后重新放置时沿用当前最大序号 + 1，避免序号跳号或与已有标记重复。
            let next = (shapes.compactMap { $0.tool == .number ? $0.number : nil }.max() ?? 0) + 1
            shapes.append(Shape(tool: .number, start: p, end: p, colorIndex: colorIndex, width: lineWidth, number: next))
            needsDisplay = true
            return
        }
        var s = Shape(tool: tool, start: p, end: p, colorIndex: colorIndex, width: lineWidth, dash: dash, arrowStyle: arrowStyle)
        if tool.isFreehand { s.points = [p] }
        cur = s
    }

    override func mouseDragged(with e: NSEvent) {
        let p = convert(e.locationInWindow, from: nil)
        if selEdge != nil {
            resizeSelection(to: p)
            needsDisplay = true
            return
        }
        if phase == .selecting, let o = dragOrigin {
            var r = NSRect(x: min(o.x, p.x), y: min(o.y, p.y), width: abs(p.x - o.x), height: abs(p.y - o.y))
            if e.modifierFlags.contains(.shift) {
                let side = max(r.width, r.height)
                r.size = NSSize(width: side, height: side)
                if p.x < o.x { r.origin.x = o.x - side }
                if p.y < o.y { r.origin.y = o.y - side }
            }
            if e.modifierFlags.contains(.option) {
                r = NSRect(x: o.x - r.width, y: o.y - r.height, width: r.width * 2, height: r.height * 2)
            }
            sel = r.intersection(bounds)
            needsDisplay = true
            return
        }
        if let idx = movingShape, let anchor = moveAnchor, var base = moveSnapshot, shapes.indices.contains(idx) {
            if !moveUndoPushed {
                pushUndo()
                moveUndoPushed = true
            }
            moveShape(&base, by: NSPoint(x: p.x - anchor.x, y: p.y - anchor.y))
            shapes[idx] = base
            needsDisplay = true
            return
        }
        guard var s = cur else { return }
        s.end = p
        if s.tool.isFreehand { s.points.append(p) }
        cur = s
        needsDisplay = true
    }

    override func mouseUp(with e: NSEvent) {
        let p = convert(e.locationInWindow, from: nil)
        if selEdge != nil { selEdge = nil; return }
        movingShape = nil
        moveSnapshot = nil
        moveUndoPushed = false
        if phase == .selecting {
            endSelecting(at: p)
            return
        }
        if let s = cur {
            var saved = s
            if s.tool == .magnifier {
                if hypot(s.end.x - s.start.x, s.end.y - s.start.y) < 36 {
                    saved.end = NSPoint(x: s.start.x + 36, y: s.start.y)
                }
                pushUndo()
                shapes.append(saved)
            } else if hypot(s.end.x - s.start.x, s.end.y - s.start.y) > 3 || s.points.count > 2 {
                pushUndo()
                shapes.append(s)
            }
            cur = nil
            needsDisplay = true
        }
    }

    func endSelecting(at p: NSPoint) {
        let moved = dragOrigin.map { hypot(p.x - $0.x, p.y - $0.y) } ?? 10
        if moved < 4 {
            cachedWinsTime = 0   // 点击瞬间强制刷新窗口列表，保证取到最新的窗口
            refreshHover(p)
            if let h = hoverRect { sel = h.intersection(bounds) }
        }
        dragOrigin = nil
        if sel.width > 4, sel.height > 4 {
            phase = .editing
            resetCursorRects()
            SnipSession.shared.didBeginEditing(self)
            if SnipSession.shared.autoLong {
                SnipSession.shared.autoLong = false
                startLongFromSelection()
                return
            }
        }
        needsDisplay = true
    }

    func updateSuperDrag(from origin: NSPoint, to p: NSPoint) {
        guard phase == .selecting else { return }
        dragOrigin = origin
        sel = NSRect(x: min(origin.x, p.x), y: min(origin.y, p.y), width: abs(p.x - origin.x), height: abs(p.y - origin.y))
            .intersection(bounds)
        needsDisplay = true
    }

    override func mouseMoved(with e: NSEvent) {
        guard phase == .selecting else { return }
        let p = convert(e.locationInWindow, from: nil)
        // 鼠标移动事件很密，每次都查窗口列表 + 无障碍元素链会拖慢选区阶段；
        // 位移不到 1.5pt 且间隔不足 50ms 时直接沿用上一次结果。
        let now = CFAbsoluteTimeGetCurrent()
        if let last = lastHoverPoint, hypot(p.x - last.x, p.y - last.y) < 1.5, now - lastHoverTime < 0.05 { return }
        lastHoverPoint = p
        lastHoverTime = now
        refreshHover(p)
        needsDisplay = true
    }

    override func scrollWheel(with e: NSEvent) {
        if phase == .editing, tool == .magnifier {
            let step: CGFloat = e.scrollingDeltaY > 0 ? 1 : -1
            lineWidth = min(8, max(2, lineWidth + step))
            if var last = shapes.last, last.tool == .magnifier {
                last.width = lineWidth
                shapes[shapes.count - 1] = last
            }
            if var live = cur, live.tool == .magnifier {
                live.width = lineWidth
                cur = live
            }
            needsDisplay = true
            return
        }
        guard phase == .selecting, !hoverChain.isEmpty else { return }
        if e.scrollingDeltaY > 0 { hoverLevel = min(hoverLevel + 1, hoverChain.count - 1) }
        if e.scrollingDeltaY < 0 { hoverLevel = max(hoverLevel - 1, 0) }
        hoverRect = hoverChain[hoverLevel]
        needsDisplay = true
    }

    func refreshHover(_ local: NSPoint) {
        let g = NSPoint(x: local.x + screen.frame.minX, y: local.y + screen.frame.minY)
        let menuH = screen.frame.maxY - screen.visibleFrame.maxY
        if g.y > screen.frame.maxY - menuH {
            hoverChain = [NSRect(x: 0, y: bounds.height - menuH, width: bounds.width, height: menuH)]
            hoverLevel = 0
            hoverRect = hoverChain[0]
            return
        }
        let now = CFAbsoluteTimeGetCurrent()
        if now - cachedWinsTime > 0.15 {
            cachedWins = windowList(excludingPID: getpid())
            cachedWinsTime = now
        }
        let wins = cachedWins
        guard let win = wins.first(where: { $0.rect.contains(g) }) else {
            hoverRect = nil
            hoverChain = []
            return
        }
        var chain = elementChain(atGlobal: g, appPID: win.pid).map {
            NSRect(x: $0.minX - screen.frame.minX, y: $0.minY - screen.frame.minY, width: $0.width, height: $0.height)
        }
        let localWin = NSRect(x: win.rect.minX - screen.frame.minX, y: win.rect.minY - screen.frame.minY,
                              width: win.rect.width, height: win.rect.height)
        if chain.isEmpty { chain = [localWin] }
        hoverChain = chain
        hoverLevel = min(hoverLevel, chain.count - 1)
        hoverRect = chain[hoverLevel]
    }

    func handleItem(_ id: String) {
        if id.hasPrefix("tool:") {
            guard let v = Int(id.dropFirst(5)), let t = Tool(rawValue: v) else { return }
            if t.hasStyleMenu, tool == t {
                stylePopupTool = stylePopupTool == t ? nil : t
            } else {
                tool = t
                stylePopupTool = t.hasStyleMenu ? t : nil
            }
            needsDisplay = true
            return
        }
        if id.hasPrefix("color:") {
            if let v = Int(id.dropFirst(6)), v < paletteColors.count { colorIndex = v }
            needsDisplay = true
            return
        }
        if id.hasPrefix("style:arrow:"), let v = Int(id.split(separator: ":").last ?? ""), let st = ArrowStyle(rawValue: v) {
            arrowStyle = st
            needsDisplay = true
            return
        }
        if id.hasPrefix("style:dash:"), let v = Int(id.split(separator: ":").last ?? ""), let st = DashStyle(rawValue: v) {
            dash = st
            needsDisplay = true
            return
        }
        switch id {
        case "action:long": startLongFromSelection()
        case "action:undo": performUndo()
        case "action:redo": performRedo()
        case "action:save": saveAndClose()
        case "action:copy": copyAndClose()
        case "action:pin": pinAndClose()
        case "action:ocr": ocr()
        case "action:close": SnipSession.shared.cancel()
        default: break
        }
        needsDisplay = true
    }

    func beginText(at p: NSPoint, initial: String = "", editing index: Int? = nil) {
        if let oldField = textField {
            oldField.delegate = nil
            textField = nil
            oldField.removeFromSuperview()
        }
        if let index, shapes.indices.contains(index) {
            // 编辑已有文字时先保存快照并把旧形状移走，取消时可以原样恢复。
            textEditSnapshot = shapes
            pushUndo()
            let old = shapes[index]
            colorIndex = old.colorIndex
            lineWidth = old.width
            shapes.remove(at: index)
            selectedShape = nil
        } else {
            textEditSnapshot = nil
        }
        let fs = fontForWidth(lineWidth)
        let fh = max(24, ceil(fs * 1.5))
        let f = NSTextField(frame: NSRect(x: p.x - 2, y: p.y - 6, width: 260, height: fh))
        f.placeholderString = "输入文字，回车确认"
        f.font = NSFont.systemFont(ofSize: fs, weight: .semibold)
        f.textColor = paletteColors[min(colorIndex, paletteColors.count - 1)]
        f.backgroundColor = .clear
        f.drawsBackground = false
        f.isBordered = false
        f.focusRingType = .none
        f.stringValue = initial
        f.delegate = self
        f.target = self
        f.action = #selector(commitText)
        addSubview(f)
        window?.makeFirstResponder(f)
        if let editor = f.currentEditor() as? NSTextView {
            editor.selectAll(nil)
        }
        textField = f
        needsDisplay = true
    }

    @objc func commitText() {
        guard let f = textField else { return }
        let text = f.stringValue.trimmingCharacters(in: .whitespacesAndNewlines)
        // 输入框绘制时在文本框内垂直居中；形状按 p 点的位置渲染，因此固定取点击点作为原点，反复编辑不会漂移。
        let origin = NSPoint(x: f.frame.minX + 2, y: f.frame.minY + 6)
        f.delegate = nil
        textField = nil
        f.removeFromSuperview()
        window?.makeFirstResponder(self)
        if !text.isEmpty {
            if textEditSnapshot == nil { pushUndo() }
            shapes.append(Shape(tool: .text, start: origin, end: origin, colorIndex: colorIndex, width: lineWidth, text: text))
        } else if textEditSnapshot != nil {
            // 清空文字相当于删除该条文字
            if let snap = textEditSnapshot { shapes = snap }
            if !undoStack.isEmpty { undoStack.removeLast() }
        }
        textEditSnapshot = nil
        needsDisplay = true
    }

    func cancelTextEditing() {
        guard let f = textField else { return }
        f.delegate = nil
        textField = nil
        f.removeFromSuperview()
        if let snap = textEditSnapshot {
            shapes = snap
            if !undoStack.isEmpty { undoStack.removeLast() }
        }
        textEditSnapshot = nil
        window?.makeFirstResponder(self)
        needsDisplay = true
    }

    func control(_ control: NSControl, textView: NSTextView, doCommandBy commandSelector: Selector) -> Bool {
        if commandSelector == #selector(NSResponder.insertNewline(_:)) {
            commitText()
            return true
        }
        if commandSelector == #selector(NSResponder.cancelOperation(_:)) {
            cancelTextEditing()
            return true
        }
        return false
    }

    func controlTextDidEndEditing(_ obj: Notification) {
        if textField != nil { commitText() }
    }

    override func flagsChanged(with e: NSEvent) {
        let down = e.modifierFlags.contains(.shift)
        if phase == .selecting, down, !loupeShiftDown { loupeHex.toggle(); needsDisplay = true }
        loupeShiftDown = down
        super.flagsChanged(with: e)
    }

    override func keyDown(with e: NSEvent) {
        if phase == .selecting, Pref.flag("loupe"), e.charactersIgnoringModifiers?.lowercased() == "c",
           !e.modifierFlags.contains(.command) {
            copyLoupeColor()
            return
        }
        if e.keyCode == 53 {
            dbg("snip esc")
            if textField != nil { cancelTextEditing(); return }
            if stylePopupTool != nil { stylePopupTool = nil; needsDisplay = true; return }
            SnipSession.shared.cancel()
            return
        }
        if e.keyCode == 36, textField != nil { commitText(); return }
        if e.modifierFlags.contains(.command), e.charactersIgnoringModifiers?.lowercased() == "z" {
            if e.modifierFlags.contains(.shift) { performRedo() } else { performUndo() }
            return
        }
        if e.modifierFlags.contains(.command), e.charactersIgnoringModifiers?.lowercased() == "y" {
            performRedo()
            return
        }
        if e.modifierFlags.contains(.command) {
            let ch = e.charactersIgnoringModifiers?.lowercased() ?? ""
            if ch == "c" { copyAndClose(); return }
            if ch == "t" { pinAndClose(); return }
            if ch == "w" { SnipSession.shared.cancel(); return }
        }
        if e.keyCode == 96, !freeImage { refreshShot(); return }
        if e.keyCode == 51 || e.keyCode == 117 {
            if let idx = selectedShape, shapes.indices.contains(idx) {
                pushUndo()
                shapes.remove(at: idx)
                selectedShape = nil
                needsDisplay = true
            } else {
                performUndo()
            }
            return
        }
        if !e.modifierFlags.contains(.command) {
            let tips: [UInt16: CGFloat] = [18: 1, 19: 2, 20: 3, 21: 5, 23: 8]
            if let w = tips[e.keyCode] { lineWidth = w; return }
        }
        if e.keyCode == 36 { copyAndClose(); return }
        if e.modifierFlags.contains(.command), e.charactersIgnoringModifiers?.lowercased() == "s" { saveAndClose(); return }
        super.keyDown(with: e)
    }

    override func updateTrackingAreas() {
        super.updateTrackingAreas()
        for t in trackingAreas { removeTrackingArea(t) }
        addTrackingArea(NSTrackingArea(rect: bounds, options: [.mouseMoved, .activeAlways, .inVisibleRect], owner: self, userInfo: nil))
    }

    func renderedImage() -> NSImage? {
        let sx = CGFloat(shot.width) / max(imageRect.width, 1)
        let sy = CGFloat(shot.height) / max(imageRect.height, 1)
        let crop = sel.intersection(imageRect)
        guard crop.width > 2, crop.height > 2 else { return nil }
        let px = CGRect(x: (crop.minX - imageRect.minX) * sx,
                        y: (imageRect.maxY - crop.maxY) * sy,
                        width: crop.width * sx, height: crop.height * sy).integral
        guard let part = shot.cropping(to: px) else { return nil }
        let w = part.width, h = part.height
        guard let ctx = CGContext(data: nil, width: w, height: h, bitsPerComponent: 8, bytesPerRow: 0,
                                  space: CGColorSpaceCreateDeviceRGB(),
                                  bitmapInfo: CGImageAlphaInfo.premultipliedLast.rawValue) else { return nil }
        ctx.draw(part, in: CGRect(x: 0, y: 0, width: w, height: h))
        // 关键：先按 像素/点 的倍率缩放坐标系，再用视图坐标（点）绘制标注。
        // 这样 Retina 屏（2x）导出的图片里，线条粗细、字号、序号大小与屏幕上看到的完全一致。
        let scaleX = CGFloat(w) / max(crop.width, 1)
        let scaleY = CGFloat(h) / max(crop.height, 1)
        ctx.scaleBy(x: scaleX, y: scaleY)
        ctx.translateBy(x: -crop.minX, y: -crop.minY)
        let nsCtx = NSGraphicsContext(cgContext: ctx, flipped: false)
        NSGraphicsContext.saveGraphicsState()
        NSGraphicsContext.current = nsCtx
        drawShapes(shapes, mapper: { $0 })
        NSGraphicsContext.restoreGraphicsState()
        guard let out = ctx.makeImage() else { return nil }
        // 用选区在屏幕上的点尺寸作为图片尺寸：Retina 屏幕上贴图/粘贴时与原图视觉大小一致。
        return NSImage(cgImage: out, size: NSSize(width: crop.width, height: crop.height))
    }

    func refreshShot() {
        guard !freeImage, let shot = captureScreen(screen), !looksBlank(shot) else { return }
        self.shot = shot
        pixelRep = nil
        needsDisplay = true
    }

    func rememberRegion() {
        // 长截图编辑界面的 sel 是图片在窗口里的缩放坐标，不是屏幕区域，不能拿来当「上一次区域」。
        guard !freeImage else { return }
        let global = NSRect(x: sel.minX + screen.frame.minX, y: sel.minY + screen.frame.minY, width: sel.width, height: sel.height)
        saveLastRegion(global)
    }

    func copyAndClose() {
        guard let img = renderedImage() else { return }
        NSPasteboard.general.clearContents()
        NSPasteboard.general.writeObjects([img])
        AppActions.lastImage = img
        rememberRegion()
        if Pref.flag("history") { saveHistory(img) }
        SnipSession.shared.finish()
    }

    func saveAndClose() {
        guard let img = renderedImage() else { return }
        AppActions.lastImage = img
        rememberRegion()
        if Pref.flag("history") { saveHistory(img) }
        // 先关闭覆盖层，否则 screenSaver 级别的遮罩会挡住保存面板。
        SnipSession.shared.finish()
        let sp = NSSavePanel()
        sp.nameFieldStringValue = "剪影_\(timestampTag()).png"
        NSApp.activate(ignoringOtherApps: true)
        if sp.runModal() == .OK, let url = sp.url, let d = pngData(img) {
            try? d.write(to: url)
        }
    }

    func pinAndClose() {
        guard let img = renderedImage() else { return }
        AppActions.lastImage = img
        if Pref.flag("history") { saveHistory(img) }
        SnipSession.shared.finish()
        PinManager.shared.pin(img)
    }

    func saveHistory(_ img: NSImage) {
        // 长截图在进入标注界面之前已经存过一份历史，这里不再重复写同一张图。
        if skipHistoryOnce { skipHistoryOnce = false; return }
        if let d = pngData(img) {
            try? d.write(to: URL(fileURLWithPath: historyDir()).appendingPathComponent("\(timestampTag()).png"))
        }
    }

    func ocr() {
        guard let img = renderedImage(), let cg = cgImage(from: img) else { return }
        window?.orderOut(nil)
        // OCR 放到后台线程，避免识别期间界面卡住；识别结束后再弹结果面板。
        DispatchQueue.global(qos: .userInitiated).async {
            let req = VNRecognizeTextRequest()
            req.recognitionLanguages = ["zh-Hans", "en-US"]
            req.recognitionLevel = .accurate
            req.usesLanguageCorrection = true
            try? VNImageRequestHandler(cgImage: cg).perform([req])
            let text = (req.results ?? []).compactMap { $0.topCandidates(1).first?.string }.joined(separator: "\n")
            DispatchQueue.main.async {
                if !text.isEmpty {
                    NSPasteboard.general.clearContents()
                    NSPasteboard.general.setString(text, forType: .string)
                }
                OCRResultPanel(text: text).show()
                self.window?.makeKeyAndOrderFront(nil)
                self.window?.makeFirstResponder(self)
            }
        }
    }

    func startLongFromSelection() {
        let global = NSRect(x: sel.minX + screen.frame.minX, y: sel.minY + screen.frame.minY,
                            width: sel.width, height: sel.height)
        SnipSession.shared.finish()
        LongCaptureController.shared.start(regionAppKit: global)
    }
}

private final class OCRPanel: NSPanel {
    override func cancelOperation(_ sender: Any?) { NSApp.stopModal() }
}

private final class OCRResultPanel: NSObject, NSWindowDelegate {
    let panel: OCRPanel

    init(text: String) {
        let vf = NSScreen.main?.visibleFrame ?? NSRect(x: 0, y: 0, width: 900, height: 700)
        let w = min(440, vf.width - 48)
        let h = min(520, vf.height - 48)
        panel = OCRPanel(contentRect: NSRect(x: vf.midX - w / 2, y: vf.midY - h / 2, width: w, height: h),
                         styleMask: [.titled, .closable], backing: .buffered, defer: false)
        super.init()
        panel.title = text.isEmpty ? "识别结果（未识别到文字）" : "识别结果（已复制到剪贴板）"
        panel.level = .floating
        panel.delegate = self
        panel.isReleasedWhenClosed = false
        let scroll = NSScrollView(frame: NSRect(x: 16, y: 56, width: w - 32, height: h - 76))
        scroll.hasVerticalScroller = true
        scroll.autohidesScrollers = true
        let textView = NSTextView(frame: NSRect(x: 0, y: 0, width: scroll.contentSize.width, height: scroll.contentSize.height))
        textView.minSize = NSSize(width: 0, height: scroll.contentSize.height)
        textView.maxSize = NSSize(width: CGFloat.greatestFiniteMagnitude, height: CGFloat.greatestFiniteMagnitude)
        textView.isVerticallyResizable = true
        textView.isHorizontallyResizable = false
        textView.autoresizingMask = [.width]
        textView.textContainer?.containerSize = NSSize(width: scroll.contentSize.width, height: CGFloat.greatestFiniteMagnitude)
        textView.textContainer?.widthTracksTextView = true
        textView.string = text
        textView.isEditable = false
        textView.isSelectable = true
        textView.font = .systemFont(ofSize: 13)
        textView.textContainerInset = NSSize(width: 2, height: 6)
        scroll.documentView = textView
        let close = NSButton(title: "关闭", target: self, action: #selector(closePanel))
        close.bezelStyle = NSButton.BezelStyle.rounded
        close.keyEquivalent = "\r"
        close.frame = NSRect(x: w - 100, y: 14, width: 80, height: 28)
        let root = NSView(frame: NSRect(x: 0, y: 0, width: w, height: h))
        root.addSubview(scroll)
        root.addSubview(close)
        panel.contentView = root
    }

    @objc func closePanel() { NSApp.stopModal() }
    func windowWillClose(_ notification: Notification) { NSApp.stopModal() }

    func show() {
        NSApp.activate(ignoringOtherApps: true)
        panel.makeKeyAndOrderFront(nil)
        NSApp.runModal(for: panel)
        panel.orderOut(nil)
    }
}
