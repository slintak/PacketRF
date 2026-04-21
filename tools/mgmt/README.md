# PacketRF Management CLI and Library

`tools/mgmt` is the standalone Python management toolkit for PacketRF firmware.
It includes:
- a CLI (`prf-mgmt`) for interactive and non-interactive device control
- a reusable Python library (`MgmtClient`, `SchemaDiscovery`) for scripts/tools
- a local mock device server (`prf-mock`) for development without hardware

## Transport and Protocol

The tool talks to the transport-neutral management model over:
- CoAP on `POST /mgmt`
- PacketRF serial control transport

The inner CBOR payload carries command paths such as:
- `/system/status`
- `/interface/np2/set`

## Install / Run

From repo root:

```sh
uv run --project tools/mgmt prf-mgmt --help
```

From `tools/mgmt`:

```sh
uv run prf-mgmt --help
```

## CLI Overview

The CLI has one generic device command entrypoint:
- `cmd /command/path [key=value ...]`

It also supports direct path shorthand:
- `prf-mgmt --uri ... /command/path [key=value ...]`
- `prf-mgmt --uri ... script <file|->` for batch execution from a script file/stdin

Key management and bootstrap commands are available in non-interactive mode:
- `admin-key ...`
- `device-key ...`
- `bootstrap ...`

Interactive shell is intentionally schema/path focused:
- execute only device command paths
- local shell commands: `help`, `refresh`, `exit`, `quit`
- management/bootstrap subcommands are blocked inside shell

## Common Commands

```sh
uv run prf-mgmt --uri coap://192.168.42.1:5683 cmd /system/status
uv run prf-mgmt --uri coap://192.168.42.1:5683 cmd /interface/np2/status
uv run prf-mgmt --uri coap://192.168.42.1:5683 cmd /interface/np2/set enabled=true mtu=1400
uv run prf-mgmt --uri coap://192.168.42.1:5683 shell
uv run prf-mgmt --uri coap://192.168.42.1:5683 script ./my-commands.mgmt
```

Schema export (JSON):

```sh
uv run prf-mgmt --uri coap://192.168.42.1:5683 schema-export
```

Batch script format:

- one command per line
- empty lines are ignored
- `#` starts a comment
- inline comments are supported (`/system/status  # note`)
- execution stops on first error (`batch_error=line N ...`)

Run from stdin:

```sh
cat ./my-commands.mgmt | uv run prf-mgmt --uri coap://192.168.42.1:5683 script -
```

Example script:

```text
# comments are allowed
/system/status
/interface/list
/interface/us0/set mode=from-pool pool=pool1
```

## Schema Discovery

Schema discovery is a first-class part of the library API (`mgmt.discovery`):
- traverse schema catalogs and targets
- build command tree in memory
- resolve templated paths (for example `<iface>`)
- provide key type metadata for validation/rendering

Library usage:

```python
from mgmt import MgmtClient

with MgmtClient("coap://192.168.42.1:5683") as client:
    discovery = client.discovery()
    roots = discovery.get_roots()
    command_paths = discovery.get_command_paths()
    set_keys = discovery.get_set_keys_for_path("/interface/np2/set")
    schema = discovery.get_schema_for_path("/interface/np2/set")
    full = discovery.as_dict()
```

Command response API:

```python
from mgmt import MgmtClient

with MgmtClient("coap://192.168.42.1:5683") as client:
    response = client.command("/system/status")
    # response["payload"] is normalized payload map (already unwrapped)
    raw = client.command("/system/status", raw_response=True)  # optional wire-like shape
```

### Partial / Targeted Schema Access

You can load/query only what you need:
- specific catalog: `get_schema_catalog("/interface/schema")`
- specific target: `get_schema_target("/interface/np2/schema")`
- specific command path: `get_schema_for_path("/interface/np2/set")`
- filtered export: `as_dict(path_prefix="/interface")`

## Schema Cache (CLI)

Persistent cache is CLI-only and handled in `mgmt/cli/schema_cache.py`.
The library discovery itself is cache-store agnostic.

CLI cache behavior:
- keyed by device identity (`serial_number`/`serial`, `schema_id`, `schema_profile`)
- reused when identity matches
- invalidated on schema-related protocol errors (`not_found`, `invalid_request`)
- stored at:
  - `$XDG_CONFIG_HOME/packetrf/cache/schema_cache.json` when `XDG_CONFIG_HOME` is set
  - otherwise `~/.config/packetrf/cache/schema_cache.json`
- legacy cache location `~/.cache/packetrf/schema_cache.json` is migrated automatically

Interactive shell history:
- stored at:
  - `$XDG_CONFIG_HOME/packetrf/mgmt_history` when `XDG_CONFIG_HOME` is set
  - otherwise `~/.config/packetrf/mgmt_history`
- legacy history location `~/.cache/packetrf/mgmt_history` is migrated automatically

Trusted device key store behavior:
- keyed by immutable device `serial_number` from `/system/status`
- not keyed by transport URI (serial path / host / port may change)

## Schema Modes and Slow Links

`--schema-mode` controls network/cache behavior:

- `auto` (default):
  - use cache, fetch missing schema data from device
  - best UX and validation/formatting quality

- `cache-only`:
  - use only local cache, no schema network fetch
  - useful on slow/unreliable links
  - if cache is incomplete, validation/help/completion are limited

- `off`:
  - disable schema usage entirely
  - this is the ultra-saving mode for very low-bandwidth links
  - sends commands without schema fetch/validation assistance

Practical guidance:
- normal LAN/local serial: use `auto`
- slow legacy radio / expensive link: use `cache-only` or `off`

## Mock Device (No Hardware Needed)

Start mock server:

```sh
uv run prf-mock
```

Then use CLI against it:

```sh
uv run prf-mgmt --uri coap://127.0.0.1:5683 --request-auth off shell
uv run prf-mgmt --uri coap://127.0.0.1:5683 --request-auth off schema-export
```

## Authentication

`--request-auth auto|on|off`

- `auto`: sign when admin key is configured
- `on`: require signed request/response handling
- `off`: never sign requests

## Package Layout

- `mgmt/cli/main.py`: CLI entrypoint
- `mgmt/cli/app.py`: CLI/shell behavior and dispatch
- `mgmt/cli/schema_cache.py`: CLI persistent schema cache wrapper
- `mgmt/discovery/`: reusable schema discovery library API
- `mgmt/mgmt_client.py`: script-friendly high-level client
- `mgmt/client.py`: session/signing/verification logic
- `mgmt/transport.py`: CoAP/serial transport wrappers
- `mgmt/cli/render.py`: terminal output formatting

## Tests

```sh
uv sync --project tools/mgmt --extra dev
uv run --project tools/mgmt pytest -q
```
