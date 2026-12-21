import Cocoa

final class AppDelegate: NSObject, NSApplicationDelegate {
    var statusItem: NSStatusItem!

    func applicationDidFinishLaunching(_ n: Notification) {
        let opts = [kAXTrustedCheckOptionPrompt.takeUnretainedValue() as String: true] as CFDictionary
        let ax = AXIsProcessTrustedWithOptions(opts)
        dbg("launch ax=\(ax) preflight=\(CGPreflightScreenCaptureAccess())")
        if !CGPreflightScreenCaptureAccess() { _ = CGRequestScreenCaptureAccess() }
        if CommandLine.arguments.contains("--snip") {
            DispatchQueue.main.asyncAfter(deadline: .now() + 0.4) { SnipSession.shared.start() }
        }
        statusItem = NSStatusBar.system.statusItem(withLength: NSStatusItem.variableLength)
        let icon = NSImage(named: "snipaste")
            ?? NSImage(named: "snipaste.icns")
            ?? Bundle.main.path(forResource: "snipaste", ofType: "icns").flatMap { NSImage(contentsOfFile: $0) }
        if let img = icon {
            img.size = NSSize(width: 18, height: 18)
            statusItem.button?.image = img
        } else {
            statusItem.button?.title = "剪影"
        }
        statusItem.button?.target = self
        statusItem.button?.action = #selector(trayClicked(_:))
        statusItem.button?.sendAction(on: [.leftMouseUp, .rightMouseUp])
        buildMenu()
        NSEvent.addGlobalMonitorForEvents(matching: [.keyDown]) { e in self.handleKey(e) }
        NSEvent.addGlobalMonitorForEvents(matching: [.scrollWheel]) { e in
            LongCaptureController.shared.noteScroll(e)
        }
        if !installSnipTap() {
            // 没有事件监听权限时的退路：同样只在真正拖动时启动，普通 ⌘+点击不拦截
            NSEvent.addGlobalMonitorForEvents(matching: [.leftMouseDown]) { e in
                let flags = e.modifierFlags.intersection(.deviceIndependentFlagsMask)
                guard flags.contains(.command), !flags.contains(.shift), !flags.contains(.option), !flags.contains(.control) else { return }
                self.superPending = true
                self.superDownPoint = NSEvent.mouseLocation
            }
            NSEvent.addGlobalMonitorForEvents(matching: [.leftMouseDragged]) { e in
                if self.superPending {
                    let p = NSEvent.mouseLocation
                    if hypot(p.x - self.superDownPoint.x, p.y - self.superDownPoint.y) >= 6 {
                        self.superPending = false
                        self.superReleased = false
                        let origin = self.superDownPoint
                        DispatchQueue.main.async { SnipSession.shared.startSuper(at: origin) }
                    }
                    return
                }
                _ = SnipSession.shared.superDrag(e)
            }
            NSEvent.addGlobalMonitorForEvents(matching: [.leftMouseUp]) { e in
                self.superPending = false
                _ = SnipSession.shared.superDrag(e)
            }
        }
        NSEvent.addLocalMonitorForEvents(matching: [.leftMouseDragged, .leftMouseUp]) { e in
            SnipSession.shared.superDrag(e) ? nil : e
        }
        NSEvent.addLocalMonitorForEvents(matching: [.keyDown]) { e in
            if SnipSession.shared.active { return e }
            // ⌘, 只在本应用内生效。全局监听器里处理会抢走所有 App 的「设置」快捷键。
            if e.modifierFlags.contains(.command), e.keyCode == 43 {
                DispatchQueue.main.async { self.showPrefs() }
                return nil
            }
            return self.handleKey(e) ? nil : e
        }
    }

    func buildMenu() {
        let menu = NSMenu()
        func add(_ t: String, _ a: Selector) {
            let i = menu.addItem(withTitle: t, action: a, keyEquivalent: "")
            i.target = self
        }
        add("截屏", #selector(snipNow))
        add("重复上一次区域", #selector(snipLast))
        add("活动窗口截屏", #selector(snipActive))
        add("延时 3 秒截屏", #selector(snipDelay))
        add("自定义尺寸截屏…", #selector(snipSized))
        add("长截屏", #selector(snipLong))
        add("白板模式", #selector(snipBoard))
        add("透明白板", #selector(snipClear))
        menu.addItem(.separator())
        add("贴图（剪贴板）", #selector(pinClipboard))
        add("最近一次截图贴图", #selector(pinLast))
        add("显示全部贴图", #selector(showPins))
        add("隐藏全部贴图", #selector(hidePins))
        add("截图历史目录", #selector(openHistory))
        menu.addItem(.separator())
        let prefs = menu.addItem(withTitle: "首选项…", action: #selector(showPrefs), keyEquivalent: ",")
        prefs.target = self
        add("关于剪影", #selector(showAbout))
        menu.addItem(.separator())
        add("退出", #selector(quit))
        statusItem.menu = nil
        self.menu = menu
    }

    private var menu: NSMenu!
    private var snipTap: CFMachPort?
    private var swallowSuperDrag = false
    private var superReleased = false
    private var superPending = false
    private var superDownPoint = NSPoint.zero
    private var superDownFlags: CGEventFlags = []
    private var superLastPoint = NSPoint.zero
    private var superDragSeen = false
    private var replayRemaining = 0
    private var replayExpiry = Date.distantPast

    /// 在事件送到别的 App 之前吃掉 Command+拖拽，避免底下的文字被一起选中。
    func installSnipTap() -> Bool {
        let mask = (1 << CGEventType.leftMouseDown.rawValue)
            | (1 << CGEventType.leftMouseDragged.rawValue)
            | (1 << CGEventType.leftMouseUp.rawValue)
        let ref = Unmanaged.passUnretained(self).toOpaque()
        guard let tap = CGEvent.tapCreate(
            tap: .cgSessionEventTap,
            place: .headInsertEventTap,
            options: .defaultTap,
            eventsOfInterest: CGEventMask(mask),
            callback: { _, type, event, user in
                guard let user else { return Unmanaged.passUnretained(event) }
                let app = Unmanaged<AppDelegate>.fromOpaque(user).takeUnretainedValue()
                return app.handleSnipTap(type: type, event: event)
            },
            userInfo: ref
        ) else {
            dbg("snip tap unavailable")
            return false
        }
        snipTap = tap
        let source = CFMachPortCreateRunLoopSource(kCFAllocatorDefault, tap, 0)
        CFRunLoopAddSource(CFRunLoopGetMain(), source, .commonModes)
        CGEvent.tapEnable(tap: tap, enable: true)
        dbg("snip tap on")
        return true
    }

    func handleSnipTap(type: CGEventType, event: CGEvent) -> Unmanaged<CGEvent>? {
        if type == .tapDisabledByTimeout || type == .tapDisabledByUserInput {
            if let snipTap { CGEvent.tapEnable(tap: snipTap, enable: true) }
            // 事件流断过：清掉未完成状态，避免下一次点击被误判
            superPending = false
            swallowSuperDrag = false
            replayRemaining = 0
            return Unmanaged.passUnretained(event)
        }
        // 把被吃掉的普通 ⌘+点击补发给下面的 App 时，让合成事件直接通过
        if replayRemaining > 0 {
            if Date() < replayExpiry {
                if type == .leftMouseDown || type == .leftMouseDragged || type == .leftMouseUp {
                    if type != .leftMouseDragged {
                        replayRemaining -= 1
                        if replayRemaining < 0 { replayRemaining = 0 }
                    }
                    return Unmanaged.passUnretained(event)
                }
            } else {
                replayRemaining = 0
            }
        }

        let flags = event.flags
        let commandOnly = flags.contains(.maskCommand)
            && !flags.contains(.maskShift)
            && !flags.contains(.maskAlternate)
            && !flags.contains(.maskControl)
        // 必须用事件自带的位置：NSEvent.mouseLocation 在事件监听回调里不会跟着拖拽更新，
        // 用它算位移永远是 0，拖拽会被误判成单击。
        let mainH = NSScreen.screens[0].frame.maxY
        let cg = event.location
        let p = NSPoint(x: cg.x, y: mainH - cg.y)

        if type == .leftMouseDown {
            superPending = false
            swallowSuperDrag = false
            superReleased = false
            guard commandOnly, Pref.flag("superSnip"),
                  !SnipSession.shared.active, !LongCaptureController.shared.active else {
                return Unmanaged.passUnretained(event)
            }
            // 先只记下按下位置：真正拖动超过阈值才启动超级截屏。
            // 如果只是 ⌘+单击，松手时把点击原样补发给下面的 App，不再把整屏“冻住”。
            superPending = true
            superDragSeen = false
            superDownPoint = p
            superLastPoint = p
            superDownFlags = flags.intersection([.maskCommand, .maskShift, .maskAlternate, .maskControl])
            return nil
        }

        if type == .leftMouseDragged {
            if superPending {
                superLastPoint = p
                let dist = hypot(p.x - superDownPoint.x, p.y - superDownPoint.y)
                if !superDragSeen {
                    superDragSeen = true
                    dbg("super drag seen dist=\(Int(dist))")
                }
                if dist >= 6 {
                    superPending = false
                    swallowSuperDrag = true
                    superReleased = false
                    let origin = superDownPoint
                    let current = p
                    dbg("super drag start \(origin) -> \(current)")
                    DispatchQueue.main.async {
                        SnipSession.shared.startSuper(at: origin, current: current)
                        if self.superReleased {
                            SnipSession.shared.superMove(to: self.superLastPoint, up: true)
                        }
                    }
                }
                return nil
            }
            if swallowSuperDrag {
                superLastPoint = p
                let pt = p
                DispatchQueue.main.async { SnipSession.shared.superMove(to: pt, up: false) }
                return nil
            }
            return Unmanaged.passUnretained(event)
        }

        if type == .leftMouseUp {
            if superPending {
                superPending = false
                replayClick(at: superDownPoint, flags: superDownFlags)
                return nil
            }
            if swallowSuperDrag {
                swallowSuperDrag = false
                superReleased = true
                superLastPoint = p
                let pt = p
                DispatchQueue.main.async { SnipSession.shared.superMove(to: pt, up: true) }
                return nil
            }
            return Unmanaged.passUnretained(event)
        }
        return Unmanaged.passUnretained(event)
    }

    /// 把被我们吃掉的 ⌘+单击补发给下面的 App，避免「点了没反应」。
    private func replayClick(at p: NSPoint, flags: CGEventFlags) {
        let mainH = NSScreen.screens[0].frame.maxY
        let cg = CGPoint(x: p.x, y: mainH - p.y)
        guard let down = CGEvent(mouseEventSource: nil, mouseType: .leftMouseDown, mouseCursorPosition: cg, mouseButton: .left),
              let up = CGEvent(mouseEventSource: nil, mouseType: .leftMouseUp, mouseCursorPosition: cg, mouseButton: .left) else { return }
        down.flags = flags
        up.flags = flags
        down.setIntegerValueField(.mouseEventClickState, value: 1)
        up.setIntegerValueField(.mouseEventClickState, value: 1)
        replayRemaining = 2
        replayExpiry = Date().addingTimeInterval(0.15)
        dbg("super click replay \(p)")
        down.post(tap: .cgSessionEventTap)
        up.post(tap: .cgSessionEventTap)
    }

    @objc func trayClicked(_ sender: Any?) {
        guard let e = NSApp.currentEvent else { SnipSession.shared.start(); return }
        if e.type == .rightMouseUp {
            showStatusMenu()
        } else {
            SnipSession.shared.start()
        }
    }

    /// 给状态栏按钮临时挂上菜单。弹出结束后系统会换一个空按钮，要把图标和点击装回去。
    func showStatusMenu() {
        let image = statusItem.button?.image
        let title = statusItem.button?.title
        statusItem.menu = menu
        statusItem.button?.performClick(nil)
        statusItem.menu = nil
        let button = statusItem.button
        if let image {
            button?.image = image
        } else {
            button?.title = (title?.isEmpty ?? true) ? "剪影" : title!
        }
        button?.target = self
        button?.action = #selector(trayClicked(_:))
        button?.sendAction(on: [.leftMouseUp, .rightMouseUp])
    }

    @discardableResult
    func handleKey(_ e: NSEvent) -> Bool {
        if LongCaptureController.shared.active {
            if e.keyCode == 53 { DispatchQueue.main.async { LongCaptureController.shared.cancel() }; return true }
            if e.keyCode == 36 || e.keyCode == 76 { DispatchQueue.main.async { LongCaptureController.shared.finish() }; return true }
        }
        let mods = e.modifierFlags.intersection([.command, .option, .control, .shift])
        if mods.isEmpty || mods == .function {
            if e.keyCode == 122 { DispatchQueue.main.async { SnipSession.shared.start() }; return true }
            if e.keyCode == 99 { DispatchQueue.main.async { AppActions.pinClipboard() }; return true }
            if e.keyCode == 96, let v = SnipSession.shared.view { v.refreshShot(); return true }
        }
        return false
    }

    @objc func snipNow() { SnipSession.shared.start() }
    @objc func snipLast() { SnipSession.shared.startLastRegion() }
    @objc func snipActive() { SnipSession.shared.startActiveWindow() }
    @objc func snipDelay() { SnipSession.shared.startDelayed() }
    @objc func snipSized() { SnipSession.shared.startFixedSize() }
    @objc func snipLong() { SnipSession.shared.autoLong = true; SnipSession.shared.start() }
    @objc func snipBoard() { SnipSession.shared.start(whiteboard: true) }
    @objc func snipClear() { SnipSession.shared.start(whiteboard: true, transparent: true) }
    @objc func pinClipboard() { AppActions.pinClipboard() }
    @objc func pinLast() { PinManager.shared.pinLast() }
    @objc func showPins() { PinManager.shared.showAll() }
    @objc func hidePins() { PinManager.shared.hideAll() }
    @objc func openHistory() { NSWorkspace.shared.open(URL(fileURLWithPath: historyDir())) }
    @objc func showPrefs() { PrefsWindowController.shared.show() }
    @objc func showAbout() {
        NSApp.activate(ignoringOtherApps: true)
        let version = (Bundle.main.object(forInfoDictionaryKey: "CFBundleShortVersionString") as? String) ?? "3.0"
        NSApp.orderFrontStandardAboutPanel(options: [
            .applicationName: "剪影",
            .applicationVersion: version,
            .version: version,
            .credits: NSAttributedString(string: "本地截图、标注与贴图工具\n长截屏为本应用附加功能")
        ])
    }
    @objc func quit() { NSApp.terminate(nil) }
}

let app = NSApplication.shared
let delegate = AppDelegate()
app.delegate = delegate
app.setActivationPolicy(.accessory)
app.run()
