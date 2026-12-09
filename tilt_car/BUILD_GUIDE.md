# Tilt Car v1: Build Guide

A phone-tilt controlled ESP32-CAM car built from parts you already own. All plastic parts are printed; nothing else needs to be bought.

![assembly](renders/front_iso.png)

| | |
|---|---|
| Size | ~168 L × 155 W × 92 H mm (to the top of the camera) |
| Wheelbase / track | 116 mm / ~129 mm |
| Ground clearance | 12.5 mm under the floor, 4 mm under the caster ball |
| Drive | 2× TT 1:48 motors with their 63.5 mm (2.5") wheels at the rear + printed ball caster at the front |
| Control | ESP32-CAM → DRV8833, powered by the 1" × 4.3" cylinder power bank |

## Layout

**Lower deck (chassis)**: the two TT motors bolt to inner walls at the rear, using M3×25 bolts and captive nuts, with the motor cans resting on saddles. The **cylinder power bank lies between the motors** in a two-saddle cradle. It slides in from the rear like a magazine, with its USB end facing back. This keeps the heaviest part low and just ahead of the drive wheels, which helps both grip and stability. The ball caster is at the front.

**Upper deck**: two 1.3" perfboards sit in trays behind the camera. The ESP32-CAM stands at the nose with the camera facing forward and the antenna pointing up, away from the motors. Motor wires come up through two slots above the motor cans. The 5 V/GND wires from the USB adapter come up through a notch in the rear edge.

![lower deck](renders/lower_deck.png)

## Files

| File | What |
|---|---|
| `cad/tilt_car.scad` | Parametric source; your measured dimensions are at the top |
| `stl/chassis.stl` | Lower deck, 158 × 90 × 33 mm |
| `stl/deck.stl` | Upper deck with the board trays, 158 × 90 × 7.5 mm |
| `stl/caster_ring.stl` | Caster retainer |
| `stl/caster_ball.stl` | 20 mm ball (or use a marble, see `ball_d`) |
| `stl/cam_mount.stl` | ESP32-CAM holder |
| `firmware/camera_test/` | Phase 3: the car's own Wi-Fi network plus live video |
| `firmware/motor_test/` | Phase 3: motor sequence test |
| `firmware/tilt_car/` | Phase 7: the real car firmware (video, joystick page, WebSocket control, failsafe, OTA with rollback) |
| `firmware/flash.sh` | `./flash.sh <sketch>` over USB, or `./flash.sh tilt_car ota` over Wi-Fi with the board left in the car |
| `export.sh` | Re-exports the STLs and renders after you edit parameters |
| `print/1_fit_test.gcode.3mf` | Sliced X2D project: camera mount, caster ring and ball |
| `print/2_chassis_deck.gcode.3mf` | Sliced X2D project: chassis and deck |
| `print/slice.sh` | Re-slices both projects after the STLs change |

All STLs are already in print orientation, and no part needs supports.

## Hardware from your kit

| Item | Qty | Used for |
|---|---|---|
| **M3 × 25** + nut | 4 | Motors: bolt goes in from the wheel side, nut sits in the hex pocket inside the wall |
| M3 × 10 | 8 | Upper deck to posts (self-taps into the 2.8 mm holes) |
| M3 × 10 | 2 | Caster ring to chassis, from below |
| M3 × 10 + nut | 2 | Camera mount to deck |
| Zip ties | ~8 | Motor cans (2), power bank (2), perfboards (2), wires |
| 470 µF 25 V electrolytic | 2 | One at the DRV8833, one at the ESP32 5 V feed |
| 100 nF ceramic | 2 | One across each motor's terminals |
| Female-female Dupont jumpers | 6 | ESP32-CAM pins to the power board header |
| Male header strip | ~12 pins | Comes with the DRV8833 boards |

---

# Step-by-step TODO

## ✅ Phase 1: Measure (done)
Tyre 63.5 mm, power bank Ø25.4 × 109.2 mm with USB on the end, perfboards 33 × 33 mm, M3 screws 6–30 mm, DRV8833 pinout. All of these are in the model.

## Phase 2: Fit-test prints (~1 h 17 min, 11 g PLA)
- [ ] Open `print/1_fit_test.gcode.3mf` in Bambu Studio (already sliced for the X2D with a 0.4 mm nozzle: 0.12 mm layers, 3 walls, 40 % gyroid, tree support under the ball only). Pick your filament slot, check the plate type, and print.
- [ ] Slide the ESP32-CAM into the mount from the top. It should go in snugly, camera facing out the window. If the rear lips rub on the header pins, set `cam_back_lip = 0.6`. If it's loose, set `cam_slot = 2.2`.
- [ ] Put the ball in the ring and check it spins freely. Sand the ball if it's rough.

## ✅ Phase 3: Bench-test the electronics (done: camera streams, both motors run both ways)
The toolchain is already installed on the Mac (`arduino-cli` + ESP32 core). Both test sketches compile.
- [ ] **Camera test**: put the ESP32-CAM on the MB, plug it into the Mac with a *data* micro-USB cable, and run `firmware/flash.sh camera_test`. On the iPhone, join Wi-Fi **TiltCar** (password `tiltcar123`) and open `http://192.168.4.1` in Safari. You should see live video.
- [ ] **Motor test**: run `firmware/flash.sh motor_test`. Then take the board **off** the MB and wire it as described at the top of `firmware/motor_test/motor_test.ino`. The DRV8833 needs its header pins soldered first. A jumper can't split, so clamp several bare-ended wires (a female jumper cut in half) in the adapter's screw terminals: 3 on + (DRV8833 VCC, DRV8833 EEP, ESP32 5V), 2 on - (DRV8833 GND, ESP32 GND), plus the 470 uF cap (stripe to -). Keep the wheels off the ground and watch the 6-step sequence. If the fast 10x boot flicker appears mid-sequence, the ESP32 reset because the 5 V rail dipped.

## Phase 4: Print the main parts (~4 h, 113 g PLA)
- [ ] Open `print/2_chassis_deck.gcode.3mf` (0.20 mm layers, 4 walls, 25 % gyroid, no supports; chassis and deck side by side on one plate) and print.
- [ ] Clean up the holes: run an M3 screw through each motor-wall hole, pre-thread each 2.8 mm post hole with an M3 screw, and press a nut into each of the 4 hex pockets (a screw pulled from the outside seats it).

## Phase 5: Solder (1–2 h)
- [ ] **Motors**: solder ~20 cm leads to each motor if they aren't pre-wired (they need to reach the deck). Solder a **100 nF** cap across each motor's two tabs. Twist each pair.
- [x] **Board B, the power board** (left-hand tray): a 5 V row and a GND row, two hole-rows apart, each joined underneath with a bare wire. Both **470 µF** caps go across the rows (stripe to GND). Two ~20 cm input wires run from the USB adapter's screw terminals. No header pins needed: cut 5 female-female jumpers in half and solder the bare ends straight into the rows: 3 on 5 V (DRV8833 VCC, DRV8833 EEP, ESP32 5V) and 2 on GND (DRV8833 GND, ESP32 GND). The female ends plug onto the parts' pins.
- [ ] **Board A, the driver mount** (right-hand tray): the DRV8833 stays on its header pins with the same jumpers as the motor test. Tape it to a perfboard with double-sided tape and zip-tie that perfboard into the tray. Once everything drives, add a dab of hot glue on each jumper socket so nothing shakes loose. A fully soldered driver board is an optional later upgrade.
- [ ] With a multimeter, check there is **no short between 5 V and GND** on both boards before you connect any power.

## Phase 6: Assemble (~1 h)
- [ ] **Caster**: drop the ball into the cup from below, then screw the ring on with 2× M3×10.
- [ ] **Motors**: the inner shaft stub goes into the big hole in the wall, the gearbox tip points to the rear, and the can points forward and rests on the saddle. Push 2× **M3×25 from the wheel side** through the motor and the wall into the captive nuts and tighten. Zip-tie each can through the saddle slot and around the floor edge notch.
- [ ] **Wheels**: push them onto the shafts and spin by hand to check they don't rub the bolt heads.
- [ ] **Power bank**: slide it in from the rear, USB end facing back, until it touches the front stop. Strap it with a zip tie or a 10 mm velcro strap through the slots beside each saddle. Plug the USB-A terminal adapter into its port.
- [ ] **Upper deck**: feed the motor leads up through the two slots and the adapter's 5 V/GND up through the rear notch, then screw the deck down with 8× M3×10.
- [ ] **Electronics**: zip-tie Board A and Board B into the trays and connect the motor leads and power.
- [ ] **Camera**: bolt the mount on with 2× M3×10 + nuts, slide the ESP32-CAM in, and plug its jumpers back on: 5V/GND to Board B, IO12–IO15 to the DRV8833.
- [ ] **On/off**: unplug the USB adapter from the power bank. You can charge the bank in place from the rear.

## Phase 7: Firmware + iPhone control *(next, with me)*
- [x] **Control path: native iPhone app** (decided). iPhone browsers only expose tilt to HTTPS pages, so a small SwiftUI app reads the motion sensor directly. This needs Xcode (free, ~10 GB). With a free Apple ID the app is reinstalled from Xcode every 7 days.
- [ ] **Car firmware** (`firmware/tilt_car/`): own Wi-Fi network `TiltCar`, QVGA MJPEG video, a test page with an on-screen joystick, WebSocket motor commands (`L R`, -100..100), **motors stop if no command arrives for 300 ms**, slew-limited speed changes, and OTA updates that roll back automatically if a new firmware doesn't come up.
  - **Once over USB** (this writes the OTA partition table): unplug the adapter, pull the 6 ESP32 jumpers, put the board on the MB, run `./flash.sh tilt_car`. Put it back in the car.
  - **Once, on the phone**: open `http://192.168.4.1`, expand *Home Wi-Fi settings*, enter your home network (2.4 GHz) and Save. It's stored only on the ESP32.
  - **From then on over Wi-Fi**: tap **Update mode** on the car's page. The car joins your home Wi-Fi as `tiltcar.local` (TiltCar keeps running), and the Mac stays on home Wi-Fi with internet. Run `./flash.sh tilt_car ota` (or ask Claude). Update mode lasts through updates until you switch the car off or tap *Leave update mode*. For driving the car runs TiltCar only, so the phone has a direct, low-latency link. Leave the car on ~15 s after an update so the new firmware is confirmed.
  - Flashing `motor_test` or `camera_test` (USB only) removes OTA until `tilt_car` is flashed again.
  - Each build gets a unique version stamp (the `fw` line on the page), so you can see an update landed. Video pauses while update mode is on.
- [ ] **Antenna**: this ESP32-CAM is set to its **external** antenna. Keep the small IPEX antenna plugged in, pressed straight down until it clicks. Without it, video dropped to 1–5 fps; with it, about 25 fps at QVGA. Tape it upright to the side of the camera mount, away from the motors.
- [ ] **iPhone app** (`ios/`, SwiftUI): live video plus tilt driving. **START** anchors the current pose; tilt relative to it drives (0–40° = 0–full speed in every direction; top edge away = forward, turn like a steering wheel = steer). **STOP** stops it, and the car's 300 ms failsafe covers app close, phone lock and Wi-Fi drops. Install steps are in [`ios/README.md`](ios/README.md): free Apple ID, Xcode, re-install every 7 days.

## Phase 8: Test and tune
- [ ] First run with the car on a box, wheels off the ground. Check each direction; if a motor runs backward, swap its two leads (or flip it in code).
- [ ] Floor test: tune the dead zone, max speed, minimum duty (`/control?min=`, default 70), and stream resolution (start at QVGA 320×240 for low lag).

---

## Wiring

Your DRV8833 pins: `IN4 IN3 GND VCC IN2 IN1 EEP` / `OUT1 OUT2 OUT3 OUT4 ULT`

| From | To | Notes |
|---|---|---|
| Power bank USB-A | USB-A terminal adapter | Unplug it to switch the car off |
| Adapter +5 V / GND | Board B 5 V / GND rows | Both 470 µF caps sit on Board B |
| Board B 5 V | DRV8833 **VCC** | |
| Board B 5 V | DRV8833 **EEP** | EEP is the sleep pin: the driver stays off unless it's HIGH |
| Board B 5 V | ESP32-CAM **5V** pin | |
| Board B GND | DRV8833 **GND**, ESP32-CAM **GND** | Common ground is required |
| ESP32 **IO12** | DRV8833 **IN1** | Left motor |
| ESP32 **IO13** | DRV8833 **IN2** | Left motor |
| ESP32 **IO14** | DRV8833 **IN3** | Right motor |
| ESP32 **IO15** | DRV8833 **IN4** | Right motor |
| DRV8833 **OUT1/OUT2** | Left motor | 100 nF across the motor tabs |
| DRV8833 **OUT3/OUT4** | Right motor | 100 nF across the motor tabs |
| DRV8833 **ULT** | not connected | Fault output; optional |

**Pin notes**
- **IO12 must be LOW when the board boots**, or the ESP32 won't start. The DRV8833 inputs have internal pull-downs, so this works as long as you don't add a pull-up to IO12.
- Avoid IO0 (boot mode), IO1/IO3 (serial, used for flashing) and IO16 (PSRAM).
- Never plug the ESP32-CAM-MB into USB while the board is also wired to the car's 5 V.

## Main parameters (`cad/tilt_car.scad`)

| Parameter | Value | Meaning |
|---|---|---|
| `wheel_d` | 63.5 | Tyre diameter. Ride height and caster height follow it automatically |
| `bat_d`, `bat_l` | 25.4, 109.2 | Power bank. Sets the cradle and front stop |
| `pcb` | 33 × 33 | Perfboard; sizes the two deck trays |
| `ball_d` | 20 | Caster ball diameter |
| `cam_back_lip` / `cam_slot` | 1.0 / 2.6 | ESP32-CAM grip tuning |
| `nut_af` | 6.0 | Hex pocket size. Raise to 6.2 if the nuts won't press in |
| `mot_in` | 30 | Motor inner-face position (sets the track width) |
| `x_front` / `caster_x` | 136 / 116 | Body length and caster position |

TT motor geometry (hole pair 20.1 mm behind the shaft and 17.5 mm apart, shaft centred in the 22.5 mm gearbox) comes from the [Yarick-Workshop TT-Gear-Motor-Placeholder](https://github.com/Yarick-Workshop/TT-Gear-Motor-Placeholder) library, which is based on Adafruit's drawing.
