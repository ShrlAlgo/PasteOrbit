import AppKit

// 窗口和图标使用 Finder 的逻辑坐标，背景图同时提供普通和 Retina 分辨率。
let output = URL(fileURLWithPath: "build/macos", isDirectory: true)
let width = 680
let height = 440
let layout: [String: Any] = [
    "title": "PasteOrbit",
    "format": "UDZO",
    "background": output.appendingPathComponent("install.png").path,
    "window": ["size": ["width": width, "height": height]],
    "icon-size": 104,
    "contents": [
        ["x": 170, "y": 156, "type": "file", "path": "build/macos/bin/Release/PasteOrbit.app"],
        ["x": 510, "y": 156, "type": "link", "path": "/Applications"]
    ]
]

func drawBackground(scale: Int) throws {
    guard let bitmap = NSBitmapImageRep(bitmapDataPlanes: nil, pixelsWide: width * scale,
        pixelsHigh: height * scale, bitsPerSample: 8, samplesPerPixel: 4, hasAlpha: true,
        isPlanar: false, colorSpaceName: .deviceRGB, bytesPerRow: 0, bitsPerPixel: 0),
        let context = NSGraphicsContext(bitmapImageRep: bitmap) else {
        throw CocoaError(.fileWriteUnknown)
    }
    NSGraphicsContext.saveGraphicsState()
    defer { NSGraphicsContext.restoreGraphicsState() }
    NSGraphicsContext.current = context
    context.cgContext.scaleBy(x: CGFloat(scale), y: CGFloat(scale))
    let w = CGFloat(width), h = CGFloat(height)
    let ink = NSColor(srgbRed: 0.09, green: 0.15, blue: 0.25, alpha: 1)
    let accent = NSColor(srgbRed: 0.10, green: 0.34, blue: 0.78, alpha: 1)
    let muted = NSColor(srgbRed: 0.28, green: 0.36, blue: 0.47, alpha: 1)

    // 以窗口顶部为基准定位文字，应用图标和文件名由 Finder 自行绘制。
    func label(_ text: String, _ top: CGFloat, _ size: CGFloat, _ weight: NSFont.Weight, _ color: NSColor) {
        let attributes: [NSAttributedString.Key: Any] = [
            .font: NSFont.systemFont(ofSize: size, weight: weight), .foregroundColor: color
        ]
        let bounds = (text as NSString).size(withAttributes: attributes)
        precondition(bounds.width <= w - 64, "DMG label too wide: \(text)")
        (text as NSString).draw(at: NSPoint(x: ((w - bounds.width) / 2).rounded(),
            y: h - top - bounds.height), withAttributes: attributes)
    }

    NSColor(srgbRed: 0.94, green: 0.96, blue: 0.99, alpha: 1).setFill()
    NSBezierPath(rect: NSRect(x: 0, y: 0, width: w, height: h)).fill()
    label("将 PasteOrbit 拖到右侧的「应用程序」文件夹", 26, 22, .semibold, ink)
    label("Drag PasteOrbit to Applications", 61, 15, .medium, muted)

    let arrow = NSBezierPath()
    arrow.move(to: NSPoint(x: 296, y: h - 156))
    arrow.line(to: NSPoint(x: 384, y: h - 156))
    arrow.move(to: NSPoint(x: 367, y: h - 139))
    arrow.line(to: NSPoint(x: 384, y: h - 156))
    arrow.line(to: NSPoint(x: 367, y: h - 173))
    arrow.lineWidth = 5
    arrow.lineCapStyle = .round
    arrow.lineJoinStyle = .round
    accent.setStroke()
    arrow.stroke()

    NSColor.white.setFill()
    NSBezierPath(roundedRect: NSRect(x: 24, y: 22, width: w - 48, height: 158),
                 xRadius: 16, yRadius: 16).fill()
    label("首次打开  /  First launch", 275, 16, .semibold, accent)
    label("从「应用程序」打开 PasteOrbit。若提示无法验证开发者，确认来源可信后，", 305, 14, .regular, ink)
    label("前往「系统设置」→「隐私与安全性」，点击「仍要打开」。", 328, 14, .medium, ink)
    label("Open PasteOrbit from Applications. If macOS cannot verify the developer,", 362, 13, .regular, muted)
    label("use System Settings → Privacy & Security → Open Anyway only if you trust the source.", 383, 13, .regular, muted)

    guard let png = bitmap.representation(using: .png, properties: [:]) else {
        throw CocoaError(.fileWriteUnknown)
    }
    let name = scale == 1 ? "install.png" : "install@2x.png"
    try png.write(to: output.appendingPathComponent(name))
}

try drawBackground(scale: 1)
try drawBackground(scale: 2)
try JSONSerialization.data(withJSONObject: layout).write(to: output.appendingPathComponent("dmg.json"))
