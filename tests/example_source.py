"""Writes copies of the examples that build the component of this clone instead of the release they name.

Each example names a release on GitHub, the line a user copies. The copy names the `components` folder of this
clone with `type: local`, so ESPHome builds the code of the clone. The copies go to tests/build/examples/
(`--out`), with examples/secrets.yaml beside them.

Run with `make examples ESPHOME=<esphome>` from tests/, which also runs `esphome config` on each copy.
Exit: 0 the copies are written, 2 could not write them.
"""

# Keeps the type hints as text, so `str | None` also runs on Python 3.9
from __future__ import annotations

import argparse
import os
import re
import shutil
import sys
from pathlib import Path

TESTS = Path(__file__).resolve().parent
REPOSITORY = TESTS.parent
EXAMPLES = REPOSITORY / "examples"
COMPONENTS = REPOSITORY / "components"
DEFAULT_OUT = TESTS / "build" / "examples"

RELEASE_SOURCE = re.compile(r"^  - source: github://marco-igomes/esphome-ceza-modbus@\S+\n", re.MULTILINE)


def with_local_source(text: str, components: Path, folder: Path) -> str:
    """The example's text with its release source replaced by `components`, as a path from `folder`."""
    if len(RELEASE_SOURCE.findall(text)) != 1:
        raise ValueError("the example does not name the release source once")
    path = Path(os.path.relpath(components, folder)).as_posix()
    local = f"  - source:\n      type: local\n      path: {path}\n"
    return RELEASE_SOURCE.sub(local, text)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--out", type=Path, default=DEFAULT_OUT, help="the folder of the copies")
    out = parser.parse_args().out.resolve()
    secrets = EXAMPLES / "secrets.yaml"
    if not secrets.is_file():
        print(f"{secrets.relative_to(REPOSITORY)} is missing: copy secrets.example.yaml and fill it in",
              file=sys.stderr)
        return 2
    out.mkdir(parents=True, exist_ok=True)
    shutil.copy(secrets, out / secrets.name)
    for example in sorted(EXAMPLES.glob("*.yaml")):
        if example.name in ("secrets.yaml", "secrets.example.yaml"):
            continue
        try:
            text = with_local_source(example.read_text(encoding="utf-8"), COMPONENTS, out)
        except ValueError as error:
            print(f"{example.name}: {error}", file=sys.stderr)
            return 2
        (out / example.name).write_text(text, encoding="utf-8")
        print(out / example.name)
    return 0


if __name__ == "__main__":
    sys.exit(main())
