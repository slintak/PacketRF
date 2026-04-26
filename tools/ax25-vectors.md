# AX.25 / Packet Radio Test Vectors

This tooling maintains deterministic golden vectors for AX.25 and packet-radio
signal processing tests.

It is meant for development and corpus refreshes, not for normal day-to-day
PacketRF operation.

## Scripts

### `generate_ax25_vector.py`

Generates:

- AX.25 frames
- KISS frames
- WAV captures representing the reference audio path

### `validate_vectors.py`

Checks the generated vectors by decoding them back through the reference tool
chain and comparing the result with the stored JSON metadata.

## Requirements

```sh
sudo apt update
sudo apt install -y direwolf alsa-utils ffmpeg socat
sudo modprobe snd-aloop
```

## Typical Use

Generate vectors:

```sh
python3 tools/generate_ax25_vector.py
```

Validate vectors:

```sh
python3 tools/validate_vectors.py
```

## Why These Vectors Exist

They provide stable reference data for:

- AFSK / G3RUH modem work
- AX.25 parser and decoder tests
- DSP pipeline verification
- future packet-radio protocol work in PacketRF
