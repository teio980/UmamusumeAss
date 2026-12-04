#!/usr/bin/env python3
"""Verify that every Hachimi image reference resolves and the resource layout stays tidy.

  CheckResourceReferences.py                    check the working tree
  CheckResourceReferences.py --snapshot OUT     also dump "reference -> SHA-256" as JSON,
                                                for proving a move kept every image identical
"""
from __future__ import annotations

import argparse
import collections
import hashlib
import json
import os
import re
import subprocess
import sys
from pathlib import Path

IMAGE = re.compile(r"\.(png|jpe?g|webp)$", re.I)
SOURCE_SUFFIXES = {".cpp", ".hpp", ".h", ".c", ".cs", ".py", ".ps1", ".sh", ".txt", ".csproj", ".json", ".jsonl"}
# Byte-identical files that are intentionally separate: each is an independent recognition slot.
ALLOWED_DUPLICATES = {
    frozenset({"entry/templates/legacy/legacy1_cached_record.png",
               "entry/templates/legacy/legacy2_cached_record.png"}),
    frozenset({"entry/templates/support/support_ready_support_start.png",
               "entry/templates/support/support_select_support_start.png"}),
    frozenset({"shared/templates/support_autofill_confirmation_support_autofill_ok.png",
               "turn/templates/rest_confirmation_rest_confirm.png"}),
}


def sha(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def walk(value, pointer=""):
    if isinstance(value, dict):
        for key, item in value.items():
            yield from walk(item, f"{pointer}/{key}")
    elif isinstance(value, list):
        for index, item in enumerate(value):
            yield from walk(item, f"{pointer}/{index}")
    elif isinstance(value, str) and IMAGE.search(value):
        yield pointer, value


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--root", type=Path, default=Path(__file__).resolve().parent.parent)
    parser.add_argument("--snapshot", type=Path)
    args = parser.parse_args()
    root = args.root.resolve()
    hachimi = root / "resource/hachimi"
    career = hachimi / "career"
    catalog = json.loads((career / "catalog.json").read_text(encoding="utf-8"))
    errors: list[str] = []
    snapshot: dict[str, str] = {}
    used: set[Path] = set()

    def collection_path(collection_id: str, name: str) -> Path:
        item = catalog["collections"][collection_id]
        return career / item["root"] / re.sub(r"\{\w+\}", lambda _: name, item["pattern"])

    def record(label: str, path: Path, text: str) -> None:
        path = Path(os.path.normpath(path))
        if path.is_file():
            # Exact case, so case-sensitive file systems agree with macOS and Windows.
            if path.name not in os.listdir(path.parent):
                errors.append(f"wrong case: {label}: {text}")
            snapshot[label] = sha(path)
            used.add(path)
        else:
            errors.append(f"broken reference: {label}: {text}")

    for file in sorted(hachimi.rglob("*.json")):
        relative = file.relative_to(root).as_posix()
        if "/testdata/" in relative:
            continue
        for pointer, text in walk(json.loads(file.read_text(encoding="utf-8"))):
            if "{" in text or pointer.startswith("/aliases/"):
                continue
            label = f"{relative}#{pointer}"
            if file == hachimi / "ura/races.json":
                record(label, collection_path("career.runtime_frame", Path(text).stem), text)
            elif file == hachimi / "common/recovery/recovery.json":
                record(label, hachimi / text, text)
            else:
                # Pipelines and Career fragments both resolve relative to their own file.
                record(label, file.parent / text, text)

    races = career / catalog["collections"]["independent.race_card"]["root"]
    for card in sorted(races.glob("*.png")):
        record(f"independent.race_card:{card.stem}", collection_path("independent.race_card", card.stem), card.name)

    for race in json.loads((hachimi / "ura/races.json").read_text(encoding="utf-8")).get("races", []):
        if placement := (race.get("observedOutcome") or {}).get("placement"):
            name = f"race_result_placement_{placement}"
            record(f"career.runtime_frame:{name}", collection_path("career.runtime_frame", name), name)

    tracked = subprocess.run(["git", "ls-files", "-z", "-co", "--exclude-standard", "src", "tests", "tools"],
                             cwd=root, capture_output=True, check=True).stdout.decode().split("\0")
    literals = re.compile(r"\"((?:(?:resource|testdata|hachimi|modes|shared|entry|event|race|settlement|skill|training|turn)[\\/]+)"
                          r"[\w.\-\\/]+\.(?:png|jpe?g|webp))\"")
    synthetic = {"resource/template.webp"}  # written below a temporary directory by its own test
    basenames: set[str] = set()
    for name in tracked:
        file = root / name
        if not name or file.suffix not in SOURCE_SUFFIXES or not file.is_file():
            continue
        text = file.read_text(encoding="utf-8", errors="ignore")
        if name.startswith("src/"):
            basenames.update(Path(x).name for x in re.findall(r"\"([\w.\-/]+\.png)\"", text))
        if file == Path(__file__).resolve():
            continue
        for literal in literals.findall(text):
            path = re.sub(r"[\\/]+", "/", literal)
            bases = [root, root / "resource", career, root / "testdata/hachimi/ura/captures"]
            hit = next((base / path for base in bases if (base / path).is_file()), None)
            if hit is None and path in synthetic:
                continue
            if hit is None:
                errors.append(f"broken literal: {name}: {literal}")
            else:
                snapshot.setdefault(f"literal:{name}:{Path(path).name}", sha(hit))

    groups: dict[str, set[str]] = collections.defaultdict(set)
    for image in sorted(p for p in hachimi.rglob("*") if p.is_file() and IMAGE.search(p.name)):
        relative = image.relative_to(hachimi).as_posix()
        if image not in used and image.name not in basenames:
            errors.append(f"unreferenced image: {relative}")
        if image.suffix.lower() == ".png":
            with image.open("rb") as stream:
                header = stream.read(24)
            width, height = (int.from_bytes(header[i:i + 4], "big") for i in (16, 20))
            if width * height >= 300_000:
                errors.append(f"oversized template {width}x{height} (crop the matched region): {relative}")
        if relative.startswith("ura/") or "testdata" in relative or "captures" in relative:
            errors.append(f"test capture among runtime resources (use testdata/): {relative}")
        parts = relative.split("/")
        if parts[0] == "career":
            groups[sha(image)].add("/".join(parts[1:]))
            at = parts.index("templates")
            if any(part in {"career", *parts[1:at]} for part in parts[at + 1:-1]):
                errors.append(f"directory repeats its owner: {relative}")
    for group in groups.values():
        if len(group) > 1 and frozenset(group) not in ALLOWED_DUPLICATES:
            errors.append(f"duplicate Career images: {sorted(group)}")

    if args.snapshot:
        args.snapshot.write_text(json.dumps(snapshot, indent=1, sort_keys=True), encoding="utf-8")
    for error in errors:
        print(error, file=sys.stderr)
    print(f"{len(snapshot)} image references checked, {len(errors)} problems.")
    return 1 if errors else 0


if __name__ == "__main__":
    sys.exit(main())
