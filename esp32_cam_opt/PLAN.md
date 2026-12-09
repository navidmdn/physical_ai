# ESP32-CAM streaming FPS optimization — plan (draft for review)

Goal: start from a plain, standard MJPEG stream, then add one optimization at a time.
After each step, measure FPS, latency, frame size and bitrate on the same live dashboard,
so we know exactly how much each change helped.

Hardware: AI-Thinker ESP32-CAM (OV2640, 4 MB PSRAM) on the ESP32-CAM-MB, arduino-cli + esp32 core 4.0.0
(the same toolchain as `tilt_car/firmware`). External IPEX antenna attached, since this was the
biggest FPS factor on the car.

---

## 1. Layout

```
esp32_cam_opt/
  PLAN.md               this file
  RESULTS.md            one row per step: settings -> fps / latency / KB / Mbps
  firmware/
    flash.sh            copied from tilt_car (USB + OTA), sketch = cam_opt
    cam_opt/            ONE sketch that grows step by step (git commit + tag per step)
  dashboard/
    index.html          the viewer UI (plain HTML/JS, opens from the Mac)
    serve.py            tiny local server (+ UDP relay in step 7)
  bench/
    bench.py            headless: stream N seconds -> JSON (so Claude can measure without the UI)
    sweep.py            runs bench over size x quality x setting grid
  results/              JSON from every run, named by step + settings
```

`git init` this folder. Each step is one commit with tag `step-N`, so any step can be rebuilt
and re-measured later.

**One sketch with runtime toggles, not one sketch per step.** Each optimization lands as a new
commit, and where possible it also gets an on/off switch at `/control`. The dashboard can then
A/B it live (for example "pipeline on vs off") without reflashing. Settings that need a camera
re-init (fb_count, XCLK) re-init the camera from code. Nothing needs a reboot.

---

## 2. Dashboard (similar to the tilt car page, with more detail)

The Mac serves it (`python3 dashboard/serve.py`), and it talks directly to the ESP. The stream
is read with `fetch()` + a `ReadableStream` MJPEG parser instead of `<img src>`, so the page sees
every frame and its headers.

Live tiles:
| Tile | How it's measured |
|---|---|
| **FPS (client)** | frames decoded per second in the browser |
| **FPS (server)** | frames the ESP sent per second (from `/status`) |
| **Latency, frame age** | ESP stamps each frame with its capture time (`X-Ts` header). The page syncs clocks with `/time` round trips (Cristian/NTP style, best of N). Age = arrival − capture + decode |
| **RTT** | `/ping` round trip over the control connection |
| **Jitter** | std-dev of inter-frame gaps |
| **Frame size / bitrate** | KB per frame, Mbps |
| **Compression** | JPEG bytes vs raw (W×H×2 for RGB565) → ratio, plus JPEG quality |
| **ESP timing breakdown** | per frame: wait-for-frame, send, idle (and queue depth once pipelined) |
| **Drops** | sensor frames skipped / frames overwritten before sending |
| **Link** | RSSI, channel, TX power, PHY mode, heap / PSRAM free |

Plus: rolling 60 s charts (fps + latency), resolution / quality / toggle buttons, a
**"Record 20 s"** button that saves a result JSON with all current settings, and a
**compare table** of saved runs (step 0 vs now).

Optional check, if you want it: glass-to-glass latency. Point the camera at a millisecond clock
on the Mac screen, take a screenshot of the clock and the video side by side, and the difference
is the true end-to-end latency. It's a manual sanity check of the computed number.

---

## 3. Steps

Each step: implement → flash → `bench.py` (Claude) + dashboard (you) → row in RESULTS.md.
Default test point: **VGA 640×480, q12, good indoor light, camera ~1 m from the router/Mac**,
plus a QVGA and SVGA row for context.

| # | Step | What changes | Why it should help |
|---|---|---|---|
| 0 | **Baseline** | Espressif `CameraWebServer`-style stream: `httpd` chunked responses, fb_count 1, GRAB_WHEN_EMPTY, default sensor, default Wi-Fi (modem sleep on) | Honest reference number |
| 1 | **Instrumentation** | Timestamps, `/time`, `/ping`, `/status` stats, dashboard parser. No speed changes | So every later step is measured the same way (should match step 0 FPS) |
| 2 | **Wi-Fi basics** | `WiFi.setSleep(false)`, TX power max vs 13 dBm, 802.11n only, pick the clearest channel | Modem sleep alone often costs 30–50% FPS and adds latency spikes |
| 3 | **Socket path** | Raw socket writes, header + JPEG in as few sends as possible, `TCP_NODELAY`, larger `SO_SNDBUF` | Removes chunk overhead and Nagle stalls (the 3 fps fix on the car) |
| 4 | **Camera buffers** | fb_count 2–3 in PSRAM, `CAMERA_GRAB_LATEST`, XCLK 20 vs 24 MHz | The sensor fills the next frame while the current one is sent; always fresh frames → lower latency |
| 5 | **Sensor tuning** | Turn off the OV2640's low-light frame-rate drop (AEC night mode / fixed exposure cap), AGC ceiling, sweep resolution × quality | In dim rooms the sensor itself slows to ~6–12 fps. Usually the biggest "mystery" FPS loss |
| 6 | **Dual-core pipeline** | Capture task on core 1 → queue → sender task on core 0 (Wi-Fi core); stream task priority | Capture and send overlap instead of taking turns |
| 7 | **Transport** | A: WebSocket binary frames. B: **UDP** frames split into ~1400 B packets, late or partial frames dropped, Mac relay → browser over WebSocket | TCP retransmits stall the whole stream on one lost packet; UDP just drops a frame. Lowest latency |
| 8 | **Network topology** | ESP as its own AP (direct, like the car) vs through the home router | Removes the router hop (AP mode is how the car runs) |
| 9 | **Adaptive quality** *(stretch)* | ESP lowers JPEG quality / size when the send queue backs up and raises it when there's room | Holds a target FPS when the link gets worse |

Rough expectations for the OV2640 on this board, to sanity-check numbers:
QVGA ~25–30+ fps, VGA ~15–25 fps, SVGA ~10–15 fps on a good link. The sensor's JPEG output and
practical Wi-Fi TCP throughput (~5–10 Mbps) are the ceilings. Steps 2–6 should bring VGA close to
the sensor limit; step 7 mostly helps latency and consistency more than peak FPS.

Things we will **not** do (out of reach on the Arduino core): recompiling the ESP-IDF sdkconfig
(lwIP buffer sizes, Wi-Fi AMPDU settings). If steps 2–7 stall, the next move is building with
ESP-IDF directly, as a separate decision.

---

## 4. Connection setup (needs your decision)

For Claude to flash, measure and iterate on its own, **the Mac needs to reach the ESP while
keeping internet**. Joining the Mac to the ESP's own network cuts Claude off.

- **Option A (recommended for steps 0–7): ESP joins your home 2.4 GHz Wi-Fi.** On first boot the ESP
  opens a setup network (`CamOpt-Setup`), you type your Wi-Fi name and password into its page once,
  and it saves them to NVS (same as the car's Update mode; Claude never sees them). Then it shows
  up as `camopt.local`. Claude can run `bench.py` and OTA-flash at any time.
- **Option B: AP mode (direct).** Best numbers, but you measure from your phone or Mac on its network,
  and Claude only works between runs. We use this for step 8 to compare.

Flashing: USB through the ESP32-CAM-MB for the first upload, then OTA (`flash.sh cam_opt ota`),
so the board can sit on a power bank or charger instead of a hub (the hub caused brownouts before).

---

## 5. Before we start

- **The ESP32 isn't detected right now.** macOS shows no USB device at all (no `/dev/cu.usbserial*`;
  last time it was `/dev/cu.usbserial-1120`). Check: data cable (not charge-only), plugged into the
  Mac directly or a powered hub, ESP32-CAM seated on the MB.
- Light: OV2640 FPS depends heavily on light. We'll do all comparisons in the same spot and lighting
  and log it in the results.
