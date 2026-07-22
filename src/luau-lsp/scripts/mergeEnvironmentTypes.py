#!/usr/bin/env python3

import argparse
from pathlib import Path

DEFAULT_SOURCE = Path(__file__).with_name("typesToMerge.d.luau")
BEGIN_MARKER = "-- BEGIN merged executor environment types"
END_MARKER = "-- END merged executor environment types"
LEGACY_BEGIN_MARKER = "-- BEGIN luau-defs environment.d.luau"


def read_types(source: Path) -> str:
    return source.read_text(encoding="utf-8")


def strip_existing_merge(original: str) -> str:
    marker_indexes = [
        index
        for marker in (BEGIN_MARKER, LEGACY_BEGIN_MARKER)
        if (index := original.find(marker)) != -1
    ]
    if marker_indexes:
        return original[: min(marker_indexes)]
    return original


def merge_types(target: Path, merged_types: str, source: Path) -> None:
    original = strip_existing_merge(target.read_text(encoding="utf-8"))
    source_label = source.as_posix()

    merged = (
        original.rstrip()
        + "\n\n"
        + BEGIN_MARKER
        + f"\n-- Source: {source_label}\n"
        + merged_types.strip()
        + "\n"
        + END_MARKER
        + "\n"
    )
    target.write_text(merged, encoding="utf-8")


def main() -> None:
    parser = argparse.ArgumentParser(
        description="Append checked-in executor environment types to generated Roblox definitions."
    )
    parser.add_argument(
        "targets",
        type=Path,
        nargs="+",
        help="One or more generated .d.luau files to update",
    )
    parser.add_argument(
        "--source",
        type=Path,
        default=DEFAULT_SOURCE,
        help="Definitions file to append (defaults to typesToMerge.d.luau next to this script)",
    )
    args = parser.parse_args()

    merged_types = read_types(args.source)
    for target in args.targets:
        merge_types(target, merged_types, args.source)


if __name__ == "__main__":
    main()
