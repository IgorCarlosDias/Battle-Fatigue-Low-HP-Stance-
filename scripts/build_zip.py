#!/usr/bin/env python3
"""Build a clean release .zip for Battle Fatigue (Low HP Stance) (Native ASI). Version is set in VERSION below."""

import zipfile
from pathlib import Path

VERSION = "2.2.2"
ROOT = Path(__file__).resolve().parent.parent
DIST_DIR = ROOT / "dist"
ZIP_PATH = DIST_DIR / f"Battle-Fatigue-Low-HP-Stance-v{VERSION}.zip"

# (source relative to repo root, archive path inside zip)
INCLUDE_FILES = [
    ("mod.json", "mod.json"),
    ("README.md", "README.md"),
    ("CHANGELOG.md", "CHANGELOG.md"),
    ("HOW_TO_INSTALL.txt", "HOW_TO_INSTALL.txt"),
    ("LICENSE", "LICENSE"),
    ("native/BattleFatigue.asi", "SparkingZERO/Binaries/Win64/plugins/BattleFatigue.asi"),
    ("native/BattleFatigue.ini", "SparkingZERO/Binaries/Win64/plugins/BattleFatigue.ini"),
]


def main() -> None:
    DIST_DIR.mkdir(parents=True, exist_ok=True)
    with zipfile.ZipFile(ZIP_PATH, "w", compression=zipfile.ZIP_DEFLATED, compresslevel=9) as zf:
        for src_rel, arc_name in INCLUDE_FILES:
            src = ROOT / src_rel
            if not src.exists():
                raise FileNotFoundError(f"Missing required release file: {src}")
            zf.write(src, arcname=arc_name)
    print(f"Created: {ZIP_PATH} ({ZIP_PATH.stat().st_size} bytes)")
    with zipfile.ZipFile(ZIP_PATH, "r") as zf:
        for info in zf.infolist():
            print(f"  {info.filename} ({info.file_size} bytes)")


if __name__ == "__main__":
    main()
