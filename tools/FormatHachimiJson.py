#!/usr/bin/env python3
"""Normalize Hachimi pipeline/career JSON.

* Removes task fields whose value equals the native loader default
  (src/UmaAssistantCore/TaskEngine/HachimiPipelineLoader.cpp). Absent and
  default-valued fields are parsed identically, so behavior is unchanged.
* Writes short scalar arrays/objects on one line.

Usage: python3 tools/FormatHachimiJson.py [--check] [files...]
Without files, formats every career JSON file and ordinary pipeline.
"""
from __future__ import annotations

import json
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1] / "resource" / "hachimi"

# Must mirror HachimiPipelineLoader::ParseTask defaults exactly.
TASK_DEFAULTS = {
    "algorithm": "MatchTemplate",
    "action": "ClickSelf",
    "templThreshold": 0.86,
    "alternativeTemplateTasks": [],
    "clickUntilGone": False,
    "reuseLastMatchOnRetry": False,
    "maxClickAttempts": 0,
    "repeatTapUntilTransition": False,
    "goneConfirmationSamples": 3,
    "transitionTemplates": [],
    "transitionRois": [],
    "pollTransitionTemplatesTogether": False,
    "transitionThreshold": 0.78,
    "transitionTimeoutMs": 2600,
    "transitionPollIntervalMs": 250,
    "repeat": 1,
    "repeat_delay": 0,
    "searchRois": [],
    "minScoreGap": 0,
    "scaleCandidates": [],
    "preDelay": 0,
    "postDelay": 0,
    "waitMs": 0,
    "timeoutMs": 10000,
    "pollIntervalMs": 0,
    "monitorStableMs": 0,
    "retryTimes": 0,
    "retryDelayMs": 750,
    "next": [],
    "onErrorNext": [],
    "exceededNext": [],
    "sub": [],
    "monitorTasks": [],
    "successTasks": [],
    "maxTimes": 0,
    "required": True,
    "success": False,
    "fuzzyThreshold": 0.86,
    "unique": True,
    "maxScrolls": 0,
    "ocrGroupRowHeight": 0,
    "ocrRowGap": 0,
    "ocrRequireAllTokens": True,
    "triggerChain": [],
    "successConfirmDelayMs": 0,
}
# Optional fields: null and absent are equivalent.
TASK_OPTIONALS = {
    "outcome", "pipeline", "entry", "swipe", "inputText", "keyCode", "template",
    "templateCollection", "roi", "fallbackRoi", "fallbackClickOffset", "transitionRoi",
    "specificRect", "successTask", "countAs", "countKey", "targetText", "ocrLanguage",
    "clickOffset", "clickAnchor", "clickVerification", "rowExpansion", "ocrMatchMode",
    "triggerTask", "recover",
}
LINE_LIMIT = 120


def same(a, b) -> bool:
    if isinstance(a, bool) or isinstance(b, bool):
        return type(a) is type(b) and a == b
    return a == b


def strip_task(task: dict, ref_w, ref_h) -> dict:
    # A derived task's explicit defaults/nulls override its base; keep them.
    if "baseTask" in task:
        return task
    out = {}
    for key, value in task.items():
        if key in TASK_DEFAULTS and same(value, TASK_DEFAULTS[key]):
            continue
        if key in TASK_OPTIONALS and value is None:
            continue
        if key == "referenceWidth" and value == ref_w:
            continue
        if key == "referenceHeight" and value == ref_h:
            continue
        out[key] = value
    return out


def strip_pipeline(doc: dict) -> dict:
    tasks = doc.get("tasks")
    if isinstance(tasks, dict) and doc.get("schemaVersion") == 1:
        ref_w = doc.get("referenceWidth", 900)
        ref_h = doc.get("referenceHeight", 1600)
        doc["tasks"] = {name: strip_task(t, ref_w, ref_h) if isinstance(t, dict) else t
                        for name, t in tasks.items()}
    return doc


def is_scalar(v) -> bool:
    return not isinstance(v, (dict, list))


def dump(value, indent: int = 0) -> str:
    inline = json.dumps(value, ensure_ascii=False, separators=(", ", ": "))
    pad = " " * indent
    if is_scalar(value):
        return inline
    simple = (isinstance(value, list) and all(is_scalar(x) or (isinstance(x, list) and all(map(is_scalar, x))) for x in value)) \
        or (isinstance(value, dict) and all(is_scalar(x) for x in value.values()))
    if not value or (simple and len(inline) + indent <= LINE_LIMIT):
        return inline
    inner = " " * (indent + 2)
    if isinstance(value, list):
        items = [inner + dump(x, indent + 2) for x in value]
        return "[\n" + ",\n".join(items) + "\n" + pad + "]"
    items = [inner + json.dumps(k, ensure_ascii=False) + ": " + dump(v, indent + 2) for k, v in value.items()]
    return "{\n" + ",\n".join(items) + "\n" + pad + "}"


def default_files() -> list[Path]:
    files = sorted((ROOT / "career").rglob("*.json"))
    files += [p for p in sorted((ROOT / "pipelines").glob("*.json")) if p.name != "start_game.json"]
    files += sorted(p for p in (ROOT / "ura").rglob("*.json") if p.stat().st_size < 200_000)
    return files


def main(argv: list[str]) -> int:
    check = "--check" in argv
    paths = [Path(a) for a in argv if a != "--check"] or default_files()
    changed = []
    for path in paths:
        original = path.read_text(encoding="utf-8")
        doc = json.loads(original)
        if path.name == "execution.json" or path.parent.name == "pipelines" or "tasks" in doc:
            doc = strip_pipeline(doc)
        formatted = dump(doc) + "\n"
        if formatted != original:
            changed.append(path)
            if not check:
                path.write_text(formatted, encoding="utf-8")
    for path in changed:
        print(("needs format: " if check else "formatted: ") + str(path))
    return 1 if check and changed else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
