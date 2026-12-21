import Cocoa

// ═══════════════════════════════════════════════════════════════════
// MARK: - 像素工具
//
// 约定：PixBuf 缓冲区第 0 行 = 图像顶部，RGBA 8bit（premultipliedLast）。
// 位移 s 的含义：cur[r] 对应 prev[r + s]。
//   s > 0 → 内容整体上移 s 像素，即页面「往下滚」（下方露出新内容）
//   s < 0 → 内容整体下移 |s| 像素，即页面「往上滚」
// ═══════════════════════════════════════════════════════════════════

struct PixBuf {
    var w: Int
    var h: Int
    var data: [UInt8]
    var bpr: Int { w * 4 }

    init?(cg: CGImage) {
        let W = cg.width, H = cg.height
        guard W > 0, H > 0 else { return nil }
        var buf = [UInt8](repeating: 0, count: W * H * 4)
        let ok: Bool = buf.withUnsafeMutableBytes { ptr -> Bool in
            guard let ctx = CGContext(data: ptr.baseAddress, width: W, height: H, bitsPerComponent: 8,
                                      bytesPerRow: W * 4, space: CGColorSpaceCreateDeviceRGB(),
                                      bitmapInfo: CGImageAlphaInfo.premultipliedLast.rawValue) else { return false }
            ctx.interpolationQuality = .none
            ctx.draw(cg, in: CGRect(x: 0, y: 0, width: W, height: H))
            return true
        }
        guard ok else { return nil }
        self.w = W; self.h = H; self.data = buf
    }

    func cgImage() -> CGImage? {
        let d = Data(data)
        guard let prov = CGDataProvider(data: d as CFData) else { return nil }
        return CGImage(width: w, height: h, bitsPerComponent: 8, bitsPerPixel: 32, bytesPerRow: bpr,
                       space: CGColorSpaceCreateDeviceRGB(),
                       bitmapInfo: CGBitmapInfo(rawValue: CGImageAlphaInfo.premultipliedLast.rawValue),
                       provider: prov, decode: nil, shouldInterpolate: false, intent: .defaultIntent)
    }
}

@inline(__always) func pixLum(_ d: [UInt8], _ i: Int) -> Int {
    (Int(d[i]) + Int(d[i + 1]) + Int(d[i + 2])) / 3
}

/// 在位移 s 下比较 cur 与 prev 的平均亮度差。
/// 忽略顶部 7% 与底部 3%（吸顶导航 / 固定底栏不随滚动移动）。
func pixShiftScore(prev: PixBuf, cur: PixBuf, shift s: Int, stepX: Int, stepY: Int) -> Double {
    let ch = cur.h, ph = prev.h
    let guardTop = Int(Double(ch) * 0.07)
    let guardBot = Int(Double(ch) * 0.03)
    let r0 = max(guardTop, s < 0 ? -s : 0)
    let r1 = min(ch - guardBot, ph - s)
    guard r1 - r0 >= max(8, ch / 20) else { return 999 }
    let sx = max(1, stepX), sy = max(1, stepY)
    var sum = 0.0
    var cnt = 0
    let cd = cur.data, pd = prev.data
    let cbpr = cur.bpr, pbpr = prev.bpr, cw = cur.w
    var y = r0
    while y < r1 {
        let rc = y * cbpr
        let rp = (y + s) * pbpr
        var x = 0
        while x < cw {
            sum += Double(abs(pixLum(cd, rc + x * 4) - pixLum(pd, rp + x * 4)))
            cnt += 1
            x += sx
        }
        y += sy
    }
    return cnt > 0 ? sum / Double(cnt) : 999
}

/// 快速对齐代价：取 cur 两条带，与 acc[P+y] 比较（采样较稀，用于窗口搜索）
func fastAlignCost(cur: PixBuf, acc: PixBuf, P: Int) -> Double {
    let ch = cur.h
    let overlap = acc.h - P          // cur 中与 acc 重叠的行数
    guard overlap > 0 else { return 999 }
    var sum = 0.0
    var cnt = 0
    // 带的位置覆盖「顶部附近、中部、下部」，只要落在重叠区域内就参与比较
    let bands: [(Double, Double)] = [(0.07, 0.16), (0.30, 0.38), (0.55, 0.63)]
    let cd = cur.data, ad = acc.data
    for (f0, f1) in bands {
        let yb = Int(Double(ch) * f0)
        let ye = min(overlap, Int(Double(ch) * f1))
        if ye - yb < 6 { continue }   // 这条带不完整/在重叠区外
        let bh = ye - yb
        let sy = max(1, bh / 8)
        let sx = max(1, cur.w / 64)
        var y = yb
        while y < ye {
            let rc = y * cur.bpr
            let ra = (P + y) * acc.bpr
            var x = 0
            while x < cur.w {
                sum += Double(abs(pixLum(cd, rc + x * 4) - pixLum(ad, ra + x * 4)))
                cnt += 1
                x += sx
            }
            y += sy
        }
    }
    return cnt > 0 ? sum / Double(cnt) : 999
}

// ═══════════════════════════════════════════════════════════════════
// MARK: - 长截屏拼接引擎（纯算法，可单独测试）
// ═══════════════════════════════════════════════════════════════════

struct StitchResult {
    var changed = false
    var appended = 0
    var shift: Int? = nil
    var note = ""
}

final class LongStitcher {
    let width: Int
    let analysisW: Int
    private(set) var viewportH: Int
    private(set) var acc: PixBuf
    private(set) var lastPix: PixBuf
    /// 上一次处理的帧顶部在 acc 中的行号（nil = 当前帧内容不在已捕获区域内）
    private(set) var lastTop: Int?
    private(set) var segs: Int = 1
    private var cachedAccCG: CGImage?
    /// 当前画面相对第一帧向下滚过的像素。只在确认对齐后更新。
    private var offset = 0
    /// 已经拼进长图的最大下滚距离。往上滚不会把它减小。
    private var captured = 0
    /// 吸顶 / 吸底的像素高度。第一帧里这两段已经在长图两端，之后不再重复拼接。
    private var headerH = 0
    private var footerH = 0
    private var stickyLocked = false

    var minOverlap: Int { max(24, Int(Double(viewportH) * 0.16)) }

    init?(firstFrame: CGImage) {
        guard let p = PixBuf(cg: firstFrame) else { return nil }
        width = p.w
        viewportH = p.h
        acc = p
        lastPix = p
        lastTop = 0
        analysisW = min(240, max(32, p.w / 5))
        cachedAccCG = firstFrame
    }

    func accumulatedImage() -> CGImage {
        if let c = cachedAccCG { return c }
        let c = acc.cgImage() ?? lastPix.cgImage()!
        cachedAccCG = c
        return c
    }

    // ─────────── 基础读写 ───────────

    /// 插到吸底栏之前。footerH == 0 时就是追加到长图底部。
    private func insertBeforeFooter(from cur: PixBuf, startRow: Int, count: Int) {
        guard count > 0, startRow >= 0, startRow + count <= cur.h else { return }
        let rowBytes = width * 4
        let at = max(0, min(acc.data.count, (acc.h - footerH) * rowBytes))
        acc.data.insert(contentsOf: cur.data[startRow * rowBytes ..< (startRow + count) * rowBytes], at: at)
        acc.h += count
        cachedAccCG = nil
    }

    private func rowMeanDiff(_ a: PixBuf, _ ay: Int, _ b: PixBuf, _ by: Int, stepX: Int) -> Double {
        guard ay >= 0, by >= 0, ay < a.h, by < b.h else { return 999 }
        let sx = max(1, stepX)
        var sum = 0
        var n = 0
        var x = 0
        let ia = ay * a.bpr
        let ib = by * b.bpr
        while x < a.w {
            let pa = ia + x * 4
            let pb = ib + x * 4
            sum += abs(pixLum(a.data, pa) - pixLum(b.data, pb))
            n += 1
            x += sx
        }
        return n > 0 ? Double(sum) / Double(n) : 999
    }

    /// 这一行是不是「有内容」。大片空白在任何位移下分数都接近 0，不能拿来对齐。
    private func lockSticky(top: Int, bot: Int) {
        guard !stickyLocked else { return }
        let cap = viewportH * 2 / 5
        headerH = min(max(0, top), cap)
        footerH = min(max(0, bot), cap)
        stickyLocked = true
    }

    /// 内容横条投票：只在有笔画的行上找位移。
    /// 先在 16 列灰度小图上粗扫候选位移，再对少数候选做 160 列精确评分与截尾平均。
    /// 预计算灰度采样后，每帧比较量从 ~5000 万次降到 ~1000 万次简单字节比较。
    private func matchShift(prev: PixBuf, cur: PixBuf, hint: Int) -> (shift: Int, score: Double)? {
        let h = cur.h
        guard h > 24, prev.h == h, prev.w == cur.w else { return nil }
        let fineCols = min(160, max(32, width / 12))
        let fineStep = max(1, width / fineCols)
        let coarseCols = 16
        let coarseStep = max(1, width / coarseCols)

        func grayRows(_ p: PixBuf, stepX: Int, cols: Int) -> [UInt8] {
            var out = [UInt8](repeating: 0, count: p.h * cols)
            out.withUnsafeMutableBufferPointer { dst in
                let d = dst.baseAddress!
                p.data.withUnsafeBufferPointer { src in
                    let s = src.baseAddress!
                    for y in 0..<p.h {
                        let rowBase = y * p.bpr
                        let drow = y * cols
                        var x = 0
                        var c = 0
                        while c < cols {
                            let i = rowBase + x * 4
                            d[drow + c] = UInt8((Int(s[i]) + Int(s[i + 1]) + Int(s[i + 2])) / 3)
                            x += stepX
                            c += 1
                        }
                    }
                }
            }
            return out
        }
        let prevFine = grayRows(prev, stepX: fineStep, cols: fineCols)
        let curFine = grayRows(cur, stepX: fineStep, cols: fineCols)
        let prevCoarse = grayRows(prev, stepX: coarseStep, cols: coarseCols)
        let curCoarse = grayRows(cur, stepX: coarseStep, cols: coarseCols)

        var contentYs: [Int] = []
        contentYs.reserveCapacity(h)
        let yStart = Int(Double(h) * 0.08)
        let yEnd = Int(Double(h) * 0.92)
        if yEnd > yStart {
            prevFine.withUnsafeBufferPointer { pf in
                let base = pf.baseAddress!
                for y in yStart..<yEnd {
                    let row = base + y * fineCols
                    var lo: UInt8 = 255
                    var hi: UInt8 = 0
                    for c in 0..<fineCols {
                        let v = row[c]
                        if v < lo { lo = v }
                        if v > hi { hi = v }
                    }
                    if Int(hi) - Int(lo) >= 18 { contentYs.append(y) }
                }
            }
        }
        // 没有足够的笔画就无法判断滚了多少，宁可不拼。
        guard contentYs.count >= 8 else { return nil }
        let bandH = max(6, min(18, h / 18))
        // 9 个锚点覆盖 6%..92% 分位，并在靠近上下边缘处也放锚点：
        // 一次滚动接近半个视口时，上一帧只有边缘一小段还留在新帧里，仍能有锚点存活。
        let quantiles: [Double] = [0.06, 0.16, 0.27, 0.38, 0.50, 0.62, 0.73, 0.84, 0.92]
        var anchors: [Int] = []
        for q in quantiles {
            let idx = min(contentYs.count - 1, max(0, Int(Double(contentYs.count - 1) * q)))
            let target = contentYs[idx]
            var best = target
            var bestD = Int.max
            for cy in contentYs where cy + bandH <= h && abs(cy - target) < bestD {
                bestD = abs(cy - target)
                best = cy
            }
            if best + bandH <= h, !anchors.contains(best) { anchors.append(best) }
        }
        guard !anchors.isEmpty else { return nil }
        let maxShift = max(4, Int(Double(h) * 0.92))

        func run() -> (shift: Int, score: Double)? {
            prevFine.withUnsafeBufferPointer { pfBuf -> (shift: Int, score: Double)? in
                curFine.withUnsafeBufferPointer { cfBuf -> (shift: Int, score: Double)? in
                    prevCoarse.withUnsafeBufferPointer { pcBuf -> (shift: Int, score: Double)? in
                        curCoarse.withUnsafeBufferPointer { ccBuf -> (shift: Int, score: Double)? in
                            let pf = pfBuf.baseAddress!
                            let cf = cfBuf.baseAddress!
                            let pc = pcBuf.baseAddress!
                            let cc = ccBuf.baseAddress!

                            func coarseBand(_ prevY: Int, _ curY: Int) -> Double {
                                let dy0 = max(0, -curY)
                                let dy1 = min(bandH - 1, h - 1 - curY)
                                let rows = dy1 - dy0 + 1
                                if rows < 4 { return 999 }
                                var sum = 0
                                for dy in dy0...dy1 {
                                    let p = pc + (prevY + dy) * coarseCols
                                    let c = cc + (curY + dy) * coarseCols
                                    var s = 0
                                    for i in 0..<coarseCols {
                                        s += abs(Int(p[i]) - Int(c[i]))
                                    }
                                    sum += s
                                }
                                return Double(sum) / Double(rows * coarseCols)
                            }

                            // 单条带的精确分：逐行误差排序后丢掉最差的 1/4 行，
                            // 避免锚点落入吸顶栏 / 固定底栏的那几行把正确位移拉爆。
                            func bandScore(_ prevY: Int, _ curY: Int) -> Double {
                                if prevY < 0 || prevY + bandH > h { return 999 }
                                var costs: [Double] = []
                                costs.reserveCapacity(bandH)
                                for dy in 0..<bandH {
                                    let cy = curY + dy
                                    if cy < 0 || cy >= h { continue }
                                    let p = pf + (prevY + dy) * fineCols
                                    let c = cf + cy * fineCols
                                    var s = 0
                                    for i in 0..<fineCols {
                                        s += abs(Int(p[i]) - Int(c[i]))
                                    }
                                    costs.append(Double(s) / Double(fineCols))
                                }
                                guard costs.count >= 4 else { return 999 }
                                costs.sort()
                                let drop = costs.count >= 8 ? costs.count / 4 : 0
                                let keep = costs.count - drop
                                var sum = 0.0
                                for i in 0..<keep { sum += costs[i] }
                                return sum / Double(keep)
                            }

                            var votes: [(shift: Int, score: Double)] = []
                            for anchor in anchors {
                                let zero = bandScore(anchor, anchor)
                                // 粗扫：每个锚点保留粗分最低的 5 个候选
                                var candS: [Int] = []
                                var candSc: [Double] = []
                                var s = 1
                                while s <= maxShift {
                                    let sc1 = coarseBand(anchor, anchor - s)
                                    if sc1 < 999 {
                                        if candSc.count < 5 {
                                            candS.append(s); candSc.append(sc1)
                                        } else if let worst = candSc.max(), sc1 < worst, let wi = candSc.firstIndex(of: worst) {
                                            candS[wi] = s; candSc[wi] = sc1
                                        }
                                    }
                                    let upY = anchor + s
                                    if upY + bandH <= h {
                                        let sc2 = coarseBand(anchor, upY)
                                        if sc2 < 999 {
                                            if candSc.count < 5 {
                                                candS.append(-s); candSc.append(sc2)
                                            } else if let worst = candSc.max(), sc2 < worst, let wi = candSc.firstIndex(of: worst) {
                                                candS[wi] = -s; candSc[wi] = sc2
                                            }
                                        }
                                    }
                                    s += 1
                                }
                                var bestS = 0
                                var best = 999.0
                                for cs in candS {
                                    var d = -2
                                    while d <= 2 {
                                        let s2 = cs + d
                                        if s2 != 0 && abs(s2) <= maxShift {
                                            let sc = bandScore(anchor, anchor - s2)
                                            if sc < best { best = sc; bestS = s2 }
                                        }
                                        d += 1
                                    }
                                }
                                // 这一条自己对不上，就弃权，不参与投票。
                                if bestS != 0, best <= 14, (best + 1.0 <= zero || best < 3) {
                                    votes.append((bestS, best))
                                }
                            }
                            guard !votes.isEmpty else { return nil }

                            // 聚到最集中的位移上。重复的列表行会在错误周期上偶发低分，多条不一致就不用。
                            var bestCluster: (shift: Int, score: Double, n: Int)?
                            for v in votes {
                                let near = votes.filter { abs($0.shift - v.shift) <= 3 }
                                // 四舍五入到最近整数；直接整除会把 249/250 的平均吃成 249，造成 1px 错位。
                                let meanS = Int((Double(near.map(\.shift).reduce(0, +)) / Double(near.count)).rounded())
                                let meanSc = near.map(\.score).reduce(0, +) / Double(near.count)
                                let better = bestCluster.map { near.count > $0.n || (near.count == $0.n && meanSc < $0.score) } ?? true
                                if better { bestCluster = (meanS, meanSc, near.count) }
                            }
                            guard var chosen = bestCluster else { return nil }
                            // 大幅下滚时，上一帧只有靠近底部的一条还留在新帧里，不能因此否决。
                            // 但多条带各投各的、分数又接近时，是重复行造成的假匹配，丢掉。
                            var rival = 999.0
                            for v in votes where abs(v.shift - chosen.shift) > 3 {
                                if v.score < rival { rival = v.score }
                            }
                            if chosen.n < 2 && chosen.score > 3 { return nil }
                            if rival < 999, chosen.score > 0.8, rival < chosen.score + 2.0 {
                                let hintAgrees = hint > 6 && abs(abs(chosen.shift) - hint) <= max(8, hint / 5)
                                if !hintAgrees { return nil }
                            }

                            // 滚轮给出的距离如果本身就对得上，优先用它，避免重复行把位移吸到错误周期。
                            if hint > 6 {
                                for sign in [1, -1] {
                                    let hs = hint * sign
                                    let near = votes.filter { abs($0.shift - hs) <= max(4, hint / 8) }
                                    if near.count >= 1, let sc = near.map(\.score).min(), sc <= chosen.score + 2.5, sc <= 12 {
                                        let meanS = near.map(\.shift).reduce(0, +) / near.count
                                        chosen = (meanS, sc, near.count)
                                        break
                                    }
                                }
                            }
                            // 滚轮说滚了很多，图像却给出一个完全不同的小位移：多半是重复内容，不采纳，保留旧基准。
                            if hint > 30, abs(abs(chosen.shift) - hint) > max(16, hint / 3), chosen.score > 0.4 {
                                return nil
                            }

                            // 像素级精修：锚点之间再取截尾平均，吸顶栏挡住的锚点不否决正确位移。
                            func trimmedAcrossAnchors(_ list: [Double]) -> Double {
                                guard !list.isEmpty else { return 999 }
                                let sorted = list.sorted()
                                let keep = max(1, (sorted.count + 1) / 2)
                                var sum = 0.0
                                for i in 0..<keep { sum += sorted[i] }
                                return sum / Double(keep)
                            }
                            var refined = chosen.shift
                            var refinedScore = 999.0
                            if refined != 0 {
                                // 中心优先：并列最优时保留已选中的位移，不被 ±1 的模糊匹配带偏。
                                for d in [0, -1, 1, -2, 2, -3, 3] {
                                    let s = refined + d
                                    if s == 0 || abs(s) > maxShift { continue }
                                    var scores: [Double] = []
                                    for anchor in anchors {
                                        let sc = bandScore(anchor, anchor - s)
                                        if sc < 999 { scores.append(sc) }
                                    }
                                    let sc = trimmedAcrossAnchors(scores)
                                    if sc < refinedScore { refinedScore = sc; refined = s }
                                }
                            }
                            guard refined != 0, refinedScore <= 14 else { return nil }
                            return (refined, refinedScore)
                        }
                    }
                }
            }
        }
        return run()
    }

    /// 页面确实在滚时，找出没跟着动的吸顶 / 吸底（聊天输入栏、顶栏）。
    /// 判据：同一行的像素在两帧里基本不变（stay 小），而它和「按位移滚过去的那一行」明显不同（moved 大）。
    /// 纯色/空白行也会自然落进上面的判据：滚动中的空白行 stay 和 moved 都很小，不会被误判成吸顶。
    private func stickyMargins(prev: PixBuf, cur: PixBuf, shift: Int) -> (top: Int, bot: Int) {
        guard abs(shift) >= 4 else { return (headerH, footerH) }
        let stepX = max(1, width / 80)
        let h = cur.h
        func isSticky(_ y: Int) -> Bool {
            let stay = rowMeanDiff(prev, y, cur, y, stepX: stepX)
            let moved = rowMeanDiff(prev, y, cur, y - shift, stepX: stepX)
            return stay <= 6 && moved >= stay + 8
        }
        var top = 0
        while top < h / 3, isSticky(top) { top += 1 }
        var bot = 0
        while bot < h / 3, isSticky(h - 1 - bot) { bot += 1 }
        return (top, bot)
    }

    /// 把新露出的滚动内容接到吸底栏前面。返回实际接上的行数。
    private func appendScrolled(cur: PixBuf, shift: Int) -> Int {
        let newOffset = offset + shift
        guard shift > 0, newOffset > captured else {
            offset = newOffset
            lastTop = offset
            return 0
        }
        let extra = newOffset - captured
        let start = cur.h - footerH - extra
        guard start >= headerH, extra >= 2, start + extra <= cur.h - footerH else {
            dbg("reject guard start=\(start) headerH=\(headerH) footerH=\(footerH) extra=\(extra) h=\(cur.h)")
            return -1
        }
        // 重叠区对不上长图，就是位移认错了，宁可不接。
        // 当前帧第 y 行对应长图第 y + 新滚动位置 行。
        let probe = headerH + 8
        let accProbe = probe + newOffset
        if probe < start, accProbe >= headerH, accProbe < acc.h - footerH {
            let d = rowMeanDiff(cur, probe, acc, accProbe, stepX: max(1, width / 100))
            if d > 16 {
                dbg("reject probe d=\(d) probe=\(probe) accProbe=\(accProbe) start=\(start) headerH=\(headerH) footerH=\(footerH)")
                return -1
            }
        }
        // 和长图里已有的尾部几乎一样 → 是误匹配，不接。
        let tail = acc.h - footerH - extra
        if tail >= 0, tail + extra <= acc.h {
            var sum = 0.0
            let samples = min(extra, 12)
            for i in 0..<samples {
                let yy = start + (extra - 1) * i / max(samples - 1, 1)
                let ay = tail + (yy - start)
                sum += rowMeanDiff(cur, yy, acc, ay, stepX: max(1, width / 80))
            }
            if sum / Double(samples) < 2.5 && samples >= 3 {
                // 新行和已有内容逐行相同，说明这段已经在长图里。
                offset = newOffset
                captured = newOffset
                lastTop = offset
                return 0
            }
        }
        insertBeforeFooter(from: cur, startRow: start, count: extra)
        offset = newOffset
        captured = newOffset
        lastTop = offset
        return extra
    }

    private func prependRows(from cur: PixBuf, count: Int) {
        guard count > 0, count <= cur.h else { return }
        let rowBytes = width * 4
        acc.data.insert(contentsOf: cur.data[0 ..< count * rowBytes], at: 0)
        acc.h += count
        cachedAccCG = nil
    }

    // ─────────── 与长图对齐 ───────────

    /// 在 [from, to] 内搜索 cur 在 acc 中的顶部偏移 P
    private func searchAlign(cur: PixBuf, from: Int, to: Int) -> Int? {
        let lo = max(0, from)
        let hi = min(to, acc.h - minOverlap)
        guard hi >= lo else { return nil }
        var bestP = -1
        var best = 999.0
        var P = lo
        while P <= hi {
            let c = fastAlignCost(cur: cur, acc: acc, P: P)
            if c < best { best = c; bestP = P }
            P += 1
        }
        guard bestP >= 0 else { return nil }
        // 用整幅重叠区域精确复验并精修 ±3
        let sx = max(1, width / 140)
        let sy = max(2, viewportH / 220)
        var bestP2 = bestP
        var bestScore = 999.0
        for p in max(0, bestP - 3) ... min(acc.h - 1, bestP + 3) {
            let sc = pixShiftScore(prev: acc, cur: cur, shift: p, stepX: sx, stepY: sy)
            if sc < bestScore { bestScore = sc; bestP2 = p }
        }
        guard bestScore <= 6.0 else { return nil }
        return bestP2
    }

    private func bottomWindow() -> (Int, Int) {
        let lo = max(0, acc.h - viewportH * 5 / 2)
        let hi = acc.h - minOverlap
        return (lo, hi)
    }

    /// 令 cur 顶部的对齐位置为 P；若 cur 底部超出 acc 则追加新露出的行
    // ─────────── 主流程 ───────────

    @discardableResult
    func process(_ frame: CGImage, hint: Int = 0) -> StitchResult {
        var res = StitchResult()
        guard let cur = PixBuf(cg: frame), cur.w == width, cur.h == viewportH else {
            res.note = "size-mismatch"
            return res
        }
        let sx = max(1, width / 140)
        let sy = max(2, viewportH / 220)
        let zero = pixShiftScore(prev: lastPix, cur: cur, shift: 0, stepX: sx, stepY: sy)
        if zero < 0.8 { res.note = "static"; return res }

        guard let hit = matchShift(prev: lastPix, cur: cur, hint: hint), abs(hit.shift) >= 2 else {
            res.note = "unmatched"
            return res
        }
        res.shift = hit.shift
        if hit.shift > 0 {
            if !stickyLocked {
                let m = stickyMargins(prev: lastPix, cur: cur, shift: hit.shift)
                lockSticky(top: m.top, bot: m.bot)
            }
            let n = appendScrolled(cur: cur, shift: hit.shift)
            if n < 0 {
                res.note = "reject"
                return res
            }
            res.appended = n
            res.changed = n > 0
            res.note = n > 0 ? "down+\(n)" : "down"
            if n > 0 { segs += 1 }
            lastPix = cur
            return res
        }
        offset += hit.shift
        if offset < 0 { offset = 0 }
        lastTop = offset
        lastPix = cur
        res.note = "up"
        return res
    }

    // ─────────── 选区高度变化（拉长 / 缩短上下边缘） ───────────

    /// topDelta > 0：选区上沿向上扩展了 topDelta 像素（露出了上方内容）
    /// bottomDelta > 0：选区下沿向下扩展了 bottomDelta 像素（露出了下方内容）
    @discardableResult
    func resize(to frame: CGImage, topDelta: Int, bottomDelta: Int) -> Bool {
        guard let cur = PixBuf(cg: frame), cur.w == width else { return false }
        let newH = cur.h
        var changed = false

        // 没有可靠锚点时先尝试在长图里定位新帧
        if lastTop == nil {
            let w = bottomWindow()
            if w.1 >= w.0, let r = searchAlign(cur: cur, from: w.0, to: w.1) { lastTop = r }
        }

        if let base = lastTop {
            let pnew = base - topDelta
            let contentEndCur = max(headerH, newH - footerH)
            if pnew < 0 {
                // 上方露出了比已捕获内容更靠上的新内容 → 把 cur 顶部多出的行接到长图顶部
                let K = min(-pnew, newH)
                if K > 0 { prependRows(from: cur, count: K); changed = true }
                lastTop = 0
                // 现在 cur 行号与长图行号一一对应；把底部新露出的内容插到吸底栏之前
                let contentEndAcc = max(headerH, acc.h - footerH)
                let start = max(headerH, contentEndAcc)
                if start < contentEndCur {
                    insertBeforeFooter(from: cur, startRow: start, count: contentEndCur - start)
                    changed = true
                }
            } else {
                lastTop = pnew
                // 当前帧第 y 行对应长图第 y + pnew 行；只取还没捕获过、且在吸底栏之前的内容行
                let contentEndAcc = max(headerH, acc.h - footerH)
                let start = max(headerH, contentEndAcc - pnew)
                if start < contentEndCur {
                    insertBeforeFooter(from: cur, startRow: start, count: contentEndCur - start)
                    changed = true
                }
            }
        } else {
            // 完全不知道位置：按几何方向朴素吸收新增的边缘
            if topDelta > 0 {
                let K = min(topDelta, newH)
                if K > 0 { prependRows(from: cur, count: K); changed = true }
            }
            if bottomDelta > 0 {
                let contentEndCur = max(headerH, newH - footerH)
                let d = min(bottomDelta, max(0, contentEndCur - headerH))
                if d > 0 {
                    insertBeforeFooter(from: cur, startRow: contentEndCur - d, count: d)
                    changed = true
                }
            }
        }

        viewportH = newH
        lastPix = cur
        if changed { segs += 1 }
        return changed
    }
}

// ═══════════════════════════════════════════════════════════════════
// MARK: - 长截屏界面（边框 / 拉伸手柄 / HUD）
// ═══════════════════════════════════════════════════════════════════

final class LongFrameView: NSView {
    override func draw(_ dirtyRect: NSRect) {
        NSColor.systemBlue.setStroke()
        let p = NSBezierPath(rect: bounds.insetBy(dx: 2.5, dy: 2.5))
        p.lineWidth = 3
        p.stroke()
    }
}

final class LongFrameWindow: NSWindow {
    init(region: NSRect) {
        let frame = region.insetBy(dx: -5, dy: -5)
        super.init(contentRect: frame, styleMask: [.borderless], backing: .buffered, defer: false)
        level = .screenSaver
        isOpaque = false
        backgroundColor = .clear
        hasShadow = false
        ignoresMouseEvents = true
        collectionBehavior = [.canJoinAllSpaces, .fullScreenAuxiliary]
        sharingType = .none
        contentView = LongFrameView(frame: NSRect(origin: .zero, size: frame.size))
    }
}

final class LongEdgeGrip: NSView {
    enum Edge { case top, bottom }
    var edge: Edge = .bottom
    private var anchor = NSRect.zero
    private var startY: CGFloat = 0
    override func resetCursorRects() { addCursorRect(bounds, cursor: .resizeUpDown) }
    override func draw(_ dirtyRect: NSRect) {
        NSColor.systemBlue.setFill()
        NSBezierPath(roundedRect: NSRect(x: bounds.midX - 28, y: bounds.midY - 4, width: 56, height: 8), xRadius: 4, yRadius: 4).fill()
        NSColor.white.withAlphaComponent(0.9).setFill()
        NSBezierPath(roundedRect: NSRect(x: bounds.midX - 16, y: bounds.midY - 1, width: 32, height: 2), xRadius: 1, yRadius: 1).fill()
    }
    override func mouseDown(with e: NSEvent) {
        anchor = LongCaptureController.shared.regionAppKit
        startY = NSEvent.mouseLocation.y
        LongCaptureController.shared.beginResize()
    }
    override func mouseDragged(with e: NSEvent) {
        let dy = NSEvent.mouseLocation.y - startY
        LongCaptureController.shared.previewResize(edge: edge, anchor: anchor, dy: dy)
    }
    override func mouseUp(with e: NSEvent) {
        LongCaptureController.shared.commitResize(edge: edge)
    }
}

final class LongEdgeWindow: NSPanel {
    let grip: LongEdgeGrip
    init(edge: LongEdgeGrip.Edge) {
        grip = LongEdgeGrip(frame: .zero)
        grip.edge = edge
        super.init(contentRect: .zero, styleMask: [.borderless, .nonactivatingPanel], backing: .buffered, defer: false)
        level = .screenSaver
        isOpaque = false
        backgroundColor = .clear
        hasShadow = false
        sharingType = .none
        collectionBehavior = [.canJoinAllSpaces, .fullScreenAuxiliary]
        contentView = grip
    }
}

final class LongHUDWindow: NSPanel {
    let preview = NSImageView()
    let label = NSTextField(labelWithString: "")
    var hostScreen: NSScreen = NSScreen.main ?? NSScreen.screens[0]
    let avoidRect: NSRect
    init(avoid: NSRect) {
        avoidRect = avoid
        super.init(contentRect: NSRect(x: 0, y: 0, width: 300, height: 220),
                   styleMask: [.borderless, .nonactivatingPanel], backing: .buffered, defer: false)
        level = .screenSaver
        isOpaque = false
        backgroundColor = NSColor(calibratedWhite: 0.1, alpha: 0.92)
        hasShadow = true
        sharingType = .none
        collectionBehavior = [.canJoinAllSpaces, .fullScreenAuxiliary]
        hostScreen = NSScreen.screens.first { $0.frame.intersects(avoid) } ?? hostScreen
        preview.imageScaling = .scaleProportionallyUpOrDown
        preview.imageAlignment = .alignCenter
        preview.frame = NSRect(x: 8, y: 64, width: 284, height: 148)
        contentView?.addSubview(preview)
        label.frame = NSRect(x: 8, y: 42, width: 284, height: 18)
        label.font = NSFont.monospacedDigitSystemFont(ofSize: 11, weight: .regular)
        label.textColor = .white
        label.alignment = .center
        contentView?.addSubview(label)
        let cancel = NSButton(title: "取消", target: self, action: #selector(cancelClicked))
        cancel.frame = NSRect(x: 36, y: 8, width: 100, height: 28)
        contentView?.addSubview(cancel)
        let done = NSButton(title: "完成", target: self, action: #selector(doneClicked))
        done.frame = NSRect(x: 164, y: 8, width: 100, height: 28)
        contentView?.addSubview(done)
        place()
    }
    func place() {
        let vf = hostScreen.visibleFrame
        let size = NSSize(width: 300, height: 220)
        let margin: CGFloat = 16
        let avoid = avoidRect.insetBy(dx: -8, dy: -8)
        // 优先选一个不挡选区的角落；选区占满屏幕时退回右上角。
        let corners = [
            NSPoint(x: vf.maxX - size.width - margin, y: vf.maxY - size.height - margin),
            NSPoint(x: vf.minX + margin, y: vf.minY + margin),
            NSPoint(x: vf.minX + margin, y: vf.maxY - size.height - margin),
            NSPoint(x: vf.maxX - size.width - margin, y: vf.minY + margin)
        ]
        let chosen = corners.first { !NSRect(origin: $0, size: size).intersects(avoid) } ?? corners[0]
        setFrameOrigin(chosen)
    }
    func update(cg: CGImage, segs: Int) {
        preview.image = NSImage(cgImage: cg, size: NSSize(width: cg.width, height: cg.height))
        label.stringValue = "\(cg.width) × \(cg.height) · \(segs) 段"
    }
    @objc func cancelClicked() { LongCaptureController.shared.cancel() }
    @objc func doneClicked() { LongCaptureController.shared.finish() }
}

// ═══════════════════════════════════════════════════════════════════
// MARK: - 控制器
// ═══════════════════════════════════════════════════════════════════

final class LongCaptureController {
    static let shared = LongCaptureController()
    var regionCG: CGRect = .zero
    var regionAppKit: NSRect = .zero
    var frameWindow: LongFrameWindow?
    var topHandle: LongEdgeWindow?
    var bottomHandle: LongEdgeWindow?
    var hud: LongHUDWindow?
    var timer: Timer?
    var stitcher: LongStitcher?
    var pendingScroll = false
    var wheelPts: CGFloat = 0
    var lastScrollTime = Date.distantPast
    var lastCapture = Date.distantPast
    var lastHudUpdate = Date.distantPast
    var resizing = false
    var resizeAnchor: NSRect = .zero
    var busy = false
    var active = false
    var ready = false

    func captureRegion(_ rect: CGRect) -> CGImage? {
        // 排除本进程的选框 / HUD，避免蓝边和按钮被拍进长图、把对齐带偏。
        typealias WLCIA = @convention(c) (CGRect, CFArray, CGWindowImageOption) -> Unmanaged<CGImage>?
        let pid = getpid()
        if let sym = dlsym(dlopen(nil, RTLD_NOW), "CGWindowListCreateImageFromArray"),
           let list = CGWindowListCopyWindowInfo([.optionOnScreenOnly], kCGNullWindowID) as? [[String: Any]] {
            let make = unsafeBitCast(sym, to: WLCIA.self)
            var ids: [CGWindowID] = []
            for info in list {
                let wpid = pid_t((info[kCGWindowOwnerPID as String] as? NSNumber)?.intValue ?? 0)
                if wpid == pid { continue }
                if let n = info[kCGWindowNumber as String] as? NSNumber {
                    ids.append(CGWindowID(n.uint32Value))
                }
            }
            if !ids.isEmpty {
                let ordered = Array(ids.reversed()) as CFArray
                // 1x 外接屏上图像宽度等于 rect 宽度，不能用 1.5 倍阈值去卡（否则永远走退路）。
                if let img = make(rect, ordered, [.bestResolution])?.takeRetainedValue(),
                   img.width >= Int(rect.width) - 1 || rect.width < 80 {
                    return img
                }
            }
        }
        // 退路：只抓选框窗口之下的窗口，天然排除自己的蓝框 / 拉伸手柄 / HUD。
        if let fw = frameWindow,
           let img = gWLCI?(rect, .optionOnScreenBelowWindow, CGWindowID(fw.windowNumber), [.bestResolution])?.takeRetainedValue(),
           img.width > 0 {
            return img
        }
        return gWLCI?(rect, .optionOnScreenOnly, kCGNullWindowID, [.bestResolution])?.takeRetainedValue()
    }

    func start(regionAppKit: NSRect) {
        guard !active else { return }
        self.regionAppKit = regionAppKit
        let main = NSScreen.screens[0].frame
        regionCG = CGRect(x: regionAppKit.minX, y: main.maxY - regionAppKit.maxY,
                          width: regionAppKit.width, height: regionAppKit.height)
        active = true
        ready = false
        pendingScroll = false
        resizing = false
        busy = false
        wheelPts = 0
        lastScrollTime = .distantPast
        stitcher = nil

        let fw = LongFrameWindow(region: regionAppKit)
        fw.orderFrontRegardless()
        frameWindow = fw
        let top = LongEdgeWindow(edge: .top)
        let bot = LongEdgeWindow(edge: .bottom)
        topHandle = top
        bottomHandle = bot
        placeChrome()
        top.orderFrontRegardless()
        bot.orderFrontRegardless()
        let h = LongHUDWindow(avoid: regionAppKit)
        h.orderFrontRegardless()
        hud = h

        // 等覆盖层完全消失后再抓第一帧
        DispatchQueue.main.asyncAfter(deadline: .now() + 0.35) { [weak self] in
            guard let self, self.active, self.ready == false, self.stitcher == nil,
                  let first = self.captureRegion(self.regionCG),
                  let st = LongStitcher(firstFrame: first) else { return }
            self.stitcher = st
            self.ready = true
            self.lastCapture = Date()
            self.lastHudUpdate = Date()
            self.hud?.update(cg: st.accumulatedImage(), segs: st.segs)
            dbg("long capture ready \(first.width)x\(first.height)")
        }
        timer?.invalidate()
        let t = Timer(timeInterval: 0.05, repeats: true) { [weak self] _ in self?.tick() }
        timer = t
        RunLoop.main.add(t, forMode: .common)
        dbg("long capture started \(regionCG)")
    }

    func placeChrome() {
        frameWindow?.setFrame(regionAppKit.insetBy(dx: -5, dy: -5), display: true)
        let barH: CGFloat = 14
        // 手柄放在选区外面，即使被拍到也不会进长图。
        topHandle?.setFrame(NSRect(x: regionAppKit.minX, y: regionAppKit.maxY + 2, width: regionAppKit.width, height: barH), display: true)
        bottomHandle?.setFrame(NSRect(x: regionAppKit.minX, y: regionAppKit.minY - barH - 2, width: regionAppKit.width, height: barH), display: true)
    }

    func beginResize() {
        resizing = true
        resizeAnchor = regionAppKit
        pendingScroll = false
    }

    func previewResize(edge: LongEdgeGrip.Edge, anchor: NSRect, dy: CGFloat) {
        guard active else { return }
        let scr = (NSScreen.screens.first { $0.frame.intersects(anchor) } ?? NSScreen.screens[0]).frame
        let minH: CGFloat = 36
        let next: NSRect
        if edge == .bottom {
            var minY = anchor.minY + dy
            var h = anchor.maxY - minY
            if h < minH { h = minH; minY = anchor.maxY - h }
            if minY < scr.minY { minY = scr.minY; h = max(minH, anchor.maxY - minY) }
            next = NSRect(x: anchor.minX, y: minY, width: anchor.width, height: min(anchor.maxY - minY, h))
        } else {
            var maxY = anchor.maxY + dy
            var h = maxY - anchor.minY
            if h < minH { h = minH; maxY = anchor.minY + h }
            if maxY > scr.maxY { maxY = scr.maxY; h = max(minH, maxY - anchor.minY) }
            next = NSRect(x: anchor.minX, y: anchor.minY, width: anchor.width, height: maxY - anchor.minY)
        }
        regionAppKit = next
        let main = NSScreen.screens[0].frame
        regionCG = CGRect(x: next.minX, y: main.maxY - next.maxY, width: next.width, height: next.height)
        placeChrome()
    }

    func commitResize(edge: LongEdgeGrip.Edge) {
        resizing = false
        pendingScroll = false
        guard active, ready, let st = stitcher, let cur = captureRegion(regionCG) else { return }
        let old = resizeAnchor
        let new = regionAppKit
        let scale = CGFloat(cur.width) / max(new.width, 1)
        let topDelta = Int(((new.maxY - old.maxY) * scale).rounded())
        let bottomDelta = Int(((old.minY - new.minY) * scale).rounded())
        let changed = st.resize(to: cur, topDelta: topDelta, bottomDelta: bottomDelta)
        lastCapture = Date()
        hud?.update(cg: st.accumulatedImage(), segs: st.segs)
        dbg("long resize \(edge == .top ? "top" : "bottom") topDelta=\(topDelta) bottomDelta=\(bottomDelta) changed=\(changed) total=\(st.acc.w)x\(st.acc.h)")
    }

    func noteScroll(_ e: NSEvent) {
        guard active, ready, !resizing, stitcher != nil else { return }
        guard regionAppKit.insetBy(dx: -80, dy: -80).contains(NSEvent.mouseLocation) else { return }
        if e.scrollingDeltaY != 0 {
            pendingScroll = true
            lastScrollTime = Date()
            wheelPts += e.scrollingDeltaY
        }
    }

    func tick() {
        guard active, ready, !busy, !resizing, let st = stitcher else { return }
        let now = Date()
        // 滚动事件驱动；另外每 0.6s 兜底轮询一次（覆盖拖动滚动条的情况）
        let idle = now.timeIntervalSince(lastScrollTime)
        let poll = now.timeIntervalSince(lastCapture) >= 0.30
        guard pendingScroll || poll else { return }
        if now.timeIntervalSince(lastCapture) < 0.05 { return }
        busy = true
        defer { busy = false }
        lastCapture = now
        guard let cur = captureRegion(regionCG) else { return }
        let scale = CGFloat(cur.width) / max(regionAppKit.width, 1)
        let hint = Int(abs(wheelPts) * scale)
        let r = st.process(cur, hint: hint)
        if r.shift != nil { wheelPts = 0 }
        if r.changed {
            // HUD 预览贵（要重建整张长图），最多 4 次/秒；滚动停稳后补一次
            if now.timeIntervalSince(lastHudUpdate) > 0.25 || idle > 0.20 {
                hud?.update(cg: st.accumulatedImage(), segs: st.segs)
                lastHudUpdate = now
            }
            dbg("long seg shift=\(r.shift ?? 0) appended=\(r.appended) total=\(st.acc.w)x\(st.acc.h) [\(r.note)]")
        } else if pendingScroll && idle < 0.15 {
            dbg("long frame shift=\(r.shift.map(String.init) ?? "nil") [\(r.note)]")
        }
        if pendingScroll && idle > 0.30 {
            pendingScroll = false
            // 一次滚动会话结束后必须清零滚轮累计量，否则某次没认出来的大滚动会把后面的
            // hint 永久撑大，matchShift 一直判定「滚轮距离和图像不符」，长截屏就卡住不动了。
            wheelPts = 0
        }
    }

    func finish() {
        timer?.invalidate(); timer = nil
        if active && ready, let st = stitcher, let cur = captureRegion(regionCG) {
            let r = st.process(cur)
            if r.changed { dbg("long final append=\(r.appended) total=\(st.acc.w)x\(st.acc.h)") }
        }
        frameWindow?.orderOut(nil); frameWindow = nil
        topHandle?.orderOut(nil); topHandle = nil
        bottomHandle?.orderOut(nil); bottomHandle = nil
        hud?.orderOut(nil); hud = nil
        active = false
        ready = false
        busy = false
        resizing = false
        pendingScroll = false
        wheelPts = 0
        guard let st = stitcher else { return }
        stitcher = nil
        let img = st.accumulatedImage()
        let scale = max(1, CGFloat(img.width) / max(regionAppKit.width, 1))
        let ns = NSImage(cgImage: img, size: NSSize(width: CGFloat(img.width) / scale, height: CGFloat(img.height) / scale))
        NSPasteboard.general.clearContents()
        NSPasteboard.general.writeObjects([ns])
        AppActions.lastImage = ns
        if Pref.flag("history"), let d = pngData(ns) {
            try? d.write(to: URL(fileURLWithPath: historyDir()).appendingPathComponent("Long_\(timestampTag()).png"))
        }
        let host = NSScreen.screens.first { $0.frame.intersects(regionAppKit) } ?? NSScreen.main ?? NSScreen.screens[0]
        SnipSession.shared.edit(cgImage: img, on: host)
    }

    func cancel() {
        timer?.invalidate(); timer = nil
        frameWindow?.orderOut(nil); frameWindow = nil
        topHandle?.orderOut(nil); topHandle = nil
        bottomHandle?.orderOut(nil); bottomHandle = nil
        hud?.orderOut(nil); hud = nil
        active = false
        ready = false
        busy = false
        resizing = false
        stitcher = nil
        pendingScroll = false
        wheelPts = 0
    }
}
