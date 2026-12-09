import CoreMotion
import Observation

/// Reads the phone's tilt and turns it into throttle / steer relative to an
/// anchor captured when you press Start.
///
/// The app runs in landscape with the home indicator on the RIGHT. In that
/// pose the screen axes, written in the device's own (portrait) axes, are:
///   screen right = -device y,  screen up = +device x,  out of screen = +device z
///
///  - steer:    rotating the phone like a steering wheel (about the screen normal)
///  - throttle: tilting the top edge away from you (forward) or toward you (back)
/// Both are measured from gravity, so they don't drift, and computed so that
/// steering doesn't change throttle and vice versa.
@Observable @MainActor
final class TiltController {
    /// -1...1, + = right
    private(set) var steer = 0.0
    /// -1...1, + = forward
    private(set) var throttle = 0.0
    /// raw angles relative to the anchor, for the on-screen indicator
    private(set) var steerDeg = 0.0
    private(set) var throttleDeg = 0.0
    private(set) var available = false

    /// tilt for full speed, in every direction
    var fullTiltDeg = 40.0
    /// small wobbles around the anchor are ignored
    var deadZoneDeg = 3.0

    private let motion = CMMotionManager()
    private var rollDeg = 0.0                          // absolute, from gravity
    private var pitchDeg = 0.0
    private var anchorRoll = 0.0
    private var anchorPitch = 0.0

    func start() {
        available = motion.isDeviceMotionAvailable
        guard available, !motion.isDeviceMotionActive else { return }
        motion.deviceMotionUpdateInterval = 1.0 / 60
        motion.startDeviceMotionUpdates(to: .main) { [weak self] m, _ in
            guard let g = m?.gravity else { return }
            MainActor.assumeIsolated { self?.update(g) }
        }
    }

    func stop() {
        motion.stopDeviceMotionUpdates()
    }

    /// The current pose becomes "zero".
    func setAnchor() {
        anchorRoll = rollDeg
        anchorPitch = pitchDeg
        steerDeg = 0; throttleDeg = 0; steer = 0; throttle = 0
    }

    private func update(_ g: CMAcceleration) {
        let sx = -g.y, sy = g.x, sz = g.z               // gravity in screen axes
        // steering-wheel angle: direction of gravity within the screen plane
        rollDeg = atan2(sx, -sy) * 180 / .pi
        // how far the screen faces up: angle of gravity out of the screen plane
        pitchDeg = atan2(-sz, (sx * sx + sy * sy).squareRoot()) * 180 / .pi

        steerDeg = wrap(rollDeg - anchorRoll)
        throttleDeg = pitchDeg - anchorPitch            // top edge away -> screen faces up more -> forward
        steer = shape(steerDeg)
        throttle = shape(throttleDeg)
    }

    /// dead zone, then linear up to full speed at fullTiltDeg
    private func shape(_ a: Double) -> Double {
        let m = abs(a)
        guard m > deadZoneDeg else { return 0 }
        let v = min(1, (m - deadZoneDeg) / (fullTiltDeg - deadZoneDeg))
        return a < 0 ? -v : v
    }

    private func wrap(_ a: Double) -> Double {
        var x = a
        while x > 180 { x -= 360 }
        while x < -180 { x += 360 }
        return x
    }
}
