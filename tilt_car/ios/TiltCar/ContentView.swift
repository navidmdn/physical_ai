import SwiftUI

struct ContentView: View {
    @State private var model = DriveModel()
    @State private var showSettings = false
    @Environment(\.scenePhase) private var scenePhase

    var body: some View {
        ZStack {
            Color.black.ignoresSafeArea()
            VideoView(image: model.video.image, connected: model.link.connected)

            HStack(alignment: .bottom) {
                VStack(alignment: .leading, spacing: 10) {
                    StatusChip(model: model)
                    Spacer()
                    TiltIndicator(steerDeg: model.tilt.steerDeg, throttleDeg: model.tilt.throttleDeg,
                                  fullDeg: model.fullTiltDeg, driving: model.driving,
                                  left: model.left, right: model.right)
                    SpeedSlider(value: $model.maxSpeed)
                }
                Spacer()
                VStack(alignment: .trailing) {
                    Button { showSettings = true } label: {
                        Image(systemName: "gearshape.fill")
                            .font(.title2).foregroundStyle(.white)
                            .padding(10).background(.ultraThinMaterial, in: Circle())
                    }
                    Spacer()
                    StartStopButton(driving: model.driving, connected: model.link.connected) {
                        model.driving ? model.stop() : model.start()
                    }
                }
            }
            .padding(.horizontal, 24)
            .padding(.vertical, 16)
        }
        .statusBarHidden()
        .persistentSystemOverlays(.hidden)
        .sheet(isPresented: $showSettings) { SettingsView(model: model) }
        .task { await model.run() }
        .onChange(of: scenePhase) { _, phase in model.scene(active: phase == .active) }
    }
}

// MARK: - pieces

struct VideoView: View {
    let image: UIImage?
    let connected: Bool

    var body: some View {
        if let image {
            Image(uiImage: image)
                .resizable()
                .scaledToFit()
                .frame(maxWidth: .infinity, maxHeight: .infinity)
                .ignoresSafeArea()
        } else {
            VStack(spacing: 10) {
                ProgressView().tint(.white)
                Text(connected ? "Waiting for video…" : "Join the Wi-Fi network \"TiltCar\"")
                    .foregroundStyle(.white.opacity(0.8))
            }
        }
    }
}

struct StatusChip: View {
    let model: DriveModel

    var body: some View {
        HStack(spacing: 8) {
            Circle().fill(model.link.connected ? .green : .red).frame(width: 10, height: 10)
            Text(text).font(.caption.monospacedDigit()).foregroundStyle(.white)
        }
        .padding(.horizontal, 12).padding(.vertical, 6)
        .background(.ultraThinMaterial, in: Capsule())
    }

    private var text: String {
        guard model.link.connected else { return "Connecting to \(model.link.host)…" }
        var parts = ["Connected", String(format: "%.0f fps", model.video.fps)]
        if let r = model.link.status?.rssi, r != 0 { parts.append("signal \(r) dBm") }
        if model.link.status?.update_mode == true { parts.append("update mode (video paused)") }
        return parts.joined(separator: " · ")
    }
}

/// Dot shows tilt relative to the anchor; the square edge = full speed.
struct TiltIndicator: View {
    let steerDeg: Double, throttleDeg: Double, fullDeg: Double
    let driving: Bool
    let left: Int, right: Int

    var body: some View {
        let size: CGFloat = 104
        let half = size / 2 - 8
        let x = CGFloat(max(-1, min(1, steerDeg / fullDeg))) * half
        let y = CGFloat(max(-1, min(1, throttleDeg / fullDeg))) * -half
        VStack(spacing: 4) {
            ZStack {
                RoundedRectangle(cornerRadius: 12).fill(.ultraThinMaterial)
                Path { p in
                    p.move(to: CGPoint(x: size / 2, y: 8)); p.addLine(to: CGPoint(x: size / 2, y: size - 8))
                    p.move(to: CGPoint(x: 8, y: size / 2)); p.addLine(to: CGPoint(x: size - 8, y: size / 2))
                }
                .stroke(.white.opacity(0.35), lineWidth: 1)
                Circle()
                    .fill(driving ? Color.green : Color.white.opacity(0.6))
                    .frame(width: 16, height: 16)
                    .offset(x: driving ? x : 0, y: driving ? y : 0)
            }
            .frame(width: size, height: size)
            Text("L \(left)  R \(right)").font(.caption2.monospacedDigit()).foregroundStyle(.white.opacity(0.8))
        }
    }
}

struct SpeedSlider: View {
    @Binding var value: Double

    var body: some View {
        HStack {
            Image(systemName: "speedometer").foregroundStyle(.white)
            Slider(value: $value, in: 0.2...1.0).frame(width: 170)
            Text("\(Int(value * 100))%").font(.caption.monospacedDigit()).foregroundStyle(.white).frame(width: 40)
        }
        .padding(.horizontal, 12).padding(.vertical, 6)
        .background(.ultraThinMaterial, in: Capsule())
    }
}

struct StartStopButton: View {
    let driving: Bool
    let connected: Bool
    let action: () -> Void

    var body: some View {
        Button(action: action) {
            VStack(spacing: 4) {
                Image(systemName: driving ? "stop.fill" : "play.fill").font(.system(size: 34, weight: .bold))
                Text(driving ? "STOP" : "START").font(.headline)
            }
            .foregroundStyle(.white)
            .frame(width: 140, height: 140)
            .background(Circle().fill(driving ? Color.red : (connected ? Color.green : Color.gray)).opacity(0.85))
            .overlay(Circle().stroke(.white.opacity(0.7), lineWidth: 3))
        }
        .disabled(!connected && !driving)
        .accessibilityLabel(driving ? "Stop" : "Start")
    }
}

struct SettingsView: View {
    @Bindable var model: DriveModel
    @State private var host = ""
    @Environment(\.dismiss) private var dismiss

    var body: some View {
        NavigationStack {
            Form {
                Section("Car address") {
                    TextField("192.168.4.1", text: $host)
                        .textInputAutocapitalization(.never)
                        .autocorrectionDisabled()
                        .keyboardType(.URL)
                    Button("TiltCar Wi-Fi (192.168.4.1)") { host = "192.168.4.1" }
                    Button("Home Wi-Fi, update mode (tiltcar.local)") { host = "tiltcar.local" }
                }
                Section("Driving") {
                    LabeledContent("Full speed at \(Int(model.fullTiltDeg))° tilt") {
                        Slider(value: $model.fullTiltDeg, in: 15...60, step: 5)
                    }
                    LabeledContent("Steering strength \(Int(model.steerStrength * 100))%") {
                        Slider(value: $model.steerStrength, in: 0.3...1.0)
                    }
                }
                Section("How to drive") {
                    Text("Hold the phone sideways like a steering wheel and tap START: that pose becomes zero. Tilt the top edge away to go forward, toward you to reverse, and turn the phone like a wheel to steer. Tap STOP to stop. The car also stops by itself if the app closes, the phone locks or Wi-Fi drops.")
                        .font(.footnote)
                }
                if let fw = model.link.status?.fw {
                    Section("Car") { LabeledContent("Firmware", value: fw) }
                }
            }
            .navigationTitle("Settings")
            .toolbar {
                ToolbarItem(placement: .confirmationAction) {
                    Button("Done") { model.setHost(host); dismiss() }
                }
            }
            .onAppear { host = model.link.host }
        }
    }
}
