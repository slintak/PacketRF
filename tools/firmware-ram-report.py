#!/usr/bin/env python3
"""Print a RAM usage breakdown for a firmware ELF."""

from __future__ import annotations

import argparse
import os
import re
import subprocess
import sys
from collections import defaultdict
from dataclasses import dataclass
from pathlib import Path


RAM_SECTION_NAMES = {
    ".ram_vector_table",
    ".uninitialized_data",
    ".data",
    ".bss",
    ".heap",
    ".stack1_dummy",
    ".stack_dummy",
}

RAM_ADDR_START = 0x20000000
RAM_ADDR_END = 0x21000000


@dataclass(frozen=True)
class SectionEntry:
    name: str
    size: int
    address: int


@dataclass(frozen=True)
class SymbolEntry:
    address: int
    size: int
    symbol_type: str
    name: str
    source: str | None


def run_command(command: list[str]) -> str:
    try:
        result = subprocess.run(
            command,
            check=True,
            capture_output=True,
            text=True,
        )
    except FileNotFoundError as exc:
        raise SystemExit(f"Required tool not found: {command[0]}") from exc
    except subprocess.CalledProcessError as exc:
        message = exc.stderr.strip() or exc.stdout.strip() or "command failed"
        raise SystemExit(f"Command failed: {' '.join(command)}\n{message}") from exc
    return result.stdout


def parse_size_sections(output: str) -> list[SectionEntry]:
    sections: list[SectionEntry] = []
    for line in output.splitlines():
        parts = line.split()
        if len(parts) != 3:
            continue
        name, size_str, addr_str = parts
        if not name.startswith("."):
            continue
        try:
            size = int(size_str)
            address = int(addr_str)
        except ValueError:
            continue
        if name in RAM_SECTION_NAMES:
            sections.append(SectionEntry(name=name, size=size, address=address))
    return sections


def strip_line_suffix(path: str) -> str:
    if path in {"??:?", "?"}:
        return path
    match = re.match(r"^(.*?):\d+(?:\s+\(discriminator\s+\d+\))?$", path)
    if match:
        return match.group(1)
    return path


def parse_nm_symbols(output: str, repo_root: Path) -> list[SymbolEntry]:
    symbols: list[SymbolEntry] = []
    for raw_line in output.splitlines():
        if not raw_line.strip():
            continue
        left, sep, right = raw_line.partition("\t")
        fields = left.split(maxsplit=3)
        if len(fields) < 4:
            continue
        addr_str, size_str, symbol_type, name = fields
        try:
            address = int(addr_str, 16)
            size = int(size_str, 16)
        except ValueError:
            continue
        if size <= 0:
            continue
        if not (RAM_ADDR_START <= address < RAM_ADDR_END):
            continue
        source = None
        if sep:
            source_text = right.strip()
            if source_text and source_text != "??:?":
                source_path = strip_line_suffix(source_text)
                source = normalize_path(source_path, repo_root)
        symbols.append(
            SymbolEntry(
                address=address,
                size=size,
                symbol_type=symbol_type,
                name=name,
                source=source,
            )
        )
    return symbols


def normalize_path(path_text: str, repo_root: Path) -> str:
    path = Path(path_text)
    if path.is_absolute():
        try:
            return path.relative_to(repo_root).as_posix()
        except ValueError:
            return path.as_posix()
    return path.as_posix()


def classify_module(source: str | None) -> str:
    if not source:
        return "<unknown>"
    if source.startswith("/"):
        return "toolchain"
    parts = source.split("/")
    if not parts:
        return source
    if parts[0] == "src":
        if len(parts) >= 2:
            return f"src/{parts[1]}"
        return "src"
    if parts[0] == "boards":
        return "boards"
    if parts[0].startswith("build-") and len(parts) >= 3 and parts[1] == "generated":
        return f"generated/{parts[2]}"
    if parts[0] == "generated" and len(parts) >= 2:
        return f"generated/{parts[1]}"
    if parts[0] == "third_party":
        if len(parts) >= 2:
            return f"third_party/{parts[1]}"
        return "third_party"
    if parts[0] == "pico-sdk":
        return "third_party/pico-sdk"
    if source.startswith("/usr/") or "arm-none-eabi" in source:
        return "toolchain"
    return parts[0]


def format_bytes(size: int) -> str:
    return f"{size:>8d} B"


def format_pct(value: int, total: int) -> str:
    if total <= 0:
        return "  n/a"
    return f"{(value / total) * 100.0:5.1f}%"


def append_table(
    lines: list[str],
    title: str,
    rows: list[tuple[str, int, str]],
    total: int,
) -> None:
    lines.append(title)
    if not rows:
        lines.append("  <none>")
        lines.append("")
        return
    for label, size, details in rows:
        suffix = f"  {details}" if details else ""
        lines.append(f"  {format_bytes(size)}  {format_pct(size, total)}  {label}{suffix}")
    lines.append("")


def build_report(elf_path: Path, sections: list[SectionEntry], symbols: list[SymbolEntry], top: int) -> str:
    section_total = sum(section.size for section in sections)
    data_bss_total = sum(section.size for section in sections if section.name in {".data", ".bss"})

    top_sections = sorted(sections, key=lambda section: section.size, reverse=True)
    top_symbols = sorted(symbols, key=lambda symbol: symbol.size, reverse=True)

    file_totals: dict[str, int] = defaultdict(int)
    module_totals: dict[str, int] = defaultdict(int)
    unknown_total = 0

    for symbol in symbols:
        if symbol.source:
            file_totals[symbol.source] += symbol.size
            module_totals[classify_module(symbol.source)] += symbol.size
        else:
            unknown_total += symbol.size

    symbol_total = sum(symbol.size for symbol in symbols)
    section_only_total = max(section_total - symbol_total, 0)

    lines: list[str] = []
    lines.append("======================================================================")
    lines.append("FIRMWARE RAM REPORT")
    lines.append("======================================================================")
    lines.append(f"ELF file:        {elf_path}")
    lines.append(f"data + bss:      {data_bss_total} B")
    lines.append(f"SRAM reserved:   {section_total} B")
    lines.append(f"RAM symbols:     {symbol_total} B")
    if section_only_total:
        lines.append(f"Section-only:    {section_only_total} B")
    if unknown_total:
        lines.append(f"Unknown source:  {unknown_total} B")
    lines.append("")

    append_table(
        lines,
        "RAM section summary",
        [(section.name, section.size, "") for section in top_sections],
        section_total,
    )

    append_table(
        lines,
        f"Top {min(top, len(top_symbols))} RAM symbols",
        [
            (
                symbol.name,
                symbol.size,
                symbol.source or "<unknown>",
            )
            for symbol in top_symbols[:top]
        ],
        section_total,
    )

    append_table(
        lines,
        f"Top {min(top, len(file_totals))} source files",
        [
            (source, size, "")
            for source, size in sorted(file_totals.items(), key=lambda item: item[1], reverse=True)[:top]
        ],
        section_total,
    )

    append_table(
        lines,
        f"Top {min(top, len(module_totals))} modules",
        [
            (module, size, "")
            for module, size in sorted(module_totals.items(), key=lambda item: item[1], reverse=True)[:top]
        ],
        section_total,
    )

    return "\n".join(lines).rstrip() + "\n"


def parse_args() -> argparse.Namespace:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--elf", required=True, help="Path to the firmware ELF")
    parser.add_argument("--output", help="Optional output file path")
    parser.add_argument("--top", type=int, default=15, help="How many top entries to print per table")
    parser.add_argument("--repo-root", default=os.getcwd(), help="Repository root for path normalization")
    return parser.parse_args()


def main() -> int:
    args = parse_args()
    elf_path = Path(args.elf).resolve()
    repo_root = Path(args.repo_root).resolve()

    if not elf_path.is_file():
        raise SystemExit(f"ELF file not found: {elf_path}")

    size_output = run_command(["arm-none-eabi-size", "-A", str(elf_path)])
    nm_output = run_command(["arm-none-eabi-nm", "-S", "-l", "-C", "--size-sort", str(elf_path)])

    sections = parse_size_sections(size_output)
    symbols = parse_nm_symbols(nm_output, repo_root)

    report = build_report(elf_path, sections, symbols, max(args.top, 1))
    sys.stdout.write(report)

    if args.output:
        output_path = Path(args.output)
        output_path.parent.mkdir(parents=True, exist_ok=True)
        output_path.write_text(report, encoding="utf-8")

    return 0


if __name__ == "__main__":
    raise SystemExit(main())
