import UIKit
import Observation

/// Ties tilt -> motor commands -> car, at 20 Hz.
@Observable @MainActor
final class DriveModel {
    let link = CarLink()
    let tilt = TiltController()
    let video = VideoFeed()

    /// true between Start and Stop
    private(set) var driving = false
    private(set) var left = 0
    private(set) var right = 0

    var maxSpeed: Double = UserDefaults.standard.object(forKey: "maxSpeed") as? Double ?? 0.6 {
        didSet { UserDefaults.standard.set(maxSpeed, forKey: "maxSpeed") }
    }
    /// how strongly steering turns the car (1 = full spin at full steer)
    var steerStrength: Double = UserDefaults.standard.object(forKey: "steerStrength") as? Double ?? 1.0 {
        didSet { UserDefaults.standard.set(steerStrength, forKey: "steerStrength") }
    }
    var fullTiltDeg: Double = UserDefaults.standard.object(forKey: "fullTiltDeg") as? Double ?? 40 {
        didSet { UserDefaults.standard.set(fullTiltDeg, forKey: "fullTiltDeg"); tilt.fullTiltDeg = fullTiltDeg }
    }

    private var active = false

    /// Runs for the lifetime of the screen.
    func run() async {
        tilt.fullTiltDeg = fullTiltDeg
        resume()
        var tick = 0
        while !Task.isCancelled {
            tick += 1
            if driving && !link.connected {
                stop()                                    // link lost: don't lurch off when it returns
            }
            if driving {
                (left, right) = mix()
                link.send(left, right)
            } else {
                left = 0; right = 0
                if tick % 4 == 0 { link.send(0, 0) }      // keep-alive, car stays stopped
            }
            try? await Task.sleep(for: .milliseconds(50))
        }
    }

    func start() {
        guard link.connected else { return }
        tilt.setAnchor()                                  // current pose = zero
        driving = true
        UIImpactFeedbackGenerator(style: .medium).impactOccurred()
    }

    func stop() {
        guard driving else { return }
        driving = false
        left = 0; right = 0
        link.send(0, 0)
        UIImpactFeedbackGenerator(style: .heavy).impactOccurred()
    }

    func setHost(_ host: String) {
        let h = host.trimmingCharacters(in: .whitespaces)
        guard !h.isEmpty, h != link.host else { return }
        stop()
        link.host = h
        link.reconnect()
        video.stop()
        video.start(host: h)
    }

    /// App came to the foreground / went away.
    func scene(active: Bool) {
        if active { resume() } else { pause() }
    }

    private func resume() {
        guard !active else { return }
        active = true
        UIApplication.shared.isIdleTimerDisabled = true   // screen stays on while driving
        tilt.start()
        link.connect()
        video.start(host: link.host)
    }

    private func pause() {
        guard active else { return }
        active = false
        stop()
        UIApplication.shared.isIdleTimerDisabled = false
        tilt.stop()
        link.disconnect()
        video.stop()
    }

    /// throttle + steer -> left/right wheel speed in percent
    private func mix() -> (Int, Int) {
        let t = tilt.throttle
        let s = tilt.steer * steerStrength
        var l = t + s, r = t - s
        let m = max(1, abs(l), abs(r))
        l /= m; r /= m
        return (Int((l * maxSpeed * 100).rounded()), Int((r * maxSpeed * 100).rounded()))
    }
}
