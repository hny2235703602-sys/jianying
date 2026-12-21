import Cocoa
import Vision
import CoreImage
import ApplicationServices

typealias WLCI = @convention(c) (CGRect, CGWindowListOption, CGWindowID, CGWindowImageOption) -> Unmanaged<CGImage>?
typealias DisplayImageFn = @convention(c) (CGDirectDisplayID) -> Unmanaged<CGImage>?

let gWLCI: WLCI? = {
    guard let h = dlopen(nil, RTLD_NOW), let s = dlsym(h, "CGWindowListCreateImage") else { return nil }
    return unsafeBitCast(s, to: WLCI.self)
}()

let gDisplayImage: DisplayImageFn? = {
    guard let h = dlopen(nil, RTLD_NOW), let s = dlsym(h, "CGDisplayCreateImage") else { return nil }
    return unsafeBitCast(s, to: DisplayImageFn.self)
}()

func cgRect(for screen: NSScreen) -> CGRect {
    let main = NSScreen.screens[0].frame
    return CGRect(x: screen.frame.minX, y: main.maxY - screen.frame.maxY,
                  width: screen.frame.width, height: screen.frame.height)
}

func appKitRect(fromCG r: CGRect) -> NSRect {
    let main = NSScreen.screens[0].frame
    return NSRect(x: r.minX, y: main.maxY - r.maxY, width: r.width, height: r.height)
}

func captureScreen(_ screen: NSScreen, whiteboard: Bool = false, transparent: Bool = false) -> CGImage? {
    let px = screen.frame.size
    let scale = screen.backingScaleFactor
    let w = Int(px.width * scale), h = Int(px.height * scale)
    if whiteboard || transparent {
        let cs = CGColorSpaceCreateDeviceRGB()
        guard let ctx = CGContext(data: nil, width: max(w, 1), height: max(h, 1), bitsPerComponent: 8, bytesPerRow: 0,
                                  space: cs, bitmapInfo: CGImageAlphaInfo.premultipliedLast.rawValue) else { return nil }
        if !transparent {
            ctx.setFillColor(NSColor.white.cgColor)
            ctx.fill(CGRect(x: 0, y: 0, width: w, height: h))
        }
        return ctx.makeImage()
    }
    if let num = screen.deviceDescription[NSDeviceDescriptionKey("NSScreenNumber")] as? NSNumber,
       let gDisplayImage, let img = gDisplayImage(CGDirectDisplayID(num.uint32Value))?.takeRetainedValue() {
        return img
    }
    return gWLCI?(cgRect(for: screen), .optionOnScreenOnly, kCGNullWindowID, [.bestResolution])?.takeRetainedValue()
}

func looksBlank(_ cg: CGImage) -> Bool {
    // 只把「几乎整张都是纯黑」当成权限被拒时的空图。
    // 不能用「偏暗」阈值：深色模式的终端、黑色壁纸、纯黑视频本身就很暗，但截图是正常的。
    // 直接读原图字节按网格采样（之前逐点 NSBitmapImageRep.colorAt，一屏要 7ms 左右）。
    if cg.bitsPerComponent == 8, cg.bitsPerPixel >= 24, let cf = cg.dataProvider?.data {
        let data = cf as Data
        let bpp = cg.bitsPerPixel / 8
        let bpr = cg.bytesPerRow
        let off: Int
        switch cg.alphaInfo {
        case .noneSkipFirst, .premultipliedFirst, .first: off = 1
        default: off = 0
        }
        let stepX = max(1, cg.width / 48), stepY = max(1, cg.height / 48)
        var black = 0, n = 0
        data.withUnsafeBytes { raw in
            guard let base = raw.bindMemory(to: UInt8.self).baseAddress else { return }
            var y = 0
            while y < cg.height {
                let row = y * bpr
                var x = 0
                while x < cg.width {
                    let i = row + x * bpp + off
                    if i + 2 < data.count {
                        n += 1
                        if base[i] <= 1 && base[i + 1] <= 1 && base[i + 2] <= 1 { black += 1 }
                    }
                    x += stepX
                }
                y += stepY
            }
        }
        if n > 8 { return Double(black) / Double(n) > 0.999 }
    }
    // 非常规像素格式（如 16 位/通道）退回逐点取色
    let rep = NSBitmapImageRep(cgImage: cg)
    let stepX = max(1, cg.width / 48), stepY = max(1, cg.height / 48)
    var black = 0, n = 0
    var y = 0
    while y < cg.height {
        var x = 0
        while x < cg.width {
            if let c = rep.colorAt(x: x, y: y)?.usingColorSpace(.sRGB) {
                var r: CGFloat = 0, g: CGFloat = 0, b: CGFloat = 0, a: CGFloat = 0
                c.getRed(&r, green: &g, blue: &b, alpha: &a)
                n += 1
                if r < 0.004 && g < 0.004 && b < 0.004 { black += 1 }
            }
            x += stepX
        }
        y += stepY
    }
    return n > 8 && Double(black) / Double(n) > 0.999
}

func openScreenRecordingSettings() {
    if let u = URL(string: "x-apple.systempreferences:com.apple.preference.security?Privacy_ScreenCapture") {
        NSWorkspace.shared.open(u)
    }
}

struct WindowInfo {
    var id: CGWindowID
    var rect: NSRect
    var owner: String
    var pid: pid_t
    var layer: Int
}

func windowList(excludingPID pid: pid_t = 0) -> [WindowInfo] {
    guard let list = CGWindowListCopyWindowInfo([.optionOnScreenOnly, .excludeDesktopElements], kCGNullWindowID) as? [[String: Any]] else { return [] }
    var out: [WindowInfo] = []
    for info in list {
        let layer = (info[kCGWindowLayer as String] as? NSNumber)?.intValue ?? 0
        if layer != 0 { continue }
        let wpid = pid_t((info[kCGWindowOwnerPID as String] as? NSNumber)?.intValue ?? 0)
        if pid != 0 && wpid == pid { continue }
        guard let bd = info[kCGWindowBounds as String] as? [String: Any] else { continue }
        let x = (bd["X"] as? NSNumber)?.doubleValue ?? 0
        let y = (bd["Y"] as? NSNumber)?.doubleValue ?? 0
        let w = (bd["Width"] as? NSNumber)?.doubleValue ?? 0
        let h = (bd["Height"] as? NSNumber)?.doubleValue ?? 0
        if w < 8 || h < 8 { continue }
        let owner = (info[kCGWindowOwnerName as String] as? String) ?? ""
        let wid = CGWindowID((info[kCGWindowNumber as String] as? NSNumber)?.uint32Value ?? 0)
        out.append(WindowInfo(id: wid, rect: appKitRect(fromCG: CGRect(x: x, y: y, width: w, height: h)),
                              owner: owner, pid: wpid, layer: layer))
    }
    return out
}

func axFrame(_ el: AXUIElement, main: NSRect) -> NSRect? {
    var posV: CFTypeRef?, sizeV: CFTypeRef?
    guard AXUIElementCopyAttributeValue(el, kAXPositionAttribute as CFString, &posV) == .success,
          AXUIElementCopyAttributeValue(el, kAXSizeAttribute as CFString, &sizeV) == .success,
          let pv = posV, let sv = sizeV,
          CFGetTypeID(pv) == AXValueGetTypeID(), CFGetTypeID(sv) == AXValueGetTypeID() else { return nil }
    var pt = CGPoint.zero, sz = CGSize.zero
    AXValueGetValue(pv as! AXValue, .cgPoint, &pt)
    AXValueGetValue(sv as! AXValue, .cgSize, &sz)
    guard sz.width > 4, sz.height > 4 else { return nil }
    return NSRect(x: pt.x, y: main.maxY - pt.y - sz.height, width: sz.width, height: sz.height)
}

func elementChain(atGlobal p: NSPoint, appPID: pid_t, maxDepth: Int = 14) -> [NSRect] {
    guard AXIsProcessTrusted(), appPID > 0 else { return [] }
    let app = AXUIElementCreateApplication(appPID)
    let main = NSScreen.screens[0].frame
    let ax = CGPoint(x: p.x, y: main.maxY - p.y)
    var el: AXUIElement?
    guard AXUIElementCopyElementAtPosition(app, Float(ax.x), Float(ax.y), &el) == .success, var cur = el else { return [] }
    var out: [NSRect] = []
    for _ in 0..<maxDepth {
        if let r = axFrame(cur, main: main), r.insetBy(dx: -1, dy: -1).contains(p), out.last?.equalTo(r) != true {
            out.append(r)
        }
        var parentV: CFTypeRef?
        guard AXUIElementCopyAttributeValue(cur, kAXParentAttribute as CFString, &parentV) == .success,
              let pv2 = parentV, CFGetTypeID(pv2) == AXUIElementGetTypeID() else { break }
        let parent = pv2 as! AXUIElement
        var pid: pid_t = 0
        if AXUIElementGetPid(parent, &pid) == .success, pid != 0, pid != appPID { break }
        cur = parent
    }
    return out
}

enum Phase { case selecting, editing }

enum DashStyle: Int, CaseIterable {
    case solid, dashed, dotted
    var pattern: [CGFloat]? {
        switch self {
        case .solid: return nil
        case .dashed: return [8, 5]
        case .dotted: return [2, 3]
        }
    }
}

enum ArrowStyle: Int, CaseIterable {
    case classic, taper, thick
}

enum Tool: Int, CaseIterable {
    case select, rect, roundedRect, ellipse, line, polyline, arrow, doubleArrow
    case pen, highlighter, mosaic, blur, number, magnifier, text, eraser

    static let toolbarOrder: [Tool] = [
        .select, .rect, .roundedRect, .ellipse, .arrow, .doubleArrow, .line, .polyline,
        .pen, .highlighter, .mosaic, .blur, .text, .number, .magnifier, .eraser
    ]

    var symbol: String {
        switch self {
        case .select: return "cursorarrow"
        case .rect: return "rectangle"
        case .roundedRect: return "custom:roundrect"
        case .ellipse: return "oval"
        case .arrow: return "arrow.up.right"
        case .doubleArrow: return "arrow.left.and.right"
        case .line: return "line.diagonal"
        case .polyline: return "scribble"
        case .pen: return "pencil.tip"
        case .highlighter: return "highlighter"
        case .mosaic: return "custom:mosaic"
        case .blur: return "custom:blur"
        case .text: return "textbox"
        case .number: return "number.circle"
        case .magnifier: return "magnifyingglass"
        case .eraser: return "eraser"
        }
    }
    var hasStyleMenu: Bool { self == .arrow || self == .doubleArrow || self == .line || self == .rect || self == .ellipse }
    var isFreehand: Bool { self == .pen || self == .highlighter || self == .polyline }
}

struct Shape {
    var tool: Tool
    var start: NSPoint
    var end: NSPoint
    var points: [NSPoint] = []
    var colorIndex: Int
    var width: CGFloat
    var text: String = ""
    var dash: DashStyle = .solid
    var arrowStyle: ArrowStyle = .classic
    var number: Int = 1

    var bounds: NSRect {
        if tool == .magnifier {
            let r = max(36, hypot(end.x - start.x, end.y - start.y))
            return NSRect(x: start.x - r, y: start.y - r, width: r * 2, height: r * 2)
        }
        if tool == .number {
            let d: CGFloat = max(22, width * 6)
            return NSRect(x: start.x - 6, y: start.y - 8, width: max(48, d), height: max(26, d))
        }
        if tool == .text {
            let size = shapeTextSize(text, width: width)
            return NSRect(x: start.x - 6, y: start.y - 8, width: max(48, size.width) + 12, height: max(26, size.height) + 12)
        }
        if tool == .pen || tool == .highlighter || tool == .polyline, !points.isEmpty {
            let xs = points.map(\.x), ys = points.map(\.y)
            return NSRect(x: xs.min() ?? 0, y: ys.min() ?? 0,
                          width: (xs.max() ?? 0) - (xs.min() ?? 0),
                          height: (ys.max() ?? 0) - (ys.min() ?? 0)).insetBy(dx: -8, dy: -8)
        }
        return NSRect(x: min(start.x, end.x), y: min(start.y, end.y),
                      width: abs(end.x - start.x), height: abs(end.y - start.y))
    }
}

let paletteColors: [NSColor] = [
    NSColor(srgbRed: 0.94, green: 0.27, blue: 0.27, alpha: 1),
    NSColor(srgbRed: 0.98, green: 0.55, blue: 0.18, alpha: 1),
    NSColor(srgbRed: 0.98, green: 0.82, blue: 0.18, alpha: 1),
    NSColor(srgbRed: 0.22, green: 0.75, blue: 0.42, alpha: 1),
    NSColor(srgbRed: 0.22, green: 0.52, blue: 0.98, alpha: 1),
    NSColor(srgbRed: 0.56, green: 0.36, blue: 0.94, alpha: 1),
    NSColor.white
]

func distanceToSegment(_ p: NSPoint, _ a: NSPoint, _ b: NSPoint) -> CGFloat {
    let dx = b.x - a.x, dy = b.y - a.y
    let len2 = dx * dx + dy * dy
    if len2 < 0.01 { return hypot(p.x - a.x, p.y - a.y) }
    let t = max(0, min(1, ((p.x - a.x) * dx + (p.y - a.y) * dy) / len2))
    return hypot(p.x - (a.x + t * dx), p.y - (a.y + t * dy))
}

func fontForWidth(_ w: CGFloat) -> CGFloat { max(14, w * 6) }

func shapeTextAttributes(width: CGFloat, color: NSColor) -> [NSAttributedString.Key: Any] {
    [.font: NSFont.systemFont(ofSize: fontForWidth(width), weight: .semibold), .foregroundColor: color]
}

func shapeTextSize(_ text: String, width: CGFloat) -> NSSize {
    let attrs: [NSAttributedString.Key: Any] = [.font: NSFont.systemFont(ofSize: fontForWidth(width), weight: .semibold)]
    let size = (text as NSString).size(withAttributes: attrs)
    return NSSize(width: ceil(size.width), height: ceil(size.height))
}

func cgImage(from image: NSImage) -> CGImage? {
    var rect = NSRect(origin: .zero, size: image.size)
    return image.cgImage(forProposedRect: &rect, context: nil, hints: nil)
}

func pngData(_ image: NSImage) -> Data? {
    guard let cg = cgImage(from: image) else { return nil }
    let rep = NSBitmapImageRep(cgImage: cg)
    return rep.representation(using: .png, properties: [:])
}

func appSupportDir() -> String {
    let p = NSHomeDirectory() + "/.剪影"
    try? FileManager.default.createDirectory(atPath: p, withIntermediateDirectories: true)
    return p
}

func historyDir() -> String {
    let p = appSupportDir() + "/history"
    try? FileManager.default.createDirectory(atPath: p, withIntermediateDirectories: true)
    return p
}

enum Pref {
    static let d = UserDefaults.standard
    /// 缺省为 true 的开关：没写过就返回 true。
    static func flag(_ k: String) -> Bool { d.object(forKey: k) == nil ? true : d.bool(forKey: k) }
    static func intOr(_ k: String, _ def: Int) -> Int { d.object(forKey: k) == nil ? def : d.integer(forKey: k) }
    static func s(_ k: String) -> String { d.string(forKey: k) ?? "" }
    static func set(_ k: String, _ v: Any) { d.set(v, forKey: k) }
}

func saveLastRegion(_ r: NSRect) {
    Pref.set("lastRegionX", Double(r.origin.x))
    Pref.set("lastRegionY", Double(r.origin.y))
    Pref.set("lastRegionW", Double(r.width))
    Pref.set("lastRegionH", Double(r.height))
}

func lastRegion() -> NSRect? {
    let w = UserDefaults.standard.double(forKey: "lastRegionW")
    if w < 4 { return nil }
    return NSRect(x: UserDefaults.standard.double(forKey: "lastRegionX"),
                  y: UserDefaults.standard.double(forKey: "lastRegionY"),
                  width: w,
                  height: UserDefaults.standard.double(forKey: "lastRegionH"))
}

func dbg(_ s: String) {
    let f = DateFormatter(); f.dateFormat = "HH:mm:ss.SSS"
    let line = "[\(f.string(from: Date()))] \(s)\n"
    let path = "/tmp/jianying-debug.log"
    if let h = FileHandle(forWritingAtPath: path) {
        h.seekToEndOfFile()
        h.write(line.data(using: .utf8)!)
        h.closeFile()
    } else {
        try? line.write(toFile: path, atomically: true, encoding: .utf8)
    }
}

/// 截图文件名用的时间戳（精确到毫秒，避免同一秒内连续保存互相覆盖）。
func timestampTag() -> String {
    let f = DateFormatter()
    f.locale = Locale(identifier: "en_US_POSIX")
    f.dateFormat = "yyyyMMdd_HHmmss_SSS"
    return f.string(from: Date())
}
