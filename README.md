# PacketRF

PacketRF is firmware for RP2350-based packet radio nodes. The
current focus is a clean, modern implementation of
[New Packet Radio](https://hackaday.io/project/164092-npr-new-packet-radio)
on the SI4463 transceiver, with a longer-term goal of growing into a
general experimentation platform for IP-over-RF networks and DTN-over-RF
networks. From the host side a PacketRF node is a normal IPv4 (or DTN) network
interface; on the air side it is whatever protocol the firmware is currently
running.

For an in-depth introduction, the documentation is at
[docs/INDEX.md](./docs/INDEX.md).

This README covers the practical bits: how to install and use the
release artifacts as a regular user, and how to build the firmware
from source as a developer.

## For users

### What a release contains

Release assets are on
[GitHub Releases](https://github.com/slintak/PacketRF/releases):

- firmware images per board variant:
  - `packetrf_fw-rfbb-a-release.uf2` / `.bin` / `.elf`
  - `packetrf_fw-pico2-release.uf2` / `.bin` / `.elf`
- firmware size reports:
  - `packetrf_fw-rfbb-a-release-report.txt`
  - `packetrf_fw-pico2-release-report.txt`
- the host-side management tool:
  - `packetrf_mgmt-<version>-py3-none-any.whl`
  - `packetrf_mgmt-<version>.tar.gz`

For first-time setup of a fresh device, walk through
[docs/quick-start.md](./docs/quick-start.md). The full reference for
the management tool itself is
[docs/mgmt-cli.md](./docs/mgmt-cli.md).

### Flashing firmware

The simplest path is UF2 drag-and-drop in BOOTSEL mode:

1. Put the board into BOOTSEL mode.
2. Mount the new USB mass-storage volume that appears.
3. Copy the matching `*.uf2` file for your board onto it.

Wiring, board variants and hardware notes are in
[docs/hardware.md](./docs/hardware.md).

### Installing `prf-mgmt`

Recommended (isolated install via `pipx`):

```sh
pipx install ./packetrf_mgmt-<version>-py3-none-any.whl
```

Direct install from a published release asset:

```sh
pipx install "packetrf-mgmt @ https://github.com/slintak/PacketRF/releases/download/v<version>/packetrf_mgmt-<version>-py3-none-any.whl"
```

Or, if you prefer a regular venv:

```sh
python -m venv .venv
. .venv/bin/activate
python -m pip install ./packetrf_mgmt-<version>-py3-none-any.whl
```

Verify with `prf-mgmt --help`.

### Scenario scripts

The `scenarios/` directory contains ready-to-run management
scenarios that are normally run from a release install:

- `scenarios/dump-all-configs.mgmt`
- `scenarios/configure-us0-from-np2-dhcp.mgmt`

Run one with:

```sh
prf-mgmt --uri coap://192.168.42.1 --admin-key default \
         script scenarios/dump-all-configs.mgmt
```

Scripts are plain text — one command per line, `#` for comments,
execution stops on the first error. See
[docs/mgmt-cli.md](./docs/mgmt-cli.md#scenario-scripts) for the
details.

### Where to read next

User-facing documentation starts at
[docs/INDEX.md](./docs/INDEX.md), and from there:

- [Supported Hardware](./docs/hardware.md)
- [Quick Start](./docs/quick-start.md)
- [New Packet Radio in PacketRF](./docs/new-packet-radio.md)
- [PacketRF Operating Guide](./docs/operating-guide.md)
- [Management CLI Guide](./docs/mgmt-cli.md)

## For developers

### Repository layout

- `app/` — firmware composition root, startup and runtime wiring
- `boards/` — board definitions and pin mappings
- `src/` — reusable firmware modules
- `docs/` — project and operator-facing documentation
- `tools/` — host-side tools and helper projects
- `tests/` — shared host-test data
- `scenarios/` — example management scenario scripts

### Build dependencies (Ubuntu/Linux)

```sh
sudo apt update
sudo apt install -y \
    git cmake ninja-build build-essential \
    python3 python3-venv \
    gcc-arm-none-eabi binutils-arm-none-eabi
```

Some distributions package `arm-none-eabi` newlib separately. If a
build later fails with missing C library objects, install the
matching newlib package as well.

Optional but useful:

- `picotool` for BOOTSEL flashing from CMake targets,
- `docker` for running the full build toolchain in a container
  (`make docker/build`, `make docker/run`),
- `uv` for the Python tooling (`prf-mgmt` and the host-side helper
  projects).

### Cloning

```sh
git clone --recursive https://github.com/slintak/PacketRF.git
cd PacketRF
```

If you cloned without submodules:

```sh
git submodule update --init --recursive
```

### `make`-based workflow

The top-level `make` wrapper hides the CMake preset noise. Listing
the available commands:

```sh
make help
```

A typical inner loop:

```sh
make test
make compile
make flash
```

Defaults: `BOARD=rfbb-a`, `BUILD=debug`. Common variants:

```sh
make compile BOARD=pico2
make flash    BOARD=pico2
make compile BUILD=release
```

Management helpers wired into the same Makefile:

```sh
make mgmt
make mgmt-cmd CMD="/system/status"
make bootstrap CODE=0110 ADMIN_KEY=default
```

Documentation build:

```sh
make docs
```

### Docker build workflow (no local toolchain install)

If you do not want to install the full build toolchain locally, you
can build and run inside the project CI tools container.

Build the local image:

```sh
make docker/build
```

Start an interactive shell in the container with this repository
mounted as the working directory:

```sh
make docker/run
```

Then run the usual commands inside the container, for example:

```sh
make compile
make test
```

Optional image tag override:

```sh
make docker/build DOCKER_CI_IMAGE=packetrf-ci-tools:test
make docker/run DOCKER_CI_IMAGE=packetrf-ci-tools:test
```

### Manual CMake reference

The presets `make` uses underneath, in case you want to talk to
CMake directly:

```sh
cmake --preset packetrf-rfbb-a-debug
cmake --build --preset packetrf-rfbb-a-debug --target packetrf_fw

cmake --build --preset packetrf-rfbb-a-debug --target flash
```

Host tests:

```sh
cmake --workflow --preset tests
```

### Developer documentation

For contributors, the right reading order is:

1. [docs/platform-architecture.md](./docs/platform-architecture.md) —
   the firmware in one diagram and a few paragraphs.
2. [docs/new-packet-radio.md](./docs/new-packet-radio.md) — what NPR
   is and what it expects from the implementation.
3. [docs/module-index.md](./docs/module-index.md) — the per-module
   developer pages, organized by area.
4. [tools/README.md](./tools/README.md) — host-side tooling and HIL
   infrastructure.

The [NEP](./docs/nep/README.md) directory contains the
protocol-facing extension proposals; read those before suggesting
changes to NPR-on-air behavior.

## Status

PacketRF is active engineering work. NPR is already usable and
interoperable with the original NPR firmware ecosystem.

## Legal note

PacketRF is intended for licensed amateur radio operators and for
developers working within their local rules, band plans, and power
limits. Nothing in this firmware enforces regulatory compliance for
you; that is your job, not ours.
