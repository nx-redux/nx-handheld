// How many macOS points one device pixel takes (spec "Display modes").
import Foundation

enum DisplayMode: String, CaseIterable, Identifiable, Sendable {
    /// 1 device pixel = 1 macOS point.
    case devicePixels
    /// The screen view measures the device's real diagonal on this monitor.
    case trueSize
    var id: String { rawValue }
}

/// trueSize: points_per_device_px = mac_points_per_inch / device_ppi, with
/// mac_points_per_inch = screenPointsWidth / (screenWidthMM / 25.4) (NSScreen.frame
/// width and CGDisplayScreenSize width) and device_ppi = hypot(w, h) / diagonal.
/// A display with no physical size (0 mm) falls back to device pixels: fellBack = true.
func pointsPerDevicePixel(mode: DisplayMode, device: DeviceProfile, screenPointsWidth: Double,
                          screenWidthMM: Double) -> (scale: Double, fellBack: Bool) {
    guard mode == .trueSize else { return (1.0, false) }
    guard screenWidthMM > 0, screenPointsWidth > 0, device.ppi > 0,
          screenWidthMM.isFinite, screenPointsWidth.isFinite else { return (1.0, true) }
    let macPointsPerInch = screenPointsWidth / (screenWidthMM / 25.4)
    return (macPointsPerInch / device.ppi, false)
}
