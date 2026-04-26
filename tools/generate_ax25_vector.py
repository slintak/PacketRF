#!/usr/bin/env python3

import math
import os
import json
import random
import shutil
import socket
import subprocess
import sys
import time
from pathlib import Path

BASE_DIR = Path(__file__).resolve().parent
OUTPUT_DIR = BASE_DIR / "packet_radio_vectors"
SAMPLE_RATE = 44100
CALLSIGN = "OK5VAS"
SSID = 1

PLAYBACK = "hw:Loopback,0,0"
CAPTURE = "hw:Loopback,1,0"
DW_INPUT = "null"
DW_PORT = 8001
STARTUP_TIMEOUT = 5.0
AUDIO_WARMUP_S = 2.0
PRE_ROLL_S = 0.25
POST_ROLL_S = 0.75
PIPELINE_LATENCY_S = 2.0
BIT_STUFFING_MARGIN = 1.25
PAYLOAD_SEED = 0xA825

MODES = [
    ("300", 300),
    ("1200", 1200),
    ("2400", 2400),
    ("4800", 4800),
    ("9600", 9600),
]

# ---------- AX25 ----------


def ax25_addr(call, ssid, last):
    call = call.upper().ljust(6)
    b = [(ord(c) << 1) & 0xFE for c in call]
    ssid_byte = 0x60 | ((ssid & 0x0F) << 1) | (1 if last else 0)
    return bytes(b + [ssid_byte])


def build_frame(payload):
    dst = ax25_addr("QST", 0, False)
    src = ax25_addr(CALLSIGN, SSID, True)
    control = bytes([0x03])  # UI
    pid = bytes([0xF0])      # no L3
    return dst + src + control + pid + payload


# ---------- KISS ----------


def kiss_wrap(frame):
    FEND = 0xC0
    FESC = 0xDB
    TFEND = 0xDC
    TFESC = 0xDD

    out = bytearray([FEND, 0x00])
    for b in frame:
        if b == FEND:
            out += bytes([FESC, TFEND])
        elif b == FESC:
            out += bytes([FESC, TFESC])
        else:
            out.append(b)
    out.append(FEND)
    return bytes(out)


# ---------- payloady ----------

def generate_payloads():
    rng = random.Random(PAYLOAD_SEED)
    payloads = []

    payloads.append(("empty", b""))
    payloads.append(("hello", b"Hello world"))

    payloads.append(("all_bytes", bytes(range(256))))
    payloads.append(("zeros", b"\x00" * 64))
    payloads.append(("ff", b"\xFF" * 64))

    payloads.append(("flag_bytes", b"\x7E" * 32))
    payloads.append(("kiss_bytes", b"\xC0\xDB" * 32))

    payloads.append(("short", bytes(rng.randrange(256) for _ in range(8))))
    payloads.append(("medium", bytes(rng.randrange(256) for _ in range(128))))
    payloads.append(("long", bytes(rng.randrange(256) for _ in range(512))))

    return payloads


# ---------- tools ----------

def check_tool(name):
    if shutil.which(name) is None:
        print(f"ERROR: {name} not found")
        sys.exit(1)


def wait_for_tcp(host, port, timeout):
    deadline = time.time() + timeout
    while time.time() < deadline:
        try:
            with socket.create_connection((host, port), timeout=0.5):
                return True
        except OSError:
            time.sleep(0.1)
    return False


def start_direwolf(mode):
    cfg = f"""
ADEVICE {DW_INPUT} {PLAYBACK}
CHANNEL 0
MYCALL {CALLSIGN}-{SSID}
MODEM {mode}
KISSPORT {DW_PORT}
"""
    cfg_path = OUTPUT_DIR / f"dw_{mode}.conf"
    cfg_path.write_text(cfg)

    proc = subprocess.Popen(
        ["direwolf", "-c", str(cfg_path), "-t", "0"],
        stdout=subprocess.DEVNULL,
        stderr=subprocess.DEVNULL
    )

    if not wait_for_tcp("127.0.0.1", DW_PORT, STARTUP_TIMEOUT):
        stop_proc(proc)
        raise RuntimeError(f"Dire Wolf did not start KISS TCP on port {DW_PORT}")
    time.sleep(AUDIO_WARMUP_S)
    return proc


def stop_proc(p):
    if p:
        p.terminate()
        try:
            p.wait(timeout=2)
        except:
            p.kill()


def record_wav(path, duration):
    return subprocess.Popen([
        "arecord",
        "-D", CAPTURE,
        "-f", "S16_LE",
        "-r", str(SAMPLE_RATE),
        "-c", "1",
        "-d", str(duration),
        str(path)
    ])


def estimate_record_seconds(baud, frame_len):
    frame_bytes_with_fcs = frame_len + 2
    estimated_bits = (frame_bytes_with_fcs * 8 * BIT_STUFFING_MARGIN) + 64
    estimated_airtime = estimated_bits / float(baud)
    return max(1, math.ceil(PRE_ROLL_S + PIPELINE_LATENCY_S + estimated_airtime + POST_ROLL_S))


def send_kiss(data):
    s = socket.socket()
    s.connect(("127.0.0.1", DW_PORT))
    s.sendall(data)
    s.close()


# ---------- main ----------

def main():
    check_tool("direwolf")
    check_tool("arecord")

    OUTPUT_DIR.mkdir(exist_ok=True)

    payloads = generate_payloads()

    for name, mode in MODES:
        print(f"=== MODE {name} ===")

        for pname, payload in payloads:
            frame = build_frame(payload)
            kiss = kiss_wrap(frame)

            wav_path = OUTPUT_DIR / f"{name}_{pname}.wav"
            json_path = OUTPUT_DIR / f"{name}_{pname}.json"

            print(f"  -> {wav_path}")
            record_seconds = estimate_record_seconds(mode, len(frame))
            dw = start_direwolf(mode)
            try:
                rec = record_wav(wav_path, record_seconds)
                time.sleep(PRE_ROLL_S)
                send_kiss(kiss)
                rec.wait()
            finally:
                stop_proc(dw)

            meta = {
                "mode": name,
                "payload_len": len(payload),
                "payload_hex": payload.hex(),
                "frame_hex": frame.hex(),
                "kiss_hex": kiss.hex(),
                "record_seconds": record_seconds,
            }

            json_path.write_text(json.dumps(meta, indent=2))

    print("\nDONE")


if __name__ == "__main__":
    main()
