import CoreGraphics
import Foundation
import ImageIO
import UniformTypeIdentifiers

func writePNG(_ img: CGImage, _ path: String) -> Bool {
    guard let dest = CGImageDestinationCreateWithURL(URL(fileURLWithPath: path) as CFURL,
                                                     UTType.png.identifier as CFString, 1, nil) else { return false }
    CGImageDestinationAddImage(dest, img, nil)
    return CGImageDestinationFinalize(dest)
}

func pixelBytes(_ img: CGImage) -> Data? { img.dataProvider?.data as Data? }

/// The real build/tg5040/nextui (Brick) through LaunchLoop: a 1024x768 frame arrives,
/// Right (scancode 79) moves the selection (frame_seq advances, the image changes).
@MainActor
func runRealNextuiCheck(buildDir: String, sdFolder: String, png: String) {
    let id = "\(getpid())-1"
    let loop = LaunchLoop(instanceID: id)
    loop.launch(device: .brick, sdFolder: URL(fileURLWithPath: sdFolder), binDir: URL(fileURLWithPath: buildDir),
                sdcardScript: URL(fileURLWithPath: sdcardScript(buildDir)))
    defer {
        loop.stop()
        RunLoop.main.run(until: Date().addingTimeInterval(0.3))
        print("--- log (\(loop.log.count) lines)")
        for l in loop.log.suffix(25) { print("  " + l) }
        loop.removeInstance()
    }
    check(loop.state == .running, "nextui running, \(loop.state)")
    guard let screen = loop.screen else { check(false, "screen"); return }

    var first: (CGImage, UInt64)?
    _ = waitUntil(15) { first = screen.latestFrame(); return first != nil }
    guard let (img0, seq0) = first else { check(false, "a frame within 15 s"); return }
    check(img0.width == 1024 && img0.height == 768, "first frame 1024x768, got \(img0.width)x\(img0.height) seq \(seq0)")
    check(screen.nextuiPid == loop.childPID, "nextui_pid \(screen.nextuiPid) = child \(loop.childPID)")
    // let the Home screen settle (art/fonts), then take the "before" frame
    RunLoop.main.run(until: Date().addingTimeInterval(1.5))
    guard let (before, seqB) = screen.latestFrame() else { check(false, "before frame"); return }
    _ = writePNG(before, png.replacingOccurrences(of: ".png", with: "-before.png"))

    check(screen.push(scancode: 79, down: true), "push Right down")
    RunLoop.main.run(until: Date().addingTimeInterval(0.1))
    check(screen.push(scancode: 79, down: false), "push Right up")
    var after: (CGImage, UInt64)?
    let changed = waitUntil(5) {
        after = screen.latestFrame()
        guard let a = after, a.1 > seqB else { return false }
        return pixelBytes(a.0) != pixelBytes(before)
    }
    RunLoop.main.run(until: Date().addingTimeInterval(0.5))
    after = screen.latestFrame() ?? after
    check(changed, "frame_seq advanced (\(seqB) -> \(after?.1 ?? 0)) and the image changed after Right")
    if let (a, _) = after {
        check(writePNG(a, png), "wrote \(png)")
    }

    // relaunch: the SIGTERM'd nextui exits (writing tmp/poweroff) before the new one starts
    let oldPid = loop.childPID
    let seqBefore = screen.frameSeq
    loop.relaunch()
    let up = waitUntil(10) { loop.childPID != 0 && loop.childPID != oldPid && screen.nextuiPid == loop.childPID
                             && screen.frameSeq > seqBefore }
    check(up, "relaunched nextui \(loop.childPID) attached and drew (old \(oldPid) gone: \(kill(oldPid, 0) != 0))")
    RunLoop.main.run(until: Date().addingTimeInterval(1.0))
    check(loop.state == .running, "still running 1 s after the relaunch, \(loop.state)")
}
