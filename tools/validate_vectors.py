#!/usr/bin/env python3

import json
import socket
import subprocess
import sys
import time
from pathlib import Path

DW_PORT = 8001
SAMPLE_RATE = 44100
STARTUP_TIMEOUT = 5.0
IDLE_TIMEOUT = 1.0
BASE_DIR = Path(__file__).resolve().parent


def wait_for_tcp(host: str, port: int, timeout: float) -> bool:
    deadline = time.time() + timeout
    while time.time() < deadline:
        try:
            with socket.create_connection((host, port), timeout=0.5):
                return True
        except OSError:
            time.sleep(0.1)
    return False


def stop_proc(proc):
    if proc is None:
        return
    if proc.poll() is not None:
        return
    proc.terminate()
    try:
        proc.wait(timeout=2)
    except subprocess.TimeoutExpired:
        proc.kill()
        proc.wait(timeout=2)


def build_rx_config(mode: str, out_path: Path) -> None:
    out_path.write_text(
        f"""ADEVICE stdin null
CHANNEL 0
MYCALL OK5VAS-1
MODEM {mode}
KISSPORT {DW_PORT}
"""
    )


def decode_kiss_frames_from_buffer(buf: bytearray):
    FEND = 0xC0
    FESC = 0xDB
    TFEND = 0xDC
    TFESC = 0xDD

    frames = []

    while True:
        try:
            start = buf.index(FEND)
        except ValueError:
            buf.clear()
            break

        if start > 0:
            del buf[:start]

        try:
            end = buf.index(FEND, 1)
        except ValueError:
            break

        raw = bytes(buf[1:end])
        del buf[: end + 1]

        if not raw:
            continue

        unescaped = bytearray()
        i = 0
        while i < len(raw):
            b = raw[i]
            if b == FESC and i + 1 < len(raw):
                n = raw[i + 1]
                if n == TFEND:
                    unescaped.append(FEND)
                elif n == TFESC:
                    unescaped.append(FESC)
                else:
                    unescaped.append(n)
                i += 2
            else:
                unescaped.append(b)
                i += 1

        if not unescaped:
            continue

        cmd = unescaped[0]
        port = (cmd >> 4) & 0x0F
        command = cmd & 0x0F

        # KISS data frame only
        if command == 0x00:
            frames.append((port, bytes(unescaped[1:])))

    return frames


def collect_kiss_frames(sock: socket.socket, idle_timeout: float):
    sock.settimeout(idle_timeout)
    buf = bytearray()
    frames = []

    while True:
        try:
            chunk = sock.recv(4096)
            if not chunk:
                break
            buf.extend(chunk)
            frames.extend(decode_kiss_frames_from_buffer(buf))
        except socket.timeout:
            break

    return frames


def feed_wav_to_direwolf(wav_path: Path, stdin_pipe):
    ffmpeg = subprocess.Popen(
        [
            "ffmpeg",
            "-v",
            "error",
            "-i",
            str(wav_path),
            "-f",
            "s16le",
            "-ac",
            "1",
            "-ar",
            str(SAMPLE_RATE),
            "-",
        ],
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
    )

    try:
        assert ffmpeg.stdout is not None
        while True:
            chunk = ffmpeg.stdout.read(4096)
            if not chunk:
                break
            stdin_pipe.write(chunk)
        stdin_pipe.close()
        rc = ffmpeg.wait(timeout=15)
        if rc != 0:
            err = ffmpeg.stderr.read().decode("utf-8", errors="ignore")
            raise RuntimeError(f"ffmpeg failed for {wav_path}:\n{err}")
    finally:
        stop_proc(ffmpeg)


def run_validation(wav_path: Path, json_path: Path) -> bool:
    meta = json.loads(json_path.read_text())
    expected = bytes.fromhex(meta["frame_hex"])
    mode = meta["mode"]

    print(f"Validating: {wav_path.name}")

    cfg_path = wav_path.with_suffix(".validate.conf")
    build_rx_config(mode, cfg_path)

    direwolf = None
    sock = None

    try:
        direwolf = subprocess.Popen(
            [
                "direwolf",
                "-c",
                str(cfg_path),
                "-r",
                str(SAMPLE_RATE),
                "-b",
                "16",
                "-t",
                "0",
                "-q",
                "d",
                "-",
            ],
            stdin=subprocess.PIPE,
            stdout=subprocess.DEVNULL,
            stderr=subprocess.DEVNULL,
        )

        if not wait_for_tcp("127.0.0.1", DW_PORT, STARTUP_TIMEOUT):
            raise RuntimeError(f"Dire Wolf did not start KISS TCP on port {DW_PORT}")

        sock = socket.socket()
        sock.connect(("127.0.0.1", DW_PORT))

        # Flush anything already waiting on the socket
        pre_frames = collect_kiss_frames(sock, 0.2)
        if pre_frames:
            print(f"  ❌ Unexpected pre-existing decoded frames: {len(pre_frames)}")
            return False

        assert direwolf.stdin is not None
        feed_wav_to_direwolf(wav_path, direwolf.stdin)

        # Collect all frames decoded from the whole WAV
        frames = collect_kiss_frames(sock, IDLE_TIMEOUT)
        payloads = [frame for _port, frame in frames]

        if not payloads:
            print("  ❌ No frame decoded")
            return False

        if len(payloads) != 1:
            print(f"  ❌ Expected exactly 1 decoded frame, got {len(payloads)}")
            for idx, got in enumerate(payloads[:5]):
                print(f"  got[{idx}] : {got.hex()}")
            if len(payloads) > 5:
                print(f"  ... and {len(payloads) - 5} more decoded frames")
            return False

        if payloads[0] == expected:
            print("  ✅ OK")
            return True

        print("  ❌ Frame mismatch")
        print(f"  expected: {expected.hex()}")
        print(f"  got[0]  : {payloads[0].hex()}")
        return False

    finally:
        if sock is not None:
            sock.close()
        stop_proc(direwolf)
        try:
            cfg_path.unlink()
        except FileNotFoundError:
            pass


def main():
    base = BASE_DIR / "packet_radio_vectors"
    if not base.exists():
        print("Directory packet_radio_vectors does not exist.")
        sys.exit(1)

    all_ok = True

    for wav in sorted(base.glob("*.wav")):
        json_path = wav.with_suffix(".json")
        if not json_path.exists():
            continue
        ok = run_validation(wav, json_path)
        all_ok = all_ok and ok

    if not all_ok:
        print("\n❌ VALIDATION FAILED")
        sys.exit(1)

    print("\n✅ ALL TEST VECTORS OK")


if __name__ == "__main__":
    main()
