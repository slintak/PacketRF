from __future__ import annotations

from .app import (
    MgmtShellCompleter,
    _build_device_request,
    _dispatch,
    _parse_device_uri,
    _parse_shell_path_args,
    _response_values,
    _response_value_types,
    _run_shell_line,
    build_parser,
    main,
    parse_args,
)

__all__ = [
    "MgmtShellCompleter",
    "_build_device_request",
    "_dispatch",
    "_parse_device_uri",
    "_parse_shell_path_args",
    "_response_values",
    "_response_value_types",
    "_run_shell_line",
    "build_parser",
    "main",
    "parse_args",
]


if __name__ == "__main__":
    raise SystemExit(main())
