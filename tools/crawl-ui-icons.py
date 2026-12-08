#!/usr/bin/env python3
"""Download the official in-game icons used by the Avalonia UI (items, stat types).

Each icon is saved as <Name>.png, where <Name> matches a GameIconKind value in
src/Umamusume.Avalonia/Services/GameIcons.cs. Add the enum value and the entry
below together, then re-run this script.
"""

from __future__ import annotations

import argparse
from io import BytesIO
import json
import sys
import time
from pathlib import Path
from urllib.error import HTTPError, URLError
from urllib.request import Request, urlopen

try:
    from PIL import Image
except ImportError as exc:
    raise SystemExit(
        "Pillow is required; install tools/requirements-support-card-images.txt"
    ) from exc


USER_AGENT = "UmamusumeAss ui icon crawler/1.0"
BASE_URL = "https://gametora.com/images/umamusume"
ICON_SIZE = 64


def item(item_id: int) -> str:
    return f"{BASE_URL}/items/item_icon_{item_id:05d}.png"


def obtain(index: int) -> str:
    return f"{BASE_URL}/icons/utx_ico_obtain_{index:02d}.png"


# GameIconKind name -> source image. Item ids come from the game's item table.
ICONS: dict[str, str] = {
    "TpDrink": item(32),            # Toughness 30
    "Monies": item(59),
    "SupportPoints": item(110),
    "AlarmClock": item(95),
    "PleasingParfait": item(116),
    "RacingShoes": item(1),
    "WinnersSash": item(69),
    "DailyRaceTicket": item(96),
    "Speed": obtain(0),
    "Stamina": obtain(1),
    "Power": obtain(2),
    "Guts": obtain(3),
    "Wit": obtain(4),
    "Friend": obtain(5),
}


def parse_args() -> argparse.Namespace:
    repository_root = Path(__file__).resolve().parents[1]
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--output-dir",
        type=Path,
        default=repository_root / "src" / "Umamusume.Avalonia" / "Assets" / "GameIcons",
    )
    parser.add_argument("--force", action="store_true", help="re-download existing icons")
    parser.add_argument("--delay", type=float, default=0.3, help="seconds between requests")
    return parser.parse_args()


def download(url: str) -> bytes:
    request = Request(url, headers={"User-Agent": USER_AGENT})
    with urlopen(request, timeout=30) as response:
        if not response.headers.get("Content-Type", "").startswith("image/"):
            raise ValueError(f"not an image: {url}")
        return response.read()


def main() -> int:
    args = parse_args()
    args.output_dir.mkdir(parents=True, exist_ok=True)
    failures: list[str] = []
    for name, url in ICONS.items():
        target = args.output_dir / f"{name}.png"
        if target.exists() and not args.force:
            continue
        try:
            image = Image.open(BytesIO(download(url))).convert("RGBA")
        except (HTTPError, URLError, OSError, ValueError) as error:
            failures.append(f"{name}: {error}")
            continue
        image = image.resize((ICON_SIZE, ICON_SIZE), Image.LANCZOS)
        image.save(target, optimize=True)
        print(f"{name} <- {url}")
        time.sleep(args.delay)

    (args.output_dir / "sources.json").write_text(
        json.dumps(ICONS, indent=2, ensure_ascii=False) + "\n", encoding="utf-8"
    )
    for failure in failures:
        print(f"failed {failure}", file=sys.stderr)
    return 1 if failures else 0


if __name__ == "__main__":
    raise SystemExit(main())
