#!/usr/bin/env python3

import argparse
from pathlib import Path
from urllib.request import urlopen

DEFAULT_SOURCE_URL = (
    "https://raw.githubusercontent.com/ActualMasterOogway/luau-defs/"
    "main/types/environment.d.luau"
)
BEGIN_MARKER = "-- BEGIN luau-defs environment.d.luau"
END_MARKER = "-- END luau-defs environment.d.luau"


def download_types(source_url: str) -> str:
    with urlopen(source_url, timeout=30) as response:
        return response.read().decode("utf-8")


def merge_types(target: Path, environment_types: str, source_url: str) -> None:
    original = target.read_text(encoding="utf-8")

    # Keep this operation idempotent if it is run without regenerating the
    # Roblox definitions first.
    marker_index = original.find(BEGIN_MARKER)
    if marker_index != -1:
        original = original[:marker_index]

    merged = (
        original.rstrip()
        + "\n\n"
        + BEGIN_MARKER
        + f"\n-- Source: {source_url}\n"
        + environment_types.strip()
        + "\n"
        + END_MARKER
        + "\n"
    )
    target.write_text(merged, encoding="utf-8")


def main() -> None:
    parser = argparse.ArgumentParser(
        description="Append luau-defs environment globals to generated Roblox definitions."
    )
    parser.add_argument(
        "targets",
        type=Path,
        nargs="+",
        help="One or more generated .d.luau files to update",
    )
    parser.add_argument("--source-url", default=DEFAULT_SOURCE_URL)
    args = parser.parse_args()

    environment_types = download_types(args.source_url)
    for target in args.targets:
        merge_types(target, environment_types, args.source_url)


if __name__ == "__main__":
    main()
