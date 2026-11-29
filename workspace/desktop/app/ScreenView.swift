// The nextui screen: SharedScreen frames drawn into a layer on the display link,
// only when frame_seq moves. Nearest-neighbour in device-pixel mode, linear in true
// size. The view's size (device size × Instance.scale) is set by ContentView.
import AppKit
import QuartzCore
import SwiftUI

struct ScreenView: NSViewRepresentable {
    let screen: SharedScreen?
    let smooth: Bool

    func makeNSView(context: Context) -> ScreenNSView { ScreenNSView() }

    func updateNSView(_ v: ScreenNSView, context: Context) {
        v.setScreen(screen)
        v.setSmooth(smooth)
    }

    /// The display link retains the view: stop it, and drop the screen, when SwiftUI
    /// tears the view down (window closed).
    static func dismantleNSView(_ v: ScreenNSView, coordinator: ()) {
        v.teardown()
    }
}

final class ScreenNSView: NSView {
    private var screen: SharedScreen?
    private var link: CADisplayLink?
    private var lastSeq: UInt64 = 0

    override init(frame: NSRect) {
        super.init(frame: frame)
        wantsLayer = true
        let l = CALayer()
        l.backgroundColor = NSColor.black.cgColor
        l.contentsGravity = .resize
        l.magnificationFilter = .nearest
        l.minificationFilter = .nearest
        layer = l
    }

    required init?(coder: NSCoder) { fatalError("init(coder:) is not used") }

    override var isFlipped: Bool { true }

    func setScreen(_ s: SharedScreen?) {
        guard s !== screen else { return }
        screen = s
        lastSeq = 0
        layer?.contents = nil
    }

    func setSmooth(_ smooth: Bool) {
        let f: CALayerContentsFilter = smooth ? .linear : .nearest
        guard layer?.magnificationFilter != f else { return }
        layer?.magnificationFilter = f
        layer?.minificationFilter = smooth ? .trilinear : .nearest
    }

    /// Stops the display link (which retains this view) and lets go of the screen.
    func teardown() {
        link?.invalidate()
        link = nil
        screen = nil
        layer?.contents = nil
    }

    override func removeFromSuperview() {
        link?.invalidate()
        link = nil
        super.removeFromSuperview()
    }

    override func viewDidMoveToWindow() {
        super.viewDidMoveToWindow()
        link?.invalidate()
        link = nil
        guard window != nil else { return }
        let l = displayLink(target: self, selector: #selector(tick(_:)))
        l.add(to: .main, forMode: .common)
        link = l
    }

    @objc private func tick(_ l: CADisplayLink) {
        // latestFrame copies only when frame_seq moved; otherwise it returns the cached image
        guard let s = screen, s.frameSeq != lastSeq, let (image, seq) = s.latestFrame() else { return }
        lastSeq = seq
        CATransaction.begin()
        CATransaction.setDisableActions(true)
        layer?.contents = image
        CATransaction.commit()
    }
}
