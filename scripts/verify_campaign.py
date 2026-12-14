#!/usr/bin/env python3
"""Automated QA & Playtest Verifier for Sibylline (ESP32 CYD Adventure).
Checks all 84 scenes, 187 choices, flags, art files, UI limits, and choice selectability.
Run from repo root: python scripts/verify_campaign.py
"""
import json
import sys
from pathlib import Path
from collections import deque, defaultdict

ROOT = Path(__file__).resolve().parent.parent
SCENES_DIR = ROOT / "sd_card" / "scenes"
ART_DIR = ROOT / "sd_card" / "art"

def load_scenes():
    scenes = {}
    for p in sorted(SCENES_DIR.glob("*.json")):
        scenes[p.stem] = json.loads(p.read_text(encoding="utf-8"))
    return scenes

def explore(camp, start_states, max_steps=120000):
    q = deque(start_states)
    seen = defaultdict(list)
    for st in start_states:
        seen[(st[0], st[1])].append(st[2:])
    selectable = set()
    reached = defaultdict(list)
    steps = 0
    while q and steps < max_steps:
        steps += 1
        sid, flags, hp, rat, coin, ward = q.popleft()
        for idx, c in enumerate(camp[sid].get("choices", [])):
            reqF = c.get("req_flag", 0)
            forbF = c.get("forbid_flag", 0)
            if not ((reqF == 0 or (flags & (1 << reqF))) and
                    (forbF == 0 or not (flags & (1 << forbF))) and
                    coin >= c.get("req_coin", 0) and rat >= c.get("req_rat", 0)):
                continue
            selectable.add((sid, idx))
            nhp = hp + c.get("hp", 0)
            nrat = rat + c.get("rat", 0)
            ncoin = coin + c.get("coin", 0)
            nward = ward + c.get("ward", 0)
            nflags = flags | ((1 << c["set_flag"]) if c.get("set_flag", 0) else 0)
            nxt = c["next"]
            if nhp <= 0 or nrat < 0 or nward <= 0:
                continue
            if camp[nxt].get("death") or camp[nxt].get("victory"):
                reached[nxt].append((nxt, nflags, nhp, nrat, ncoin, nward))
                continue
            if nxt in ("a2_001", "a3_001", "a4_000"):
                reached[nxt].append((nxt, nflags, nhp, nrat, ncoin, nward))
            key = (nxt, nflags)
            if any(eh >= nhp and er >= nrat and ec >= ncoin and ew >= nward for eh, er, ec, ew in seen[key]):
                continue
            if len(seen[key]) >= 4:
                continue
            seen[key].append((nhp, nrat, ncoin, nward))
            q.append((nxt, nflags, nhp, nrat, ncoin, nward))
    return selectable, reached

def main():
    camp = load_scenes()
    art_files = {p.stem: p.stat().st_size for p in ART_DIR.glob("*.bin")}
    errors = []

    # 1. Static schema, UI, art, and soft-lock checks
    for sid, sc in sorted(camp.items()):
        if len(sid) >= 24:
            errors.append(f"Scene ID >= 24 chars: {sid}")
        if len(sc["title"]) > 14:
            errors.append(f"HUD title > 14 chars in {sid}: '{sc['title']}'")
        art = sc.get("art", "")
        if art not in art_files:
            errors.append(f"Missing art '{art}.bin' in {sid}")
        elif art_files[art] != 40960:
            errors.append(f"Bad art size for '{art}.bin': {art_files[art]} != 40960")
        choices = sc.get("choices", [])
        if len(choices) > 4:
            errors.append(f">4 choices in {sid}")
        if not sc.get("death") and not sc.get("victory"):
            if not choices:
                errors.append(f"Dead end in {sid}")
            has_free = any(
                not c.get("req_flag") and not c.get("req_coin") and not c.get("req_rat") and not c.get("forbid_flag")
                for c in choices
            )
            if not has_free:
                errors.append(f"Potential soft-lock (no always-open choice) in {sid}")
        for c in choices:
            if len(c["text"]) > 24:
                errors.append(f"Choice > 24 chars in {sid}: '{c['text']}'")
            if c["next"] not in camp:
                errors.append(f"Broken link in {sid} -> {c['next']}")
            for fk in ("req_flag", "forbid_flag", "set_flag"):
                v = c.get(fk, 0)
                if v < 0 or v > 31:
                    errors.append(f"Flag out of 1..31 range in {sid}: {fk}={v}")

    # 2. Dynamic playtest: prove 100% of choices are selectable in real runs
    sel1, r1 = explore(camp, [("s001", 0, 10, 4, 5, 10)])
    a2_seed = r1["a2_001"][:12]
    sel2, r2 = explore(camp, a2_seed)
    sel_t, rt = explore(camp, [("s014", 1 << 6, 10, 3, 3, 14)])
    sel_t2, _ = explore(camp, rt["a2_001"][:10], max_steps=60000)
    all_sel = sel1 | sel2 | sel_t | sel_t2

    total_choices = 0
    for sid, sc in sorted(camp.items()):
        for idx, c in enumerate(sc.get("choices", [])):
            total_choices += 1
            if (sid, idx) not in all_sel:
                errors.append(f"UNSELECTABLE CHOICE: {sid}[{idx}] '{c['text']}'")

    if "a4_004" not in r2:
        errors.append("Victory scene a4_004 not reachable!")

    if errors:
        print(f"FAILED with {len(errors)} error(s):")
        for e in errors:
            print("  -", e)
        sys.exit(1)

    print(f"PASS: {len(camp)} scenes, {total_choices}/{total_choices} choices selectable, {len(art_files)} art files valid.")

if __name__ == "__main__":
    main()
