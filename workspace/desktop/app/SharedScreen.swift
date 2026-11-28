// The app's side of the shm nextui draws into (platform/nxdesktop_shm.h): created
// here before nextui starts (nextui attaches once, at startup), read per frame.
import CoreGraphics
import Foundation

final class SharedScreen: @unchecked Sendable {
    let name: String
    /// The mapping. Tests write frames through it; the app only reads.
    let shared: UnsafeMutablePointer<NXDSShared>
    private let lock = NSLock()
    private var buffer: [UInt32]
    private var cached: (image: CGImage, seq: UInt64)?
    private var closed = false

    /// Creates the object `name` (≤ 31 chars, e.g. "/nxds-<id>"): a stale object of
    /// the same name is unlinked first; nil when shm_open/ftruncate/mmap fail.
    init?(name: String) {
        guard let p = NXDS_create(name) else { return nil }
        self.name = name
        shared = p
        buffer = [UInt32](repeating: 0, count: Int(NXDS_MAX_W) * Int(NXDS_MAX_H))
    }

    deinit { close() }

    /// Unmap and shm_unlink (window closed). Idempotent; nothing may be used after.
    func close() {
        lock.lock(); defer { lock.unlock() }
        guard !closed else { return }
        closed = true
        cached = nil
        NXDS_destroy(shared, name)
    }

    /// The pid nextui stored when it attached (0 = none yet).
    var nextuiPid: Int32 {
        lock.lock(); defer { lock.unlock() }
        return closed ? 0 : NXDS_nextuiPid(shared)
    }

    var frameSeq: UInt64 {
        lock.lock(); defer { lock.unlock() }
        return closed ? 0 : NXDS_loadFrame(shared, nil, nil)
    }

    /// The last frame nextui published, copied out of the shm, and its frame_seq; nil
    /// before the first frame. The same image is returned until frame_seq moves.
    func latestFrame() -> (CGImage, UInt64)? {
        lock.lock(); defer { lock.unlock() }
        guard !closed else { return nil }
        let now = NXDS_loadFrame(shared, nil, nil)
        if now == 0 { return nil }
        if let c = cached, c.seq == now { return (c.image, c.seq) }
        var w: UInt32 = 0, h: UInt32 = 0
        let seq = buffer.withUnsafeMutableBufferPointer { NXDS_copyFrame(shared, $0.baseAddress, $0.count, &w, &h) }
        guard seq != 0, let image = SharedScreen.makeImage(buffer, Int(w), Int(h)) else { return cached.map { ($0.image, $0.seq) } }
        cached = (image, seq)
        return (image, seq)
    }

    /// A button event for nextui; false when the ring is full (or closed).
    @discardableResult
    func push(scancode: UInt32, down: Bool) -> Bool {
        lock.lock(); defer { lock.unlock() }
        guard !closed else { return false }
        return NXDS_pushInput(shared, NXDSInputEvent(scancode: scancode, down: down ? 1 : 0))
    }

    /// Before each nextui start: events queued while none ran are dropped.
    func dropPendingInput() {
        lock.lock(); defer { lock.unlock() }
        if !closed { NXDS_dropPendingInput(shared) }
    }

    /// SDL_PIXELFORMAT_ARGB8888 = a native (little-endian) 32-bit 0xAARRGGBB, i.e.
    /// B,G,R,A bytes. nextui's frames are opaque, so the alpha byte is skipped.
    static func makeImage(_ px: [UInt32], _ w: Int, _ h: Int) -> CGImage? {
        guard w > 0, h > 0, w * h <= px.count else { return nil }
        let data = px.withUnsafeBytes { Data($0.prefix(w * h * 4)) }
        guard let provider = CGDataProvider(data: data as CFData) else { return nil }
        let info = CGBitmapInfo(rawValue: CGBitmapInfo.byteOrder32Little.rawValue | CGImageAlphaInfo.noneSkipFirst.rawValue)
        return CGImage(width: w, height: h, bitsPerComponent: 8, bitsPerPixel: 32, bytesPerRow: w * 4,
                       space: CGColorSpace(name: CGColorSpace.sRGB) ?? CGColorSpaceCreateDeviceRGB(),
                       bitmapInfo: info, provider: provider, decode: nil, shouldInterpolate: false,
                       intent: .defaultIntent)
    }
}
