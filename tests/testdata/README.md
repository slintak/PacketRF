# Golden Testdata

This directory stores pregenerated binary test artifacts used by host-side tests.

## Packet radio vectors

`packet_radio_vectors.tar.gz` contains the validated packet radio golden corpus
from `tools/packet_radio_vectors/`.

The archive is committed on purpose:

- generating the WAV corpus depends on Linux audio loopback behavior,
- Dire Wolf timing and buffering vary across systems,
- host tests should consume stable golden data rather than regenerate it.

Host-test CMake extracts the archive into:

`build-host-tests/testdata/packet_radio_vectors/`

The generator and validator scripts under `tools/` remain maintenance tools for
intentional corpus refreshes, not a dependency of normal test runs.
