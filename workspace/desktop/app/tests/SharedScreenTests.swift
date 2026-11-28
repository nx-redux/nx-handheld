import CoreGraphics
import Foundation

/// First pixel of a CGImage as (r, g, b, a), drawn into an RGBA context.
func firstPixel(_ img: CGImage) -> (UInt8, UInt8, UInt8, UInt8) {
    var px = [UInt8](repeating: 0, count: 4)
    let ctx = CGContext(data: &px, width: 1, height: 1, bitsPerComponent: 8, bytesPerRow: 4,
                        space: CGColorSpace(name: CGColorSpace.sRGB)!, bitmapInfo: CGImageAlphaInfo.premultipliedLast.rawValue)!
    // the top-left pixel lands in the 1x1 context when the image's bottom-left is at -(h-1)
    ctx.draw(img, in: CGRect(x: 0, y: -(img.height - 1), width: img.width, height: img.height))
    return (px[0], px[1], px[2], px[3])
}

@MainActor
func runSharedScreenTests() {
    let name = "/nxds-ss-\(getpid())"
    guard let screen = SharedScreen(name: name) else { check(false, "SharedScreen(name:) creates \(name)"); return }
    check(screen.shared.pointee.magic == NXDS_MAGIC && screen.shared.pointee.version == NXDS_VERSION, "magic/version set")
    check(screen.latestFrame() == nil, "no frame yet")
    check(screen.nextuiPid == 0, "no nextui attached")

    // a 4x2 ARGB8888 frame: top-left red, the rest blue
    var px = [UInt32](repeating: 0xFF00_00FF, count: 8)
    px[0] = 0xFFFF_0000
    NXDS_writeFrame(screen.shared, &px, 4, 2, 16)
    guard let (img, seq) = screen.latestFrame() else { check(false, "frame after write"); return }
    check(seq == 1 && img.width == 4 && img.height == 2, "frame 1 is 4x2, got \(seq) \(img.width)x\(img.height)")
    let p = firstPixel(img)
    check(p == (255, 0, 0, 255), "ARGB8888 0xFFFF0000 reads as red, got \(p)")

    // a copy, not a view of the shared pixels
    px[0] = 0xFF00_FF00
    NXDS_writeFrame(screen.shared, &px, 4, 2, 16)
    check(firstPixel(img) == (255, 0, 0, 255), "the earlier image keeps its pixels")
    if let (img2, seq2) = screen.latestFrame() {
        check(seq2 == 2 && firstPixel(img2) == (0, 255, 0, 255), "frame 2 green")
    } else { check(false, "frame 2") }

    // a size change (Brick -> Smart Pro S) is picked up
    var big = [UInt32](repeating: 0xFF10_2030, count: 1280 * 720)
    NXDS_writeFrame(screen.shared, &big, 1280, 720, 1280 * 4)
    if let (img3, _) = screen.latestFrame() { check(img3.width == 1280 && img3.height == 720, "1280x720 frame") }
    else { check(false, "1280x720 frame") }

    // input ring
    check(screen.push(scancode: 79, down: true) && screen.push(scancode: 79, down: false), "push")
    var ev = NXDSInputEvent()
    check(NXDS_popInput(screen.shared, &ev) && ev.scancode == 79 && ev.down == 1, "nextui pops Right down")
    check(NXDS_popInput(screen.shared, &ev) && ev.scancode == 79 && ev.down == 0, "then Right up")
    var pushed = 0
    while screen.push(scancode: 1, down: true) { pushed += 1; if pushed > 1000 { break } }
    check(pushed == Int(NXDS_RING), "ring full after \(NXDS_RING), got \(pushed)")

    // a second SharedScreen of the same name (stale object) starts fresh
    let again = SharedScreen(name: name)
    check(again != nil && again!.latestFrame() == nil, "re-create replaces the stale object")
    again?.close()
    screen.close()
    check(!NXDS_exists(name), "close() unlinks")
}
