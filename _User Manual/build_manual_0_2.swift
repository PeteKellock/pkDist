import AppKit
import CoreText
import PDFKit

// Build the editable manual from its Markdown, drawing diagrams and plots as
// Quartz vector paths and placing the supplied signal-flow PDF pages directly.
let root = URL(fileURLWithPath: FileManager.default.currentDirectoryPath)
let manualDir = root.appendingPathComponent("_User Manual")
let markdownURL = manualDir.appendingPathComponent("User Manual Draft 0.2.md")
let outputURL = manualDir.appendingPathComponent("User Manual Draft 0.2.pdf")
let sourceFiguresURL = manualDir.appendingPathComponent("pkDist-Signal-Flow-Figures.pdf")
let screenshotURL = root.appendingPathComponent("_Test Results/Screenshot 2026-11-14 at 17.37.58.png")
let pageSize = CGSize(width: 612, height: 792) // US Letter portrait for text pages.
let ink = CGColor(red: 0.10, green: 0.15, blue: 0.19, alpha: 1)
let muted = CGColor(red: 0.31, green: 0.38, blue: 0.43, alpha: 1)
let blue = CGColor(red: 0.12, green: 0.39, blue: 0.66, alpha: 1)
let pale = CGColor(red: 0.91, green: 0.95, blue: 0.98, alpha: 1)
let rule = CGColor(red: 0.67, green: 0.73, blue: 0.77, alpha: 1)
let white = CGColor(gray: 1, alpha: 1)

struct PageInfo {
    let page: PDFPage
    let sectionPage: Int
}

final class ManualRenderer {
    let pdf: CGContext
    var pageNo = 0
    var sectionPage = 0
    var y: CGFloat = 50
    var tocSectionPages: [String: Int]
    var tocRects: [(CGRect, String)] = []
    var chapterPages: [String: Int] = [:]
    var anchorPages: [String: Int] = [:]
    var pageLinks: [(Int, CGRect, String)] = []
    var chapterNames = [
        "1. Installation and Getting Started",
        "2. Reference Manual",
        "3. Tutorials",
        "4. Inner Workings"
    ]
    var pageIsLandscape = false

    init(context: CGContext, tocPages: [String: Int], anchors: [String: Int] = [:]) {
        pdf = context
        tocSectionPages = tocPages
        anchorPages = anchors
    }

    func beginPage(landscape: Bool = false, chapterStart: Bool = false) {
        pageIsLandscape = landscape
        let size = landscape ? CGSize(width: 792, height: 612) : pageSize
        pdf.beginPDFPage([kCGPDFContextMediaBox as String: CGRect(origin: .zero, size: size)] as CFDictionary)
        pageNo += 1
        sectionPage += 1
        y = chapterStart ? 54 : 48
        pdf.setFillColor(white)
        pdf.fill(CGRect(origin: .zero, size: size))
        line("pkDist USER MANUAL  /  DRAFT 0.2  /  78a483c", x: 44, top: 20, size: 8, bold: true, color: muted)
        line("VST3 build 2026-11-16 18:12:58", x: size.width - 210, top: 20, size: 8, color: muted)
        stroke(CGPoint(x: 44, y: size.height - 36), CGPoint(x: size.width - 44, y: size.height - 36), color: rule, width: 0.5)
    }

    func endPage() {
        let width = pageIsLandscape ? 792.0 : 612.0
        let height = pageIsLandscape ? 612.0 : 792.0
        stroke(CGPoint(x: 44, y: 34), CGPoint(x: width - 44, y: 34), color: rule, width: 0.5)
        line("pkDist  •  draft 0.2  •  source 78a483c", x: 44, top: height - 29, size: 7.5, color: muted)
        line("Page \(pageNo)", x: width - 82, top: height - 29, size: 7.5, color: muted)
        pdf.endPDFPage()
    }

    func newPage(landscape: Bool = false) {
        endPage(); beginPage(landscape: landscape)
    }

    func chapter(_ title: String) {
        if pageNo > 0 { endPage() }
        beginPage(chapterStart: true)
        chapterPages[title] = pageNo
        sectionPage = 1
        heading(title, level: 1)
    }

    func heading(_ text: String, level: Int) {
        let sizes: [CGFloat] = [25, 17, 12.5]
        let size = sizes[min(max(level - 1, 0), 2)]
        let before: CGFloat = level == 1 ? 12 : (level == 2 ? 13 : 9)
        let after: CGFloat = level == 1 ? 11 : 6
        ensureSpace(before + size * 1.8 + after + (level == 2 ? 165 : (level == 3 ? 90 : 0)))
        y += before
        let h = drawText(text, x: 48, top: y, width: 516, size: size, bold: true, color: level == 1 ? blue : ink)
        y += h + after
        if level == 1 { stroke(CGPoint(x: 48, y: pageSize.height - y + 2), CGPoint(x: 564, y: pageSize.height - y + 2), color: rule, width: 0.65) }
        if chapterNames.contains(text) { chapterPages[text] = pageNo }
        anchorPages[slug(text)] = pageNo
    }

    func paragraph(_ text: String, indent: CGFloat = 0, size: CGFloat = 9.6, color: CGColor = ink, leading: CGFloat = 1.27) {
        let attr = inlineAttributed(text, size: size, baseColor: color, leading: leading)
        let links = extractLinks(text)
        let width = 516 - indent
        var start = 0
        while start < attr.length {
            let remaining = NSAttributedString(attributedString: attr.attributedSubstring(from: NSRange(location: start, length: attr.length - start)))
            let setter = CTFramesetterCreateWithAttributedString(remaining as CFAttributedString)
            let proposed = CTFramesetterSuggestFrameSizeWithConstraints(setter, CFRange(location: 0, length: remaining.length), nil, CGSize(width: width, height: 10000), nil)
            let blockHeight = max(12, proposed.height + 2)
            let freeHeight = pageHeight - y - 46
            // Keep ordinary paragraphs together instead of leaving a final line
            // stranded on a nearly empty page. Only very long blocks may split.
            if blockHeight > freeHeight && blockHeight < pageHeight - 120 && y > 60 {
                newPage(landscape: pageIsLandscape)
            } else if y + min(blockHeight, 650) > pageHeight - 46 {
                newPage(landscape: pageIsLandscape)
            }
            let available = pageHeight - y - 46
            let paragraphTop = y
            let rect = CGRect(x: 48 + indent, y: pageHeight - y - available, width: width, height: available)
            let path = CGPath(rect: rect, transform: nil)
            let frame = CTFramesetterCreateFrame(setter, CFRange(location: 0, length: remaining.length), path, nil)
            pdf.saveGState(); pdf.textMatrix = .identity; CTFrameDraw(frame, pdf); pdf.restoreGState()
            let visible = CTFrameGetVisibleStringRange(frame)
            if visible.length == 0 { newPage(landscape: pageIsLandscape); continue }
            let usedHeight = CTFramesetterSuggestFrameSizeWithConstraints(setter, CFRange(location: 0, length: visible.length), nil, CGSize(width: width, height: available), nil).height
            if !links.isEmpty {
                let hitBox = CGRect(x: 48 + indent, y: pageHeight - paragraphTop - usedHeight, width: width, height: usedHeight)
                for (_, target) in links { pageLinks.append((pageNo, hitBox, target)) }
            }
            y += max(13, usedHeight + 2)
            start += visible.length
            if start < attr.length { newPage(landscape: pageIsLandscape) }
        }
        y += 4
    }

    func bullet(_ text: String, depth: Int = 0) {
        paragraph("•  " + text, indent: CGFloat(depth * 12), size: 9.35, leading: 1.22)
    }

    func ensureSpace(_ amount: CGFloat) {
        if y + amount > pageHeight - 44 { newPage(landscape: pageIsLandscape) }
    }

    var pageHeight: CGFloat { pageIsLandscape ? 612 : 792 }

    func line(_ text: String, x: CGFloat, top: CGFloat, size: CGFloat, bold: Bool = false, color: CGColor = ink) {
        let f = CTFontCreateWithName((bold ? "Helvetica-Bold" : "Helvetica") as CFString, size, nil)
        let attrs: [NSAttributedString.Key: Any] = [kCTFontAttributeName as NSAttributedString.Key: f,
                                                     kCTForegroundColorAttributeName as NSAttributedString.Key: color]
        let l = CTLineCreateWithAttributedString(NSAttributedString(string: text, attributes: attrs) as CFAttributedString)
        pdf.saveGState(); pdf.textMatrix = .identity
        pdf.textPosition = CGPoint(x: x, y: pageHeight - top - size)
        CTLineDraw(l, pdf); pdf.restoreGState()
    }

    func centeredLine(_ text: String, centerX: CGFloat, top: CGFloat, size: CGFloat,
                      bold: Bool = false, color: CGColor = ink) {
        let font = CTFontCreateWithName((bold ? "Helvetica-Bold" : "Helvetica") as CFString, size, nil)
        let attributes: [NSAttributedString.Key: Any] = [
            kCTFontAttributeName as NSAttributedString.Key: font,
            kCTForegroundColorAttributeName as NSAttributedString.Key: color
        ]
        let ctLine = CTLineCreateWithAttributedString(NSAttributedString(string: text,
                                                                          attributes: attributes) as CFAttributedString)
        let width = CGFloat(CTLineGetTypographicBounds(ctLine, nil, nil, nil))
        line(text, x: centerX - width / 2, top: top, size: size, bold: bold, color: color)
    }

    @discardableResult func drawText(_ text: String, x: CGFloat, top: CGFloat, width: CGFloat, size: CGFloat, bold: Bool = false, color: CGColor = ink) -> CGFloat {
        let a = inlineAttributed(text, size: size, baseColor: color, bold: bold, leading: 1.18)
        let setter = CTFramesetterCreateWithAttributedString(a as CFAttributedString)
        let fit = CTFramesetterSuggestFrameSizeWithConstraints(setter, CFRange(location: 0, length: a.length), nil, CGSize(width: width, height: 200), nil)
        let rect = CGRect(x: x, y: pageHeight - top - fit.height, width: width, height: fit.height + 1)
        pdf.saveGState(); pdf.textMatrix = .identity
        CTFrameDraw(CTFramesetterCreateFrame(setter, CFRange(location: 0, length: a.length), CGPath(rect: rect, transform: nil), nil), pdf)
        pdf.restoreGState()
        return fit.height
    }

    func inlineAttributed(_ text: String, size: CGFloat, baseColor: CGColor, bold: Bool = false, leading: CGFloat) -> NSAttributedString {
        let baseFont = CTFontCreateWithName((bold ? "Helvetica-Bold" : "Helvetica") as CFString, size, nil)
        let result = NSMutableAttributedString(string: text, attributes: [
            kCTFontAttributeName as NSAttributedString.Key: baseFont,
            kCTForegroundColorAttributeName as NSAttributedString.Key: baseColor
        ])
        var spacing = CGFloat(size * (leading - 1))
        let style = withUnsafePointer(to: &spacing) { pointer in
            CTParagraphStyleCreate([CTParagraphStyleSetting(spec: .lineSpacingAdjustment,
                valueSize: MemoryLayout<CGFloat>.size, value: UnsafeRawPointer(pointer))], 1)
        }
        result.addAttribute(kCTParagraphStyleAttributeName as NSAttributedString.Key, value: style, range: NSRange(location: 0, length: result.length))
        applyPattern("\\*\\*(.+?)\\*\\*", to: result, fontName: "Helvetica-Bold", size: size)
        applyPattern("`([^`]+)`", to: result, fontName: "Menlo", size: size * 0.92)
        applyMarkdownLinks(result)
        return result
    }

    func extractLinks(_ text: String) -> [(String, String)] {
        guard let regex = try? NSRegularExpression(pattern: "\\[([^\\]]+)\\]\\(([^)]+)\\)") else { return [] }
        let ns = text as NSString
        return regex.matches(in: text, range: NSRange(location: 0, length: ns.length)).compactMap {
            guard $0.numberOfRanges == 3 else { return nil }
            return (ns.substring(with: $0.range(at: 1)), ns.substring(with: $0.range(at: 2)))
        }
    }

    func applyMarkdownLinks(_ text: NSMutableAttributedString) {
        guard let regex = try? NSRegularExpression(pattern: "\\[([^\\]]+)\\]\\(([^)]+)\\)") else { return }
        let str = text.string
        for match in regex.matches(in: str, range: NSRange(location: 0, length: (str as NSString).length)).reversed() {
            let ns = str as NSString
            let title = ns.substring(with: match.range(at: 1))
            let replacement = NSAttributedString(string: title, attributes: [
                kCTFontAttributeName as NSAttributedString.Key: CTFontCreateWithName("Helvetica" as CFString, 9.6, nil),
                kCTForegroundColorAttributeName as NSAttributedString.Key: blue,
                NSAttributedString.Key.underlineStyle: NSUnderlineStyle.single.rawValue
            ])
            text.replaceCharacters(in: match.range(at: 0), with: replacement)
        }
    }

    func slug(_ title: String) -> String {
        let lower = title.lowercased()
        let filtered = lower.map { $0.isLetter || $0.isNumber || $0 == " " || $0 == "-" ? $0 : " " }
        return String(filtered).split(whereSeparator: { $0.isWhitespace || $0 == "-" }).joined(separator: "-")
    }

    func applyPattern(_ pattern: String, to text: NSMutableAttributedString, fontName: String, size: CGFloat) {
        guard let regex = try? NSRegularExpression(pattern: pattern) else { return }
        let str = text.string
        for match in regex.matches(in: str, range: NSRange(location: 0, length: (str as NSString).length)).reversed() {
            guard match.numberOfRanges > 1, let r = Range(match.range(at: 1), in: str) else { continue }
            let inner = String(str[r])
            let whole = match.range(at: 0)
            let replacement = NSAttributedString(string: inner, attributes: [
                kCTFontAttributeName as NSAttributedString.Key: CTFontCreateWithName(fontName as CFString, size, nil),
                kCTForegroundColorAttributeName as NSAttributedString.Key: ink
            ])
            text.replaceCharacters(in: whole, with: replacement)
        }
    }

    func stroke(_ a: CGPoint, _ b: CGPoint, color: CGColor, width: CGFloat) {
        pdf.saveGState(); pdf.setStrokeColor(color); pdf.setLineWidth(width); pdf.move(to: a); pdf.addLine(to: b); pdf.strokePath(); pdf.restoreGState()
    }

    func roundedRect(_ rect: CGRect, radius: CGFloat = 7, fill: CGColor, border: CGColor = rule) {
        let r = CGRect(x: rect.minX, y: pageHeight - rect.maxY, width: rect.width, height: rect.height)
        pdf.saveGState(); pdf.setFillColor(fill); pdf.setStrokeColor(border); pdf.setLineWidth(0.8)
        pdf.addPath(CGPath(roundedRect: r, cornerWidth: radius, cornerHeight: radius, transform: nil)); pdf.drawPath(using: .fillStroke); pdf.restoreGState()
    }

    func drawMarker(_ marker: String) {
        switch marker {
        case "{{FLOW_FIGURES}}": insertSourceFigures()
        case "{{GUI_OVERVIEW}}": drawScreenshot()
        case "{{SINUSOID_PLOTS}}": drawSinusoidPlots()
        case "{{CONTROL_FLOW}}": drawControlFlow()
        case "{{PAGE_BREAK}}": endPage(); beginPage()
        default: break
        }
    }

    func insertSourceFigures() {
        guard let src = CGPDFDocument(sourceFiguresURL as CFURL) else { paragraph("[Could not open supplied signal-flow figures.]", color: muted); return }
        endPage()
        for i in 1...min(src.numberOfPages, 2) {
            beginPage()
            if let p = src.page(at: i) {
                let box = p.getBoxRect(.mediaBox)
                let scale = min(516 / box.width, 696 / box.height)
                let w = box.width * scale, h = box.height * scale
                let origin = CGPoint(x: (612 - w) / 2, y: (792 - h) / 2)
                pdf.saveGState()
                pdf.translateBy(x: origin.x, y: origin.y)
                pdf.scaleBy(x: scale, y: scale)
                pdf.drawPDFPage(p) // Native PDF drawing preserves vector paths and type.
                pdf.restoreGState()
                if i == 1 { drawFigure1aFinalOutputGain() }
            }
            endPage()
        }
        beginPage()
    }

    func drawFigure1aFinalOutputGain() {
        // Cover only the original endpoint and source footer, then redraw these
        // elements as vector paths and text. The rest of the supplied diagram
        // remains embedded as native PDF vectors.
        let endpoint = CGRect(x: 128, y: 606, width: 180, height: 90)
        let endpointRect = CGRect(x: endpoint.minX,
                                  y: pageHeight - endpoint.maxY,
                                  width: endpoint.width,
                                  height: endpoint.height)
        pdf.saveGState()
        pdf.setFillColor(white)
        pdf.fill(endpointRect)
        let footer = CGRect(x: 52, y: pageHeight - 761, width: 510, height: 69)
        pdf.fill(footer)
        pdf.restoreGState()

        func box(_ x: CGFloat, _ top: CGFloat, _ width: CGFloat, _ title: String) {
            roundedRect(CGRect(x: x, y: top, width: width, height: 22), radius: 5,
                        fill: pale, border: rule)
            centeredLine(title, centerX: x + width / 2, top: top + 6.5,
                         size: 7.2, bold: true, color: ink)
        }

        func arrow(_ from: CGPoint, _ to: CGPoint) {
            let a = CGPoint(x: from.x, y: pageHeight - from.y)
            let b = CGPoint(x: to.x, y: pageHeight - to.y)
            pdf.saveGState()
            pdf.setStrokeColor(muted)
            pdf.setFillColor(muted)
            pdf.setLineWidth(0.8)
            pdf.move(to: a); pdf.addLine(to: b); pdf.strokePath()
            let down = to.y >= from.y
            let tip = b
            let sign: CGFloat = down ? 1 : -1
            pdf.move(to: tip)
            pdf.addLine(to: CGPoint(x: tip.x - 3.1, y: tip.y + sign * 5))
            pdf.addLine(to: CGPoint(x: tip.x + 3.1, y: tip.y + sign * 5))
            pdf.closePath(); pdf.fillPath()
            pdf.restoreGState()
        }

        let centerX: CGFloat = 218
        // The wet signal enters from the DC-removal block above. The dry path
        // approaches the blend from the right, as in the supplied figure.
        arrow(CGPoint(x: centerX, y: 584), CGPoint(x: centerX, y: 606))
        stroke(CGPoint(x: centerX + 65, y: pageHeight - 617),
               CGPoint(x: 436, y: pageHeight - 617), color: muted, width: 0.8)
        pdf.saveGState()
        pdf.setFillColor(muted)
        pdf.move(to: CGPoint(x: centerX + 65, y: pageHeight - 617))
        pdf.addLine(to: CGPoint(x: centerX + 70, y: pageHeight - 614))
        pdf.addLine(to: CGPoint(x: centerX + 70, y: pageHeight - 620))
        pdf.closePath(); pdf.fillPath(); pdf.restoreGState()

        box(centerX - 65, 606, 130, "Final Dry/Wet blend")
        arrow(CGPoint(x: centerX, y: 628), CGPoint(x: centerX, y: 638))
        box(centerX - 78, 638, 156, "Smoothed final output gain")
        arrow(CGPoint(x: centerX, y: 660), CGPoint(x: centerX, y: 670))
        box(centerX - 49, 670, 98, "Audio output")
        line("Source: Git 78a483c  |  VST3 build 2026-11-16 18:12:58",
             x: 83, top: 738, size: 7.2, color: muted)
    }

    func drawScreenshot() {
        guard let image = NSImage(contentsOf: screenshotURL), let cg = image.cgImage(forProposedRect: nil, context: nil, hints: nil) else {
            paragraph("[GUI screenshot unavailable]", color: muted); return
        }
        let maxW: CGFloat = 516, maxH: CGFloat = 295
        let s = min(maxW / CGFloat(cg.width), maxH / CGFloat(cg.height))
        let w = CGFloat(cg.width) * s, h = CGFloat(cg.height) * s
        ensureSpace(h + 60)
        let x = (612 - w) / 2, top = y
        let r = CGRect(x: x, y: 792 - top - h, width: w, height: h)
        pdf.saveGState(); pdf.interpolationQuality = .high; pdf.draw(cg, in: r); pdf.restoreGState()
        // Numbered callouts stay readable at normal PDF zoom and do not obscure labels.
        let points: [(CGFloat, CGFloat, String)] = [
            (0.20, 0.30, "1"), (0.76, 0.18, "2"), (0.49, 0.53, "3"), (0.29, 0.82, "4"), (0.75, 0.82, "5")
        ]
        for (fx, fy, label) in points {
            let cx = x + fx * w, cy = top + fy * h
            pdf.saveGState(); pdf.setFillColor(blue); pdf.fillEllipse(in: CGRect(x: cx - 9, y: 792 - cy - 9, width: 18, height: 18)); pdf.restoreGState()
            line(label, x: cx - 2.6, top: cy - 5.7, size: 9, bold: true, color: white)
        }
        y += h + 5
        paragraph("Annotated orientation capture. Callouts: 1 stage panels; 2 Plugin On and build header; 3 global options, Stage Order, Level Independence and preset buttons; 4 Transfer Curve; 5 Sine Response. The visible build timestamp is 2026-11-14 17:19:25, earlier than the documented 22:28:16 build. The capture is for orientation only; replace it with a screenshot from the pinned build before publication.", size: 8.5, color: muted)
    }

    func drawSinusoidPlots() {
        endPage(); beginPage()
        line("Tutorial 2  |  Code-derived Transfer Curve responses", x: 48, top: 48, size: 17, bold: true, color: blue)
        line("C = 2 cycles  •  Depth = 0.65  •  Phase = 0°  •  Depth Scaling = 0", x: 48, top: 76, size: 9, color: ink)
        line("Identical axes: input amplitude x = −1…+1; output y = −1.7…+1.7.", x: 48, top: 92, size: 8, color: muted)
        let panelW: CGFloat = 516, panelH: CGFloat = 160
        let starts: [(CGFloat, String)] = [(-1, "Freq Scaling −1"), (0, "Freq Scaling 0"), (1, "Freq Scaling +1")]
        for (i, item) in starts.enumerated() { drawPlotPanel(x: 48, top: 120 + CGFloat(i) * 171, width: panelW, height: panelH, scaling: item.0, title: item.1) }
        paragraphOnPage("The plotted output is x plus the sinusoidal contribution. The +1 setting places about 1½ cycles in the left half and ½ in the right; −1 reverses them; zero places one in each half. The shaded band marks the external 0.5-peak sine’s range; the dotted line is y=x. These curves are calculated from the source formula, not captured from Max. Sine Response uses a different, full-scale two-cycle test input over time.", x: 48, top: 650, width: 516, size: 8.1)
        endPage(); beginPage()
    }

    func paragraphOnPage(_ text: String, x: CGFloat, top: CGFloat, width: CGFloat, size: CGFloat) {
        _ = drawText(text, x: x, top: top, width: width, size: size, color: ink)
    }

    func drawPlotPanel(x: CGFloat, top: CGFloat, width: CGFloat, height: CGFloat, scaling s: Double, title: String) {
        let box = CGRect(x: x, y: top, width: width, height: height)
        roundedRect(box, radius: 5, fill: pale)
        line(title, x: x + 8, top: top + 8, size: 10, bold: true)
        let plotTop = top + 31
        let plotHeight = height - 51
        let plot = CGRect(x: x + 34, y: plotTop, width: width - 48, height: plotHeight)
        let xmap: (Double) -> CGFloat = { plot.minX + CGFloat(($0 + 1) / 2) * plot.width }
        let ymin = -1.7, ymax = 1.7
        let ymap: (Double) -> CGFloat = { topValue in self.pageHeight - (plotTop + plotHeight - CGFloat((topValue - ymin) / (ymax - ymin)) * plotHeight) }
        let shadeTop = plotTop
        let shade = CGRect(x: xmap(-0.5), y: pageHeight - shadeTop - plotHeight, width: xmap(0.5) - xmap(-0.5), height: plotHeight)
        pdf.saveGState(); pdf.setFillColor(CGColor(red: 0.73, green: 0.83, blue: 0.90, alpha: 0.55)); pdf.fill(shade); pdf.restoreGState()
        for tick in [-1.0, -0.5, 0.0, 0.5, 1.0] {
            stroke(CGPoint(x: xmap(tick), y: pageHeight - plotTop), CGPoint(x: xmap(tick), y: pageHeight - plotTop - plotHeight), color: CGColor(gray: 0.82, alpha: 1), width: 0.35)
            line(String(format: "%.1f", tick), x: xmap(tick) - 10, top: plotTop + plotHeight + 3, size: 7.0, color: muted)
        }
        for tick in [-1.5, -1.0, -0.5, 0.0, 0.5, 1.0, 1.5] {
            stroke(CGPoint(x: plot.minX, y: ymap(tick)), CGPoint(x: plot.maxX, y: ymap(tick)), color: CGColor(gray: 0.82, alpha: 1), width: 0.35)
            line(String(format: "%.1f", tick), x: x + 2, top: pageHeight - ymap(tick) - 4, size: 6.8, color: muted)
        }
        line("y", x: x + 12, top: plotTop - 10, size: 6.5, bold: true, color: muted)
        // Subtle identity guide and the computed nonlinear response.
        pdf.saveGState(); pdf.setStrokeColor(CGColor(gray: 0.52, alpha: 1)); pdf.setLineWidth(0.65); pdf.setLineDash(phase: 0, lengths: [2, 2])
        pdf.move(to: CGPoint(x: xmap(-1), y: ymap(-1))); pdf.addLine(to: CGPoint(x: xmap(1), y: ymap(1))); pdf.strokePath(); pdf.restoreGState()
        pdf.saveGState(); pdf.setStrokeColor(blue); pdf.setLineWidth(1.45)
        let depth = 0.65, cycles = 2.0
        for i in 0...400 {
            let input = -1.0 + 2.0 * Double(i) / 400.0
            let u = min(1, max(-1, input))
            let warped = u - s * u * u / 2 + (input - u) * (1 - s * u)
            let value = input + depth * sin(Double.pi * cycles * warped)
            let p = CGPoint(x: xmap(input), y: ymap(value))
            if i == 0 { pdf.move(to: p) } else { pdf.addLine(to: p) }
        }
        pdf.strokePath(); pdf.restoreGState()
        pdf.saveGState(); pdf.setStrokeColor(ink); pdf.setLineWidth(0.6); pdf.stroke(CGRect(x: plot.minX, y: pageHeight - plotTop - plotHeight, width: plot.width, height: plotHeight)); pdf.restoreGState()
        line("input amplitude x", x: x + 34, top: top + height - 16, size: 6.6, color: muted)
        line("y = x", x: x + width - 34, top: top + 23, size: 6.1, color: muted)
    }

    func drawControlFlow() {
        endPage(); beginPage()
        line("Inner Workings  |  Control and state flow", x: 48, top: 45, size: 17, bold: true, color: blue)
        line("Follow downward from a control change to the block processor. The paths stay separate until processBlock().",
             x: 48, top: 70, size: 8.3, color: muted)

        // Distinct line patterns retain their meaning in grayscale print.
        stroke(CGPoint(x: 54, y: pageHeight - 92), CGPoint(x: 79, y: pageHeight - 92), color: blue, width: 1.2)
        line("solid: current parameter values", x: 85, top: 86, size: 7.2, color: muted)
        pdf.saveGState(); pdf.setStrokeColor(blue); pdf.setLineWidth(1.1); pdf.setLineDash(phase: 0, lengths: [4, 3])
        pdf.move(to: CGPoint(x: 245, y: pageHeight - 92)); pdf.addLine(to: CGPoint(x: 270, y: pageHeight - 92)); pdf.strokePath(); pdf.restoreGState()
        line("dashed: worker request / prepared curve", x: 276, top: 86, size: 7.2, color: muted)
        pdf.saveGState(); pdf.setStrokeColor(muted); pdf.setLineWidth(1.1); pdf.setLineDash(phase: 0, lengths: [1.5, 2.5])
        pdf.move(to: CGPoint(x: 448, y: pageHeight - 92)); pdf.addLine(to: CGPoint(x: 473, y: pageHeight - 92)); pdf.strokePath(); pdf.restoreGState()
        line("dotted: separate RMS result", x: 479, top: 86, size: 7.2, color: muted)

        func box(_ x: CGFloat, _ top: CGFloat, _ width: CGFloat, _ height: CGFloat,
                 _ title: String, _ detail: String) {
            roundedRect(CGRect(x: x, y: top, width: width, height: height), radius: 8, fill: pale)
            centeredLine(title, centerX: x + width / 2, top: top + 10, size: 10.2, bold: true, color: blue)
            centeredLine(detail, centerX: x + width / 2, top: top + 29, size: 7.3, color: ink)
        }
        func route(_ points: [CGPoint], pattern: Int) {
            pdf.saveGState(); pdf.setStrokeColor(pattern == 2 ? muted : blue); pdf.setFillColor(pattern == 2 ? muted : blue)
            pdf.setLineWidth(1.15)
            if pattern == 1 { pdf.setLineDash(phase: 0, lengths: [4, 3]) }
            if pattern == 2 { pdf.setLineDash(phase: 0, lengths: [1.5, 2.5]) }
            guard let first = points.first, let last = points.last else { pdf.restoreGState(); return }
            pdf.move(to: CGPoint(x: first.x, y: pageHeight - first.y))
            for point in points.dropFirst() { pdf.addLine(to: CGPoint(x: point.x, y: pageHeight - point.y)) }
            pdf.strokePath()
            let previous = points[points.count - 2]
            let angle = atan2(last.y - previous.y, last.x - previous.x), length: CGFloat = 6
            let tip = CGPoint(x: last.x, y: pageHeight - last.y)
            pdf.move(to: tip)
            pdf.addLine(to: CGPoint(x: last.x - length * cos(angle - .pi / 6),
                                    y: pageHeight - (last.y - length * sin(angle - .pi / 6))))
            pdf.addLine(to: CGPoint(x: last.x - length * cos(angle + .pi / 6),
                                    y: pageHeight - (last.y - length * sin(angle + .pi / 6))))
            pdf.closePath(); pdf.fillPath(); pdf.restoreGState()
        }

        // The host/editor share registered APVTS parameters. The processor
        // samples their atomic native values directly for every audio block.
        box(84, 108, 444, 48, "Host / Editor", "GUI attachments and host automation change APVTS parameters")
        box(84, 190, 444, 48, "APVTS + processor bookkeeping", "Current values, custom Linear state, and update generations")
        route([CGPoint(x: 306, y: 156), CGPoint(x: 306, y: 190)], pattern: 0)
        centeredLine("parameter notification", centerX: 385, top: 166, size: 6.9, color: muted)

        box(58, 274, 236, 52, "Current parameter values", "Atomic native values sampled by processBlock()")
        box(318, 274, 236, 52, "Worker request mailbox", "Versioned curve and reference-settings snapshot")
        route([CGPoint(x: 306, y: 238), CGPoint(x: 306, y: 254), CGPoint(x: 176, y: 254), CGPoint(x: 176, y: 274)], pattern: 0)
        route([CGPoint(x: 306, y: 238), CGPoint(x: 306, y: 254), CGPoint(x: 436, y: 254), CGPoint(x: 436, y: 274)], pattern: 1)
        centeredLine("block reads", centerX: 116, top: 256, size: 6.8, color: muted)
        centeredLine("published request", centerX: 493, top: 256, size: 6.8, color: muted)

        box(196, 366, 220, 50, "Processor worker", "Prepares curve maps; renders RMS reference if enabled")
        route([CGPoint(x: 436, y: 326), CGPoint(x: 436, y: 346), CGPoint(x: 306, y: 346), CGPoint(x: 306, y: 366)], pattern: 1)
        centeredLine("polls and coalesces", centerX: 385, top: 337, size: 6.8, color: muted)

        box(58, 448, 236, 54, "Prepared-curve mailbox", "Source curve + affine maps + curve generation")
        box(318, 448, 236, 54, "RMS result atomics", "Computed gain + computed generation, published separately")
        route([CGPoint(x: 306, y: 416), CGPoint(x: 306, y: 432), CGPoint(x: 176, y: 432), CGPoint(x: 176, y: 448)], pattern: 1)
        route([CGPoint(x: 306, y: 416), CGPoint(x: 306, y: 432), CGPoint(x: 436, y: 432), CGPoint(x: 436, y: 448)], pattern: 2)
        centeredLine("curve snapshot", centerX: 220, top: 434, size: 6.8, color: muted)
        centeredLine("gain and sequence", centerX: 490, top: 434, size: 6.8, color: muted)

        box(84, 548, 444, 52, "Audio callback: processBlock()", "Selects a safe curve and matching RMS gain; builds block targets")
        // Current APVTS values bypass worker latency. The two worker products
        // enter separately so the diagram does not imply one atomic publication.
        route([CGPoint(x: 58, y: 300), CGPoint(x: 48, y: 300), CGPoint(x: 48, y: 574), CGPoint(x: 84, y: 574)], pattern: 0)
        route([CGPoint(x: 176, y: 502), CGPoint(x: 176, y: 548)], pattern: 1)
        route([CGPoint(x: 436, y: 502), CGPoint(x: 436, y: 548)], pattern: 2)
        centeredLine("current values each block", centerX: 112, top: 402, size: 6.5, color: muted)
        box(122, 624, 368, 46, "PkDistDspKernel::process()", "Runs the selected signal path and applies final output gain")
        route([CGPoint(x: 306, y: 600), CGPoint(x: 306, y: 624)], pattern: 0)

        roundedRect(CGRect(x: 58, y: 690, width: 496, height: 46), radius: 6,
                    fill: CGColor(red: 0.95, green: 0.96, blue: 0.96, alpha: 1))
        centeredLine("Randomize All Stages / successful Load Preset", centerX: 306, top: 697,
                     size: 8.2, bold: true, color: blue)
        centeredLine("20 ms fade down → install only when ready at silence → wait for ramps → 20 ms fade up",
                     centerX: 306, top: 714, size: 7.4, color: ink)
        endPage(); beginPage()
    }

    func arrow(_ pts: [CGPoint], dashed: Bool = false, label: String) {
        guard let a = pts.first, let b = pts.last else { return }
        pdf.saveGState(); pdf.setStrokeColor(dashed ? muted : blue); pdf.setFillColor(dashed ? muted : blue); pdf.setLineWidth(1.2)
        if dashed { pdf.setLineDash(phase: 0, lengths: [4, 3]) }
        pdf.move(to: CGPoint(x: a.x, y: pageHeight - a.y)); pdf.addLine(to: CGPoint(x: b.x, y: pageHeight - b.y)); pdf.strokePath()
        let angle = atan2(b.y - a.y, b.x - a.x), len: CGFloat = 6
        let tip = CGPoint(x: b.x, y: pageHeight - b.y)
        pdf.move(to: tip); pdf.addLine(to: CGPoint(x: b.x - len * cos(angle - .pi/6), y: pageHeight - (b.y - len * sin(angle - .pi/6))))
        pdf.addLine(to: CGPoint(x: b.x - len * cos(angle + .pi/6), y: pageHeight - (b.y - len * sin(angle + .pi/6)))); pdf.closePath(); pdf.fillPath(); pdf.restoreGState()
        let isVertical = abs(a.x - b.x) < 1
        line(label, x: isVertical ? b.x + 12 : (a.x + b.x) / 2 - 38,
             top: isVertical ? min(a.y, b.y) + 11 : min(a.y, b.y) + 45,
             size: 7, color: muted)
    }

    func tableOfContents(_ pages: [String: Int]) {
        beginPage()
        line("pkDist", x: 48, top: 86, size: 34, bold: true, color: blue)
        line("USER MANUAL  /  DRAFT 0.2", x: 49, top: 128, size: 11, bold: true, color: muted)
        paragraph("Transfer-curve distortion: first-use guide, control reference, practical tutorials, and a source-linked tour of the JUCE implementation.", size: 11)
        y = 224
        heading("Contents", level: 2)
        let items: [(String, Int)] = [
            (chapterNames[0], 0), ("The two linked signal-flow figures", 1), ("Five-minute first session", 1),
            (chapterNames[1], 0), ("Linear", 1), ("Sinusoid", 1), ("Stage Order", 1),
            ("Level Independence", 1), ("Presets: Save Preset and Load Preset", 1),
            ("Host automation and parameter names", 1), ("Graphs and diagnostic readouts", 1),
            (chapterNames[2], 0), ("Tutorial 1: Linear shaping and repeatable random curves", 1),
            ("Tutorial 2: Sinusoid cycle redistribution", 1),
            ("Tutorial 3: Stage Order changes the interaction", 1),
            ("Tutorial 4: Level Independence and RMS compensation", 1),
            (chapterNames[3], 0), ("4.1 What Max loads", 1), ("4.2 The main pkDist objects", 1),
            ("4.3 Follow one audio block", 1), ("4.4 Follow one control change", 1),
            ("4.5 Thread boundaries, publication, and generations", 1),
            ("4.6 State restoration and graph generation", 1), ("4.7 Source-reading route", 1)
        ]
        for (title, level) in items {
            let top = y
            let page = pages[title] ?? anchorPages[slug(title)] ?? 0
            line(title, x: level == 0 ? 54 : 70, top: top,
                 size: level == 0 ? 10.2 : 8.2, bold: level == 0, color: level == 0 ? blue : ink)
            let pageText = "\(page)"
            line(pageText, x: 544, top: top, size: level == 0 ? 9.5 : 8.2, bold: level == 0, color: ink)
            stroke(CGPoint(x: level == 0 ? 54 : 70, y: pageHeight - top - 13),
                   CGPoint(x: 556, y: pageHeight - top - 13), color: rule, width: 0.35)
            tocRects.append((CGRect(x: 50, y: pageHeight - top - 15, width: 510, height: 18), title))
            y += level == 0 ? 21 : 16
        }
        y += 8
        paragraph("Source: Git commit `78a483caf08410df241c718678fd7463de459ab9`. Documented artifact: Apple Silicon ARM64 VST3, build identifier `2026-11-16 18:12:58`. Host checks still outstanding are in the separate Draft 0.1 review checklist.", size: 8.8)
    }

    func renderMarkdown(_ text: String) {
        var inContents = false
        var beforeFirstChapter = true
        let lines = text.components(separatedBy: .newlines)
        var lineIndex = 0
        while lineIndex < lines.count {
            let raw = lines[lineIndex]
            let s = raw.trimmingCharacters(in: .whitespacesAndNewlines)
            lineIndex += 1
            if beforeFirstChapter {
                if s.hasPrefix("# 1.") { beforeFirstChapter = false }
                else { continue }
            }
            if s.isEmpty { y += 3; continue }
            if s == "## Contents" { inContents = true; continue }
            if inContents && s.hasPrefix("- [") { continue }
            if inContents && s.hasPrefix("# 1.") { inContents = false }
            if s.hasPrefix("{{") && s.hasSuffix("}}") { drawMarker(s); continue }
            if s.hasPrefix("# ") {
                let title = String(s.dropFirst(2))
                if chapterNames.contains(title) { chapter(title) } else { heading(title, level: 1) }
                continue
            }
            if s.hasPrefix("### ") { heading(String(s.dropFirst(4)), level: 3); continue }
            if s.hasPrefix("## ") {
                let title = String(s.dropFirst(3))
                if title == "4.7 Source-reading route" && y > 90 { newPage() }
                heading(title, level: 2)
                continue
            }
            if s.hasPrefix("---") { y += 6; stroke(CGPoint(x: 48, y: pageHeight - y), CGPoint(x: 564, y: pageHeight - y), color: rule, width: 0.5); y += 8; continue }
            if s.hasPrefix("- ") { bullet(String(s.dropFirst(2))); continue }
            if s.hasPrefix("|"), s.hasSuffix("|") {
                var tableRows: [[String]] = []
                var current = s
                while current.hasPrefix("|"), current.hasSuffix("|") {
                    let columns = current.split(separator: "|", omittingEmptySubsequences: true)
                        .map { String($0).trimmingCharacters(in: .whitespaces) }
                    if !columns.allSatisfy({ $0.allSatisfy { $0 == "-" || $0 == ":" } })
                        && !columns.isEmpty { tableRows.append(columns) }
                    guard lineIndex < lines.count else { break }
                    current = lines[lineIndex].trimmingCharacters(in: .whitespacesAndNewlines)
                    if current.hasPrefix("|"), current.hasSuffix("|") { lineIndex += 1 }
                }
                if !tableRows.isEmpty { drawMarkdownTable(tableRows) }
                continue
            }
            paragraph(s)
        }
        endPage()
    }

    func drawMarkdownTable(_ rows: [[String]]) {
        let columnCount = rows.map(\.count).max() ?? 0
        guard columnCount > 0 else { return }
        let availableWidth: CGFloat = 516
        // Tutorial tables use two columns; allocating slightly more room to
        // their value/instruction column makes complete settings readable.
        let widths: [CGFloat] = columnCount == 2
            ? [availableWidth * 0.43, availableWidth * 0.57]
            : (columnCount == 4 ? [132, 62, 135, 187]
                                : Array(repeating: availableWidth / CGFloat(columnCount), count: columnCount))
        let fontSize: CGFloat = 8.4
        let padX: CGFloat = 7
        let padY: CGFloat = 5
        for (rowIndex, row) in rows.enumerated() {
            let cells = (0..<columnCount).map { $0 < row.count ? row[$0] : "" }
            let heights = cells.enumerated().map { index, text -> CGFloat in
                let width = widths[index] - 2 * padX
                let attributed = inlineAttributed(text, size: fontSize, baseColor: ink,
                                                  bold: rowIndex == 0, leading: 1.12)
                let setter = CTFramesetterCreateWithAttributedString(attributed as CFAttributedString)
                return CTFramesetterSuggestFrameSizeWithConstraints(setter,
                    CFRange(location: 0, length: attributed.length), nil,
                    CGSize(width: width, height: 500), nil).height
            }
            let rowHeight = max(22, (heights.max() ?? 10) + 2 * padY)
            ensureSpace(rowHeight + 5)
            let top = y
            let rowRect = CGRect(x: 48, y: pageHeight - top - rowHeight,
                                 width: availableWidth, height: rowHeight)
            pdf.saveGState()
            pdf.setFillColor(rowIndex == 0
                ? CGColor(red: 0.84, green: 0.90, blue: 0.94, alpha: 1)
                : (rowIndex.isMultiple(of: 2) ? pale : white))
            pdf.fill(rowRect)
            pdf.setStrokeColor(rule); pdf.setLineWidth(0.45); pdf.stroke(rowRect)
            pdf.restoreGState()
            var x: CGFloat = 48
            for index in 0..<columnCount {
                if index > 0 {
                    stroke(CGPoint(x: x, y: pageHeight - top),
                           CGPoint(x: x, y: pageHeight - top - rowHeight), color: rule, width: 0.4)
                }
                _ = drawText(cells[index], x: x + padX, top: top + padY,
                             width: widths[index] - 2 * padX,
                             size: fontSize, bold: rowIndex == 0, color: ink)
                x += widths[index]
            }
            y += rowHeight
        }
        y += 8
    }
}

func makeContext(_ url: URL) -> CGContext {
    var box = CGRect(origin: .zero, size: pageSize)
    guard let context = CGContext(url as CFURL, mediaBox: &box, [kCGPDFContextTitle as String: "pkDist User Manual", kCGPDFContextAuthor as String: "pkDist project"] as CFDictionary) else { fatalError("Could not create (url.path)") }
    return context
}

guard let source = try? String(contentsOf: markdownURL, encoding: .utf8) else { fatalError("Cannot read manuscript") }

// First pass records the page of each chapter; second pass prints those numbers
// in the contents page. The four chapter title lines occupy fixed-width rows.
let tempURL = URL(fileURLWithPath: NSTemporaryDirectory()).appendingPathComponent("pkdist-manual-pass1.pdf")
        let pass1 = ManualRenderer(context: makeContext(tempURL), tocPages: [:])
pass1.tableOfContents([:]); pass1.renderMarkdown(source); pass1.pdf.closePDF()
let chapterPages = pass1.chapterPages
let final = ManualRenderer(context: makeContext(outputURL), tocPages: chapterPages, anchors: pass1.anchorPages)
final.tableOfContents(chapterPages); final.renderMarkdown(source); final.pdf.closePDF()

// Add functional in-document chapter links to the table of contents.
if let doc = PDFDocument(url: outputURL), let tocPage = doc.page(at: 0) {
    for (rect, title) in final.tocRects {
        guard let pageIndex = final.chapterPages[title] ?? final.anchorPages[final.slug(title)],
              let target = doc.page(at: pageIndex - 1) else { continue }
        let annotation = PDFAnnotation(bounds: rect, forType: .link, withProperties: nil)
        annotation.action = PDFActionGoTo(destination: PDFDestination(page: target, at: CGPoint(x: 0, y: target.bounds(for: .mediaBox).height)))
        tocPage.addAnnotation(annotation)
    }
    for (pageIndex, rect, targetString) in final.pageLinks {
        guard let page = doc.page(at: pageIndex - 1) else { continue }
        let annotation = PDFAnnotation(bounds: rect, forType: .link, withProperties: nil)
        if targetString.hasPrefix("#"),
           let targetPageNumber = final.anchorPages[String(targetString.dropFirst())],
           let targetPage = doc.page(at: targetPageNumber - 1) {
            annotation.action = PDFActionGoTo(destination: PDFDestination(page: targetPage,
                at: CGPoint(x: 0, y: targetPage.bounds(for: .mediaBox).height)))
        } else if let url = URL(string: targetString), ["http", "https"].contains(url.scheme ?? "") {
            annotation.action = PDFActionURL(url: url)
        } else { continue }
        page.addAnnotation(annotation)
    }
    if !doc.write(to: outputURL) { fatalError("Could not finalize PDF navigation") }
    print("TOC links: \(final.tocRects.count); inline cross-references: \(final.pageLinks.count)")
}
if let doc = PDFDocument(url: outputURL) {
    print("PDF pages: \(doc.pageCount)")
    let previewDir = URL(fileURLWithPath: NSTemporaryDirectory()).appendingPathComponent("pkdist-manual-review", isDirectory: true)
    try? FileManager.default.createDirectory(at: previewDir, withIntermediateDirectories: true)
    var thumbs: [CGImage] = []
    for index in 0..<doc.pageCount {
        guard let page = doc.page(at: index) else { continue }
        let text = (page.string ?? "").replacingOccurrences(of: "\\n", with: " ")
        print(String(format: "Page %02d: %@", index + 1, String(text.prefix(115))))
        let thumb = page.thumbnail(of: CGSize(width: 1224, height: 1584), for: .mediaBox)
        if let cg = thumb.cgImage(forProposedRect: nil, context: nil, hints: nil) {
            thumbs.append(cg)
            let rep = NSBitmapImageRep(cgImage: cg)
            if let data = rep.representation(using: .png, properties: [:]) {
                try? data.write(to: previewDir.appendingPathComponent(String(format: "page-%02d.png", index + 1)))
            }
        }
    }
    // Contact sheets of eight pages make the full pagination easy to review.
    for batchStart in stride(from: 0, to: thumbs.count, by: 8) {
        let batch = Array(thumbs[batchStart..<min(batchStart + 8, thumbs.count)])
        let cellW = 270, cellH = 360, cols = 2
        let rows = (batch.count + cols - 1) / cols
        guard let bitmap = CGContext(data: nil, width: cols * cellW, height: rows * cellH, bitsPerComponent: 8, bytesPerRow: 0, space: CGColorSpaceCreateDeviceRGB(), bitmapInfo: CGImageAlphaInfo.premultipliedLast.rawValue) else { continue }
        bitmap.setFillColor(CGColor(gray: 0.82, alpha: 1)); bitmap.fill(CGRect(x: 0, y: 0, width: cols * cellW, height: rows * cellH))
        for (slot, image) in batch.enumerated() {
            let col = slot % cols, row = slot / cols
            let aspect = min(CGFloat(cellW - 16) / CGFloat(image.width), CGFloat(cellH - 16) / CGFloat(image.height))
            let w = CGFloat(image.width) * aspect, h = CGFloat(image.height) * aspect
            bitmap.draw(image, in: CGRect(x: CGFloat(col * cellW) + (CGFloat(cellW) - w) / 2,
                                          y: CGFloat((rows - 1 - row) * cellH) + (CGFloat(cellH) - h) / 2,
                                          width: w, height: h))
        }
        if let contact = bitmap.makeImage() {
            let rep = NSBitmapImageRep(cgImage: contact)
            if let data = rep.representation(using: .png, properties: [:]) {
                try? data.write(to: previewDir.appendingPathComponent(String(format: "contact-%02d.png", batchStart / 8 + 1)))
            }
        }
    }
    print("Rendered page previews: \(previewDir.path)")
}
print("Wrote \(outputURL.path)")
