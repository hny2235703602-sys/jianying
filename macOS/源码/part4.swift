import Cocoa
import Vision

enum AppActions {
    static var lastImage: NSImage?
    static func pinClipboard() {
        let pb = NSPasteboard.general
        if let img = NSImage(pasteboard: pb) {
            PinManager.shared.pin(img)
            return
        }
        if let s = pb.string(forType: .string), !s.isEmpty {
            let img = NSImage(size: NSSize(width: 280, height: 80))
            img.lockFocus()
            NSColor(calibratedWhite: 0.12, alpha: 0.92).setFill()
            NSRect(x: 0, y: 0, width: 280, height: 80).fill()
            (s as NSString).draw(in: NSRect(x: 10, y: 10, width: 260, height: 60), withAttributes: [
                .font: NSFont.systemFont(ofSize: 14), .foregroundColor: NSColor.white
            ])
            img.unlockFocus()
            PinManager.shared.pin(img)
        }
    }
}

final class SnipSession {
    static let shared = SnipSession()
    var window: OverlayWindow?
    var view: SelectionView?
    var windows: [OverlayWindow] = []
    var autoLong = false
    var superDragging = false
    var superOrigin: NSPoint?
    var delayedToken: UUID?
    var active: Bool { window != nil || !windows.isEmpty }

    /// Command + 拖拽：在任意界面直接拉出选区。
    /// current：按下之后已经拖到的位置；事件监听回调里拿到的坐标比 NSEvent.mouseLocation 可靠。
    func startSuper(at p: NSPoint, current: NSPoint? = nil) {
        guard Pref.flag("superSnip"), !active, !LongCaptureController.shared.active else { return }
        dbg("super snip \(p)")
        superDragging = true
        superOrigin = p
        start(point: p)
        guard let v = viewOnScreen(containing: p) ?? view else {
            superDragging = false
            superOrigin = nil
            return
        }
        let cur = current ?? NSEvent.mouseLocation
        let local = NSPoint(x: p.x - v.screen.frame.minX, y: p.y - v.screen.frame.minY)
        v.dragOrigin = local
        v.updateSuperDrag(from: local, to: NSPoint(x: cur.x - v.screen.frame.minX,
                                                    y: cur.y - v.screen.frame.minY))
        v.needsDisplay = true
    }

    func superMove(to g: NSPoint, up: Bool) {
        guard superDragging, let origin = superOrigin else { return }
        let host = viewOnScreen(containing: origin) ?? view
        guard let v = host else { return }
        let local = NSPoint(x: g.x - v.screen.frame.minX, y: g.y - v.screen.frame.minY)
        let o = NSPoint(x: origin.x - v.screen.frame.minX, y: origin.y - v.screen.frame.minY)
        v.updateSuperDrag(from: o, to: local)
        if up {
            superDragging = false
            superOrigin = nil
            dbg("super end sel=\(Int(v.sel.width))x\(Int(v.sel.height))")
            v.endSelecting(at: local)
        }
    }

    func superDrag(_ e: NSEvent) -> Bool {
        guard superDragging else { return false }
        superMove(to: NSEvent.mouseLocation, up: e.type == .leftMouseUp)
        return true
    }

    func viewOnScreen(containing p: NSPoint) -> SelectionView? {
        windows.compactMap { $0.selectionView }.first { $0.screen.frame.contains(p) }
    }

    func start(point: NSPoint? = nil, whiteboard: Bool = false, transparent: Bool = false, region: NSRect? = nil) {
        delayedToken = nil
        if LongCaptureController.shared.active { dbg("snip ignored, long capture active"); return }
        if active { autoLong = false; dbg("snip ignored, already active"); return }
        dbg("snip start")
        if !CGPreflightScreenCaptureAccess() {
            _ = CGRequestScreenCaptureAccess()
            showCaptureAlert()
            return
        }
        let m = point ?? NSEvent.mouseLocation
        var made: [OverlayWindow] = []
        for scr in NSScreen.screens {
            guard let shot = captureScreen(scr, whiteboard: whiteboard, transparent: transparent),
                  whiteboard || transparent || !looksBlank(shot) else {
                dbg("snip blank \(scr.frame)")
                continue
            }
            dbg("snip captured \(shot.width)x\(shot.height) screen \(scr.frame)")
            made.append(makeWindow(screen: scr, shot: shot, freeImage: false, opaque: !transparent))
        }
        guard !made.isEmpty else { showCaptureAlert(); return }
        windows = made
        let key = made.first { $0.frame.contains(m) } ?? made[0]
        window = key
        view = key.selectionView
        for w in made { w.orderFrontRegardless() }
        key.makeKeyAndOrderFront(nil)
        if let v = view { key.makeFirstResponder(v) }
        NSApp.activate(ignoringOtherApps: true)
        if let region {
            for w in made {
                guard let v = w.selectionView, v.screen.frame.intersects(region) else { continue }
                let local = NSRect(x: region.minX - v.screen.frame.minX, y: region.minY - v.screen.frame.minY,
                                   width: region.width, height: region.height).intersection(v.bounds)
                guard local.width > 4, local.height > 4 else { continue }
                v.sel = local
                v.phase = .editing
                didBeginEditing(v)
                w.makeKeyAndOrderFront(nil)
                w.makeFirstResponder(v)
                v.resetCursorRects()
                v.needsDisplay = true
                break
            }
        }
    }

    func startActiveWindow() {
        let selfPID = getpid()
        let front = NSWorkspace.shared.frontmostApplication?.processIdentifier ?? 0
        let wins = windowList(excludingPID: selfPID)
        if front != 0, front != selfPID {
            if let w = wins.first(where: { $0.pid == front && $0.rect.width > 40 && $0.rect.height > 40 }) {
                start(region: w.rect)
            } else {
                start()
            }
            return
        }
        // 剪影自己在最前面（例如刚关掉首选项窗口）时，取屏幕上最靠前的其他应用窗口
        if let w = wins.first(where: { $0.rect.width > 40 && $0.rect.height > 40 }) {
            start(region: w.rect)
        } else {
            start()
        }
    }

    func startLastRegion() {
        guard let r = lastRegion() else { start(); return }
        start(region: r)
    }

    func startDelayed() {
        let token = UUID()
        delayedToken = token
        DispatchQueue.main.asyncAfter(deadline: .now() + 3) {
            guard self.delayedToken == token, !self.active else { return }
            self.start()
        }
    }

    func startFixedSize() {
        let alert = NSAlert()
        alert.messageText = "自定义尺寸截屏"
        alert.addButton(withTitle: "开始")
        alert.addButton(withTitle: "取消")
        let box = NSView(frame: NSRect(x: 0, y: 0, width: 220, height: 28))
        let w = NSTextField(string: "800")
        w.frame = NSRect(x: 36, y: 2, width: 60, height: 24)
        let h = NSTextField(string: "500")
        h.frame = NSRect(x: 140, y: 2, width: 60, height: 24)
        box.addSubview(NSTextField(labelWithString: "宽"))
        box.subviews[0].frame = NSRect(x: 0, y: 4, width: 30, height: 18)
        box.addSubview(w)
        box.addSubview(NSTextField(labelWithString: "高"))
        box.subviews[2].frame = NSRect(x: 108, y: 4, width: 30, height: 18)
        box.addSubview(h)
        alert.accessoryView = box
        guard alert.runModal() == .alertFirstButtonReturn else { return }
        let width = max(20, Double(w.stringValue) ?? 800)
        let height = max(20, Double(h.stringValue) ?? 500)
        let m = NSEvent.mouseLocation
        start(region: NSRect(x: m.x - width / 2, y: m.y - height / 2, width: width, height: height))
    }

    func didBeginEditing(_ view: SelectionView) {
        windows.removeAll { w in
            guard w.selectionView !== view else { return false }
            w.orderOut(nil)
            return true
        }
        window = view.window as? OverlayWindow
        self.view = view
        // 选区在副屏时当前窗口会切换，必须重新指定第一响应者，否则快捷键（Esc/⌘Z 等）全部失效。
        view.window?.makeFirstResponder(view)
    }

    /// 长截屏结束后，用同一套标注工具编辑这张长图。
    func edit(cgImage: CGImage, on screen: NSScreen? = nil) {
        if active { finish() }
        let scr = screen ?? NSScreen.main ?? NSScreen.screens[0]
        let win = makeWindow(screen: scr, shot: cgImage, freeImage: true, opaque: true)
        windows = [win]
        window = win
        if let v = win.selectionView {
            view = v
            v.skipHistoryOnce = true
        } else {
            view = nil
        }
        NSApp.activate(ignoringOtherApps: true)
        win.orderFrontRegardless()
        win.makeKeyAndOrderFront(nil)
        if let v = view { win.makeFirstResponder(v) }
    }

    private func makeWindow(screen: NSScreen, shot: CGImage, freeImage: Bool, opaque: Bool) -> OverlayWindow {
        let win = OverlayWindow(contentRect: screen.frame, styleMask: [.borderless], backing: .buffered, defer: false)
        win.level = .screenSaver
        win.isOpaque = opaque
        win.backgroundColor = opaque ? .black : .clear
        win.hasShadow = false
        win.animationBehavior = .none
        win.hidesOnDeactivate = false
        win.isReleasedWhenClosed = false
        win.collectionBehavior = [.canJoinAllSpaces, .stationary, .ignoresCycle]
        win.acceptsMouseMovedEvents = true
        let v = SelectionView(frame: NSRect(origin: .zero, size: screen.frame.size), screen: screen, shot: shot, freeImage: freeImage)
        // 两层结构：底层只放截图原图（自己一层，标注层重绘时不重新光栅化整屏位图），上层透明画遮罩 / 标注 / 工具栏。
        let container = NSView(frame: NSRect(origin: .zero, size: screen.frame.size))
        container.wantsLayer = true
        let back = ShotBackView(frame: freeImage ? v.imageRect : container.bounds)
        back.image = shot
        if !freeImage { back.autoresizingMask = [.width, .height] }
        v.backView = back
        container.addSubview(back)
        container.addSubview(v)
        win.contentView = container
        win.setFrame(screen.frame, display: false)
        v.needsDisplay = true
        win.display()
        dbg("snip window on \(screen.frame) level=\(win.level.rawValue)")
        return win
    }

    func showCaptureAlert() {
        NSApp.activate(ignoringOtherApps: true)
        let a = NSAlert()
        a.messageText = "需要屏幕录制权限"
        a.informativeText = "请在 系统设置 → 隐私与安全性 → 屏幕录制 中勾选「剪影」，然后从菜单栏退出剪影再打开。"
        a.addButton(withTitle: "去授权")
        a.addButton(withTitle: "取消")
        if a.runModal() == .alertFirstButtonReturn { openScreenRecordingSettings() }
    }

    func cancel() {
        dbg("snip cancel\n\(Thread.callStackSymbols.joined(separator: "\n"))")
        finish()
    }
    func finish() {
        dbg("snip finish")
        autoLong = false
        superDragging = false
        superOrigin = nil
        for w in windows { w.orderOut(nil) }
        windows = []
        window = nil
        view = nil
    }
}
