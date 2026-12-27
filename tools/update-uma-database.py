#!/usr/bin/env python3
"""One-stop cross-platform updater for the Global Umamusume database and assets.

Runs the complete refresh pipeline in order:
  1. database          - Refresh trainees, base_characters, support_cards, races,
                         indexes, and meta from GameTora Global manifests.
  2. skills            - Refresh skills.json from GachaData + Umamusume Wiki
                         (preserving verified in-game search mappings) and
                         supplement newly released Global skills from GameTora.
  3. events            - Refresh events.json (trainee, support card, and scenario
                         training events with per-choice effects) from GameTora's
                         training event helper data, plus event indexes and meta.
  4. trainee-images    - Download missing 512x512 trainee portraits as RGBA WebP.
  5. live-outfits      - Download missing 512x512 standing live outfits from
                         Umamusume Wiki (outfit 000101).
  6. system-references - Generate missing 141x147 face-only WebP crops for both
                         live outfits and trainee race outfits.
  7. support-cards     - Download missing 450x600 support card images as RGB WebP
                         and generate 130x117 PNG selection templates.
  8. ui-icons          - Download missing skill icons and fixed Avalonia UI icons.
  9. verify            - Validate database invariants and asset completeness.

Usage:
  python3 tools/update-uma-database.py
  python3 tools/update-uma-database.py --dry-run
  python3 tools/update-uma-database.py --stages database,skills
  python3 tools/update-uma-database.py --skip ui-icons --workers 8
"""

from __future__ import annotations

import argparse
import base64
from collections import Counter, defaultdict, deque
from concurrent.futures import ThreadPoolExecutor, as_completed
from datetime import datetime, timezone
from html.parser import HTMLParser
from io import BytesIO
import json
import os
from pathlib import Path
import re
import sys
import tempfile
import time
from typing import Any, Callable
import unicodedata
from urllib.error import HTTPError, URLError
from urllib.parse import quote
from urllib.request import Request, urlopen


REPO_ROOT = Path(__file__).resolve().parents[1]
DATABASE_DIR = REPO_ROOT / "resource" / "uma" / "database" / "global"
ASSETS_DIR = REPO_ROOT / "resource" / "uma" / "assets"
TRAINEE_IMAGES_DIR = ASSETS_DIR / "images" / "global" / "trainees"
LIVE_OUTFITS_DIR = ASSETS_DIR / "images" / "global" / "live_outfits"
SUPPORT_IMAGES_DIR = ASSETS_DIR / "images" / "global" / "support_cards"
SUPPORT_TEMPLATES_DIR = ASSETS_DIR / "templates" / "global" / "support_cards"
SKILL_ICONS_DIR = ASSETS_DIR / "images" / "global" / "skill_icons"
SYSTEM_REF_DIR = REPO_ROOT / "resource" / "uma" / "system_reference"
UI_ICONS_DIR = REPO_ROOT / "src" / "Umamusume.Avalonia" / "Assets" / "GameIcons"

USER_AGENT = "UmamusumeAss database updater/2.0"
GAMETORA_BASE = "https://gametora.com"
GAMETORA_MANIFEST_URL = f"{GAMETORA_BASE}/data/manifests/umamusume.json"
GACHADATA_SKILLS_URL = "https://gacha-data.com/umamusume/skills/"
WIKI_BASE_URL = "https://umamusu.wiki"
WIKI_API_URL = f"{WIKI_BASE_URL}/w/api.php"
WIKI_SKILLS_URL = f"{WIKI_BASE_URL}/Game:List_of_Skills"
WIKI_IMAGES_URL = f"{WIKI_BASE_URL}/w/images"

DEFAULT_OUTFIT_ID = "000101"
SUPPORT_TEMPLATE_SIZE = (130, 117)
SKILL_ICON_SIZE = 64
REFERENCE_SIZE = (141, 147)
RACE_TIGHT_BOX = (8, 6, 133, 118)

ALL_STAGES = [
    "database",
    "skills",
    "events",
    "trainee-images",
    "live-outfits",
    "system-references",
    "support-cards",
    "ui-icons",
    "verify",
]

SUPPORT_TYPE_MAP = {
    "speed": "Speed",
    "stamina": "Stamina",
    "power": "Power",
    "guts": "Guts",
    "intelligence": "Wit",
    "wit": "Wit",
    "friend": "Friend",
    "group": "Group",
}

GRADE_NAME_MAP = {
    100: "G1",
    200: "G2",
    300: "G3",
    400: "OP",
    700: "Pre-OP",
    800: "Maiden",
    900: "DEBUT",
}

SPECIAL_SKILL_IDS = {
    "Carnival Bonus": 1000011,
}

MANUAL_FACE_BOXES: dict[str, tuple[int, int, int, int]] = {
    "102801": (190, 100, 350, 300),
    "103002": (150, 100, 330, 290),
}

SKILL_TABLE_COLUMNS = [
    "name",
    "type",
    "effect",
    "skill_points",
    "evaluation_points",
    "duration_seconds",
    "other_tiers",
    "trainees",
    "hint_cards",
    "activates_when",
]

FIXED_UI_ICONS: dict[str, str] = {
    "TpDrink": f"{GAMETORA_BASE}/images/umamusume/items/item_icon_00032.png",
    "Monies": f"{GAMETORA_BASE}/images/umamusume/items/item_icon_00059.png",
    "SupportPoints": f"{GAMETORA_BASE}/images/umamusume/items/item_icon_00110.png",
    "AlarmClock": f"{GAMETORA_BASE}/images/umamusume/items/item_icon_00095.png",
    "PleasingParfait": f"{GAMETORA_BASE}/images/umamusume/items/item_icon_00116.png",
    "RacingShoes": f"{GAMETORA_BASE}/images/umamusume/items/item_icon_00001.png",
    "WinnersSash": f"{GAMETORA_BASE}/images/umamusume/items/item_icon_00069.png",
    "Speed": f"{GAMETORA_BASE}/images/umamusume/icons/utx_ico_obtain_00.png",
    "Stamina": f"{GAMETORA_BASE}/images/umamusume/icons/utx_ico_obtain_01.png",
    "Power": f"{GAMETORA_BASE}/images/umamusume/icons/utx_ico_obtain_02.png",
    "Guts": f"{GAMETORA_BASE}/images/umamusume/icons/utx_ico_obtain_03.png",
    "Wit": f"{GAMETORA_BASE}/images/umamusume/icons/utx_ico_obtain_04.png",
    "Friend": f"{GAMETORA_BASE}/images/umamusume/icons/utx_ico_obtain_05.png",
    "Group": f"{GAMETORA_BASE}/images/umamusume/icons/utx_ico_obtain_06.png",
    "RarityR": f"{WIKI_IMAGES_URL}/a/a2/Support_Rarity_R_Badge.png",
    "RaritySR": f"{WIKI_IMAGES_URL}/8/87/Support_Rarity_SR_Badge.png",
    "RaritySSR": f"{WIKI_IMAGES_URL}/7/7a/Support_Rarity_SSR_Badge.png",
}

CUT_UI_ICONS: dict[str, str] = {
    "GameApp": "App Store icon of the official Cygames release, rounded corners added",
    "DailyRaces": "Trophy on the Daily Races button, git 06d5617:resource/hachimi/templates/daily_race/daily_program.png",
    "TeamTrials": "Team figures on the Team Trials screen, git acdf51e:resource/hachimi/templates/team_race/02_team_trials.png",
    "Career": "Career Rank medal on the career result screen, testdata/hachimi/ura/captures/settlement/career_rank_a_10376_bluestacks_mac_20261203.png",
    "Presents": "Home presents button, tests/UmamusumeWpfGui.Tests/Fixtures/Shop/home-shop-button.png",
    "Missions": "Home missions button, tests/UmamusumeWpfGui.Tests/Fixtures/Shop/home-shop-button.png; parts under the badge and ribbon (right edge, bottom edge) mirrored from the visible side",
    "Shop": "Home shop button, testdata/hachimi/ura/captures/runtime_frames/ura_returned_home.png and settlement/settlement_home_mumu_20261013.png",
}


def maybe_reexec_in_venv() -> None:
    """If Pillow is missing in the current Python but <repo>/.venv exists, re-exec there."""
    if os.environ.get("UMA_UPDATER_REEXEC") == "1":
        return
    try:
        import PIL  # noqa: F401
        return
    except ImportError:
        pass
    for candidate in (
        REPO_ROOT / ".venv" / "bin" / "python",
        REPO_ROOT / ".venv" / "Scripts" / "python.exe",
    ):
        if candidate.is_file() and candidate.resolve() != Path(sys.executable).resolve():
            env = os.environ.copy()
            env["UMA_UPDATER_REEXEC"] = "1"
            os.execve(str(candidate), [str(candidate), *sys.argv], env)


def require_pillow():
    try:
        from PIL import Image
    except ImportError as exc:
        raise SystemExit(
            "Pillow is required for image/template stages. Install it via:\n"
            "  python3 -m venv .venv && .venv/bin/pip install -r tools/requirements-support-card-images.txt\n"
            "Then run: .venv/bin/python tools/update-uma-database.py"
        ) from exc
    return Image


def rel_posix(path: Path) -> str:
    try:
        return path.resolve().relative_to(REPO_ROOT.resolve()).as_posix()
    except ValueError:
        return path.as_posix()


def fetch_bytes(url: str, timeout: float = 30.0, retries: int = 3) -> bytes:
    last_error: Exception | None = None
    for attempt in range(1, retries + 1):
        try:
            req = Request(url, headers={"User-Agent": USER_AGENT})
            with urlopen(req, timeout=timeout) as resp:
                if resp.status != 200:
                    raise RuntimeError(f"HTTP {resp.status} for {url}")
                return resp.read()
        except HTTPError as exc:
            if exc.code in {400, 404, 410}:
                raise
            last_error = exc
        except (URLError, TimeoutError, OSError, RuntimeError) as exc:
            last_error = exc
        if attempt < retries:
            time.sleep(0.6 * attempt)
    assert last_error is not None
    raise last_error


def fetch_json(url: str, timeout: float = 30.0, retries: int = 3) -> Any:
    return json.loads(fetch_bytes(url, timeout=timeout, retries=retries).decode("utf-8"))


def fetch_text(url: str, timeout: float = 30.0, retries: int = 3) -> str:
    return fetch_bytes(url, timeout=timeout, retries=retries).decode("utf-8", "replace")


def write_atomic_bytes(data: bytes, target: Path) -> None:
    target.parent.mkdir(parents=True, exist_ok=True)
    fd, tmp_name = tempfile.mkstemp(prefix=f"{target.stem}.", suffix=".tmp", dir=target.parent)
    os.close(fd)
    tmp_path = Path(tmp_name)
    try:
        tmp_path.write_bytes(data)
        os.replace(tmp_path, target)
    finally:
        tmp_path.unlink(missing_ok=True)


def write_atomic_json(payload: Any, target: Path) -> None:
    content = (json.dumps(payload, ensure_ascii=False, indent=2) + "\n").encode("utf-8")
    write_atomic_bytes(content, target)


def load_json_if_exists(path: Path) -> Any:
    if not path.is_file():
        return None
    return json.loads(path.read_text(encoding="utf-8-sig"))


def clean_text(value: str) -> str:
    return " ".join(value.split())


def ascii_query(value: str) -> str:
    normalized = unicodedata.normalize("NFKD", value)
    return clean_text(normalized.encode("ascii", "ignore").decode("ascii"))


def ordinal(n: int) -> str:
    if 11 <= (n % 100) <= 13:
        return f"{n}th"
    return f"{n}{ {1: 'st', 2: 'nd', 3: 'rd'}.get(n % 10, 'th') }"


def distance_band(distance: int) -> str:
    if distance <= 1400:
        return "short"
    if distance <= 1800:
        return "mile"
    if distance <= 2400:
        return "medium"
    return "long"


def grade_name(grade_code: int) -> str:
    return GRADE_NAME_MAP.get(grade_code, "UNKNOWN")


def format_requirement_text(objective: dict[str, Any], races: list[dict[str, Any]]) -> str:
    order = int(objective["order"])
    cond_type = int(objective["cond_type"])
    cond_value = int(objective["cond_value"])
    cond_value_2 = int(objective.get("cond_value_2") or 0)
    race_type = int(objective.get("race_type") or 0)

    if cond_type == 3:
        return f"{order}. Have at least {cond_value} fans"
    if races:
        first_name = str(races[0].get("name_en") or "target race")
        if cond_value == 0:
            return f"{order}. Participate in the {first_name}"
        if cond_value == 1:
            return f"{order}. Place 1st in the {first_name}"
        return f"{order}. Place {ordinal(cond_value)} or better in the {first_name}"
    if cond_type == 2:
        tier_label = {
            1: "G1",
            2: "G2 or higher",
            3: "G3 or higher",
            4: "OP or higher",
            7: "Pre-OP or higher",
        }.get(race_type, "specified")
        place = "1st" if cond_value == 1 else f"{ordinal(cond_value)} or better"
        count = max(1, cond_value_2)
        return f"{order}. Place {place} in {count} {tier_label} races"
    return f"{order}. Complete career objective"


def format_effect_value(value: int, symbol: str) -> str:
    if value < 0:
        return "-"
    if symbol == "percent":
        return f"+{value}%"
    return f"+{value}"


def decode_support_effects(
    raw_effects: list[list[int]],
    rarity: int,
    effects_meta: dict[int, dict[str, Any]],
) -> tuple[list[dict[str, Any]], list[dict[str, Any]]]:
    """Decode GameTora 12-element support effect rows into training_effects and key_effects.

    Row indices: [effect_id, lv1, lv5, lv10, lv15, lv20, lv25, lv30, lv35, lv40, lv45, lv50]
    """
    training_effects: list[dict[str, Any]] = []
    key_effects: list[dict[str, Any]] = []
    max_level_idx = {1: 9, 2: 10, 3: 11}.get(rarity, 11)  # R=Lv40, SR=Lv45, SSR=Lv50

    for row in raw_effects or []:
        if len(row) < 12:
            continue
        effect_id = int(row[0])
        meta = effects_meta.get(effect_id, {})
        name = str(meta.get("name_en") or f"Effect {effect_id}")
        symbol = str(meta.get("symbol") or "none")

        training_effects.append(
            {
                "effect": name,
                "initial": format_effect_value(int(row[1]), symbol),
                "lv10": format_effect_value(int(row[3]), symbol),
                "lv20": format_effect_value(int(row[5]), symbol),
                "lv30": format_effect_value(int(row[7]), symbol),
                "lv40": format_effect_value(int(row[9]), symbol),
                "lv50": format_effect_value(int(row[11]), symbol),
            }
        )

        # Resolve the effective value at the card's max level (last non-negative value <= max_level_idx)
        resolved_val = -1
        for idx in range(1, min(len(row), max_level_idx + 1)):
            if int(row[idx]) >= 0:
                resolved_val = int(row[idx])
        if resolved_val >= 0:
            key_effects.append(
                {
                    "effect": name,
                    "value": format_effect_value(resolved_val, symbol),
                }
            )

    return training_effects, key_effects


class GameToraContext:
    """Lazy cache for GameTora manifest and hashed JSON bundles."""

    def __init__(self, timeout: float = 30.0) -> None:
        self.timeout = timeout
        self._manifest: dict[str, str] | None = None
        self._bundles: dict[str, Any] = {}

    @property
    def manifest(self) -> dict[str, str]:
        if self._manifest is None:
            self._manifest = fetch_json(GAMETORA_MANIFEST_URL, timeout=self.timeout)
        return self._manifest

    def bundle(self, key: str) -> Any:
        if key not in self._bundles:
            if key not in self.manifest:
                raise RuntimeError(f"GameTora manifest missing key '{key}'")
            url = f"{GAMETORA_BASE}/data/umamusume/{key}.{self.manifest[key]}.json"
            self._bundles[key] = fetch_json(url, timeout=self.timeout)
        return self._bundles[key]


# ---------------------------------------------------------------------------
# Stage 1: Core Global Database (GameTora)
# ---------------------------------------------------------------------------


def build_stats_dict(values: list[int]) -> dict[str, int]:
    return {
        "speed": int(values[0]),
        "stamina": int(values[1]),
        "power": int(values[2]),
        "guts": int(values[3]),
        "wit": int(values[4]),
    }


def stage_database(ctx: GameToraContext, args: argparse.Namespace) -> dict[str, Any]:
    print("\n=== Stage 1/9: Core Global Database (GameTora) ===")
    now_utc = datetime.now(timezone.utc)
    crawled_at = now_utc.replace(microsecond=0).isoformat().replace("+00:00", "Z")
    today_str = now_utc.strftime("%Y-%m-%d")

    raw_chars = ctx.bundle("character-cards")
    raw_supps = ctx.bundle("support-cards")
    raw_effects = ctx.bundle("support_effects")
    raw_objectives = ctx.bundle("ura-objectives")

    effects_meta = {int(e["id"]): e for e in raw_effects if isinstance(e, dict) and "id" in e}
    objectives_by_char = {
        int(entry["char_id"]): entry.get("objectives") or []
        for entry in raw_objectives
        if isinstance(entry, dict) and "char_id" in entry
    }

    def is_released_global(row: dict[str, Any]) -> bool:
        rel = row.get("release_en")
        if not rel or not isinstance(rel, str):
            return False
        if args.include_upcoming:
            return True
        return rel <= today_str

    en_chars = sorted(
        (c for c in raw_chars if is_released_global(c)),
        key=lambda c: int(c["card_id"]),
    )
    en_supps = sorted(
        (s for s in raw_supps if is_released_global(s)),
        key=lambda s: int(s["support_id"]),
    )

    if len(en_chars) < 70 or len(en_supps) < 250:
        raise RuntimeError(
            f"Unexpectedly small GameTora Global catalog: {len(en_chars)} trainees, {len(en_supps)} support cards"
        )

    # Preserve existing requirement_text when GameTora objective ID matches (keeps exact prose where already crawled)
    existing_req_texts: dict[str, str] = {}
    existing_trainees = load_json_if_exists(DATABASE_DIR / "trainees.json") or []
    for t in existing_trainees:
        for obj in t.get("career_objectives") or []:
            if obj.get("objective_id") and obj.get("requirement_text"):
                existing_req_texts[str(obj["objective_id"])] = str(obj["requirement_text"])

    trainees: list[dict[str, Any]] = []
    race_by_id: dict[int, dict[str, Any]] = {}
    trainee_by_race: dict[str, list[int]] = defaultdict(list)
    objective_by_id: dict[str, int] = {}

    for c in en_chars:
        trainee_id = int(c["card_id"])
        base_char_id = int(c["char_id"])
        rarity = int(c["rarity"])
        slug = str(c["url_name"])
        apt = c.get("aptitude") or ["G"] * 10
        surface_apt = {"turf": apt[0], "dirt": apt[1]}
        distance_apt = {"short": apt[2], "mile": apt[3], "medium": apt[4], "long": apt[5]}
        strategy_apt = {"front": apt[6], "pace": apt[7], "late": apt[8], "end": apt[9]}

        strategies = [k for k in ("front", "pace", "late", "end") if strategy_apt[k] in {"S", "A"}]
        if not strategies:
            strategies = [k for k in ("front", "pace", "late", "end") if strategy_apt[k] == "B"]

        detail_stats: list[dict[str, Any]] = []
        base_raw = c.get("base_stats")
        if rarity == 1 and base_raw:
            detail_stats.append({"star_level": 1, "stats": build_stats_dict(base_raw)})
            if c.get("two_star_stats"):
                detail_stats.append({"star_level": 2, "stats": build_stats_dict(c["two_star_stats"])})
            if c.get("three_star_stats"):
                detail_stats.append({"star_level": 3, "stats": build_stats_dict(c["three_star_stats"])})
        elif rarity == 2 and base_raw:
            detail_stats.append({"star_level": 2, "stats": build_stats_dict(base_raw)})
            if c.get("three_star_stats"):
                detail_stats.append({"star_level": 3, "stats": build_stats_dict(c["three_star_stats"])})
        elif base_raw:
            detail_stats.append({"star_level": 3, "stats": build_stats_dict(base_raw)})

        if c.get("four_star_stats"):
            detail_stats.append({"star_level": 4, "stats": build_stats_dict(c["four_star_stats"])})
        if c.get("five_star_stats"):
            detail_stats.append({"star_level": 5, "stats": build_stats_dict(c["five_star_stats"])})

        base_stats_obj = build_stats_dict(c.get("three_star_stats") or base_raw or [0, 0, 0, 0, 0])
        stat_bonus = c.get("stat_bonus") or [0, 0, 0, 0, 0]
        growth_rates = {
            "speed": int(stat_bonus[0]) if stat_bonus[0] else None,
            "stamina": int(stat_bonus[1]) if stat_bonus[1] else None,
            "power": int(stat_bonus[2]) if stat_bonus[2] else None,
            "guts": int(stat_bonus[3]) if stat_bonus[3] else None,
            "intelligence": int(stat_bonus[4]) if stat_bonus[4] else None,
        }

        # Build career objectives & collect races
        raw_char_objs = objectives_by_char.get(base_char_id)
        if not raw_char_objs:
            raise RuntimeError(f"Missing ura-objectives for trainee {trainee_id} (char_id={base_char_id})")

        career_objectives: list[dict[str, Any]] = []
        seen_orders: set[int] = set()
        for obj in raw_char_objs:
            turn = int(obj["turn"])
            cond_type = int(obj["cond_type"])
            obj_races = [r for r in (obj.get("races") or []) if isinstance(r, dict) and int(r.get("id") or 0) > 0]
            # Exclude URA Finale placeholder turns (74/76/78) to match GameTora character page objectiveData.
            if turn > 72 and cond_type == 1 and not obj_races:
                continue
            order = int(obj["order"])
            # For branching objectives (multiple entries sharing the same order), keep the primary branch.
            if order in seen_orders:
                continue
            seen_orders.add(order)
            objective_id = f"career_{trainee_id}_{order:02d}"
            if objective_id in objective_by_id:
                raise RuntimeError(f"Duplicate objective_id '{objective_id}'")
            objective_by_id[objective_id] = trainee_id

            race_ids: list[str] = []
            for race in obj_races:
                rid = int(race["id"])
                rid_str = str(rid)
                race_ids.append(rid_str)
                dist = int(race["distance"])
                gcode = int(race["grade"])
                tcode = int(race["terrain"])
                race_record: dict[str, Any] = {
                    "race_id": rid,
                    "name_en": str(race.get("name_en") or ""),
                    "name_jp": str(race.get("name_ja") or race.get("name_jp") or ""),
                    "name_ko": str(race.get("name_ko") or ""),
                    "name_tw": str(race.get("name_zh_tw") or race.get("name_tw") or ""),
                    "group": int(race.get("group") or 0),
                    "grade": grade_name(gcode),
                    "grade_code": gcode,
                    "track_id": int(race.get("track") or 0),
                    "surface": "turf" if tcode == 1 else ("dirt" if tcode == 2 else "unknown"),
                    "terrain_code": tcode,
                    "distance": dist,
                    "distance_band": distance_band(dist),
                    "fans_needed": int(race.get("fans_needed") or 0),
                    "fans_gained": int(race.get("fans_gained") or 0),
                    "icon_id": int(race.get("icon_id") or 0),
                }
                if race.get("url_name"):
                    race_record["url_name"] = str(race["url_name"])
                if rid not in race_by_id:
                    race_by_id[rid] = race_record
                if trainee_id not in trainee_by_race[rid_str]:
                    trainee_by_race[rid_str].append(trainee_id)

            cond_type = int(obj["cond_type"])
            cond_value = int(obj["cond_value"])
            kind = "fans" if cond_type == 3 else ("race_result" if race_ids else "condition")
            target: dict[str, Any] = {}
            if cond_type == 3:
                target["minimum"] = cond_value
            elif race_ids and cond_value == 0:
                target["participation"] = True
            elif race_ids:
                target["placement_at_most"] = cond_value

            obj_record: dict[str, Any] = {
                "objective_id": objective_id,
                "order": order,
                "kind": kind,
                "turn": int(obj["turn"]),
                "race_ids": race_ids,
                "target": target,
                "condition": {
                    "type": cond_type,
                    "id": int(obj.get("cond_id") or 0),
                    "value": cond_value,
                    "value_2": int(obj.get("cond_value_2") or 0),
                    "race_type": int(obj.get("race_type") or 0),
                    "target_type": int(obj.get("target_type") or 0),
                    "race_choice": int(obj.get("race_choice") or 0),
                    "race_choice_details": int(obj.get("race_choice_details") or 0),
                },
                "requirement_text": existing_req_texts.get(objective_id)
                or format_requirement_text(obj, obj_races),
            }
            if "turns_break" in obj and obj["turns_break"] is not None:
                obj_record["turns_after_previous"] = int(obj["turns_break"])
            career_objectives.append(obj_record)

        title_en = str(c.get("title_en_gl") or (f"[{c['title']}]" if c.get("title") else ""))
        detail_url = f"{GAMETORA_BASE}/umamusume/characters/{slug}"
        trainees.append(
            {
                "trainee_id": trainee_id,
                "base_character_id": base_char_id,
                "name_en": str(c.get("name_en") or ""),
                "name_jp": str(c.get("name_jp") or ""),
                "name_ko": str(c.get("name_ko") or ""),
                "name_tw": str(c.get("name_tw") or ""),
                "title_en": title_en,
                "rarity": rarity,
                "strategies": strategies,
                "base_stats": base_stats_obj,
                "detail_stats": detail_stats,
                "growth_rates": growth_rates,
                "aptitudes": {
                    "surface": surface_apt,
                    "distance": distance_apt,
                    "strategy": strategy_apt,
                },
                "image_url": f"{GAMETORA_BASE}/images/umamusume/characters/chara_stand_{base_char_id}_{trainee_id}.png",
                "detail_url": detail_url,
                "release_date": str(c["release_en"]),
                "source_status": 200,
                "source_error": None,
                "region": "global",
                "available": True,
                "slug": slug,
                "career_objectives": career_objectives,
                "career_objectives_source_url": detail_url,
            }
        )

    # Build base_characters grouped by base_character_id
    by_base: dict[int, list[dict[str, Any]]] = defaultdict(list)
    for t in trainees:
        by_base[t["base_character_id"]].append(t)

    base_characters: list[dict[str, Any]] = []
    for base_id in sorted(by_base):
        group = sorted(by_base[base_id], key=lambda item: item["trainee_id"])
        first = group[0]
        base_characters.append(
            {
                "base_character_id": base_id,
                "name_en": first["name_en"],
                "name_jp": first["name_jp"],
                "trainee_ids": [item["trainee_id"] for item in group],
                "region": "global",
                "available": True,
            }
        )
    base_char_id_set = set(by_base.keys())

    # Build support_cards
    support_cards: list[dict[str, Any]] = []
    for s in en_supps:
        card_id = int(s["support_id"])
        rarity_int = int(s["rarity"])
        raw_type = str(s.get("type") or "").strip().lower()
        card_type = SUPPORT_TYPE_MAP.get(raw_type)
        if not card_type:
            raise RuntimeError(f"Unknown support card type '{raw_type}' for card {card_id}")

        char_id = int(s["char_id"]) if s.get("char_id") is not None else None
        featured_char_id = char_id if char_id in base_char_id_set else None
        featured_name = str(s.get("name_en_gl") or s.get("char_name") or "").strip()
        title_en = str(s.get("title_en_gl") or s.get("title_en") or "").strip()
        full_name = f"{title_en} {featured_name}".strip() if title_en else featured_name
        slug = str(s.get("url_name") or "")
        training_effects, key_effects = decode_support_effects(
            s.get("effects") or [], rarity_int, effects_meta
        )
        hints = s.get("hints") or {}
        support_cards.append(
            {
                "support_card_id": card_id,
                "name_en": full_name,
                "featured_character_id": featured_char_id,
                "featured_character_name_en": featured_name,
                "rarity": str(rarity_int),
                "type": card_type,
                "image_url": f"{GAMETORA_BASE}/images/umamusume/supports/tex_support_card_{card_id}.png",
                "detail_url": f"{GAMETORA_BASE}/umamusume/supports/{slug}" if slug else None,
                "training_effects": training_effects,
                "key_effects": key_effects,
                "release_date": str(s["release_en"]),
                "hint_skill_ids": [int(x) for x in (hints.get("hint_skills") or [])],
                "event_skill_ids": [int(x) for x in (s.get("event_skills") or [])],
                "source_status": 200,
                "source_error": None,
                "region": "global",
                "available": True,
                "slug": slug or None,
                "source_name": "GameTora Global Database",
                "source_url": f"{GAMETORA_BASE}/umamusume/supports",
            }
        )

    races = [race_by_id[rid] for rid in sorted(race_by_id)]

    # Build indexes
    def add_index(index: dict[str, list[int]], key: str | None, value: int) -> None:
        if not key or not key.strip():
            return
        norm = key.strip().lower()
        bucket = index.setdefault(norm, [])
        if value not in bucket:
            bucket.append(value)

    trainee_by_id = {str(t["trainee_id"]): t["trainee_id"] for t in trainees}
    trainee_by_name: dict[str, list[int]] = {}
    trainee_by_base: dict[str, list[int]] = {}
    for t in trainees:
        add_index(trainee_by_name, t["name_en"], t["trainee_id"])
        add_index(trainee_by_name, t["name_jp"], t["trainee_id"])
        add_index(trainee_by_base, str(t["base_character_id"]), t["trainee_id"])

    support_by_id = {str(c["support_card_id"]): c["support_card_id"] for c in support_cards}
    support_by_name: dict[str, list[int]] = {}
    support_by_type: dict[str, list[int]] = {}
    support_by_char: dict[str, list[int]] = {}
    for c in support_cards:
        add_index(support_by_name, c["name_en"], c["support_card_id"])
        add_index(support_by_type, c["type"], c["support_card_id"])
        if c["featured_character_id"] is not None:
            add_index(support_by_char, str(c["featured_character_id"]), c["support_card_id"])

    indexes = {
        "trainee_by_id": trainee_by_id,
        "trainee_by_name": dict(sorted(trainee_by_name.items())),
        "trainee_by_base_character": dict(sorted(trainee_by_base.items(), key=lambda kv: int(kv[0]))),
        "support_card_by_id": support_by_id,
        "support_card_by_name": dict(sorted(support_by_name.items())),
        "support_card_by_type": dict(sorted(support_by_type.items())),
        "support_card_by_featured_character": dict(
            sorted(support_by_char.items(), key=lambda kv: int(kv[0]))
        ),
        "race_by_id": {str(r["race_id"]): r["race_id"] for r in races},
        "trainee_by_race_id": {
            k: sorted(trainee_by_race[k])
            for k in sorted(trainee_by_race, key=lambda key: int(key))
        },
        "career_objective_by_id": dict(sorted(objective_by_id.items())),
    }

    latest_trainee_release = max(t["release_date"] for t in trainees)
    latest_support_release = max(c["release_date"] for c in support_cards)
    meta = {
        "source_name": "GameTora Global Database",
        "source_url": f"{GAMETORA_BASE}/umamusume",
        "source_type": "unofficial-community-site",
        "region": "global",
        "crawled_at_utc": crawled_at,
        "latest_release_dates": {
            "trainees": latest_trainee_release,
            "support_cards": latest_support_release,
        },
        "manifest_hashes": {
            "character-cards": ctx.manifest["character-cards"],
            "support-cards": ctx.manifest["support-cards"],
            "support_effects": ctx.manifest["support_effects"],
            "ura-objectives": ctx.manifest["ura-objectives"],
        },
        "counts": {
            "base_characters": len(base_characters),
            "trainees": len(trainees),
            "support_cards": len(support_cards),
            "objectives": len(objective_by_id),
            "races": len(races),
        },
        "career_objective_source": {
            "source_name": "GameTora Global Character Database",
            "source_url": f"{GAMETORA_BASE}/umamusume/characters",
            "source_type": "unofficial-community-site",
            "region": "global",
            "crawled_at_utc": crawled_at,
            "counts": {
                "trainees": len(trainees),
                "objectives": len(objective_by_id),
                "races": len(races),
            },
        },
        "support_card_catalog_source": {
            "source_name": "GameTora Global Support Card Database",
            "source_url": f"{GAMETORA_BASE}/umamusume/supports",
            "source_type": "unofficial-community-site",
            "region": "global",
            "crawled_at_utc": crawled_at,
            "cards_total": len(support_cards),
        },
        "notes": [
            "Generated by tools/update-uma-database.py from GameTora Global manifests.",
            "Each Global trainee outfit/form is stored as its own trainee_id entry.",
            "Trainee portraits (512x512 RGBA WebP), standing live outfits (512x512 PNG), support card art (450x600 RGB WebP + 130x117 PNG templates), skill icons, and face-only system_reference crops are refreshed by the same pipeline.",
        ],
    }

    old_trainees = len(existing_trainees)
    old_supps = len(load_json_if_exists(DATABASE_DIR / "support_cards.json") or [])
    old_races = len(load_json_if_exists(DATABASE_DIR / "races.json") or [])
    print(
        f"  Trainees:      {old_trainees} -> {len(trainees)} ({len(base_characters)} base characters, latest {latest_trainee_release})"
    )
    print(
        f"  Support cards: {old_supps} -> {len(support_cards)} (latest {latest_support_release})"
    )
    print(
        f"  Objectives:    {len(objective_by_id)} across {len(races)} races (was {old_races} races)"
    )

    # The events stage owns these keys; keep them when only the core stage runs.
    previous_indexes = load_json_if_exists(DATABASE_DIR / "indexes.json") or {}
    for key, value in previous_indexes.items():
        if key.startswith("event_") and key not in indexes:
            indexes[key] = value
    previous_meta = load_json_if_exists(DATABASE_DIR / "meta.json") or {}
    if "event_catalog_source" in previous_meta:
        meta["event_catalog_source"] = previous_meta["event_catalog_source"]
        if "events" in (previous_meta.get("counts") or {}):
            meta["counts"]["events"] = previous_meta["counts"]["events"]
        for key, value in (previous_meta.get("manifest_hashes") or {}).items():
            meta["manifest_hashes"].setdefault(key, value)

    if not args.dry_run:
        write_atomic_json(trainees, DATABASE_DIR / "trainees.json")
        write_atomic_json(base_characters, DATABASE_DIR / "base_characters.json")
        write_atomic_json(support_cards, DATABASE_DIR / "support_cards.json")
        write_atomic_json(races, DATABASE_DIR / "races.json")
        write_atomic_json(indexes, DATABASE_DIR / "indexes.json")
        write_atomic_json(meta, DATABASE_DIR / "meta.json")
        print(f"  Wrote core database JSON files to {rel_posix(DATABASE_DIR)}")
    else:
        print("  [dry-run] Skipped writing core database JSON files.")

    return {
        "trainees": trainees,
        "base_characters": base_characters,
        "support_cards": support_cards,
        "races": races,
        "en_chars_raw": en_chars,
        "en_supps_raw": en_supps,
    }


# ---------------------------------------------------------------------------
# Stage 2: Global Skills (GachaData + Umamusume Wiki + GameTora supplement)
# ---------------------------------------------------------------------------


class SkillTableParser(HTMLParser):
    def __init__(self) -> None:
        super().__init__(convert_charrefs=True)
        self.rows: list[dict[str, Any]] = []
        self._in_row = False
        self._in_cell = False
        self._row: list[str] = []
        self._cell: list[str] = []
        self._icons: list[str] = []

    def handle_starttag(self, tag: str, attrs: list[tuple[str, str | None]]) -> None:
        attributes = dict(attrs)
        if tag == "tr":
            self._in_row = True
            self._row = []
            self._icons = []
        elif self._in_row and tag in {"td", "th"}:
            self._in_cell = True
            self._cell = []
        elif self._in_cell and tag == "img":
            self._icons.append(attributes.get("src") or "")
        elif self._in_cell and tag == "br":
            self._cell.append(" ")

    def handle_endtag(self, tag: str) -> None:
        if self._in_row and tag in {"td", "th"}:
            self._row.append(clean_text("".join(self._cell)))
            self._in_cell = False
        elif tag == "tr" and self._in_row:
            if self._row:
                self.rows.append({"cells": self._row, "icons": self._icons})
            self._in_row = False

    def handle_data(self, data: str) -> None:
        if self._in_cell:
            self._cell.append(data)


class WikiIndexParser(HTMLParser):
    def __init__(self) -> None:
        super().__init__(convert_charrefs=True)
        self.rows: list[list[dict[str, Any]]] = []
        self._in_row = False
        self._in_cell = False
        self._row: list[dict[str, Any]] = []
        self._cell_text: list[str] = []
        self._links: list[dict[str, str]] = []
        self._link: dict[str, Any] | None = None

    def handle_starttag(self, tag: str, attrs: list[tuple[str, str | None]]) -> None:
        attributes = dict(attrs)
        if tag == "tr":
            self._in_row = True
            self._row = []
        elif self._in_row and tag in {"td", "th"}:
            self._in_cell = True
            self._cell_text = []
            self._links = []
        elif self._in_cell and tag == "a":
            self._link = {"href": attributes.get("href") or "", "text": ""}
        elif self._in_cell and tag == "br":
            self._cell_text.append(" ")

    def handle_endtag(self, tag: str) -> None:
        if tag == "a" and self._link is not None:
            self._link["text"] = clean_text(self._link["text"])
            self._links.append(self._link)
            self._link = None
        elif self._in_row and tag in {"td", "th"}:
            self._row.append({"text": clean_text("".join(self._cell_text)), "links": self._links})
            self._in_cell = False
        elif tag == "tr" and self._in_row:
            if self._row:
                self.rows.append(self._row)
            self._in_row = False

    def handle_data(self, data: str) -> None:
        if self._in_cell:
            self._cell_text.append(data)
            if self._link is not None:
                self._link["text"] += data


def _parse_int(value: str) -> int | None:
    match = re.search(r"-?\d+", value.replace(",", ""))
    return int(match.group()) if match else None


def _parse_float(value: str) -> float | None:
    match = re.search(r"-?(?:\d+\.?\d*|\.\d+)", value)
    return float(match.group()) if match else None


def _icon_id(icons: list[str]) -> int | None:
    for source in icons:
        match = re.search(r"/(\d+)\.(?:webp|png)(?:\?|$)", source)
        if match:
            return int(match.group(1))
    return None


def _aliases_for(name: str, query: str) -> list[str]:
    values = [query]
    compact = re.sub(r"[^A-Za-z0-9]", "", query)
    if compact and compact.lower() != query.replace(" ", "").lower():
        values.append(compact)
    return list(dict.fromkeys(item for item in values if item))


def stage_skills(
    ctx: GameToraContext,
    args: argparse.Namespace,
    db_state: dict[str, Any],
) -> list[dict[str, Any]]:
    print("\n=== Stage 2/9: Global Skills Catalog (GachaData + Wiki + GameTora supplement) ===")
    skills_path = DATABASE_DIR / "skills.json"
    existing_payload = load_json_if_exists(skills_path) or {}
    old_count = len(existing_payload.get("skills") or [])

    verified_by_name: dict[str, dict[str, Any]] = {
        item["skillName"]: item
        for item in existing_payload.get("skills", [])
        if isinstance(item, dict)
        and item.get("skillName")
        and item.get("skillId")
        and item.get("gameSearchMapped") is True
        and int(item.get("searchResultRow") or 0) > 0
    }

    # 1. Scrape GachaData skill table
    parser = SkillTableParser()
    parser.feed(fetch_text(GACHADATA_SKILLS_URL, timeout=args.timeout))
    table = [row for row in parser.rows if len(row["cells"]) == len(SKILL_TABLE_COLUMNS)]
    expected_headers = [
        "Name", "Type", "Effect", "SP", "Points", "Duration (s)",
        "Other tiers", "Trainees", "Hint cards", "Activates when",
    ]
    if not table or table[0]["cells"] != expected_headers:
        raise RuntimeError("Could not recognize the skill table on GachaData")

    records: list[dict[str, Any]] = []
    for source_row, row in enumerate(table[1:], start=1):
        cells = row["cells"]
        if not cells[0] or not cells[1]:
            continue
        records.append(
            {
                "source_row": source_row,
                "skill_id": None,
                "skill_id_candidates": [],
                "icon_id": _icon_id(row["icons"]),
                "name": cells[0],
                "type": cells[1],
                "effect": cells[2],
                "skill_point_cost": _parse_int(cells[3]),
                "evaluation_points": _parse_int(cells[4]),
                "duration_seconds": _parse_float(cells[5]),
                "other_tiers": cells[6] or None,
                "trainees": [item.strip() for item in cells[7].split(",") if item.strip()],
                "hint_cards": cells[8] or None,
                "activates_when": cells[9] or None,
                "skill_id_resolution": None,
            }
        )
    if len(records) < 600:
        raise RuntimeError(f"GachaData skill table unexpectedly short: {len(records)} rows")

    # 2. Scrape Umamusume Wiki skill ID index
    wiki_parser = WikiIndexParser()
    wiki_parser.feed(fetch_text(WIKI_SKILLS_URL, timeout=args.timeout))
    wiki_ids: dict[str, list[dict[str, Any]]] = defaultdict(list)
    for row in wiki_parser.rows:
        if len(row) < 4:
            continue
        for link in row[1]["links"]:
            match = re.fullmatch(r"/Game:Skills/(\d+)", link["href"])
            if not match or not link["text"]:
                continue
            wiki_ids[link["text"]].append(
                {"skill_id": int(match.group(1)), "listed_total_cost": _parse_int(row[3]["text"])}
            )

    # 3. Also load GameTora skills index (used as fallback ID/icon resolver & for newest Global skills)
    gt_skills_raw = ctx.bundle("skills")
    gt_by_id: dict[int, dict[str, Any]] = {}
    gt_by_name: dict[str, list[dict[str, Any]]] = defaultdict(list)
    for s in gt_skills_raw:
        if not isinstance(s, dict) or "id" not in s:
            continue
        gt_by_id[int(s["id"])] = s
        if s.get("name_en"):
            gt_by_name[str(s["name_en"]).strip()].append(s)
        gene = s.get("gene_version")
        if isinstance(gene, dict) and "id" in gene:
            gt_by_id[int(gene["id"])] = gene

    unresolved: list[str] = []
    for record in records:
        candidates = wiki_ids.get(record["name"], [])
        expected_cost = record["skill_point_cost"] or 0
        local = verified_by_name.get(record["name"])
        if local and record["type"] == "Normal":
            local_cost = local.get("needSkillPoint")
            if local_cost != record["skill_point_cost"]:
                raise RuntimeError(
                    f"Cost mismatch for {record['name']}: local {local_cost}, source {record['skill_point_cost']}"
                )
            record["skill_id"] = int(local["skillId"])
            record["skill_id_resolution"] = "installed-global-client-name"
            continue

        if len(candidates) == 1:
            record["skill_id"] = candidates[0]["skill_id"]
            record["skill_id_resolution"] = "wiki-exact-name"
        elif candidates:
            cost_matches = [item for item in candidates if item["listed_total_cost"] == expected_cost]
            if len(cost_matches) == 1:
                record["skill_id"] = cost_matches[0]["skill_id"]
                record["skill_id_resolution"] = "wiki-exact-name-and-cost"
            elif record["type"] == "Rare":
                pos = [item for item in candidates if (item["listed_total_cost"] or 0) > 0]
                if len(pos) == 1:
                    record["skill_id"] = pos[0]["skill_id"]
                    record["skill_id_resolution"] = "wiki-exact-name-and-rarity"
        elif record["name"] in SPECIAL_SKILL_IDS:
            record["skill_id"] = SPECIAL_SKILL_IDS[record["name"]]
            record["skill_id_resolution"] = "wiki-direct-skill-page"

        # Fallback to GameTora exact name (+ cost/rarity disambiguation) if wiki didn't resolve it
        if record["skill_id"] is None:
            gt_cands = gt_by_name.get(record["name"], [])
            expected_rarity = {"Normal": {1}, "Rare": {2}, "Unique": {3, 4, 5}}.get(record["type"], set())
            filtered = [s for s in gt_cands if int(s.get("rarity") or 0) in expected_rarity] or gt_cands
            if len(filtered) > 1 and record["skill_point_cost"] is not None:
                filtered = [s for s in filtered if s.get("cost") == record["skill_point_cost"]] or filtered
            if len(filtered) == 1:
                record["skill_id"] = int(filtered[0]["id"])
                record["skill_id_resolution"] = "gametora-exact-name"

        if record["skill_id"] is None:
            unresolved.append(f"{record['name']} ({record['type']})")

    if unresolved:
        raise RuntimeError(f"{len(unresolved)} skill IDs could not be resolved: {', '.join(unresolved[:10])}")

    skills: list[dict[str, Any]] = []
    seen_ids: dict[int, str] = {}
    for record in records:
        skill_id = int(record["skill_id"])
        if skill_id in seen_ids:
            if seen_ids[skill_id] == record["name"]:
                continue  # Deduplicate repeated source rows (e.g., Racing Carnival Bonus variants)
            raise RuntimeError(
                f"Duplicate skill ID {skill_id} for '{record['name']}' and '{seen_ids[skill_id]}'"
            )
        old = verified_by_name.get(record["name"]) if record["type"] == "Normal" else None
        if old is not None and int(old["skillId"]) != skill_id:
            raise RuntimeError(f"Verified skill ID changed for {record['name']}")
        name = record["name"]
        search_text = (old.get("searchText") if old else None) or ascii_query(name) or name
        point_cost = record["skill_point_cost"]
        selectable = record["type"] in {"Normal", "Rare"} and isinstance(point_cost, int) and point_cost > 0
        rarity = {"Normal": 1, "Rare": 2, "Unique": 3}.get(record["type"], 0)
        resolved_icon_id = record["icon_id"] or int((gt_by_id.get(skill_id) or {}).get("iconid") or 0)
        seen_ids[skill_id] = name
        skills.append(
            {
                "skillId": skill_id,
                "skillName": name,
                "originalName": old.get("originalName", "") if old else "",
                "aliases": old.get("aliases", []) if old else _aliases_for(name, search_text),
                "rarity": rarity,
                "skillType": record["type"],
                "gradeValue": record["evaluation_points"] or 0,
                "skillCategory": old.get("skillCategory", "") if old else "",
                "skillCategoryId": old.get("skillCategoryId", 0) if old else 0,
                "effectSummary": record["effect"],
                "needSkillPoint": point_cost,
                "activationCondition": record["activates_when"] or "",
                "iconId": resolved_icon_id,
                "searchText": search_text,
                "gameSearchMapped": bool(old and old.get("gameSearchMapped")),
                "searchResultRow": old.get("searchResultRow", 0) if old else 0,
                "availableInGlobal": True,
                "availabilitySource": (
                    old.get("availabilitySource", "global-client-master")
                    if old
                    else "gacha-data-public-table"
                ),
                "singleModeEnabled": selectable,
                "isGeneralSkill": old.get("isGeneralSkill") if old else None,
                "sourceRow": record["source_row"],
                "skillIdResolution": record["skill_id_resolution"],
                "durationSeconds": record["duration_seconds"],
                "otherTiers": record["other_tiers"],
                "trainees": record["trainees"],
                "hintCards": record["hint_cards"],
            }
        )

    # 4. Supplement newly released Global skills from GameTora (referenced by Global trainees/supports)
    supplemented_count = 0
    if not args.no_skill_supplement:
        en_chars_raw = db_state.get("en_chars_raw")
        en_supps_raw = db_state.get("en_supps_raw")
        today_str = datetime.now(timezone.utc).strftime("%Y-%m-%d")
        if en_chars_raw is None:
            en_chars_raw = [
                c for c in ctx.bundle("character-cards")
                if isinstance(c.get("release_en"), str) and (args.include_upcoming or c["release_en"] <= today_str)
            ]
        if en_supps_raw is None:
            en_supps_raw = [
                s for s in ctx.bundle("support-cards")
                if isinstance(s.get("release_en"), str) and (args.include_upcoming or s["release_en"] <= today_str)
            ]

        char_names_by_skill: dict[int, list[str]] = defaultdict(list)
        card_names_by_skill: dict[int, list[str]] = defaultdict(list)
        referenced_ids: set[int] = set()

        for c in en_chars_raw:
            cname = str(c.get("name_en") or "")
            keys = ["skills_unique", "skills_innate", "skills_event"]
            keys.append("skills_awakening_en" if c.get("skills_awakening_en") else "skills_awakening")
            for k in keys:
                for sid in c.get(k) or []:
                    sid_int = int(sid)
                    referenced_ids.add(sid_int)
                    if cname and cname not in char_names_by_skill[sid_int]:
                        char_names_by_skill[sid_int].append(cname)

        for s in en_supps_raw:
            title = str(s.get("title_en_gl") or s.get("title_en") or "").strip()
            featured = str(s.get("name_en_gl") or s.get("char_name") or "").strip()
            sname = f"{title} {featured}".strip()
            for sid in (s.get("event_skills") or []) + ((s.get("hints") or {}).get("hint_skills") or []):
                sid_int = int(sid)
                referenced_ids.add(sid_int)
                if sname and sname not in card_names_by_skill[sid_int]:
                    card_names_by_skill[sid_int].append(sname)

        next_row = len(skills) + 1
        for sid in sorted(referenced_ids - set(seen_ids.keys())):
            gt = gt_by_id.get(sid)
            if not gt or not gt.get("name_en"):
                continue  # Skip JP-only skills without official Global EN localization
            name = clean_text(str(gt["name_en"]))
            raw_rarity = int(gt.get("rarity") or 1)
            if raw_rarity == 1:
                skill_type, rarity = "Normal", 1
            elif raw_rarity == 2:
                skill_type, rarity = "Rare", 2
            else:
                skill_type, rarity = "Unique", 3

            point_cost = int(gt["cost"]) if isinstance(gt.get("cost"), int) and gt["cost"] > 0 else None
            selectable = skill_type in {"Normal", "Rare"} and isinstance(point_cost, int) and point_cost > 0
            en_loc = (gt.get("loc") or {}).get("en") or {}
            cond_groups = en_loc.get("condition_groups") or gt.get("condition_groups") or []
            first_cond = cond_groups[0] if cond_groups and isinstance(cond_groups[0], dict) else {}
            activation_cond = str(first_cond.get("condition") or "")
            base_time = first_cond.get("base_time")
            duration_sec = round(base_time / 10000.0, 2) if isinstance(base_time, (int, float)) and base_time > 0 else None

            other_names = [
                clean_text(str(gt_by_id[int(vid)]["name_en"]))
                for vid in (gt.get("versions") or [])
                if int(vid) in gt_by_id and gt_by_id[int(vid)].get("name_en")
            ]
            search_text = ascii_query(name) or name
            seen_ids[sid] = name
            supplemented_count += 1
            skills.append(
                {
                    "skillId": sid,
                    "skillName": name,
                    "originalName": str(gt.get("jpname") or ""),
                    "aliases": _aliases_for(name, search_text),
                    "rarity": rarity,
                    "skillType": skill_type,
                    "gradeValue": 0,
                    "skillCategory": "",
                    "skillCategoryId": 0,
                    "effectSummary": clean_text(str(gt.get("desc_en") or gt.get("endesc") or "")),
                    "needSkillPoint": point_cost,
                    "activationCondition": activation_cond,
                    "iconId": int(gt.get("iconid") or 0),
                    "searchText": search_text,
                    "gameSearchMapped": False,
                    "searchResultRow": 0,
                    "availableInGlobal": True,
                    "availabilitySource": "gametora-global-supplement",
                    "singleModeEnabled": selectable,
                    "isGeneralSkill": None,
                    "sourceRow": next_row,
                    "skillIdResolution": "gametora-global-card-reference",
                    "durationSeconds": duration_sec,
                    "otherTiers": ", ".join(other_names) if other_names else None,
                    "trainees": char_names_by_skill.get(sid, []),
                    "hintCards": ", ".join(card_names_by_skill[sid]) if card_names_by_skill.get(sid) else None,
                }
            )
            next_row += 1

    if len(seen_ids) != len(skills):
        raise RuntimeError("Complete skill catalog contains duplicate skill IDs")

    type_counts = Counter(skill["skillType"] for skill in skills)
    selectable_count = sum(1 for skill in skills if skill["singleModeEnabled"])
    verified_count = sum(1 for skill in skills if skill["gameSearchMapped"])

    payload = {
        "schema": "uma.independent-training.skills.v5",
        "region": "global",
        "source": {
            "sourceName": "GachaData Umamusume Skills + GameTora Global Supplement",
            "sourceType": "unofficial-community-skill-reference",
            "sourceUrl": GACHADATA_SKILLS_URL,
            "region": "global",
            "retrievedAtUtc": datetime.now(timezone.utc)
            .replace(microsecond=0)
            .isoformat()
            .replace("+00:00", "Z"),
            "skillIdCrosswalk": {
                "sourceName": "Umamusume Wiki skill index + GameTora Global manifest",
                "sourceUrl": WIKI_SKILLS_URL,
                "resolution": (
                    "IDs are matched by exact English skill name; duplicate names are "
                    "disambiguated using listed total skill-point cost. Existing verified "
                    "Global client IDs are preferred when present, and newly released Global "
                    "skills referenced by GameTora Global cards are supplemented."
                ),
            },
            "directSkillIdReferences": [
                {
                    "skillName": name,
                    "skillId": skill_id,
                    "sourceUrl": f"{WIKI_BASE_URL}/Game:Skills/{skill_id}",
                }
                for name, skill_id in SPECIAL_SKILL_IDS.items()
            ],
            "counts": {
                "skillRows": len(skills),
                "fromGachaData": len(records),
                "supplementedFromGameTora": supplemented_count,
                "byType": dict(sorted(type_counts.items())),
                "withSkillPointCost": sum(skill["needSkillPoint"] is not None for skill in skills),
                "selectableSkillRows": selectable_count,
                "verifiedSearchMappings": verified_count,
                "withSkillId": len(skills),
            },
            "notes": [
                "The complete catalog includes Normal, Rare, and Unique entries in the Global database.",
                "needSkillPoint is the per-entry SP shown by the source table, excluding prerequisite-tier costs.",
                "Blank source SP cells are kept as null, not converted to zero.",
                "A positive SP on a Normal or Rare skill makes it selectable; new skills use OCR search without an unverified static row fallback.",
            ],
        },
        "skills": skills,
        "verifiedMappingCount": verified_count,
        "searchRule": (
            "Previously verified search queries and result rows are retained. "
            "Other selectable skills use ASCII-normalized name search and OCR; "
            "only verified rows permit a fixed-row fallback."
        ),
    }

    print(
        f"  Skills:        {old_count} -> {len(skills)} "
        f"(GachaData: {len(records)}, GameTora supplement: +{supplemented_count}, "
        f"selectable: {selectable_count}, verified mappings: {verified_count})"
    )
    if not args.dry_run:
        write_atomic_json(payload, skills_path)
        print(f"  Wrote {rel_posix(skills_path)}")
    else:
        print("  [dry-run] Skipped writing skills.json.")
    return skills


# ---------------------------------------------------------------------------
# Stage 3: Global Training Events (GameTora training event helper data)
# ---------------------------------------------------------------------------

# GameTora ships training events as compact arrays. Index fields are offset and
# names are XOR-obfuscated; the constants below mirror its client decoder
# (decompressEvent in the training-event-helper bundle).
EVENT_NAME_OFFSET = 86
EVENT_CHOICE_OFFSET = 28
EVENT_REWARD_OFFSET = 36
EVENT_NAME_XOR_KEY = b"k106"

# Fallbacks for GameTora's server timeline. The live values are read from the
# helper page bundle when reachable, so a Global anniversary updates on its own.
FALLBACK_EVENT_PERIODS = [
    "pre_aoharu", "pre_2021_12_27", "pre_first_anni", "pre_mant", "pre_gl", "pre_nar",
    "pre_2nd_anni", "pre_2_5th_anni", "pre_3rd_anni", "pre_gff", "pre_2024_wedding",
    "pre_mecha", "pre_tl", "pre_dyi", "pre_sp_removal", "pre_yhs", "pre_santa_anita",
    "pre_breeders", "pre_tracen_ken", "present",
]
FALLBACK_GLOBAL_EVENT_PERIOD = "pre_2_5th_anni"
EVENT_HELPER_PAGE_URL = f"{GAMETORA_BASE}/umamusume/training-event-helper"

EVENT_BUNDLE_KEYS = [
    "training_events/char",
    "training_events/char_card",
    "training_events/shared",
    "training_events/sr",
    "training_events/ssr",
    "training_events/friend",
    "training_events/group",
    "training_events/scenario",
    "dict/evrew",
    "dict/te_names_en",
    "scenarios",
    "support-cards",
    "status-effects",
]

# GameTora reward code -> stable effect type. Unlisted codes keep their code.
EVENT_EFFECT_TYPES = {
    "en": "energy",
    "me": "max_energy",
    "sp": "speed",
    "st": "stamina",
    "po": "power",
    "gu": "guts",
    "in": "wit",
    "5s": "all_stats",
    "rs": "random_stats",
    "hi_s": "highest_stat",
    "lo_s": "lowest_stat",
    "ls": "last_trained_stat",
    "pt": "skill_points",
    "sk": "skill_hint",
    "sg": "obtain_skill",
    "sre": "lose_skill",
    "sr": "skill_hint_one_of",
    "srh": "strategy_hint",
    "se": "obtain_status",
    "se_r": "remove_status",
    "he": "heal_status",
    "ha": "heal_all_statuses",
    "bo": "bond",
    "bo_ch": "bond_chairman",
    "bo_l": "bond_lowest",
    "bo_l_c": "bond_lowest_count",
    "bo_r": "bond_random",
    "fa": "fans",
    "mo": "mood",
    "fe": "full_energy",
    "no": "nothing",
    "ee": "chain_ended",
    "ds": "can_start_dating",
    "di": "or",
    "di_s": "or",
    "nl": "line_break",
    "ct": "note",
    "rr": "race_rewards",
    "rc": "objective_race_changed",
    "rh": "race_harder",
    "ra": "race_aborted",
    "noa": "objective_added",
    "forced_strat": "forced_strategy",
    "rl": "races_locked",
    "rl_date": "races_locked_on_date",
    "fd": "facilities_disabled",
    "oofa": "only_one_facility",
    "rest_only": "rest_only",
    "race_only": "race_only",
    "rtu": "random_training_up",
    "et": "event_trigger",
    "event_block": "event_block",
    "event_unlock": "event_unlock",
    "app": "aptitude_points",
    "ntsr": "specialty_rate_up",
    "race_related_hint": "race_related_hint",
    "track_hint": "track_hint",
    "stat_not_disabled": "stat_not_disabled",
    "unspecified_stats": "stats",
    "expensive_races": "expensive_races",
    "brian_tryhard": "harder_goals",
    "pa": "passion",
    "mn": "mental",
    "mt": "lowest_token",
    "rf": "red_fragment",
    "bf": "blue_fragment",
    "yf": "yellow_fragment",
}

# Codes that describe when the following effects apply (GameTora's "※" lines),
# stored as {"type": "condition", "condition": <code>, ...}.
EVENT_CONDITION_CODES = {
    "pl", "gr", "w_e", "sc", "co", "da", "char", "char_h_dl",
    "brp", "brg", "brf", "bp2",
    "both_previous_chain_good", "one_previous_chain_good", "both_previous_chain_bad", "other_cases",
    "result_good", "result_average", "result_bad",
    "mood_min", "mood_max", "mood_exact", "mood_or", "energy_min", "energy_max",
    "fans_minimum", "fans_maximum", "se_has", "se_h", "se_nh", "hp", "ps_h", "ps_nh",
    "sl", "nsl", "mc_linked", "highest_facility", "most_trained",
    "wl_e", "wl_l", "wl_c", "wl_mn",
    "aoharu_team_name", "aoharu_run_reward", "aoharu_team_s", "larc_chara_choice", "match_by_name",
}

# Reward codes whose detail field is a skill, status, character, or count.
EVENT_DETAIL_FIELDS = {
    "sk": "skill_id",
    "sg": "skill_id",
    "sre": "skill_id",
    "hp": "skill_id",
    "se": "status_id",
    "se_r": "status_id",
    "he": "status_id",
    "se_h": "status_id",
    "se_nh": "status_id",
    "se_has": "status_id",
    "bo": "character_id",
    "sl": "character_id",
    "char": "character_id",
    "char_h_dl": "character_id",
    "wl_mn": "character_id",
    "ttl_gauge": "character_id",
    "rs": "count",
    "srh": "count",
    "bo_l_c": "count",
    "bo_r": "count",
    "fd": "count",
    "rl": "turns",
    "di": "chance",
    "di_s": "chance",
    "rc": "race_id",
    "rh": "race_id",
    "ra": "race_id",
    "noa": "race_id",
    "et": "event_id",
    "event_block": "event_id",
    "event_unlock": "event_id",
}

FRIEND_SPECIAL_TYPES = ["ft", "at", "pd", "fs", "ff", "ny"]


def _decode_event_name(value: Any) -> str:
    if not value or not isinstance(value, str):
        return ""
    raw = base64.b64decode(value)
    plain = bytes(b ^ EVENT_NAME_XOR_KEY[i % len(EVENT_NAME_XOR_KEY)] for i, b in enumerate(raw))
    return plain.decode("utf-8", "replace")


def _event_effect_value(value: Any) -> Any:
    if isinstance(value, str) and re.fullmatch(r"[+-]\d+", value):
        return int(value)
    return value


def _detect_event_periods(timeout: float) -> tuple[list[str], str, str]:
    """Read GameTora's server timeline and the Global period from its JS bundle."""
    try:
        html = fetch_text(EVENT_HELPER_PAGE_URL, timeout=timeout)
        chunks = sorted(set(re.findall(r'/_next/static/chunks/[^"\']+\.js', html)))
        for chunk in chunks:
            text = fetch_text(f"{GAMETORA_BASE}{chunk}", timeout=timeout)
            match = re.search(r'=\[("pre_aoharu"[^\]]*"present")\],\w+=\{([^}]*)\}', text)
            if not match:
                continue
            periods = re.findall(r'"([\w]+)"', match.group(1))
            servers = dict(re.findall(r'(\w+):"([\w]+)"', match.group(2)))
            global_period = servers.get("en")
            if global_period in periods:
                return periods, global_period, "gametora-bundle"
    except (HTTPError, URLError, TimeoutError, OSError, RuntimeError) as exc:
        print(f"  WARN could not read GameTora server timeline ({exc}); using built-in fallback.")
    return FALLBACK_EVENT_PERIODS, FALLBACK_GLOBAL_EVENT_PERIOD, "fallback"


class GameToraEventDecoder:
    """Python port of GameTora's decompressEvent, resolved for the Global server."""

    def __init__(
        self,
        names: list[Any],
        rewards: list[Any],
        periods: list[str],
        server_period: str,
    ) -> None:
        self.names = [_decode_event_name(n) for n in names]
        self.rewards = rewards
        self.periods = periods
        self.server_index = periods.index(server_period)
        self.unknown_codes: Counter[str] = Counter()

    def _period_index(self, period: Any) -> int:
        try:
            return self.periods.index(str(period))
        except ValueError:
            return -1

    def _server_is_newer(self, period: Any) -> bool:
        index = self._period_index(period)
        return index != -1 and self.server_index > index

    def _effect(self, reward_ref: Any) -> dict[str, Any] | None:
        if not isinstance(reward_ref, int):
            return None
        index = reward_ref - EVENT_REWARD_OFFSET
        if index <= 0 or index >= len(self.rewards) or not self.rewards[index]:
            return None
        row = self.rewards[index]
        code = str(row[0])
        if code in EVENT_CONDITION_CODES:
            effect: dict[str, Any] = {"type": "condition", "condition": code}
        elif code in EVENT_EFFECT_TYPES:
            effect = {"type": EVENT_EFFECT_TYPES[code]}
        else:
            effect = {"type": code, "code": code}
            self.unknown_codes[code] += 1
        value = row[1] if len(row) > 1 else None
        detail = row[2] if len(row) > 2 else None
        if value is not None:
            effect["value"] = _event_effect_value(value)
        if code == "sr" and isinstance(detail, list):
            effect["options"] = [
                {"skill_id": item.get("d"), "value": _event_effect_value(item.get("v"))}
                for item in detail
                if isinstance(item, dict)
            ]
        elif detail is not None:
            effect[EVENT_DETAIL_FIELDS.get(code, "detail")] = detail
        if len(row) > 3 and row[3]:
            effect["random"] = True
        return effect

    def _choices(self, raw: Any) -> list[dict[str, Any]]:
        if raw == "no" or not isinstance(raw, list):
            return [{"option": 1, "effects": [{"type": "nothing"}]}]
        choices = []
        for number, entry in enumerate(raw, start=1):
            effects = [e for e in (self._effect(r) for r in (entry[1] or [])) if e is not None]
            choices.append({"option": number, "effects": effects})
        return choices

    def decode(self, raw: Any, owner_id: int | None = None) -> dict[str, Any] | None:
        """Decode one compact event. Returns None if Global does not have it."""
        if not isinstance(raw, list) or len(raw) < 3:
            return None
        name_index = raw[0] - EVENT_NAME_OFFSET if isinstance(raw[0], int) else None
        name = self.names[name_index] if name_index is not None and 0 <= name_index < len(self.names) else ""
        event: dict[str, Any] = {
            "story_id": raw[2],
            "name_en": name,
            "choices": self._choices(raw[1]),
        }
        single_unnamed = raw[1] == "no" or (
            isinstance(raw[1], list) and len(raw[1]) == 1
        )
        overrides: list[tuple[Any, Any]] = []
        history: list[tuple[Any, Any]] = []
        flags: dict[str, Any] = {}
        for extra in raw[3:]:
            if not isinstance(extra, list) or not extra:
                continue
            code = extra[0]
            arg = extra[1] if len(extra) > 1 else None
            if code == 0:
                flags["conditions"] = arg
            elif code == 1:
                flags["chain_step"] = arg
            elif code == 2:
                overrides = [(item[0], item[1]) for item in arg or []]
            elif code == 3:
                flags["meaningless_choices"] = True
            elif code == 4:
                flags["special_type"] = arg
            elif code == 5:
                flags["relevant_character_id"] = arg
            elif code == 6:
                flags["repeat"] = True if arg is None else arg
            elif code == 7:
                flags["repeat_changes_values"] = True
            elif code == 8:
                # did_not_exist: absent on servers that have not passed this period.
                if not self._server_is_newer(arg):
                    return None
            elif code == 9:
                history = [(item[0], item[1]) for item in arg or []]
            elif code == 10:
                flags["force_has_choices"] = True
            elif code == 11:
                alt = self.decode(arg, owner_id)
                if alt is not None:
                    flags["alternative"] = alt
            elif code == 12:
                flags["note"] = arg
            elif code == 13:
                placements = []
                for placement, data in arg or []:
                    decoded = self.decode(data, owner_id)
                    if decoded is not None:
                        placements.append({"placement": placement, "event": decoded})
                flags["placement_variants"] = placements
            elif code == 14:
                return None
            elif code == 15:
                flags["turn"] = arg
            elif code == 16:
                flags["secret"] = arg

        if history:
            # Keep only versions the Global server has not moved past; the oldest such wins.
            pending = [(p, d) for p, d in history if not self._server_is_newer(p)]
            if pending:
                period, data = min(pending, key=lambda item: self._period_index(item[0]))
                historic = self.decode(data, owner_id)
                if historic is not None:
                    event.update({k: v for k, v in historic.items() if k in ("name_en", "choices")})
                    event["historic_period"] = period
                    single_unnamed = isinstance(data, list) and len(data) > 1 and (
                        data[1] == "no" or (isinstance(data[1], list) and len(data[1]) == 1)
                    )

        if owner_id is not None:
            for card_id, data in overrides:
                if card_id == owner_id:
                    specific = self.decode(data, owner_id)
                    if specific is not None:
                        event.update(specific)
                        single_unnamed = isinstance(data, list) and len(data) > 1 and (
                            data[1] == "no" or (isinstance(data[1], list) and len(data[1]) == 1)
                        )
                    break

        event["has_choices"] = (not single_unnamed) or bool(
            flags.get("meaningless_choices") or flags.get("force_has_choices")
        )
        event.update(flags)
        return event


# Scenario packages under resource/hachimi and their GameTora scenario ids.
SCENARIO_PACKAGE_IDS = {1: "ura", 2: "aoharu", 3: "grand_concert", 4: "climax", 5: "grand_masters"}
HACHIMI_DIR = REPO_ROOT / "resource" / "hachimi"

# GameTora status ids that hurt the trainee; the rest are buffs.
NEGATIVE_STATUS_IDS = {1, 2, 3, 4, 5, 6, 12, 19, 20, 21}

STAT_CODE_TYPES = {"sp": "speed", "st": "stamina", "po": "power", "gu": "guts", "in": "wit", "pt": "skill_points"}


def _fx(kind: str, value: Any = None, **fields: Any) -> dict[str, Any]:
    effect: dict[str, Any] = {"type": kind}
    if value is not None:
        effect["value"] = value
    effect.update(fields)
    return effect


def _choices(*options: list[dict[str, Any]]) -> list[dict[str, Any]]:
    return [{"option": n, "effects": effects} for n, effects in enumerate(options, start=1)]


def _race_result_choices(energy_top: int, energy_bottom: int, energy_bottom_alt: int,
                         tiers: list[tuple[int, int]]) -> list[dict[str, Any]]:
    """Victory / Solid Showing / Defeat: rewards per race grade (G1, G2-G3, OP-Pre-OP)."""
    grades = [[100], [200, 300], [400, 700]]

    def per_grade(energy_list: list[int]) -> list[dict[str, Any]]:
        effects: list[dict[str, Any]] = []
        for index, (grade, (stat, points)) in enumerate(zip(grades, tiers)):
            if index:
                effects.append(_fx("line_break"))
            effects.append(_fx("condition", condition="gr", detail=grade))
            for alt_index, energy in enumerate(energy_list):
                if alt_index:
                    effects.append(_fx("or"))
                effects += [_fx("energy", energy), _fx("random_stats", stat, count=1),
                            _fx("skill_points", points), _fx("race_related_hint", random=True)]
        return effects

    return _choices(per_grade([energy_top]), per_grade([energy_bottom, energy_bottom_alt]))


def build_common_events(char_rows: list[Any], trainees_by_char: dict[int, list[int]]) -> list[dict[str, Any]]:
    """Generic events GameTora keeps in its page code rather than its data files."""
    events: list[dict[str, Any]] = []

    def common(story_id: int, name: str, choices: list[dict[str, Any]], **extra: Any) -> None:
        events.append({"event_key": f"common:{story_id}", "story_id": story_id, "name_en": name,
                       "source": "common", "category": "common", "choices": choices,
                       "has_choices": len(choices) > 1, **extra})

    common(102, "New Year's Shrine Visit", _choices(
        [_fx("energy", 30)], [_fx("all_stats", 8)], [_fx("skill_points", 35)]))
    common(104, "At Summer Camp (Year 2)", _choices([_fx("power", 10)], [_fx("guts", 10)]))
    common(715, "Extra Training", _choices(
        [_fx("energy", -5), _fx("last_trained_stat", 5), _fx("heal_status", random=True),
         _fx("bond", 5, character_id=9002)],
        [_fx("energy", 5)]))
    common(713, "Get Well Soon!", _choices(
        [_fx("mood", -1), _fx("last_trained_stat", -5), _fx("obtain_status", status_id=6, random=True)],
        [_fx("mood", -1), _fx("last_trained_stat", -10), _fx("obtain_status", status_id=6, random=True),
         _fx("or"), _fx("obtain_status", status_id=10)]))
    common(714, "Don't Overdo It!", _choices(
        [_fx("energy", 10), _fx("mood", -3), _fx("last_trained_stat", -10), _fx("random_stats", -10, count=2),
         _fx("obtain_status", status_id=6, random=True)],
        [_fx("mood", -3), _fx("last_trained_stat", -10), _fx("random_stats", -10, count=2),
         _fx("obtain_status", status_id=6), _fx("or"), _fx("energy", 10), _fx("obtain_status", status_id=10)]))
    common(720, "Just an Acupuncturist, No Worries! ☆", _choices(
        [_fx("or", chance="~30"), _fx("all_stats", 20), _fx("or", chance="~70"), _fx("mood", -2),
         _fx("all_stats", -15), _fx("obtain_status", status_id=1)],
        [_fx("or", chance="~45"), _fx("obtain_skill", skill_id=200352), _fx("obtain_skill", skill_id=200382),
         _fx("or", chance="~55"), _fx("energy", -20), _fx("mood", -2)],
        [_fx("or", chance="~70"), _fx("max_energy", 12), _fx("energy", 40), _fx("heal_all_statuses"),
         _fx("or", chance="~30"), _fx("energy", -20), _fx("mood", -2), _fx("obtain_status", status_id=6)],
        [_fx("or", chance="~85"), _fx("energy", 20), _fx("mood", 1), _fx("obtain_status", status_id=8),
         _fx("or", chance="~15"), _fx("energy", -15), _fx("mood", -1), _fx("obtain_status", status_id=6, random=True)],
        [_fx("energy", 10)]),
        note="A second page asks to confirm (Go ahead / Wait, hold on); it is answered with the first option.")
    common(708, "Victory!", _race_result_choices(-15, -5, -20, [(10, 45), (8, 35), (5, 30)]))
    common(709, "Solid Showing", _race_result_choices(-20, -10, -30, [(8, 45), (5, 35), (3, 30)]))
    common(710, "Defeat", _race_result_choices(-25, -15, -35, [(4, 25), (3, 20), (0, 10)]))

    # Per-character variants: New Year's Resolutions, Dance Lesson and one recovery event.
    for row in char_rows:
        char_id = int(row[0])
        trainee_ids = sorted(trainees_by_char.get(char_id, []))
        if not trainee_ids or len(row) < 2 or not isinstance(row[1], list):
            continue
        info = row[1]
        localized = next((names for names in (row[5] if len(row) > 5 else []) if names and names[0] == "en"), None)

        def personal(story_id: int, name: str, choices: list[dict[str, Any]]) -> None:
            events.append({"event_key": f"trainee:{story_id}:{char_id}", "story_id": story_id, "name_en": name,
                           "source": "trainee", "category": "common", "character_id": char_id,
                           "trainee_ids": trainee_ids, "choices": choices, "has_choices": len(choices) > 1})

        def stat(code: str, amount: int) -> dict[str, Any]:
            kind = STAT_CODE_TYPES.get(code, code)
            return _fx(kind, amount * 2 if kind == "skill_points" else amount)

        if info and isinstance(info[0], str):
            personal(101, "New Year's Resolutions", _choices(
                [_fx(STAT_CODE_TYPES.get(info[0], info[0]), 25)], [_fx("energy", 20)], [_fx("skill_points", 20)]))
        if len(info) > 1 and isinstance(info[1], list) and len(info[1]) == 2:
            personal(506, "Dance Lesson", _choices([stat(info[1][0], 10)], [stat(info[1][1], 10)]))
        if len(info) > 4 and isinstance(info[4], list) and localized and len(localized) > 2 and localized[2]:
            personal(char_id * 1000 + 4, localized[2], _choices(
                [_fx("energy", 10), _fx("skill_points", 5)],
                [_fx("or", chance="~90"), _fx("energy", 30), _fx("skill_points", 10),
                 _fx("or", chance="~10"), _fx("energy", 30), _fx("skill_points", 10), _fx("speed", -5),
                 _fx("power", 5), _fx("obtain_status", status_id=4)]))
    return events


def authored_scenario_choices() -> list[dict[str, Any]]:
    """Choices already authored in resource/hachimi/*/events/events.json (ocrTitle)."""
    authored = []
    action_options = {"event.choice_first": 1, "event.choice_second": 2}
    package_scenarios = {package: sid for sid, package in SCENARIO_PACKAGE_IDS.items()}
    for path in sorted(HACHIMI_DIR.glob("*/events/events.json")):
        document = load_json_if_exists(path) or {}
        package = document.get("scenarioId") or path.parent.parent.name
        for event in document.get("events") or []:
            recognition = event.get("ocrTitle") or {}
            option = action_options.get(recognition.get("actionId"))
            if not option or not event.get("title"):
                continue
            authored.append({
                "title": event["title"],
                "option": option,
                "scenario_id": package_scenarios.get(package),
                "package": package,
                "event_id": event.get("eventId"),
                "note": event.get("note"),
                "path": rel_posix(path),
            })
    return authored


def _effect_score(effect: dict[str, Any]) -> float:
    kind = effect.get("type")
    value = effect.get("value")
    amount = float(value) if isinstance(value, (int, float)) and not isinstance(value, bool) else 0.0
    if isinstance(value, str):
        numbers = [int(n) for n in re.findall(r"[+-]?\d+", value)]
        amount = sum(numbers) / len(numbers) if numbers else 0.0
    weights = {
        # A slight stat preference (speed first) breaks ties between single-stat choices.
        "speed": 1.15, "stamina": 1.0, "power": 1.05, "guts": 0.9, "wit": 0.95,
        "highest_stat": 1.0, "lowest_stat": 1.0, "last_trained_stat": 1.0, "stat_not_disabled": 1.0,
        "skill_points": 0.5, "energy": 0.8, "max_energy": 1.5, "mood": 8.0, "bond": 0.3,
        "bond_lowest": 0.3, "bond_random": 0.3, "fans": 0.002, "skill_hint": 6.0, "lowest_token": 0.5,
    }
    if kind in weights:
        return weights[kind] * amount
    if kind == "all_stats":
        return 5 * amount
    if kind in ("random_stats", "stats"):
        return amount * float(effect.get("count") or effect.get("detail") or 1)
    if kind == "skill_hint_one_of":
        return 6.0
    if kind in ("obtain_skill",):
        return 25.0
    if kind == "lose_skill":
        return -25.0
    if kind == "strategy_hint":
        return 6.0 * float(effect.get("count") or 1)
    if kind in ("race_related_hint", "track_hint"):
        return 4.0
    if kind == "obtain_status":
        return -30.0 if effect.get("status_id") in NEGATIVE_STATUS_IDS else 12.0
    if kind == "remove_status":
        return 30.0 if effect.get("status_id") in NEGATIVE_STATUS_IDS else -12.0
    if kind == "heal_status":
        return 12.0
    if kind == "heal_all_statuses":
        return 15.0
    if kind == "full_energy":
        return 60.0
    return 0.0


def choice_score(effects: list[dict[str, Any]]) -> float:
    """Expected value of one choice: 'or' splits random outcomes, conditions split cases."""
    def chance(effect: dict[str, Any]) -> float | None:
        digits = re.findall(r"\d+", str(effect.get("chance") or ""))
        return float(digits[0]) / 100 if digits else None

    cases: list[list[dict[str, Any]]] = [[]]
    for effect in effects:
        if effect.get("type") == "line_break":
            cases.append([])
        else:
            cases[-1].append(effect)
    case_scores = []
    for case in cases:
        branches: list[tuple[float | None, list[dict[str, Any]]]] = [(None, [])]
        for effect in case:
            if effect.get("type") == "or":
                if branches[-1][1] or branches[-1][0] is not None:
                    branches.append((chance(effect), []))
                else:
                    branches[-1] = (chance(effect), [])
            else:
                branches[-1][1].append(effect)
        known = sum(c for c, _ in branches if c is not None)
        unknown = [b for b in branches if b[0] is None]
        share = (max(0.0, 1 - known) / len(unknown)) if unknown else 0.0
        total = 0.0
        for probability, items in branches:
            weight = probability if probability is not None else share
            total += weight * sum(_effect_score(e) * (0.5 if e.get("random") else 1.0) for e in items)
        case_scores.append(total)
    return sum(case_scores) / len(case_scores) if case_scores else 0.0


def recommend_choice(event: dict[str, Any]) -> tuple[int, str]:
    if event.get("recommended_reason") == "authored" and event.get("recommended_option"):
        return int(event["recommended_option"]), "authored"
    choices = event.get("choices") or []
    if len(choices) <= 1:
        return 1, "only_choice"
    scores = [round(choice_score(c.get("effects") or []), 3) for c in choices]
    best = max(range(len(scores)), key=lambda i: (scores[i], -i))
    return best + 1, "highest_score"



def stage_events(
    ctx: GameToraContext,
    args: argparse.Namespace,
    db_state: dict[str, Any],
) -> list[dict[str, Any]]:
    print("\n=== Stage 3/9: Global Training Events (GameTora) ===")
    now_utc = datetime.now(timezone.utc)
    crawled_at = now_utc.replace(microsecond=0).isoformat().replace("+00:00", "Z")

    trainees = db_state.get("trainees") or load_json_if_exists(DATABASE_DIR / "trainees.json")
    support_cards = db_state.get("support_cards") or load_json_if_exists(DATABASE_DIR / "support_cards.json")
    if not trainees or not support_cards:
        raise RuntimeError("trainees.json / support_cards.json not found; run the 'database' stage first.")

    periods, server_period, period_source = _detect_event_periods(args.timeout)
    print(f"  Global server period: {server_period} ({period_source})")

    decoder = GameToraEventDecoder(
        names=ctx.bundle("dict/te_names_en"),
        rewards=ctx.bundle("dict/evrew"),
        periods=periods,
        server_period=server_period,
    )

    trainee_ids = {int(t["trainee_id"]) for t in trainees}
    trainees_by_char: dict[int, list[int]] = defaultdict(list)
    for t in trainees:
        trainees_by_char[int(t["base_character_id"])].append(int(t["trainee_id"]))
    # NPC cards (Tazuna, Aoi, ...) have no featured character in support_cards.json,
    # so take the character from GameTora's own card list.
    gametora_card_chars = {
        int(row["support_id"]): int(row["char_id"])
        for row in ctx.bundle("support-cards")
        if isinstance(row, dict) and row.get("support_id") and row.get("char_id")
    }
    cards_by_id = {int(c["support_card_id"]): c for c in support_cards}
    card_char: dict[int, int | None] = {}
    cards_by_char: dict[int, list[dict[str, Any]]] = defaultdict(list)
    for c in support_cards:
        card_id = int(c["support_card_id"])
        char_id = c.get("featured_character_id") or gametora_card_chars.get(card_id)
        card_char[card_id] = int(char_id) if char_id is not None else None
        if char_id is not None:
            cards_by_char[int(char_id)].append(c)

    # (source, category, story_id, serialized payload) -> merged entry
    merged: dict[tuple[Any, ...], dict[str, Any]] = {}
    skipped_unnamed = 0

    def add(
        raw: Any,
        *,
        source: str,
        category: str,
        owner_id: int | None,
        trainee_owner: int | None = None,
        card_owner: int | None = None,
        character_id: int | None = None,
        scenario_id: int | None = None,
        special_type: str | None = None,
    ) -> None:
        nonlocal skipped_unnamed
        event = decoder.decode(raw, owner_id)
        if event is None:
            return
        if not event["name_en"]:
            skipped_unnamed += 1
            return
        if special_type:
            event["special_type"] = special_type
        payload = json.dumps(event, ensure_ascii=False, sort_keys=True)
        key = (source, category, character_id, scenario_id, event["story_id"], payload)
        entry = merged.get(key)
        if entry is None:
            entry = {
                "story_id": event["story_id"],
                "name_en": event["name_en"],
                "source": source,
                "category": category,
            }
            if character_id is not None:
                entry["character_id"] = character_id
            if scenario_id is not None:
                entry["scenario_id"] = scenario_id
            if source == "trainee":
                entry["trainee_ids"] = []
            if source == "support_card":
                entry["support_card_ids"] = []
            entry.update({k: v for k, v in event.items() if k not in ("story_id", "name_en")})
            merged[key] = entry
        if trainee_owner is not None and trainee_owner not in entry["trainee_ids"]:
            entry["trainee_ids"].append(trainee_owner)
        if card_owner is not None and card_owner not in entry["support_card_ids"]:
            entry["support_card_ids"].append(card_owner)

    # Trainee events: shared by every outfit of the character, plus outfit-specific ones.
    for row in ctx.bundle("training_events/char"):
        char_id = int(row[0])
        for trainee_id in sorted(trainees_by_char.get(char_id, [])):
            for raw in row[2]:
                add(raw, source="trainee", category="training", owner_id=trainee_id,
                    trainee_owner=trainee_id, character_id=char_id)
            for raw in row[3]:
                add(raw, source="trainee", category="outing", owner_id=trainee_id,
                    trainee_owner=trainee_id, character_id=char_id)
            for raw in row[4] if len(row) > 4 else []:
                add(raw, source="trainee", category="race", owner_id=trainee_id,
                    trainee_owner=trainee_id, character_id=char_id)
    for row in ctx.bundle("training_events/char_card"):
        trainee_id = int(row[0])
        if trainee_id not in trainee_ids:
            continue
        for raw in row[1]:
            add(raw, source="trainee", category="outfit", owner_id=trainee_id,
                trainee_owner=trainee_id, character_id=trainee_id // 100)

    # Support card random events, shared by the character's Speed..Wit cards.
    shared_by_char = {int(row[0]): row[1] for row in ctx.bundle("training_events/shared")}
    for char_id, raws in shared_by_char.items():
        for card in cards_by_char.get(char_id, []):
            if card.get("type") in ("Friend", "Group"):
                continue
            card_id = int(card["support_card_id"])
            for raw in raws:
                add(raw, source="support_card", category="random", owner_id=card_id,
                    card_owner=card_id, character_id=char_id)

    # SR / SSR chain events.
    for bundle_key in ("training_events/sr", "training_events/ssr"):
        for row in ctx.bundle(bundle_key):
            card_id = int(row[0])
            card = cards_by_id.get(card_id)
            if card is None:
                continue
            for raw in row[1]:
                add(raw, source="support_card", category="chain", owner_id=card_id,
                    card_owner=card_id, character_id=card_char.get(card_id))

    # Friend cards, keyed by character.
    for row in ctx.bundle("training_events/friend"):
        char_id = int(row[0])
        for card in cards_by_char.get(char_id, []):
            if card.get("type") != "Friend":
                continue
            card_id = int(card["support_card_id"])
            for slot, raw in enumerate(row[1] or []):
                if raw and slot < len(FRIEND_SPECIAL_TYPES):
                    special = FRIEND_SPECIAL_TYPES[slot]
                    add(raw, source="support_card", category="random" if special == "pd" else "special",
                        owner_id=card_id, card_owner=card_id, character_id=char_id, special_type=special)
            for raw in row[2]:
                special = next((x[1] for x in raw[3:] if isinstance(x, list) and x and x[0] == 4), None)
                add(raw, source="support_card", category="special" if special else "random",
                    owner_id=card_id, card_owner=card_id, character_id=char_id)
            for raw in row[3]:
                add(raw, source="support_card", category="outing", owner_id=card_id,
                    card_owner=card_id, character_id=char_id)

    # Group cards: member characters' random events plus their own.
    for row in ctx.bundle("training_events/group"):
        card_id = int(row[0])
        card = cards_by_id.get(card_id)
        if card is None:
            continue
        for member in row[1]:
            for raw in shared_by_char.get(int(member), []):
                add(raw, source="support_card", category="random", owner_id=card_id,
                    card_owner=card_id, character_id=int(member))
        for raw in row[2]:
            special = next((x[1] for x in raw[3:] if isinstance(x, list) and x and x[0] == 4), None)
            add(raw, source="support_card",
                category="special" if special and special != "pd" else "random",
                owner_id=card_id, card_owner=card_id, character_id=card_char.get(card_id))
        for raw in row[3]:
            add(raw, source="support_card", category="outing", owner_id=card_id,
                card_owner=card_id, character_id=card_char.get(card_id))

    # Scenario events for scenarios already running on Global.
    now_ts = now_utc.timestamp()
    global_scenarios = {
        int(s["id"]): s
        for s in ctx.bundle("scenarios")
        if isinstance(s, dict) and s.get("start_en") and (args.include_upcoming or s["start_en"] <= now_ts)
    }
    for row in ctx.bundle("training_events/scenario"):
        scenario_id = int(row[0])
        if scenario_id not in global_scenarios:
            continue
        for raw in list(row[1]) + list(row[2]):
            add(raw, source="scenario", category="scenario", owner_id=None, scenario_id=scenario_id)

    events = list(merged.values())
    for entry in events:
        if "trainee_ids" in entry:
            entry["trainee_ids"].sort()
        if "support_card_ids" in entry:
            entry["support_card_ids"].sort()

    source_order = {"trainee": 0, "support_card": 1, "scenario": 2}

    def owner_key(entry: dict[str, Any]) -> int:
        owners = entry.get("trainee_ids") or entry.get("support_card_ids") or [entry.get("scenario_id") or 0]
        return int(owners[0])

    events.sort(key=lambda e: (source_order[e["source"]], owner_key(e), str(e["story_id"]), e["category"]))

    # Stable unique keys; variants of one story for different owners get a suffix.
    seen: Counter[str] = Counter()
    for entry in events:
        base = f"{entry['source']}:{entry['story_id']}"
        seen[base] += 1
        key = base if seen[base] == 1 else f"{base}#{seen[base]}"
        entry_items = list(entry.items())
        entry.clear()
        entry["event_key"] = key
        entry.update(entry_items)

    events += build_common_events(ctx.bundle("training_events/char"), trainees_by_char)

    # Choices authored for scenario packages (ocrTitle) become database recommendations.
    names_in_scope: set[tuple[str, int | None]] = {
        (clean_text(e["name_en"]).lower(), e.get("scenario_id")) for e in events
    }
    common_names = {clean_text(e["name_en"]).lower() for e in events if e["source"] == "common"}
    authored_count = 0
    for authored in authored_scenario_choices():
        name = clean_text(authored["title"]).lower()
        if name in common_names or (name, authored["scenario_id"]) in names_in_scope:
            continue  # The database already describes this event's real choices.
        if authored["scenario_id"] is None:
            continue
        options = max(2, authored["option"])
        entry = {
            "event_key": f"scenario:{authored['package']}:{authored['event_id']}",
            "story_id": None,
            "name_en": authored["title"],
            "source": "scenario",
            "category": "scenario",
            "scenario_id": authored["scenario_id"],
            "choices": [{"option": n, "effects": []} for n in range(1, options + 1)],
            "has_choices": True,
            "recommended_option": authored["option"],
            "recommended_reason": "authored",
            "authored_in": authored["path"],
        }
        if authored.get("note"):
            entry["note"] = authored["note"]
        events.append(entry)
        authored_count += 1

    for entry in events:
        if not entry.get("has_choices"):
            entry.pop("recommended_option", None)
            entry.pop("recommended_reason", None)
            continue
        for choice in entry["choices"]:
            choice["score"] = round(choice_score(choice.get("effects") or []), 1)
        option, reason = recommend_choice(entry)
        entry["recommended_option"] = option
        entry["recommended_reason"] = reason

    event_by_name: dict[str, list[str]] = {}
    for entry in events:
        normalized = clean_text(entry["name_en"]).lower()
        event_by_name.setdefault(normalized, []).append(entry["event_key"])

    scenarios_meta = [
        {"scenario_id": sid, "package": SCENARIO_PACKAGE_IDS.get(sid), "name_en": s.get("name_en"),
         "name_en_full": s.get("name_en_full")}
        for sid, s in sorted(global_scenarios.items())
    ]
    statuses = {
        str(row["id"]): {
            "name_en": row.get("name_en") or row.get("name_en_eon") or "",
            "negative": int(row["id"]) in NEGATIVE_STATUS_IDS,
        }
        for row in ctx.bundle("status-effects")
        if isinstance(row, dict) and row.get("id") is not None
    }
    counts = Counter(e["source"] for e in events)
    if authored_count:
        print(f"  Imported {authored_count} authored scenario choice(s) from resource/hachimi.")
    payload = {
        "$schema": "uma.database.events.v1",
        "region": "global",
        "source_name": "GameTora Training Event Helper",
        "source_url": EVENT_HELPER_PAGE_URL,
        "source_type": "unofficial-community-site",
        "crawled_at_utc": crawled_at,
        "server_period": server_period,
        "scenarios": scenarios_meta,
        "statuses": statuses,
        "notes": [
            "Generated by tools/update-uma-database.py (stage 'events').",
            "Choices are numbered top to bottom as shown in game; option text is not published for Global.",
            "Effects keep GameTora's order; an 'or' effect separates alternative random outcomes.",
            "Events with a historic_period use the older values the Global server still runs.",
            "Generic events (source 'common', and trainee events with category 'common') mirror values GameTora keeps in its page code.",
            "recommended_option is the default choice: 'authored' copies a choice set in resource/hachimi/*/events/events.json, "
            "'highest_score' is the choice with the best expected score (choice.score), 'only_choice' needs no decision.",
        ],
        "events": events,
    }

    existing = load_json_if_exists(DATABASE_DIR / "events.json") or {}
    old_count = len(existing.get("events") or [])
    print(
        f"  Events:        {old_count} -> {len(events)} "
        f"(trainee {counts['trainee']}, support card {counts['support_card']}, scenario {counts['scenario']}, "
        f"common {counts['common']})"
    )
    if skipped_unnamed:
        print(f"  WARN skipped {skipped_unnamed} event occurrence(s) without an English name.")
    if decoder.unknown_codes:
        print(f"  Unmapped effect codes kept as-is: {dict(decoder.unknown_codes.most_common())}")

    if not args.dry_run:
        write_atomic_json(payload, DATABASE_DIR / "events.json")

        indexes = load_json_if_exists(DATABASE_DIR / "indexes.json") or {}
        indexes["event_by_name"] = dict(sorted(event_by_name.items()))
        write_atomic_json(indexes, DATABASE_DIR / "indexes.json")

        meta = load_json_if_exists(DATABASE_DIR / "meta.json") or {}
        meta.setdefault("counts", {})["events"] = len(events)
        meta.setdefault("manifest_hashes", {}).update(
            {key: ctx.manifest[key] for key in EVENT_BUNDLE_KEYS if key in ctx.manifest}
        )
        meta["event_catalog_source"] = {
            "source_name": payload["source_name"],
            "source_url": payload["source_url"],
            "source_type": payload["source_type"],
            "region": "global",
            "crawled_at_utc": crawled_at,
            "server_period": server_period,
            "counts": dict(sorted(counts.items())),
        }
        write_atomic_json(meta, DATABASE_DIR / "meta.json")
        print(f"  Wrote {rel_posix(DATABASE_DIR / 'events.json')} and updated indexes/meta")
    else:
        print("  [dry-run] Skipped writing events.json.")
    return events


# ---------------------------------------------------------------------------
# Stage 4: Trainee Portrait Images (512x512 RGBA WebP)
# ---------------------------------------------------------------------------


def _save_as_webp_bytes(raw_bytes: bytes, mode: str, lossless: bool = False) -> bytes:
    Image = require_pillow()
    with Image.open(BytesIO(raw_bytes)) as img:
        converted = img.convert(mode)
        buf = BytesIO()
        if lossless:
            converted.save(buf, format="WEBP", lossless=True, method=6)
        else:
            converted.save(buf, format="WEBP", quality=92, method=6)
        return buf.getvalue()


def _run_parallel(
    items: list[Any],
    worker_fn: Callable[[Any], dict[str, Any]],
    workers: int,
) -> list[dict[str, Any]]:
    results: list[dict[str, Any] | None] = [None] * len(items)
    with ThreadPoolExecutor(max_workers=max(1, workers)) as pool:
        future_map = {pool.submit(worker_fn, item): idx for idx, item in enumerate(items)}
        for future in as_completed(future_map):
            idx = future_map[future]
            results[idx] = future.result()
    return [r for r in results if r is not None]


def stage_trainee_images(args: argparse.Namespace, db_state: dict[str, Any]) -> None:
    print("\n=== Stage 4/9: Trainee Portrait Images (512x512 RGBA WebP) ===")
    require_pillow()
    trainees = db_state.get("trainees") or load_json_if_exists(DATABASE_DIR / "trainees.json")
    if not trainees:
        raise RuntimeError("trainees.json not found; run the 'database' stage first.")

    if args.dry_run:
        missing = [t for t in trainees if not (TRAINEE_IMAGES_DIR / f"{t['trainee_id']}.webp").is_file()]
        print(f"  [dry-run] Total trainees: {len(trainees)}, missing portraits: {len(missing)}")
        return

    TRAINEE_IMAGES_DIR.mkdir(parents=True, exist_ok=True)

    def process(record: dict[str, Any]) -> dict[str, Any]:
        tid = int(record["trainee_id"])
        url = record.get("image_url")
        target = TRAINEE_IMAGES_DIR / f"{tid}.webp"
        entry: dict[str, Any] = {
            "trainee_id": tid,
            "name_en": record.get("name_en", ""),
            "source_url": url,
            "path": rel_posix(target),
            "status": "skipped",
        }
        if target.is_file() and not args.force_images:
            return entry
        if not url:
            entry["status"] = "missing-url"
            return entry
        try:
            raw = fetch_bytes(url, timeout=args.timeout)
            if len(raw) >= 12 and raw[:4] == b"RIFF" and raw[8:12] == b"WEBP":
                data = raw
            else:
                data = _save_as_webp_bytes(raw, mode="RGBA", lossless=True)
            write_atomic_bytes(data, target)
            entry["status"] = "downloaded"
        except Exception as exc:
            entry["status"] = "failed"
            entry["error"] = str(exc)
        return entry

    results = _run_parallel(trainees, process, workers=args.workers)
    downloaded = sum(r["status"] == "downloaded" for r in results)
    skipped = sum(r["status"] == "skipped" for r in results)
    failed = [r for r in results if r["status"] not in {"downloaded", "skipped"}]

    manifest = {
        "format": "uma-source-image-v1",
        "source": GAMETORA_BASE,
        "images_are": "512x512 RGBA WebP trainee standing portraits (converted from PNG when needed)",
        "count": len(results),
        "downloaded": downloaded,
        "skipped": skipped,
        "failed": len(failed),
        "images": results,
    }
    write_atomic_json(manifest, TRAINEE_IMAGES_DIR / "manifest.json")
    print(f"  Trainee images: {downloaded} downloaded, {skipped} skipped, {len(failed)} failed")
    if failed:
        for item in failed[:10]:
            print(f"    FAILED {item['trainee_id']} ({item['name_en']}): {item.get('error', item['status'])}", file=sys.stderr)
        raise RuntimeError(f"{len(failed)} trainee image downloads failed")


# ---------------------------------------------------------------------------
# Stage 5: Standing Live Outfit PNGs (Umamusume Wiki)
# ---------------------------------------------------------------------------


def _find_wiki_stand_url(base_id: int, outfit_id: str, timeout: float) -> str | None:
    filename = f"Game Asset chara stand {base_id} {outfit_id}.png"
    query = (
        f"{WIKI_API_URL}?action=query&format=json&titles={quote(f'File:{filename}')}"
        "&prop=imageinfo&iiprop=url"
    )
    payload = fetch_json(query, timeout=timeout)
    pages = payload.get("query", {}).get("pages", {})
    for page in pages.values():
        image_info = page.get("imageinfo")
        if image_info and image_info[0].get("url"):
            return str(image_info[0]["url"])
    return None


def stage_live_outfits(args: argparse.Namespace, db_state: dict[str, Any]) -> None:
    print("\n=== Stage 5/9: Standing Live Outfit PNGs (Umamusume Wiki) ===")
    base_chars = db_state.get("base_characters") or load_json_if_exists(DATABASE_DIR / "base_characters.json")
    if not base_chars:
        raise RuntimeError("base_characters.json not found; run the 'database' stage first.")

    if args.dry_run:
        missing = [c for c in base_chars if not (LIVE_OUTFITS_DIR / f"{c['base_character_id']}.png").is_file()]
        print(f"  [dry-run] Total base characters: {len(base_chars)}, missing live outfits: {len(missing)}")
        return

    LIVE_OUTFITS_DIR.mkdir(parents=True, exist_ok=True)
    existing_manifest = load_json_if_exists(LIVE_OUTFITS_DIR / "manifest.json") or {}
    existing_urls = {
        int(item["base_character_id"]): item.get("source_url")
        for item in existing_manifest.get("images", [])
        if isinstance(item, dict) and item.get("base_character_id")
    }

    def process(record: dict[str, Any]) -> dict[str, Any]:
        base_id = int(record["base_character_id"])
        name = str(record.get("name_en") or "")
        target = LIVE_OUTFITS_DIR / f"{base_id}.png"
        entry: dict[str, Any] = {
            "base_character_id": base_id,
            "name_en": name,
            "game_outfit_id": DEFAULT_OUTFIT_ID,
            "source_url": existing_urls.get(base_id),
            "path": rel_posix(target),
            "status": "skipped",
        }
        if target.is_file() and not args.force_images:
            return entry
        try:
            url = _find_wiki_stand_url(base_id, DEFAULT_OUTFIT_ID, args.timeout)
            entry["source_url"] = url
            if not url:
                entry["status"] = "missing-game-asset"
                return entry
            data = fetch_bytes(url, timeout=args.timeout)
            write_atomic_bytes(data, target)
            entry["status"] = "downloaded"
        except Exception as exc:
            entry["status"] = "failed"
            entry["error"] = str(exc)
        return entry

    # Use modest concurrency against MediaWiki API
    results = _run_parallel(base_chars, process, workers=min(4, args.workers))
    downloaded = sum(r["status"] == "downloaded" for r in results)
    skipped = sum(r["status"] == "skipped" for r in results)
    missing = [r for r in results if r["status"] == "missing-game-asset"]
    failed = [r for r in results if r["status"] == "failed"]

    manifest = {
        "format": "uma-game-chara-stand-live-outfit-v1",
        "source": WIKI_BASE_URL,
        "game_outfit_id": DEFAULT_OUTFIT_ID,
        "description": "In-game 512x512 standing chara-stand assets for the default live outfit; original PNG files, no crop or resize.",
        "count": len(results),
        "downloaded": downloaded,
        "skipped": skipped,
        "failed": len(failed),
        "missing": len(missing),
        "images": results,
    }
    write_atomic_json(manifest, LIVE_OUTFITS_DIR / "manifest.json")
    print(
        f"  Live outfits:  {downloaded} downloaded, {skipped} skipped, "
        f"{len(missing)} missing on wiki, {len(failed)} failed"
    )
    if missing:
        print(
            "    WARN missing wiki live outfits: "
            + ", ".join(f"{r['base_character_id']} ({r['name_en']})" for r in missing)
        )
    if failed:
        for item in failed[:10]:
            print(f"    FAILED {item['base_character_id']}: {item.get('error')}", file=sys.stderr)
        raise RuntimeError(f"{len(failed)} live outfit downloads failed")


# ---------------------------------------------------------------------------
# Stage 6: Face-Only System References (141x147 lossless WebP)
# ---------------------------------------------------------------------------


def _is_face_pixel(pixel: tuple[int, int, int, int]) -> bool:
    r, g, b, a = pixel
    return a >= 128 and r >= 180 and g >= 110 and b >= 90 and (r - g) >= 20 and (g - b) >= 5


def _find_face_component(image: Any) -> tuple[int, int, int, int] | None:
    rgba = image.convert("RGBA")
    width, height = rgba.size
    scan_height = min(height, 300)
    pixels = rgba.load()
    mask = bytearray(width * scan_height)
    for y in range(scan_height):
        row_start = y * width
        for x in range(width):
            if _is_face_pixel(pixels[x, y]):
                mask[row_start + x] = 1

    visited = bytearray(len(mask))
    components: list[tuple[int, tuple[int, int, int, int]]] = []
    for y in range(scan_height):
        for x in range(width):
            start = y * width + x
            if not mask[start] or visited[start]:
                continue
            queue = deque([start])
            visited[start] = 1
            area = 0
            min_x, min_y, max_x, max_y = width, scan_height, 0, 0
            while queue:
                current = queue.popleft()
                cy, cx = divmod(current, width)
                area += 1
                if cx < min_x:
                    min_x = cx
                if cy < min_y:
                    min_y = cy
                if cx > max_x:
                    max_x = cx
                if cy > max_y:
                    max_y = cy
                for dy, dx in ((1, 0), (-1, 0), (0, 1), (0, -1)):
                    nx, ny = cx + dx, cy + dy
                    if 0 <= nx < width and 0 <= ny < scan_height:
                        nidx = ny * width + nx
                        if mask[nidx] and not visited[nidx]:
                            visited[nidx] = 1
                            queue.append(nidx)
            if area >= 500 and (max_x - min_x + 1) >= 40 and (max_y - min_y + 1) >= 40:
                components.append((area, (min_x, min_y, max_x + 1, max_y + 1)))

    if not components:
        return None
    return max(components, key=lambda item: item[0])[1]


def _make_face_crop(
    image: Any,
    face_box: tuple[int, int, int, int],
    output_size: tuple[int, int],
    *,
    center_y_override: int | None = None,
) -> Any:
    Image = require_pillow()
    src_w, src_h = image.size
    out_w, out_h = output_size
    aspect = out_w / out_h
    face_left, _face_top, face_right, _face_bottom = face_box
    face_width = face_right - face_left

    if face_width > 190:
        center_x = src_w // 2
        crop_w = round(170 * aspect)
    else:
        center_x = (face_left + face_right) // 2
        crop_w = max(150, face_width + 10)
    crop_w = min(crop_w, src_w)
    crop_h = min(src_h, max(1, round(crop_w / aspect)))
    center_y = 178 if center_y_override is None else center_y_override
    crop_top = max(0, min(center_y - crop_h // 2, src_h - crop_h))
    crop_left = max(0, min(center_x - crop_w // 2, src_w - crop_w))
    crop_box = (crop_left, crop_top, crop_left + crop_w, crop_top + crop_h)
    resampling = getattr(Image, "Resampling", Image).LANCZOS
    face_ref = image.crop(crop_box).resize(output_size, resampling)
    tight_box = (
        round(out_w * 12 / 141),
        round(out_h * 18 / 147),
        round(out_w * 129 / 141),
        round(out_h * 142 / 147),
    )
    return face_ref.crop(tight_box).resize(output_size, resampling)


def stage_system_references(args: argparse.Namespace) -> None:
    print("\n=== Stage 6/9: Face-Only System References (141x147 WebP) ===")
    Image = require_pillow()
    example_path = SYSTEM_REF_DIR / "1011_live.webp"
    if example_path.is_file():
        with Image.open(example_path) as example:
            output_size = example.size
    else:
        output_size = REFERENCE_SIZE

    if args.dry_run:
        live_sources = [p for p in sorted(LIVE_OUTFITS_DIR.glob("*.png")) if p.stem.isdigit()]
        trainee_sources = [p for p in sorted(TRAINEE_IMAGES_DIR.glob("*.webp")) if p.stem.isdigit()]
        live_missing = sum(not (SYSTEM_REF_DIR / f"{p.stem}_live.webp").is_file() for p in live_sources)
        trainee_missing = sum(not (SYSTEM_REF_DIR / f"{p.stem}.webp").is_file() for p in trainee_sources)
        print(f"  [dry-run] Missing live refs: {live_missing}, missing trainee refs: {trainee_missing}")
        return

    SYSTEM_REF_DIR.mkdir(parents=True, exist_ok=True)
    resampling = getattr(Image, "Resampling", Image).LANCZOS
    live_created, live_skipped, trainee_created, trainee_skipped = 0, 0, 0, 0
    fallbacks: list[str] = []

    for source in sorted(LIVE_OUTFITS_DIR.glob("*.png")):
        if not source.stem.isdigit():
            continue
        target = SYSTEM_REF_DIR / f"{source.stem}_live.webp"
        if target.is_file() and not args.force_crops:
            live_skipped += 1
            continue
        with Image.open(source) as img:
            face_box = _find_face_component(img)
            if face_box is None:
                face_box = (176, 100, 336, 260)
                fallbacks.append(f"{source.stem}_live")
            crop = _make_face_crop(img.convert("RGBA"), face_box, output_size)
            buf = BytesIO()
            crop.save(buf, format="WEBP", lossless=True, method=6)
            write_atomic_bytes(buf.getvalue(), target)
        live_created += 1

    for source in sorted(TRAINEE_IMAGES_DIR.glob("*.webp")):
        if not source.stem.isdigit():
            continue
        target = SYSTEM_REF_DIR / f"{source.stem}.webp"
        if target.is_file() and not args.force_crops:
            trainee_skipped += 1
            continue
        with Image.open(source) as img:
            rgba = img.convert("RGBA")
            face_box = MANUAL_FACE_BOXES.get(source.stem)
            if face_box is None:
                face_box = _find_face_component(rgba)
            if face_box is None:
                face_box = (176, 100, 336, 260)
                fallbacks.append(source.stem)
            center_y = max(110, (face_box[1] + face_box[3]) // 2 - 15)
            crop = _make_face_crop(rgba, face_box, output_size, center_y_override=center_y)
            crop = crop.crop(RACE_TIGHT_BOX).resize(output_size, resampling)
            buf = BytesIO()
            crop.save(buf, format="WEBP", lossless=True, method=6)
            write_atomic_bytes(buf.getvalue(), target)
        trainee_created += 1

    print(
        f"  System refs:   live {live_created} created / {live_skipped} skipped; "
        f"trainee {trainee_created} created / {trainee_skipped} skipped"
    )
    if fallbacks:
        print(f"    NOTE centered-portrait fallback used for: {', '.join(fallbacks)}")


# ---------------------------------------------------------------------------
# Stage 7: Support Card Images (450x600 WebP) & 130x117 PNG Templates
# ---------------------------------------------------------------------------


def _write_support_selection_template(source_path: Path, target: Path) -> None:
    Image = require_pillow()
    with Image.open(source_path) as source:
        image = source.convert("RGB")
        width, height = image.size
        target_ratio = SUPPORT_TEMPLATE_SIZE[0] / SUPPORT_TEMPLATE_SIZE[1]
        if width / height > target_ratio:
            crop_w = round(height * target_ratio)
            left = (width - crop_w) // 2
            box = (left, 0, left + crop_w, height)
        else:
            crop_h = round(width / target_ratio)
            top = (height - crop_h) // 2
            box = (0, top, width, top + crop_h)
        resampling = getattr(Image, "Resampling", Image).LANCZOS
        buf = BytesIO()
        image.crop(box).resize(SUPPORT_TEMPLATE_SIZE, resampling).save(buf, format="PNG", optimize=True)
        write_atomic_bytes(buf.getvalue(), target)


def stage_support_cards(args: argparse.Namespace, db_state: dict[str, Any]) -> None:
    print("\n=== Stage 7/9: Support Card Images & 130x117 Selection Templates ===")
    require_pillow()
    cards = db_state.get("support_cards") or load_json_if_exists(DATABASE_DIR / "support_cards.json")
    if not cards:
        raise RuntimeError("support_cards.json not found; run the 'database' stage first.")

    if args.dry_run:
        missing_imgs = sum(not (SUPPORT_IMAGES_DIR / f"{c['support_card_id']}.webp").is_file() for c in cards)
        missing_tpls = sum(not (SUPPORT_TEMPLATES_DIR / str(c["support_card_id"]) / "card.png").is_file() for c in cards)
        print(f"  [dry-run] Support cards: {len(cards)}, missing images: {missing_imgs}, missing templates: {missing_tpls}")
        return

    SUPPORT_IMAGES_DIR.mkdir(parents=True, exist_ok=True)
    SUPPORT_TEMPLATES_DIR.mkdir(parents=True, exist_ok=True)

    def process(record: dict[str, Any]) -> dict[str, Any]:
        cid = int(record["support_card_id"])
        url = record.get("image_url")
        target = SUPPORT_IMAGES_DIR / f"{cid}.webp"
        template = SUPPORT_TEMPLATES_DIR / str(cid) / "card.png"
        entry: dict[str, Any] = {
            "support_card_id": cid,
            "name_en": record.get("name_en", ""),
            "source_url": url,
            "path": rel_posix(target),
            "status": "skipped",
            "template_path": rel_posix(template),
            "template_status": "skipped",
        }
        if not target.is_file() or args.force_images:
            if not url:
                entry["status"] = "missing-url"
                return entry
            try:
                raw = fetch_bytes(url, timeout=args.timeout)
                if len(raw) >= 12 and raw[:4] == b"RIFF" and raw[8:12] == b"WEBP":
                    data = raw
                else:
                    data = _save_as_webp_bytes(raw, mode="RGB", lossless=False)
                write_atomic_bytes(data, target)
                entry["status"] = "downloaded"
            except Exception as exc:
                entry["status"] = "failed"
                entry["error"] = str(exc)
                return entry

        if not template.is_file() or args.force_images or args.force_crops:
            try:
                _write_support_selection_template(target, template)
                entry["template_status"] = "created"
            except Exception as exc:
                entry["template_status"] = "failed"
                entry["template_error"] = str(exc)
        return entry

    results = _run_parallel(cards, process, workers=args.workers)
    downloaded = sum(r["status"] == "downloaded" for r in results)
    skipped = sum(r["status"] == "skipped" for r in results)
    tpl_created = sum(r.get("template_status") == "created" for r in results)
    tpl_skipped = sum(r.get("template_status") == "skipped" for r in results)
    failed = [
        r for r in results
        if r["status"] not in {"downloaded", "skipped"} or r.get("template_status") == "failed"
    ]

    manifest = {
        "format": "uma-source-support-card-image-v1",
        "sources": sorted({r["source_url"].split("/", 3)[2] for r in results if r.get("source_url")}),
        "images_are": "450x600 RGB WebP support card images (converted from PNG when needed)",
        "count": len(results),
        "downloaded": downloaded,
        "skipped": skipped,
        "failed": sum(r["status"] == "failed" for r in results),
        "selection_templates_created": tpl_created,
        "selection_templates_skipped": tpl_skipped,
        "selection_templates_failed": sum(r.get("template_status") == "failed" for r in results),
        "images": results,
    }
    write_atomic_json(manifest, SUPPORT_IMAGES_DIR / "manifest.json")
    print(
        f"  Support cards: {downloaded} images downloaded / {skipped} skipped; "
        f"{tpl_created} templates created / {tpl_skipped} skipped; {len(failed)} failed"
    )
    if failed:
        for item in failed[:10]:
            print(f"    FAILED card {item['support_card_id']}: {item.get('error') or item.get('template_error')}", file=sys.stderr)
        raise RuntimeError(f"{len(failed)} support card asset operations failed")


# ---------------------------------------------------------------------------
# Stage 8: Skill Icons & Fixed Avalonia UI Icons (64x64 RGBA PNG)
# ---------------------------------------------------------------------------


def stage_ui_icons(args: argparse.Namespace, db_state: dict[str, Any]) -> None:
    print("\n=== Stage 8/9: Skill Icons & Avalonia UI Icons ===")
    Image = require_pillow()
    skills_list = db_state.get("skills")
    if skills_list is None:
        skills_payload = load_json_if_exists(DATABASE_DIR / "skills.json")
        if not skills_payload:
            raise RuntimeError("skills.json not found; run the 'skills' stage first.")
        skills_list = skills_payload.get("skills", [])

    skill_icon_ids = sorted(
        {
            int(row["iconId"])
            for row in skills_list
            if isinstance(row.get("iconId"), int) and row["iconId"] > 0
        }
    )
    skill_targets = {
        f"utx_ico_skill_{icon_id}": f"{GAMETORA_BASE}/images/umamusume/skill_icons/utx_ico_skill_{icon_id}.png"
        for icon_id in skill_icon_ids
    }

    if args.dry_run:
        missing_fixed = sum(not (UI_ICONS_DIR / f"{name}.png").is_file() for name in FIXED_UI_ICONS)
        missing_skill = sum(not (SKILL_ICONS_DIR / f"{name}.png").is_file() for name in skill_targets)
        print(f"  [dry-run] Missing UI icons: {missing_fixed}, missing skill icons: {missing_skill} (of {len(skill_targets)})")
        return

    UI_ICONS_DIR.mkdir(parents=True, exist_ok=True)
    SKILL_ICONS_DIR.mkdir(parents=True, exist_ok=True)
    resampling = getattr(Image, "Resampling", Image).LANCZOS

    def fetch_batch(icons: dict[str, str], out_dir: Path) -> tuple[int, int, list[str]]:
        jobs = list(icons.items())

        def work(pair: tuple[str, str]) -> dict[str, Any]:
            name, url = pair
            target = out_dir / f"{name}.png"
            if target.is_file() and not args.force_images:
                return {"name": name, "status": "skipped"}
            try:
                raw = fetch_bytes(url, timeout=args.timeout)
                with Image.open(BytesIO(raw)) as img:
                    resized = img.convert("RGBA").resize((SKILL_ICON_SIZE, SKILL_ICON_SIZE), resampling)
                    buf = BytesIO()
                    resized.save(buf, format="PNG", optimize=True)
                    write_atomic_bytes(buf.getvalue(), target)
                return {"name": name, "status": "downloaded"}
            except Exception as exc:
                return {"name": name, "status": "failed", "error": str(exc)}

        res = _run_parallel(jobs, work, workers=args.workers)
        dl = sum(r["status"] == "downloaded" for r in res)
        sk = sum(r["status"] == "skipped" for r in res)
        errs = [f"{r['name']}: {r['error']}" for r in res if r["status"] == "failed"]
        return dl, sk, errs

    ui_dl, ui_sk, ui_errs = fetch_batch(FIXED_UI_ICONS, UI_ICONS_DIR)
    sk_dl, sk_sk, sk_errs = fetch_batch(skill_targets, SKILL_ICONS_DIR)
    write_atomic_json(FIXED_UI_ICONS | CUT_UI_ICONS, UI_ICONS_DIR / "sources.json")

    print(
        f"  UI icons:      {ui_dl} downloaded / {ui_sk} skipped; "
        f"Skill icons: {sk_dl} downloaded / {sk_sk} skipped"
    )
    all_errs = ui_errs + sk_errs
    if all_errs:
        for err in all_errs[:10]:
            print(f"    FAILED icon {err}", file=sys.stderr)
        raise RuntimeError(f"{len(all_errs)} icon downloads failed")


# ---------------------------------------------------------------------------
# Stage 9: Built-in Integrity Verification
# ---------------------------------------------------------------------------


def stage_verify() -> None:
    print("\n=== Stage 9/9: Verify Database & Assets ===")
    errors: list[str] = []

    trainees = load_json_if_exists(DATABASE_DIR / "trainees.json") or []
    base_chars = load_json_if_exists(DATABASE_DIR / "base_characters.json") or []
    support_cards = load_json_if_exists(DATABASE_DIR / "support_cards.json") or []
    races = load_json_if_exists(DATABASE_DIR / "races.json") or []
    skills_payload = load_json_if_exists(DATABASE_DIR / "skills.json") or {}
    skills = skills_payload.get("skills") or []
    events_payload = load_json_if_exists(DATABASE_DIR / "events.json") or {}
    events = events_payload.get("events") or []

    # Uniqueness checks
    if len({t["trainee_id"] for t in trainees}) != len(trainees):
        errors.append("Duplicate trainee_id in trainees.json")
    if len({c["support_card_id"] for c in support_cards}) != len(support_cards):
        errors.append("Duplicate support_card_id in support_cards.json")
    if len({r["race_id"] for r in races}) != len(races):
        errors.append("Duplicate race_id in races.json")
    if len({s["skillId"] for s in skills}) != len(skills):
        errors.append("Duplicate skillId in skills.json")

    # Event checks
    if not events:
        errors.append("events.json is missing or has no events")
    if len({e.get("event_key") for e in events}) != len(events):
        errors.append("Duplicate event_key in events.json")
    trainee_id_set = {t["trainee_id"] for t in trainees}
    card_id_set = {c["support_card_id"] for c in support_cards}
    skill_id_set = {s["skillId"] for s in skills}
    unnamed_events = [e.get("event_key") for e in events if not e.get("name_en")]
    choiceless_events = [e.get("event_key") for e in events if not e.get("choices")]
    orphan_events = [
        e.get("event_key")
        for e in events
        if any(t not in trainee_id_set for t in e.get("trainee_ids", []))
        or any(c not in card_id_set for c in e.get("support_card_ids", []))
    ]
    unknown_event_skills = sorted(
        {
            eff["skill_id"]
            for e in events
            for choice in e.get("choices", [])
            for eff in choice.get("effects", [])
            if isinstance(eff.get("skill_id"), int) and eff["skill_id"] not in skill_id_set
        }
    )
    if unnamed_events:
        errors.append(f"Events without name_en ({len(unnamed_events)}): {unnamed_events[:5]}")
    if choiceless_events:
        errors.append(f"Events without choices ({len(choiceless_events)}): {choiceless_events[:5]}")
    if orphan_events:
        errors.append(f"Events referencing unknown trainees/support cards ({len(orphan_events)}): {orphan_events[:5]}")
    if unknown_event_skills:
        print(f"  WARN event skills missing from skills.json ({len(unknown_event_skills)}): {unknown_event_skills[:10]}")

    # Asset coverage checks
    valid_types = {"Speed", "Stamina", "Power", "Guts", "Wit", "Friend", "Group"}
    valid_rarities = {"1", "2", "3"}

    missing_trainee_img = [t["trainee_id"] for t in trainees if not (TRAINEE_IMAGES_DIR / f"{t['trainee_id']}.webp").is_file()]
    missing_trainee_ref = [t["trainee_id"] for t in trainees if not (SYSTEM_REF_DIR / f"{t['trainee_id']}.webp").is_file()]
    missing_live_img = [b["base_character_id"] for b in base_chars if not (LIVE_OUTFITS_DIR / f"{b['base_character_id']}.png").is_file()]
    missing_live_ref = [b["base_character_id"] for b in base_chars if not (SYSTEM_REF_DIR / f"{b['base_character_id']}_live.webp").is_file()]
    missing_card_img = [c["support_card_id"] for c in support_cards if not (SUPPORT_IMAGES_DIR / f"{c['support_card_id']}.webp").is_file()]
    missing_card_tpl = [c["support_card_id"] for c in support_cards if not (SUPPORT_TEMPLATES_DIR / str(c["support_card_id"]) / "card.png").is_file()]
    bad_card_type = [c["support_card_id"] for c in support_cards if c.get("type") not in valid_types]
    bad_card_rarity = [c["support_card_id"] for c in support_cards if c.get("rarity") not in valid_rarities]
    zero_icon_skills = [s["skillId"] for s in skills if not isinstance(s.get("iconId"), int) or s["iconId"] <= 0]
    missing_skill_icons = sorted(
        {
            int(s["iconId"])
            for s in skills
            if isinstance(s.get("iconId"), int)
            and s["iconId"] > 0
            and not (SKILL_ICONS_DIR / f"utx_ico_skill_{s['iconId']}.png").is_file()
        }
    )

    if zero_icon_skills:
        errors.append(f"Skills with missing/zero iconId ({len(zero_icon_skills)}): {zero_icon_skills[:10]}")

    if missing_trainee_img:
        errors.append(f"Missing trainee images ({len(missing_trainee_img)}): {missing_trainee_img[:5]}")
    if missing_trainee_ref:
        errors.append(f"Missing trainee system_reference crops ({len(missing_trainee_ref)}): {missing_trainee_ref[:5]}")
    if missing_card_img:
        errors.append(f"Missing support card images ({len(missing_card_img)}): {missing_card_img[:5]}")
    if missing_card_tpl:
        errors.append(f"Missing support card templates ({len(missing_card_tpl)}): {missing_card_tpl[:5]}")
    if bad_card_type:
        errors.append(f"Invalid support card types: {bad_card_type[:5]}")
    if bad_card_rarity:
        errors.append(f"Invalid support card rarities: {bad_card_rarity[:5]}")
    if missing_skill_icons:
        errors.append(f"Missing skill icons ({len(missing_skill_icons)}): {missing_skill_icons[:10]}")

    # Live outfits are optional fallback if umamusu.wiki lacks a brand-new character, warn rather than fail
    if missing_live_img or missing_live_ref:
        print(
            f"  WARN live outfits missing: {len(missing_live_img)} PNGs ({missing_live_img[:5]}), "
            f"{len(missing_live_ref)} refs"
        )

    if errors:
        for err in errors:
            print(f"  ERROR: {err}", file=sys.stderr)
        raise RuntimeError(f"Database verification failed with {len(errors)} error(s)")

    print(
        f"  VERIFIED OK: {len(trainees)} trainees, {len(base_chars)} base characters, "
        f"{len(support_cards)} support cards, {len(races)} races, {len(skills)} skills, "
        f"{len(events)} events — all assets complete."
    )


def parse_args() -> argparse.Namespace:
    parser = argparse.ArgumentParser(
        description=__doc__,
        formatter_class=argparse.RawDescriptionHelpFormatter,
    )
    parser.add_argument(
        "--stages",
        type=str,
        default=",".join(ALL_STAGES),
        help=f"Comma-separated stages to run (default: all). Choices: {', '.join(ALL_STAGES)}",
    )
    parser.add_argument(
        "--skip",
        type=str,
        default="",
        help="Comma-separated stages to skip.",
    )
    parser.add_argument(
        "--dry-run",
        action="store_true",
        help="Fetch manifests/tables and print planned changes without modifying files.",
    )
    parser.add_argument(
        "--force-images",
        action="store_true",
        help="Re-download existing image assets instead of skipping them.",
    )
    parser.add_argument(
        "--force-crops",
        action="store_true",
        help="Re-generate existing system_reference crops and support card selection templates.",
    )
    parser.add_argument(
        "--include-upcoming",
        action="store_true",
        help="Include Global entries whose release_en date is after today UTC.",
    )
    parser.add_argument(
        "--no-skill-supplement",
        action="store_true",
        help="Only use GachaData skills without supplementing newer Global skills from GameTora.",
    )
    parser.add_argument(
        "--workers",
        type=int,
        default=6,
        help="Max concurrent download workers (default: 6).",
    )
    parser.add_argument(
        "--timeout",
        type=float,
        default=30.0,
        help="HTTP request timeout in seconds (default: 30).",
    )
    return parser.parse_args()


def main() -> int:
    maybe_reexec_in_venv()
    args = parse_args()
    selected = [s.strip() for s in args.stages.split(",") if s.strip()]
    skipped = {s.strip() for s in args.skip.split(",") if s.strip()}

    unknown = (set(selected) | skipped) - set(ALL_STAGES)
    if unknown:
        raise SystemExit(f"Unknown stage(s): {', '.join(sorted(unknown))}. Valid: {', '.join(ALL_STAGES)}")

    stages = [s for s in selected if s not in skipped]
    if not stages:
        print("No stages selected.")
        return 0

    started = time.monotonic()
    print(f"Umamusume Global Database Updater -> stages: {', '.join(stages)}")
    ctx = GameToraContext(timeout=args.timeout)
    db_state: dict[str, Any] = {}

    if "database" in stages:
        db_state = stage_database(ctx, args)
    if "skills" in stages:
        db_state["skills"] = stage_skills(ctx, args, db_state)
    if "events" in stages:
        db_state["events"] = stage_events(ctx, args, db_state)
    if "trainee-images" in stages:
        stage_trainee_images(args, db_state)
    if "live-outfits" in stages:
        stage_live_outfits(args, db_state)
    if "system-references" in stages:
        stage_system_references(args)
    if "support-cards" in stages:
        stage_support_cards(args, db_state)
    if "ui-icons" in stages:
        stage_ui_icons(args, db_state)
    if "verify" in stages and not args.dry_run:
        stage_verify()

    elapsed = time.monotonic() - started
    print(f"\nDone in {elapsed:.1f}s.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
