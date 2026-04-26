#!/usr/bin/env python3
"""Simple include-graph analyzer for src/npr.

Builds module-level dependencies from local #include "npr/..." directives,
prints incoming/outgoing edges for key modules, reports include cycles, and
optionally enforces the dependency directions documented in tmp/ARCH.md.
"""

from __future__ import annotations

import argparse
import pathlib
import re
from collections import defaultdict

INCLUDE_RE = re.compile(r'^\s*#\s*include\s+"npr/([^"]+)"')


def module_name_for(path: pathlib.Path, npr_root: pathlib.Path) -> str:
    rel = path.relative_to(npr_root)
    parts = list(rel.parts)
    if parts[-1].endswith((".hpp", ".cpp")):
        parts[-1] = parts[-1].rsplit(".", 1)[0]
    return "/".join(parts)


def parse_edges(npr_root: pathlib.Path) -> dict[str, set[str]]:
    module_for_include: dict[str, str] = {}
    files = sorted(npr_root.rglob("*"))
    for path in files:
        if not path.is_file() or path.suffix not in {".hpp", ".cpp"}:
            continue
        module_for_include[str(path.relative_to(npr_root))] = module_name_for(path, npr_root)

    edges: dict[str, set[str]] = defaultdict(set)
    for path in files:
        if not path.is_file() or path.suffix not in {".hpp", ".cpp"}:
            continue
        src_module = module_name_for(path, npr_root)
        for line in path.read_text(encoding="utf-8", errors="ignore").splitlines():
            m = INCLUDE_RE.match(line)
            if not m:
                continue
            include_rel = m.group(1)
            target = module_for_include.get(include_rel)
            if target is None:
                continue
            if target != src_module:
                edges[src_module].add(target)
    for mod in module_for_include.values():
        edges.setdefault(mod, set())
    return edges


def find_cycles(edges: dict[str, set[str]]) -> list[list[str]]:
    color: dict[str, int] = {n: 0 for n in edges}
    stack: list[str] = []
    stack_idx: dict[str, int] = {}
    cycles: list[list[str]] = []

    def dfs(node: str) -> None:
        color[node] = 1
        stack_idx[node] = len(stack)
        stack.append(node)
        for nxt in sorted(edges[node]):
            c = color[nxt]
            if c == 0:
                dfs(nxt)
            elif c == 1:
                i = stack_idx[nxt]
                cycle = stack[i:] + [nxt]
                # canonical rotation for de-dup
                core = cycle[:-1]
                min_i = min(range(len(core)), key=lambda j: core[j])
                rot = core[min_i:] + core[:min_i] + [core[min_i]]
                if rot not in cycles:
                    cycles.append(rot)
        stack.pop()
        stack_idx.pop(node, None)
        color[node] = 2

    for n in sorted(edges):
        if color[n] == 0:
            dfs(n)
    return cycles


def reverse_edges(edges: dict[str, set[str]]) -> dict[str, set[str]]:
    rev: dict[str, set[str]] = defaultdict(set)
    for src, dsts in edges.items():
        rev.setdefault(src, set())
        for dst in dsts:
            rev[dst].add(src)
    return rev


def layer_name(module: str) -> str:
    parts = module.split("/")
    if len(parts) == 1:
        return "root"
    return parts[0]


def forbidden_layer_edges(edges: dict[str, set[str]]) -> list[tuple[str, str]]:
    allowed: dict[str, set[str]] = {
        "runtime": {"runtime", "mac", "phy", "stats", "common", "root"},
        "mac": {"mac", "frames", "ipv4", "stats", "common", "root"},
        "phy": {"phy", "stats", "common", "root"},
        "frames": {"frames", "stats", "common", "root"},
        "ipv4": {"ipv4", "common", "root"},
        "stats": {"stats", "common", "root"},
        "control": {"control", "runtime", "stats", "common", "root"},
        "common": {"common", "root"},
        "root": {"root", "common", "frames"},
    }

    violations: list[tuple[str, str]] = []
    for src, dsts in edges.items():
        src_layer = layer_name(src)
        allowed_targets = allowed.get(src_layer)
        if allowed_targets is None:
            continue
        for dst in sorted(dsts):
            dst_layer = layer_name(dst)
            if dst_layer not in allowed_targets:
                violations.append((src, dst))
    return violations


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--root", default="src/npr")
    ap.add_argument("--dot", default="")
    ap.add_argument("--check", action="store_true")
    ap.add_argument(
        "--focus",
        nargs="*",
        default=["phy_tdm_executor", "slave_mac_scheduler", "tdma_scheduler", "tdm_slot_timing_controller"],
    )
    args = ap.parse_args()

    npr_root = pathlib.Path(args.root).resolve()
    edges = parse_edges(npr_root)
    rev = reverse_edges(edges)
    cycles = find_cycles(edges)
    violations = forbidden_layer_edges(edges)

    print(f"Modules: {len(edges)}")
    print(f"Edges: {sum(len(v) for v in edges.values())}")
    print()

    for key in args.focus:
        matches = [m for m in sorted(edges) if m.endswith(key)]
        if not matches:
            continue
        for m in matches:
            out = ", ".join(sorted(edges[m])) or "-"
            inc = ", ".join(sorted(rev[m])) or "-"
            print(f"[{m}]")
            print(f"  depends_on: {out}")
            print(f"  depended_by: {inc}")
            print()

    if cycles:
        print("Include cycles:")
        for cyc in cycles:
            print(f"  - {' -> '.join(cyc)}")
    else:
        print("Include cycles: none")

    if violations:
        print()
        print("Forbidden layer edges:")
        for src, dst in violations:
            print(f"  - {src} -> {dst}")
    else:
        print()
        print("Forbidden layer edges: none")

    if args.dot:
        dot_path = pathlib.Path(args.dot)
        with dot_path.open("w", encoding="utf-8") as f:
            f.write("digraph npr_deps {\n")
            f.write("  rankdir=LR;\n")
            for src in sorted(edges):
                f.write(f'  "{src}";\n')
            for src in sorted(edges):
                for dst in sorted(edges[src]):
                    f.write(f'  "{src}" -> "{dst}";\n')
            f.write("}\n")
        print(f"DOT written: {dot_path}")

    if args.check and (cycles or violations):
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
