#!/usr/bin/env python3
"""Download the official in-game icons used by the Avalonia UI.

Fixed icons (items, support types, rarity badges) are saved as <Name>.png, where
<Name> matches a GameIconKind value in src/Umamusume.AppCore/Services/GameIconKind.cs.
Add the enum value and the entry below together, then re-run this script.

Menu button icons (CUT_ICONS) are not available as separate files; they were cut by hand
and are only listed here so sources.json stays complete. This script never overwrites them.

Skill icons are saved per icon id (utx_ico_skill_<iconId>) for every iconId in
resource/uma/database/global/skills.json.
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
WIKI_IMAGES = "https://umamusu.wiki/w/images"
ICON_SIZE = 64


def item(item_id: int) -> str:
    return f"{BASE_URL}/items/item_icon_{item_id:05d}.png"


def obtain(index: int) -> str:
    return f"{BASE_URL}/icons/utx_ico_obtain_{index:02d}.png"


def skill(icon_id: int) -> str:
    return f"{BASE_URL}/skill_icons/utx_ico_skill_{icon_id}.png"


# GameIconKind name -> source image. Item ids come from the game's item table.
ICONS: dict[str, str] = {
    "TpDrink": item(32),            # Toughness 30
    "Monies": item(59),
    "SupportPoints": item(110),
    "AlarmClock": item(95),
    "PleasingParfait": item(116),
    "RacingShoes": item(1),
    "WinnersSash": item(69),
    "Speed": obtain(0),
    "Stamina": obtain(1),
    "Power": obtain(2),
    "Guts": obtain(3),
    "Wit": obtain(4),
    "Friend": obtain(5),
    "Group": obtain(6),
    # Support card rarity badges, as shown on support cards in game.
    "RarityR": f"{WIKI_IMAGES}/a/a2/Support_Rarity_R_Badge.png",
    "RaritySR": f"{WIKI_IMAGES}/8/87/Support_Rarity_SR_Badge.png",
    "RaritySSR": f"{WIKI_IMAGES}/7/7a/Support_Rarity_SSR_Badge.png",
}

HOME_SCREEN = "tests/UmamusumeWpfGui.Tests/Fixtures/Shop/home-shop-button.png"

# GameIconKind name -> where the icon was cut from (game screenshots in this repository).
CUT_ICONS: dict[str, str] = {
    "GameApp": "App Store icon of the official Cygames release, rounded corners added",
    "DailyRaces": "Trophy on the Daily Races button, git 06d5617:resource/hachimi/templates/daily_race/daily_program.png",
    "TeamTrials": "Team figures on the Team Trials screen, git acdf51e:resource/hachimi/templates/team_race/02_team_trials.png",
    "Career": "Career Rank medal on the career result screen, "
    "testdata/hachimi/ura/captures/settlement/career_rank_a_10376_bluestacks_mac_20261203.png",
    "Presents": f"Home presents button, {HOME_SCREEN}",
    "Missions": f"Home missions button, {HOME_SCREEN}; "
    "parts under the badge and ribbon (right edge, bottom edge) mirrored from the visible side",
    "Shop": "Home shop button, testdata/hachimi/ura/captures/runtime_frames/ura_returned_home.png and "
    "settlement/settlement_home_mumu_20261013.png",
}


def parse_args() -> argparse.Namespace:
    repository_root = Path(__file__).resolve().parents[1]
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--output-dir",
        type=Path,
        default=repository_root / "src" / "Umamusume.Avalonia" / "Assets" / "GameIcons",
    )
    parser.add_argument(
        "--skills-json",
        type=Path,
        default=repository_root / "resource" / "uma" / "database" / "global" / "skills.json",
    )
    parser.add_argument(
        "--skill-icon-dir",
        type=Path,
        default=repository_root / "resource" / "uma" / "assets" / "images" / "global" / "skill_icons",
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


def fetch_all(icons: dict[str, str], output_dir: Path, args: argparse.Namespace, failures: list[str]) -> None:
    output_dir.mkdir(parents=True, exist_ok=True)
    for name, url in icons.items():
        target = output_dir / f"{name}.png"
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


def skill_icon_ids(skills_json: Path) -> list[int]:
    data = json.loads(skills_json.read_text(encoding="utf-8-sig"))
    return sorted({row["iconId"] for row in data["skills"] if isinstance(row.get("iconId"), int)})


def main() -> int:
    args = parse_args()
    failures: list[str] = []
    fetch_all(ICONS, args.output_dir, args, failures)
    skills = {f"utx_ico_skill_{icon_id}": skill(icon_id) for icon_id in skill_icon_ids(args.skills_json)}
    fetch_all(skills, args.skill_icon_dir, args, failures)

    (args.output_dir / "sources.json").write_text(
        json.dumps(ICONS | CUT_ICONS, indent=2, ensure_ascii=False) + "\n", encoding="utf-8"
    )
    for failure in failures:
        print(f"failed {failure}", file=sys.stderr)
    return 1 if failures else 0


if __name__ == "__main__":
    raise SystemExit(main())
