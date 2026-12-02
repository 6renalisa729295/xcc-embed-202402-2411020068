#!/usr/bin/env python3
"""STM32 experiment-7 serial -> HTTP gateway.

Usage:
  python gateway.py --port COM3 --baud 115200
  python gateway.py --simulate          # software-only demo, never for hardware acceptance

HTTP:
  GET  /              web page
  GET  /api/data      latest cached sample + status + history
  POST /api/sync      queue date/time sync (JSON body optional, defaults to PC local time)

The 202 response means "queued", not "device confirmed". Wait for ACK/TIME in /api/data.
"""
from __future__ import annotations

import argparse
import json
import os
import re
import sys
import threading
import time
from collections import deque
from datetime import datetime
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

try:
    import serial
    from serial.tools import list_ports
except Exception:  # pyserial is optional in --simulate mode
    serial = None
    list_ports = None

# 板载 CMSIS-DAP 的 USB CDC：VID_C251 & PID_F001
BOARD_VID_PID = "C251"

HERE = Path(__file__).resolve().parent
ENV_RE = re.compile(
    r"^ENV,(\d{4}),(\d{2}),(\d{2}),(\d{2}),(\d{2}),(\d{2}),(\d{1,3}),(\d{1,3})$"
)

state_lock = threading.Lock()
state = {
    "connected": False,
    "port": None,
    "baud": None,
    "simulated": False,
    "status": "disconnected",
    "latest": None,
    "history": deque(maxlen=180),
    "sensor_error": None,
    "last_error": None,
    "sync": {
        "status": "idle",
        "last_result": None,
        "last_time": None,
        "queued_at": None,
    },
}
pending_sync = {"dt": None}
# 自动校时：板子没有 RTC 电池，靠 PC 周期性推时间，LCD 与数码管才能一直显示电脑时间
AUTO_SYNC_PERIOD = 20.0
last_auto_sync = [0.0]
stop_event = threading.Event()


def now_iso() -> str:
    return datetime.now().isoformat(timespec="seconds")


def parse_iso(s: str | None) -> datetime | None:
    if not s:
        return None
    try:
        return datetime.fromisoformat(s)
    except ValueError:
        return None


def age_seconds() -> float | None:
    latest = state["latest"]
    if not latest:
        return None
    t = parse_iso(latest.get("received_at"))
    if not t:
        return None
    return max(0.0, (datetime.now() - t).total_seconds())


def set_status() -> None:
    if state["simulated"]:
        state["status"] = "simulated"
        return
    age = age_seconds()
    if not state["connected"]:
        state["status"] = "disconnected"
    elif state["sensor_error"]:
        state["status"] = "sensor_error"
    elif age is None or age > 7.0:
        state["status"] = "stale"
    else:
        state["status"] = "ok"


def apply_line(line: str) -> None:
    line = line.strip()
    if not line:
        return
    with state_lock:
        m = ENV_RE.match(line)
        if m:
            y, mo, d, h, mi, s, temp, hum = m.groups()
            sample = {
                "device_time": f"{y}-{mo}-{d} {h}:{mi}:{s}",
                "temp": int(temp),
                "hum": int(hum),
                "received_at": now_iso(),
            }
            state["latest"] = sample
            state["history"].append(sample)
            state["sensor_error"] = None
            state["last_error"] = None
            set_status()
            return

        if line.startswith("ERR,"):
            parts = line.split(",", 2)
            code = parts[1] if len(parts) > 1 else "UNKNOWN"
            if code == "INVALID":
                state["sync"]["last_result"] = "invalid"
                state["sync"]["status"] = "rejected"
            else:
                state["sensor_error"] = line
                state["last_error"] = line
            set_status()
            return

        if line == "ACK,P":
            state["last_error"] = None
            return

        if line == "ACK,T":
            state["sync"]["status"] = "accepted"
            state["sync"]["last_result"] = "accepted"
            state["sync"]["last_time"] = now_iso()
            return

        if line.startswith("TIME,"):
            state["sync"]["status"] = "confirmed"
            state["sync"]["last_result"] = "confirmed"
            state["sync"]["last_time"] = now_iso()
            return

        if line.startswith("ACK,BOOT"):
            state["last_error"] = None
            return

        state["last_error"] = line


def build_time_frame(dt: datetime) -> bytes:
    yy = dt.year - 2000
    if not (0 <= yy <= 99):
        raise ValueError("year out of range")
    payload = [yy, dt.month, dt.day, dt.hour, dt.minute, dt.second]
    chk = 0
    for b in payload:
        chk ^= b
    payload.append(chk)
    return bytes(payload)


def pick_board_port(hint: str) -> str:
    """返回真正的板子串口名。

    优先按 CMSIS-DAP 的 VID 匹配（USB CDC 挂在 C251 复合设备上），
    这样可以避开被 ELTIMA 等虚拟串口占用的 COM 号；
    找不到就退回命令行给的 hint。
    """
    if list_ports is None:
        return hint
    cands = list(list_ports.comports())
    for p in cands:
        hwid = (p.hwid or "").upper()
        if BOARD_VID_PID in hwid:
            return p.device
    for p in cands:
        desc = (p.description or "")
        if "USB 串行设备" in desc or "USB Serial Device" in desc:
            return p.device
    return hint


def serial_worker(port: str, baud: int) -> None:
    ser = None
    buf = b""
    while not stop_event.is_set():
        if ser is None:
            port = pick_board_port(port)
            try:
                ser = serial.Serial(port, baud, timeout=0.2)
                with state_lock:
                    state["connected"] = True
                    state["port"] = port
                    state["baud"] = baud
                    set_status()
                print(f"[serial] connected {port} @ {baud}")
            except Exception as exc:
                with state_lock:
                    state["connected"] = False
                    set_status()
                print(f"[serial] cannot open {port}: {exc}; retrying", file=sys.stderr)
                stop_event.wait(2.0)
                continue

        # Send a queued sync request. 202 only means it reached this queue.
        with state_lock:
            queued = pending_sync["dt"]
        if queued is None and (time.time() - last_auto_sync[0]) >= AUTO_SYNC_PERIOD:
            last_auto_sync[0] = time.time()
            with state_lock:
                if pending_sync["dt"] is None:
                    pending_sync["dt"] = datetime.now()
                    state["sync"]["status"] = "auto"
            with state_lock:
                queued = pending_sync["dt"]
        if queued is not None:
            try:
                ser.write(b"\xFF")
                time.sleep(0.15)
                ser.reset_input_buffer()
                ser.write(build_time_frame(queued))
                with state_lock:
                    pending_sync["dt"] = None
                    state["sync"]["status"] = "sent"
                    state["sync"]["queued_at"] = now_iso()
                print(f"[sync] sent frame for {queued.isoformat(timespec='seconds')}")
            except Exception as exc:
                print(f"[sync] send failed: {exc}", file=sys.stderr)

        try:
            data = ser.read(256)
        except Exception as exc:
            print(f"[serial] read failed: {exc}", file=sys.stderr)
            try:
                ser.close()
            except Exception:
                pass
            ser = None
            with state_lock:
                state["connected"] = False
                set_status()
            continue

        if not data:
            continue
        buf += data
        while b"\n" in buf:
            raw, buf = buf.split(b"\n", 1)
            try:
                apply_line(raw.decode("utf-8", errors="replace").rstrip("\r"))
            except Exception as exc:
                print(f"[parse] {exc}", file=sys.stderr)

    if ser is not None:
        try:
            ser.close()
        except Exception:
            pass


def simulate_worker() -> None:
    with state_lock:
        state["simulated"] = True
        state["connected"] = True
        state["port"] = "SIMULATED"
        state["baud"] = 115200
        set_status()
    tick = 0
    while not stop_event.is_set():
        tick += 1
        sample = {
            "device_time": datetime.now().strftime("%Y-%m-%d %H:%M:%S"),
            "temp": 20 + (tick % 8),
            "hum": 40 + (tick % 11),
            "received_at": now_iso(),
            "simulated": True,
        }
        with state_lock:
            state["latest"] = sample
            state["history"].append(sample)
            if pending_sync["dt"] is not None:
                pending_sync["dt"] = None
                state["sync"]["status"] = "confirmed"
                state["sync"]["last_result"] = "confirmed (simulated)"
                state["sync"]["last_time"] = now_iso()
            set_status()
        stop_event.wait(1.0)


class Handler(BaseHTTPRequestHandler):
    server_version = "STM32Gateway/1.0"

    def _send(self, code: int, body: bytes, content_type: str) -> None:
        self.send_response(code)
        self.send_header("Content-Type", content_type)
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Access-Control-Allow-Origin", "*")
        self.send_header("Cache-Control", "no-store")
        self.end_headers()
        self.wfile.write(body)

    def _json(self, code: int, obj: dict) -> None:
        self._send(code, json.dumps(obj, ensure_ascii=False).encode("utf-8"),
                   "application/json; charset=utf-8")

    def do_GET(self) -> None:
        if self.path.startswith("/api/data"):
            with state_lock:
                age = age_seconds()
                payload = {
                    "server_time": now_iso(),
                    "connected": state["connected"],
                    "port": state["port"],
                    "baud": state["baud"],
                    "simulated": state["simulated"],
                    "status": state["status"],
                    "age_seconds": None if age is None else round(age, 1),
                    "latest": state["latest"],
                    "history": list(state["history"]),
                    "sync": dict(state["sync"]),
                    "last_error": state["last_error"],
                }
            self._json(200, payload)
            return

        if self.path in ("/", "/index.html"):
            path = HERE / "web" / "index.html"
            if path.exists():
                self._send(200, path.read_bytes(), "text/html; charset=utf-8")
            else:
                self._send(404, b"index.html missing", "text/plain; charset=utf-8")
            return

        self._send(404, b"not found", "text/plain; charset=utf-8")

    def do_POST(self) -> None:
        if not self.path.startswith("/api/sync"):
            self._send(404, b"not found", "text/plain; charset=utf-8")
            return
        try:
            length = int(self.headers.get("Content-Length", "0"))
            raw = self.rfile.read(length) if length else b"{}"
            body = json.loads(raw.decode("utf-8") or "{}")
        except Exception:
            body = {}

        dt_str = body.get("datetime")
        if dt_str:
            try:
                dt = datetime.fromisoformat(str(dt_str))
            except ValueError:
                self._json(400, {"error": "invalid datetime"})
                return
        else:
            dt = datetime.now()

        if dt.year < 2000 or dt.year > 2099:
            self._json(400, {"error": "year out of range"})
            return

        with state_lock:
            pending_sync["dt"] = dt
            state["sync"]["status"] = "queued"
            state["sync"]["queued_at"] = now_iso()
        # 202 == queued, not confirmed.
        self._json(202, {
            "status": "queued",
            "message": "202 means queued; wait for ACK/TIME before claiming success",
            "datetime": dt.isoformat(timespec="seconds"),
        })

    def log_message(self, fmt: str, *args) -> None:
        print("[http] " + (fmt % args))


def main() -> None:
    ap = argparse.ArgumentParser()
    ap.add_argument("--port", default="auto",
                    help="serial port; 'auto' (default) locates the board by USB VID")
    ap.add_argument("--baud", type=int, default=115200)
    ap.add_argument("--host", default="0.0.0.0")
    ap.add_argument("--http-port", type=int, default=8765)
    ap.add_argument("--simulate", action="store_true", help="software-only demo")
    args = ap.parse_args()

    if args.simulate:
        threading.Thread(target=simulate_worker, daemon=True).start()
    else:
        if serial is None:
            print("pyserial is required. Install: pip install -r requirements.txt",
                  file=sys.stderr)
            sys.exit(1)
        threading.Thread(target=serial_worker,
                         args=(args.port, args.baud), daemon=True).start()

    server = ThreadingHTTPServer((args.host, args.http_port), Handler)
    print(f"[http] http://{args.host}:{args.http_port}  (open on phone via PC IP:{args.http_port})")
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        pass
    finally:
        stop_event.set()
        server.server_close()


if __name__ == "__main__":
    main()
