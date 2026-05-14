# PacketRF Third-Party Notices

This project includes and/or depends on third-party software components.
This file summarizes the main third-party components vendored in this
repository and their licenses.

## Vendored components in `third_party/`

- Catch2
  - Path: `third_party/Catch2`
  - License: Boost Software License 1.0 (BSL-1.0)
  - License file: `third_party/Catch2/LICENSE.txt`

- FreeRTOS-Kernel
  - Path: `third_party/FreeRTOS-Kernel`
  - License: MIT
  - License file: `third_party/FreeRTOS-Kernel/LICENSE.md`

- littlefs
  - Path: `third_party/littlefs`
  - License: BSD-3-Clause
  - License file: `third_party/littlefs/LICENSE.md`

- m.css
  - Path: `third_party/m.css`
  - License: MIT
  - License file: `third_party/m.css/COPYING`

- pico-sdk
  - Path: `third_party/pico-sdk`
  - License: BSD-3-Clause (top-level SDK license)
  - License file: `third_party/pico-sdk/LICENSE.TXT`

## Additional notes

- DHCP server-derived files under `src/net/dhcps/` include code adapted
  from Espressif ESP-IDF DHCP server implementation and are marked as:
  - License: Apache License 2.0
  - See file headers and `src/net/dhcps/README.md` for details.

## Python tooling dependencies

The host-side Python tools (`tools/mgmt`, `tools/hil`) also use third-party
Python packages resolved at install time. Their licenses are governed by
those upstream projects and should be reviewed in deployment/compliance
contexts where redistribution obligations apply.

## Project license

The PacketRF project license is provided in `LICENSE`.
