"""Minimal Feetech STS/SCS bus driver (STS3215 servos used in SO-101) over pyserial."""
import threading
import time

import serial

# STS3215 control table (little-endian, 2-byte words)
REG = {
    "id": (5, 1),
    "baud": (6, 1),
    "min_limit": (9, 2),
    "max_limit": (11, 2),
    "homing_offset": (31, 2),
    "torque_enable": (40, 1),
    "acceleration": (41, 1),
    "goal_position": (42, 2),
    "goal_time": (44, 2),
    "goal_speed": (46, 2),
    "lock": (55, 1),
    "present_position": (56, 2),
    "present_speed": (58, 2),
    "present_load": (60, 2),
    "present_voltage": (62, 1),
    "present_temperature": (63, 1),
    "moving": (66, 1),
    "present_current": (69, 2),
}

PING, READ, WRITE, SYNC_WRITE = 0x01, 0x02, 0x03, 0x83


class FeetechBus:
    def __init__(self, port, baudrate=1_000_000, timeout=0.02):
        self.ser = serial.Serial(port, baudrate=baudrate, timeout=timeout)
        self.lock = threading.Lock()

    def close(self):
        self.ser.close()

    @staticmethod
    def _checksum(body):
        return (~sum(body)) & 0xFF

    def _send(self, sid, instr, params=b""):
        body = bytes([sid, len(params) + 2, instr]) + bytes(params)
        pkt = b"\xff\xff" + body + bytes([self._checksum(body)])
        self.ser.reset_input_buffer()
        self.ser.write(pkt)

    def _recv(self):
        # find header
        hdr = b""
        deadline = time.time() + 0.05
        while time.time() < deadline:
            b = self.ser.read(1)
            if not b:
                continue
            hdr = (hdr + b)[-2:]
            if hdr == b"\xff\xff":
                break
        else:
            return None
        head = self.ser.read(2)
        if len(head) < 2:
            return None
        sid, length = head[0], head[1]
        rest = self.ser.read(length)
        if len(rest) < length:
            return None
        err, params, chk = rest[0], rest[1:-1], rest[-1]
        if self._checksum(bytes([sid, length]) + rest[:-1]) != chk:
            return None
        return sid, err, params

    def ping(self, sid):
        with self.lock:
            self._send(sid, PING)
            return self._recv() is not None

    def read(self, sid, name):
        addr, size = REG[name]
        with self.lock:
            self._send(sid, READ, bytes([addr, size]))
            r = self._recv()
        if r is None or len(r[2]) < size:
            return None
        p = r[2]
        val = p[0] if size == 1 else p[0] | (p[1] << 8)
        if name == "present_load":
            val = -(val & 0x3FF) if val & 0x400 else val  # sign-magnitude, bit 10, units 0.1%
        elif name in ("present_speed", "present_current") and val & 0x8000:
            val = -(val & 0x7FFF)  # sign-magnitude, bit 15
        return val

    def read_block(self, sid, addr, size):
        with self.lock:
            self._send(sid, READ, bytes([addr, size]))
            r = self._recv()
        if r is None or len(r[2]) < size:
            return None
        return r[2]

    def write(self, sid, name, value):
        addr, size = REG[name]
        data = bytes([value & 0xFF]) if size == 1 else bytes([value & 0xFF, (value >> 8) & 0xFF])
        with self.lock:
            self._send(sid, WRITE, bytes([addr]) + data)
            if sid != 0xFE:
                return self._recv() is not None
        return True

    def status(self, sid):
        """Read position..current (regs 56-70) in one transaction."""
        p = self.read_block(sid, 56, 15)
        if p is None:
            return None

        def w(i):
            return p[i] | (p[i + 1] << 8)

        def signed(v):
            return -(v & 0x7FFF) if v & 0x8000 else v

        return {
            "position": w(0),
            "speed": signed(w(2)),
            "load": (-(w(4) & 0x3FF) if w(4) & 0x400 else w(4)) / 10.0,  # % of max torque
            "voltage": p[6] / 10.0,
            "temperature": p[7],
            "moving": p[10],
            "current": signed(w(13)),
        }
