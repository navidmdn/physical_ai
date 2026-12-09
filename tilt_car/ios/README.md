# TiltCar iPhone app

SwiftUI app: live video from the car, plus tilt driving.

- **START** captures how you're holding the phone right now as the anchor, and driving begins.
- Tilt relative to that anchor: **top edge away = forward**, toward you = reverse, **turn the phone like a steering wheel** to steer.
- **0 → 40° of tilt = 0 → full speed** in every direction (adjustable in Settings), with a small dead zone so a steady hand means "stop".
- **STOP** stops the car. The car also stops by itself within 0.3 s if the app closes, the phone locks or Wi-Fi drops. Driving also turns off if the link drops, so the car never lurches off when the link comes back.
- The max-speed slider scales everything. Settings has the car address, the full-speed tilt angle and the steering strength.

Hold the phone in **landscape with the home indicator on the right**. The app is locked to that orientation because the tilt math depends on it.

Files: `TiltCar/TiltController.swift` (tilt math), `DriveModel.swift` (20 Hz loop + mixing), `CarLink.swift` (WebSocket `ws://<car>/ws`, "L R" commands), `VideoFeed.swift` (MJPEG from `:81/stream`), `ContentView.swift` (UI). `project.yml` is the XcodeGen spec; after adding or removing files run `xcodegen` here to regenerate `TiltCar.xcodeproj`.

## Install on your iPhone (free Apple ID)

One-time setup:
1. **Install Xcode** from the Mac App Store and open it once. Accept the license, and when it asks which platforms to install, include **iOS**.
2. **Sign in:** Xcode → Settings → **Accounts** → **+** → Apple ID. A "Personal Team" appears. That's free.
3. **Open the project:** double-click `tilt_car/ios/TiltCar.xcodeproj`. Click **TiltCar** (blue icon, top left) → target **TiltCar** → **Signing & Capabilities** → **Team** = *your name (Personal Team)*. If it says the bundle identifier is taken, change `com.tiltcar.app.k7q2` to anything unique.
4. **Connect the iPhone** with a cable, unlock it, and tap **Trust This Computer**.
5. **Developer Mode** (iPhone): Settings → Privacy & Security → **Developer Mode** → On → restart → confirm. The switch only appears after the phone has been connected to Xcode once.

Install / update:
6. In Xcode's top bar, pick **your iPhone** as the destination and press **▶** (⌘R).
7. First launch only: if iOS says *Untrusted Developer*, go to Settings → General → **VPN & Device Management** → your Apple ID → **Trust**.
8. When the app asks to find devices on your **local network**, tap **Allow**. Without it, it can't reach the car.

**Free Apple ID limit:** the app keeps working for **7 days**. After that, plug in and press ▶ in Xcode again to refresh it (your settings are kept). A paid developer account ($99/yr) makes it last a year.

**Wireless installs:** after the first cable install, Xcode → Window → **Devices and Simulators** → select the iPhone → tick **Connect via network**. From then on ▶ works without the cable when both are on the same Wi-Fi.

## Driving

1. Car on. iPhone: join Wi-Fi **TiltCar** (`tiltcar123`), then open the app.
2. Wait for the green **Connected** chip and video.
3. Hold the phone like a steering wheel, comfortably tilted, and tap **START**.
4. Tilt gently. Start with max speed around 40–60 %.
5. Tap **STOP** when you're done.
