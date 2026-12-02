"""Stage and verify a local Pulse build with both dialog architectures."""
from __future__ import annotations

import argparse
import os
from pathlib import Path
import tempfile

from pack_installer import _dialog_tools, collect, package_installed_dual


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--build", type=Path, required=True, help="x64 build directory")
    parser.add_argument("--x86-build", type=Path, required=True, help="x86 dialog companion build directory")
    parser.add_argument("--output", type=Path, required=True, help="new directory for the runnable layout")
    args = parser.parse_args()

    root = Path(__file__).resolve().parents[2]
    output = Path(os.path.abspath(args.output))
    dialog = _dialog_tools()
    try:
        build = dialog.no_links(args.build)
        x86 = dialog.no_links(args.x86_build)
        dialog.no_links(output.parent)
        if output.exists() or output.is_symlink():
            raise FileExistsError(f"output already exists: {output}")
        if output.is_relative_to(build) or output.is_relative_to(x86):
            raise ValueError("output must be outside both build directories")

        version = (root / "version.txt").read_text(encoding="utf-8").strip()
        items = collect(root, build)
        with tempfile.TemporaryDirectory(prefix=".pulse-dialog-dev-", dir=output.parent) as temporary:
            staged = Path(temporary) / "Pulse"
            package_installed_dual(root, build, staged, version, items, x86)
            dialog.publish_directory(staged, output)
    except (OSError, ValueError) as error:
        parser.exit(1, f"{parser.prog}: {error}\n")

    print(f"Verified x64 and x86 dialog runtime: {output / 'pulse.exe'}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
