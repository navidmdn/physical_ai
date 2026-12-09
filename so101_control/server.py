"""SO-101 per-motor control UI.

Run:  python3 server.py [--port /dev/cu.usbmodemXXXX]
Open: http://localhost:8101
"""
import argparse
import glob
import json
import threading
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

from feetech import FeetechBus

JOINTS = {
    1: "shoulder_pan",
    2: "shoulder_lift",
    3: "elbow_flex",
    4: "wrist_flex",
    5: "wrist_roll",
    6: "gripper",
}

STATE = {"bus": None, "port": None, "baud": None, "motors": {}, "error": None}
STATE_LOCK = threading.Lock()


def find_ports():
    return sorted(glob.glob("/dev/cu.usbmodem*") + glob.glob("/dev/cu.usbserial*") + glob.glob("/dev/cu.wchusbserial*"))


def connect(port=None):
    with STATE_LOCK:
        if STATE["bus"]:
            STATE["bus"].close()
            STATE["bus"] = None
        STATE["motors"] = {}
        ports = [port] if port else find_ports()
        if not ports:
            STATE["error"] = "No USB serial adapter found"
            return
        for p in ports:
            for baud in (1_000_000, 500_000):
                try:
                    bus = FeetechBus(p, baud)
                except Exception as e:  # noqa: BLE001
                    STATE["error"] = f"Cannot open {p}: {e}"
                    break
                found = [i for i in range(1, 13) if bus.ping(i)]
                if found:
                    STATE.update(bus=bus, port=p, baud=baud, error=None)
                    for i in found:
                        lo, hi = bus.read(i, "min_limit"), bus.read(i, "max_limit")
                        if not lo and not hi or lo is None or hi is None or lo >= hi:
                            lo, hi = 0, 4095
                        STATE["motors"][i] = {
                            "id": i,
                            "name": JOINTS.get(i, f"motor_{i}"),
                            "min": lo,
                            "max": min(hi, 4095),
                        }
                        # gentle defaults; the UI's speed/accel sliders change these
                        bus.write(i, "goal_speed", 800)
                        bus.write(i, "acceleration", 50)
                    return
                bus.close()
        STATE.update(port=ports[0], baud=None)
        STATE["error"] = (
            f"Adapter found on {ports[0]} but no servos answered. "
            "Check the servo power supply and the cable from the board to the arm."
        )


def snapshot():
    bus = STATE["bus"]
    motors = []
    for i, m in sorted(STATE["motors"].items()):
        st = bus.status(i) if bus else None
        torque = bus.read(i, "torque_enable") if bus else None
        motors.append({**m, "status": st, "torque": torque})
    return {"port": STATE["port"], "baud": STATE["baud"], "error": STATE["error"], "motors": motors}


def handle_command(cmd):
    bus = STATE["bus"]
    if cmd.get("action") == "rescan":
        connect(cmd.get("port"))
        return {"ok": True}
    if not bus:
        return {"ok": False, "error": "Not connected"}
    action = cmd.get("action")
    ids = [cmd["id"]] if "id" in cmd else list(STATE["motors"])
    if action == "torque":
        on = bool(cmd["on"])
        for i in ids:
            if on:
                # hold current pose so the joint doesn't jump when torque engages
                pos = bus.read(i, "present_position")
                if pos is not None:
                    bus.write(i, "goal_position", pos)
            bus.write(i, "torque_enable", 1 if on else 0)
        return {"ok": True}
    if action == "goal":
        m = STATE["motors"].get(cmd["id"])
        if not m:
            return {"ok": False, "error": "Unknown motor"}
        pos = max(m["min"], min(m["max"], int(cmd["position"])))
        # goal first, then torque: enabling torque with a stale goal makes the joint lunge
        bus.write(cmd["id"], "goal_position", pos)
        if bus.read(cmd["id"], "torque_enable") != 1:
            bus.write(cmd["id"], "torque_enable", 1)
        return {"ok": True, "position": pos}
    if action == "motion":
        for i in ids:
            if "speed" in cmd:
                bus.write(i, "goal_speed", int(cmd["speed"]))
            if "accel" in cmd:
                bus.write(i, "acceleration", int(cmd["accel"]))
        return {"ok": True}
    return {"ok": False, "error": f"Unknown action {action}"}


class Handler(BaseHTTPRequestHandler):
    def log_message(self, *args):
        pass

    def _json(self, obj, code=200):
        data = json.dumps(obj).encode()
        self.send_response(code)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(data)))
        self.end_headers()
        self.wfile.write(data)

    def do_GET(self):
        if self.path == "/api/state":
            return self._json(snapshot())
        if self.path in ("/", "/index.html"):
            data = (Path(__file__).parent / "index.html").read_bytes()
            self.send_response(200)
            self.send_header("Content-Type", "text/html; charset=utf-8")
            self.send_header("Content-Length", str(len(data)))
            self.end_headers()
            self.wfile.write(data)
            return
        self.send_error(404)

    def do_POST(self):
        if self.path != "/api/command":
            return self.send_error(404)
        body = self.rfile.read(int(self.headers.get("Content-Length", 0)))
        try:
            self._json(handle_command(json.loads(body)))
        except Exception as e:  # noqa: BLE001
            self._json({"ok": False, "error": str(e)}, 500)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--port", help="serial port (auto-detect if omitted)")
    ap.add_argument("--http", type=int, default=8101)
    args = ap.parse_args()
    connect(args.port)
    print(f"Serial: {STATE['port']} baud={STATE['baud']} motors={list(STATE['motors'])} {STATE['error'] or ''}")
    print(f"UI: http://localhost:{args.http}")
    ThreadingHTTPServer(("127.0.0.1", args.http), Handler).serve_forever()


if __name__ == "__main__":
    main()
