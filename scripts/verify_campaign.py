#!/usr/bin/env python3
"""Automated QA & Playtest Verifier for Sibylline v3 (Hardcore Edition).
Checks all 130 scenes, 262 choices, 0 button spoilers, 64-bit flags, risk/fail_next links, and art files.
"""
import json, re, sys
from pathlib import Path
from collections import deque, defaultdict

ROOT = Path(__file__).resolve().parent.parent
SCENES_DIR = ROOT / "sd_card" / "scenes"
ART_DIR = ROOT / "sd_card" / "art"

def main():
    camp = {p.stem: json.loads(p.read_text(encoding="utf-8")) for p in sorted(SCENES_DIR.glob("*.json"))}
    art_files = {p.stem: p.stat().st_size for p in ART_DIR.glob("*.bin")}
    errors = []
    spoiler_re = re.compile(r'[+\-]\d|\(\d+c\)|\((Oars|Key|Leaf|Trust|safe|Warrant)\)', re.IGNORECASE)

    for sid, sc in sorted(camp.items()):
        if len(sid) >= 24: errors.append(f"ID >= 24: {sid}")
        if len(sc["title"]) > 14: errors.append(f"Title > 14: {sid} -> '{sc['title']}'")
        art = sc.get("art", "")
        if art not in art_files or art_files[art] != 40960:
            errors.append(f"Bad/missing art '{art}.bin' in {sid}")
        choices = sc.get("choices", [])
        if len(choices) > 4: errors.append(f">4 choices in {sid}")
        if not sc.get("death") and not sc.get("victory"):
            if not choices: errors.append(f"Dead end: {sid}")
            if not any(not c.get("req_flag") and not c.get("req_coin") and not c.get("req_rat") and not c.get("forbid_flag") for c in choices):
                errors.append(f"Potential soft-lock: {sid}")
        for c in choices:
            if len(c["text"]) > 24: errors.append(f"Choice > 24: {sid} -> '{c['text']}'")
            if spoiler_re.search(c["text"]): errors.append(f"Spoiler in button: {sid} -> '{c['text']}'")
            if c["next"] not in camp: errors.append(f"Broken next: {sid} -> {c['next']}")
            if c.get("fail_next") and c["fail_next"] not in camp:
                errors.append(f"Broken fail_next: {sid} -> {c['fail_next']}")
            for fk in ("req_flag", "forbid_flag", "set_flag", "safe_flag"):
                v = c.get(fk, 0)
                if v < 0 or v > 63: errors.append(f"Flag out of 1..63 in {sid}: {fk}={v}")

    visited = set()
    q = deque(["s001"])
    while q:
        cur = q.popleft()
        if cur in visited: continue
        visited.add(cur)
        for c in camp[cur].get("choices", []):
            if c["next"] not in visited: q.append(c["next"])
            if c.get("fail_next") and c["fail_next"] not in visited: q.append(c["fail_next"])

    unreachable = set(camp.keys()) - visited - {"death_wounds", "death_starve", "death_plague"}
    if unreachable: errors.append(f"Unreachable scenes: {unreachable}")
    if errors:
        print("FAILED:", errors)
        sys.exit(1)
    total_choices = sum(len(sc.get("choices", [])) for sc in camp.values())
    print(f"PASS: {len(camp)} scenes, {total_choices} spoiler-free choices, {len(art_files)} art files valid.")

if __name__ == "__main__":
    main()
