# Artifacts

Each run creates a timestamped artifact root:

`<root>/<UTC timestamp>/`

Example:

`/tmp/hil-artifacts/20260324T133822Z/`

## Structure

`session/`:

- `flash.log`: all flash backend commands with stdout/stderr and exit codes,
- `flash-preflight.log`: preflight probe output before erase/flash starts,
- `uart-session.log`: continuous debug UART log for the full test run,
- `control.json`: session control transcript (pretty-printed JSON blocks),
- `pytest-output.log`: pytest progress, skip reasons, and fail longrepr output,
- `bootstrap-admin-key.pem`: temporary admin key generated for bootstrap,
- `bootstrap-device-identity.json`: key id captured from `/crypto/device`.

`tests/<sanitized nodeid>/`:

- transport-specific transcripts (for example `serial-control.json`, `coap_usb-control.json`),
- per-test helper outputs when needed.

## Required Artifacts

The sanity test requires these files to exist and be non-empty:

- `session/flash.log`
- `session/uart-session.log`
- `session/control.json`
- `session/pytest-output.log`

If any of these files is missing or empty, the run fails.

Default root:

`/tmp/hil-artifacts/`

Override via:

`--hil-artifacts /path/to/root`

File naming is sanitized from pytest node ids to keep paths portable.
