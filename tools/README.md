# Tools

This directory contains host-side utilities, standalone helper
scripts, and maintenance tooling for PacketRF development. Not
everything in here is part of the day-to-day operator workflow —
some of it is daily-use, some of it is test infrastructure, and some
of it is one-off engineering aid that happens to live in the same
tree.

## The two real subprojects

`tools/mgmt/` — the standalone Python management CLI and library
(`prf-mgmt`) for talking to PacketRF devices. This is the only
host-side tool a normal user actually needs. End-user documentation
lives in [docs/mgmt-cli.md](../docs/mgmt-cli.md).

`tools/hil/` — the hardware-in-the-loop framework used for
real-device testing. Useful if you are working on lab automation or
on the firmware itself; not part of normal operator workflow.

## Repository-level helper scripts

- `docs_docker.sh` — build the generated API documentation in Docker.
- `firmware-report.sh` — firmware size report helper.
- `firmware-ram-report.py` — RAM usage breakdown helper.
- `cloc-report.sh` — code metrics helper.
- `analyze_npr_deps.py` — NPR dependency-direction checker.

## AX.25 / packet-radio vector tooling

These scripts maintain the AX.25 / packet-radio golden vector corpus
used by host-side tests:

- `generate_ax25_vector.py`
- `validate_vectors.py`

They are documented in [ax25-vectors.md](./ax25-vectors.md).

## Which tools matter for which audience

If you are new to PacketRF and just want to talk to a device,
`tools/mgmt/` is the one you want. The `make mgmt` target in the
repository root runs it without installation hassle.

If you want to build the rendered documentation locally,
`tools/docs_docker.sh` is the easiest route — it sets up Doxygen
and the rendering pipeline in a container so you do not have to
install them on the host.

If you are working on lab automation and real-device tests,
`tools/hil/` is the framework. It assumes you have at least one
real PacketRF node on a serial port.
