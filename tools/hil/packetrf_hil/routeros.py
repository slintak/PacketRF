"""RouterOS output parsing helpers shared across HIL tooling."""

from __future__ import annotations

import re


def parse_routeros_as_value_rows(output: str) -> list[dict[str, str]]:
    """Parse RouterOS `print as-value` output into key/value rows."""

    rows: list[dict[str, str]] = []
    for line in output.splitlines():
        raw = line.strip()
        if not raw or raw.startswith(";;;"):
            continue
        row: dict[str, str] = {}
        for key, value in re.findall(r'([^\s=]+)=(".*?"|[^\s]+)', raw):
            if value.startswith('"') and value.endswith('"'):
                value = value[1:-1]
            row[key] = value
        if row:
            rows.append(row)
    return rows

