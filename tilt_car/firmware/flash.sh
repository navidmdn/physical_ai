#!/bin/zsh
# Compile + upload a sketch to the ESP32-CAM.
#
#   ./flash.sh tilt_car          USB: board on its ESP32-CAM-MB, then opens the serial monitor
#   ./flash.sh tilt_car ota      Wi-Fi: board stays in the car. Either tap "Update mode" on the
#                                car's page (Mac stays on home Wi-Fi, car = tiltcar.local),
#                                or join the Mac to "TiltCar" (192.168.4.1)
#   ./flash.sh motor_test        (camera_test / motor_test have no OTA: USB only)
#
# Partition scheme "Minimal SPIFFS" = two 1.9 MB app slots, needed for OTA.
# The first USB upload with this script writes that partition table.
# Needs: brew install arduino-cli  +  arduino-cli core install esp32:esp32
set -e
cd "${0:A:h}"
SKETCH=${1:?usage: ./flash.sh <sketch folder> [ota]}
SKETCH=${SKETCH%/}
MODE=${2:-usb}
FQBN=esp32:esp32:esp32cam:PartitionScheme=min_spiffs
CAR=${CAR_IP:-}
BUILD=build/$SKETCH

# unique version stamp per build (shown as "fw" on the car's page), so you can see an update landed
if grep -q build_id.h "$SKETCH/$SKETCH.ino"; then
  echo "#define FW_BUILD_ID \"$(date '+%Y-%m-%d %H:%M:%S')\"" > "$SKETCH/build_id.h"
fi
arduino-cli compile -b $FQBN --output-dir "$BUILD" "$SKETCH"

if [[ $MODE == ota ]]; then
  BIN="$BUILD/$SKETCH.ino.bin"
  echo "\nLooking for the car …"
  OLD=""
  if [[ -n $CAR ]]; then HOSTS=($CAR); else HOSTS=(tiltcar.local 192.168.4.1); fi
  for host in $HOSTS; do
    OLD=$(curl -4 -s -m 4 "http://$host/status") && { CAR=$host; break; }
  done
  [[ -n "$OLD" ]] || { echo "Car not reachable. On the phone (joined to TiltCar) open http://192.168.4.1 and tap \"Update mode\", wait ~10 s, then run this again. (Or join this Mac to \"TiltCar\".)"; exit 1; }
  echo "Found it at $CAR"
  echo "Running now: $(echo $OLD | sed -E 's/.*"fw":"([^"]*)".*/\1/')"
  echo "Uploading $(stat -f%z "$BIN") bytes over Wi-Fi (motors are held off during the update) …"
  curl -4 -f -s -S -m 120 -H "Expect:" -H "Content-Type: application/octet-stream" \
       --data-binary @"$BIN" "http://$CAR/update"
  echo "Waiting for the car to reboot and rejoin …"
  sleep 5
  NEW=""
  for i in {1..30}; do
    NEW=$(curl -4 -s -m 2 "http://$CAR/status") && break
    sleep 1
  done
  if [[ -n "$NEW" ]]; then
    echo "Running now: $(echo $NEW | sed -E 's/.*"fw":"([^"]*)".*/\1/')"
    [[ $NEW == *'"rolled_back":true'* ]] && echo "WARNING: a firmware was rolled back at some point (see the page)."
  else
    echo "No answer after the reboot. Check the fw line on the phone: http://192.168.4.1"
  fi
  echo "Done. Leave the car on ~15 s so the new firmware is confirmed (otherwise it rolls back)."
  exit 0
fi

PORT=$(ls /dev/cu.usbserial* /dev/cu.wchusbserial* /dev/cu.usbmodem* 2>/dev/null | head -1)
[[ -n "$PORT" ]] || { echo "No ESP32-CAM-MB found. Plug it in with a DATA micro-USB cable (some cables are charge-only)."; exit 1; }
echo "Port: $PORT"
arduino-cli upload -b $FQBN -p "$PORT" --input-dir "$BUILD" "$SKETCH"
echo "\nUploaded. Serial monitor (Ctrl-C to quit). Press the RST button on the ESP32-CAM if nothing prints."
arduino-cli monitor -p "$PORT" -c baudrate=115200
