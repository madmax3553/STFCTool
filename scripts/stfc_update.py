#!/usr/bin/env python3
"""STFCTool snapshot updater, diff engine, and dashboard generator.

Zero third-party dependencies (Python stdlib only).
Ingests Spock's Club JSON exports (from ~/Downloads, clipboard, or --file),
archives dated snapshots, diffs against the prior snapshot, auto-evaluates
checklist goals, writes data/player_data/dashboard.json for the FTXUI TUI,
and updates STFC_PROGRESS.md.
"""

from __future__ import annotations

import argparse
import datetime
import glob
import json
import os
import re
import shutil
import ssl
import subprocess
import sys
import urllib.request
from pathlib import Path
from typing import Any

ROOT = Path(__file__).resolve().parent.parent
GAME_DATA_DIR = ROOT / "data" / "game_data"
PLAYER_DATA_DIR = ROOT / "data" / "player_data"
SNAPSHOTS_DIR = PLAYER_DATA_DIR / "snapshots"
SPOCKS_EXPORT_PATH = PLAYER_DATA_DIR / "spocks_export.json"
DASHBOARD_PATH = PLAYER_DATA_DIR / "dashboard.json"
HISTORY_PATH = PLAYER_DATA_DIR / "history.json"
CHECKLIST_STATE_PATH = PLAYER_DATA_DIR / "checklist_state.json"
PROGRESS_MD_PATH = ROOT / "STFC_PROGRESS.md"
DOWNLOADS_DIR = Path.home() / "Downloads"

API_ENDPOINTS = [
    ("/officer", "officers.json"),
    ("/ship", "ships.json"),
    ("/research", "research.json"),
    ("/building", "buildings.json"),
    ("/resource", "resources.json"),
    ("/consumable", "consumables.json"),
    ("/translations/en/officers", "translations_officers.json"),
    ("/translations/en/ships", "translations_ships.json"),
    ("/translations/en/researches", "translations_researches.json"),
    ("/translations/en/buildings", "translations_buildings.json"),
    ("/translations/en/resources", "translations_resources.json"),
    ("/translations/en/synergies", "translations_synergies.json"),
]

HULL_TYPES = {0: "Int", 1: "Surv", 2: "Exp", 3: "BB"}

TAG_RE = re.compile(r"<[^>]+>")


def strip_tags(text: str) -> str:
    return TAG_RE.sub("", text or "").strip()


def load_json(path: Path, default: Any = None) -> Any:
    if not path.exists():
        return default
    with path.open("r", encoding="utf-8") as f:
        return json.load(f)


def save_json(path: Path, data: Any) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    tmp = path.with_suffix(path.suffix + ".tmp")
    with tmp.open("w", encoding="utf-8") as f:
        json.dump(data, f, indent=2)
    tmp.replace(path)


def refresh_game_data() -> int:
    GAME_DATA_DIR.mkdir(parents=True, exist_ok=True)
    ctx = ssl.create_default_context()
    ctx.check_hostname = False
    ctx.verify_mode = ssl.CERT_NONE
    ok = 0
    for endpoint, filename in API_ENDPOINTS:
        url = f"https://api.spocks.club{endpoint}"
        req = urllib.request.Request(
            url, headers={"User-Agent": "STFCTool/1.0 (+local-audit)"}
        )
        try:
            with urllib.request.urlopen(req, timeout=30, context=ctx) as resp:
                if resp.status == 200:
                    body = resp.read()
                    # Validate JSON before overwriting cache
                    json.loads(body)
                    out = GAME_DATA_DIR / filename
                    tmp = out.with_suffix(".json.tmp")
                    tmp.write_bytes(body)
                    tmp.replace(out)
                    ok += 1
        except Exception as exc:
            print(f"[warn] failed to fetch {endpoint}: {exc}", file=sys.stderr)
    return ok


def read_clipboard() -> str:
    for cmd in (["wl-paste", "--no-newline"], ["xclip", "-o", "-selection", "clipboard"]):
        if shutil.which(cmd[0]):
            res = subprocess.run(cmd, capture_output=True, text=True, timeout=5)
            if res.returncode == 0 and res.stdout.strip():
                return res.stdout
    raise RuntimeError("Could not read JSON from clipboard (wl-paste/xclip failed)")


def find_newest_download() -> Path | None:
    if not DOWNLOADS_DIR.exists():
        return None
    matches = sorted(
        DOWNLOADS_DIR.glob("spocksclub-data-export_*.json"),
        key=lambda p: p.stat().st_mtime,
        reverse=True,
    )
    return matches[0] if matches else None


def ingest_export(args: argparse.Namespace) -> tuple[dict[str, Any], str]:
    SNAPSHOTS_DIR.mkdir(parents=True, exist_ok=True)
    source_desc = str(SPOCKS_EXPORT_PATH)

    if args.clipboard:
        raw = read_clipboard()
        data = json.loads(raw)
        if "buildings" not in data or "ships" not in data:
            raise RuntimeError("Clipboard does not contain a Spock's Club export JSON")
        save_json(SPOCKS_EXPORT_PATH, data)
        source_desc = "clipboard"
    elif args.file:
        src = Path(args.file).expanduser().resolve()
        data = load_json(src)
        if not isinstance(data, dict) or "buildings" not in data:
            raise RuntimeError(f"Invalid Spock's Club export file: {src}")
        if src != SPOCKS_EXPORT_PATH.resolve():
            shutil.copy2(src, SPOCKS_EXPORT_PATH)
        source_desc = str(src)
    else:
        dl = find_newest_download()
        if dl is not None:
            use_dl = (not SPOCKS_EXPORT_PATH.exists()) or (
                dl.stat().st_mtime > SPOCKS_EXPORT_PATH.stat().st_mtime + 1.0
            )
            if use_dl:
                shutil.copy2(dl, SPOCKS_EXPORT_PATH)
                source_desc = f"Downloads/{dl.name}"
        if not SPOCKS_EXPORT_PATH.exists():
            raise RuntimeError(
                "No Spock's Club export found in ~/Downloads or data/player_data/spocks_export.json"
            )
        data = load_json(SPOCKS_EXPORT_PATH)

    # Archive dated snapshot keyed by last_synced_at (deduplicates same sync)
    synced_at = (data.get("meta") or {}).get("last_synced_at") or ""
    if synced_at:
        stamp = re.sub(r"[^0-9T]", "", synced_at)[:13].replace("T", "_")
    else:
        stamp = datetime.datetime.now().strftime("%Y%m%d_%H%M")
    snap_path = SNAPSHOTS_DIR / f"snapshot_{stamp}.json"
    if not snap_path.exists():
        save_json(snap_path, data)

    return data, source_desc


def load_previous_snapshot(current_synced_at: str) -> tuple[dict[str, Any] | None, str]:
    snaps = sorted(SNAPSHOTS_DIR.glob("snapshot_*.json"), key=lambda p: p.name, reverse=True)
    for sp in snaps:
        d = load_json(sp)
        if not isinstance(d, dict):
            continue
        ts = (d.get("meta") or {}).get("last_synced_at", "")
        if ts and ts != current_synced_at:
            return d, ts
    # Fallback baseline: legacy player_data.json (Sep 7) normalized to same shape
    legacy = load_json(PLAYER_DATA_DIR / "player_data.json")
    if isinstance(legacy, dict) and legacy.get("ships"):
        ts = ""
        if legacy.get("last_sync"):
            ts = datetime.datetime.fromtimestamp(
                legacy["last_sync"], datetime.timezone.utc
            ).isoformat()
        norm = {
            "buildings": [{"id": b["bid"], "level": b["level"]} for b in legacy.get("buildings", [])],
            "research": [{"id": r["rid"], "level": r["level"]} for r in legacy.get("research", [])],
            "resources": [{"id": r["rid"], "amount": r["amount"]} for r in legacy.get("resources", [])],
            "officers": [
                {"id": o["oid"], "rank": o["rank"], "level": o["level"], "shards": o["shard_count"]}
                for o in legacy.get("officers", [])
            ],
            "ships": [
                {"id": s["psid"], "hull_id": s["hull_id"], "tier": s["tier"], "level": s["level"]}
                for s in legacy.get("ships", [])
            ],
        }
        return norm, ts or "legacy"
    return None, ""


def load_translations(path: Path, prefix: str) -> dict[str, str]:
    raw = load_json(path, [])
    out: dict[str, str] = {}
    for x in raw:
        k = x.get("key", "")
        if k.startswith(prefix) and "short" not in k and "desc" not in k:
            out[str(x["id"])] = strip_tags(x.get("text", ""))
    return out


def compute_speedups(res_by_name: dict[str, int]) -> dict[str, float]:
    cats = {
        "standard_days": 0.0,
        "sigma_days": 0.0,
        "repair_days": 0.0,
        "sigma_repair_days": 0.0,
        "assignment_days": 0.0,
        "sigma_assignment_days": 0.0,
    }
    for name, amt in res_by_name.items():
        if "Speed Up" not in name or amt <= 0:
            continue
        m = re.match(r"^(\d+)\s+(Minute|Hour|Day)\s+(.*)$", name)
        if not m:
            continue
        val, unit, rest = int(m.group(1)), m.group(2), m.group(3)
        mult = 60 if unit == "Minute" else 3600 if unit == "Hour" else 86400
        days = (val * mult * amt) / 86400.0
        if "Σ-Repair" in rest:
            cats["sigma_repair_days"] += days
        elif "Repair" in rest:
            cats["repair_days"] += days
        elif "Σ-Assignment" in rest:
            cats["sigma_assignment_days"] += days
        elif "Assignment" in rest:
            cats["assignment_days"] += days
        elif "Σ-" in rest:
            cats["sigma_days"] += days
        else:
            cats["standard_days"] += days
    return {k: round(v, 1) for k, v in cats.items()}


def sum_sigma_tokens(res_by_name: dict[str, int], kind: str) -> int:
    total = 0
    pat = re.compile(rf"^(\d+)(K|M)?\s+Σ-{re.escape(kind)}\s+Token$")
    for name, amt in res_by_name.items():
        if amt <= 0:
            continue
        m = pat.match(name)
        if not m:
            continue
        val = int(m.group(1))
        suf = m.group(2)
        if suf == "K":
            val *= 1_000
        elif suf == "M":
            val *= 1_000_000
        total += val * amt
    return total


def build_dashboard(
    export: dict[str, Any],
    prev: dict[str, Any] | None,
    prev_ts: str,
    source_desc: str,
) -> dict[str, Any]:
    gd_ships = {s["id"]: s for s in load_json(GAME_DATA_DIR / "ships.json", [])}
    gd_bldg = {b["id"]: b for b in load_json(GAME_DATA_DIR / "buildings.json", [])}
    gd_off = {o["id"]: o for o in load_json(GAME_DATA_DIR / "officers.json", [])}
    gd_res = {r["id"]: r for r in load_json(GAME_DATA_DIR / "research.json", [])}

    t_ships = load_translations(GAME_DATA_DIR / "translations_ships.json", "ship_name_")
    t_bldg = load_translations(GAME_DATA_DIR / "translations_buildings.json", "starbase_module_")
    t_off = load_translations(GAME_DATA_DIR / "translations_officers.json", "officer_name_")
    t_mat = load_translations(GAME_DATA_DIR / "translations_resources.json", "resource_name_")
    t_rname = load_translations(GAME_DATA_DIR / "translations_researches.json", "research_project_name_")
    t_rdesc = load_translations(GAME_DATA_DIR / "translations_researches.json", "research_project_description_")

    b_map = {b["id"]: b["level"] for b in export.get("buildings", [])}
    r_map = {r["id"]: r["level"] for r in export.get("research", [])}
    res_map = {r["id"]: r["amount"] for r in export.get("resources", [])}
    res_by_name: dict[str, int] = {}
    for r in export.get("resources", []):
        amt = r.get("amount", 0)
        if amt:
            nm = t_mat.get(str(r["id"]), "")
            if nm:
                res_by_name[nm] = res_by_name.get(nm, 0) + amt

    ops = b_map.get(0, 0)
    next_ops = ops + 1
    loyalty = (export.get("loyalty") or [{}])[0]
    synced_at = (export.get("meta") or {}).get("last_synced_at") or datetime.datetime.now(
        datetime.timezone.utc
    ).isoformat()

    # Sigma loose + token totals
    sigma_res = {}
    for kind in ("Parsteel", "Tritanium", "Dilithium"):
        loose = res_by_name.get(f"Σ-{kind}", 0)
        tokens = sum_sigma_tokens(res_by_name, kind)
        sigma_res[kind.lower()] = {
            "name": f"Σ-{kind}",
            "loose": loose,
            "tokens": tokens,
            "total": loose + tokens,
        }

    # Ops N+1 readiness
    ops_next: dict[str, Any] = {
        "target_ops": next_ops,
        "base_build_days": 0.0,
        "prereqs": [],
        "costs": [],
        "verdict": "HOLD",
    }
    for lv in gd_bldg.get(0, {}).get("levels", []):
        if lv.get("id") == next_ops:
            ops_next["base_build_days"] = round(lv.get("build_time_in_seconds", 0) / 86400.0, 1)
            for req in lv.get("requirements", []):
                bid = req.get("requirement_id", 0)
                rlv = req.get("requirement_level", 0)
                cur = b_map.get(bid, 0)
                ops_next["prereqs"].append(
                    {
                        "name": t_bldg.get(str(bid), f"Building#{bid}"),
                        "current": cur,
                        "required": rlv,
                        "met": cur >= rlv,
                    }
                )
            for cost in lv.get("costs", []):
                cid = cost["resource_id"]
                need = cost["amount"]
                cname = t_mat.get(str(cid), f"Res#{cid}")
                loose = res_map.get(cid, 0)
                tok = 0
                if cname.startswith("Σ-"):
                    tok = sum_sigma_tokens(res_by_name, cname[2:])
                total = loose + tok
                short = max(0, need - total)
                ops_next["costs"].append(
                    {
                        "name": cname,
                        "need": need,
                        "owned_loose": loose,
                        "owned_tokens": tok,
                        "total_owned": total,
                        "short": short,
                        "pct": round(min(1.0, total / need) * 100, 1) if need > 0 else 100.0,
                    }
                )
            break

    all_prereqs = all(p["met"] for p in ops_next["prereqs"]) if ops_next["prereqs"] else False
    all_costs = all(c["short"] == 0 for c in ops_next["costs"]) if ops_next["costs"] else False
    ops_next["verdict"] = "READY" if (all_prereqs and all_costs) else "HOLD"

    # 6-star materials & mining recommendation
    mat_triad = []
    for mat in ("Ore", "Crystal", "Gas"):
        raw = res_by_name.get(f"6★ Raw {mat}", 0)
        com = res_by_name.get(f"6★ Common Refined {mat}", 0)
        unc = res_by_name.get(f"6★ Uncommon Refined {mat}", 0)
        rare = res_by_name.get(f"6★ Rare Refined {mat}", 0)
        if rare < 5_000 and raw < 5_000_000:
            rec = "MINE + REFINE"
        elif rare < 5_000:
            rec = "BOTTLENECK (REFINE)"
        elif unc > 120_000 and rare > 10_000:
            rec = "SURPLUS"
        else:
            rec = "STEADY"
        mat_triad.append(
            {"name": f"6★ {mat}", "raw": raw, "common": com, "uncommon": unc, "rare": rare, "status": rec}
        )

    ship_parts = {
        "bb_unc": res_by_name.get("6★ Uncommon Battleship Parts", 0),
        "bb_rare": res_by_name.get("6★ Rare Battleship Parts", 0),
        "exp_unc": res_by_name.get("6★ Uncommon Explorer Parts", 0),
        "exp_rare": res_by_name.get("6★ Rare Explorer Parts", 0),
        "int_unc": res_by_name.get("6★ Uncommon Interceptor Parts", 0),
        "int_rare": res_by_name.get("6★ Rare Interceptor Parts", 0),
        "surv_unc": res_by_name.get("6★ Uncommon Survey Parts", 0),
        "surv_rare": res_by_name.get("6★ Rare Survey Parts", 0),
    }

    speedups = compute_speedups(res_by_name)

    # Fleet categorization + deltas vs previous snapshot
    prev_ship_by_hull: dict[int, tuple[int, int]] = {}
    if prev:
        for ps in prev.get("ships", []):
            hid = ps.get("hull_id", 0)
            cur_pair = (ps.get("tier", 0), ps.get("level", 0))
            if hid not in prev_ship_by_hull or cur_pair > prev_ship_by_hull[hid]:
                prev_ship_by_hull[hid] = cur_pair

    anchors, catchup, miners, completed_ships = [], [], [], []
    ship_deltas = []
    seen_hull_best: dict[int, tuple[int, int, str]] = {}
    for s in export.get("ships", []):
        hid = s.get("hull_id", 0)
        gs = gd_ships.get(hid, {})
        name = t_ships.get(str(hid), f"Hull#{hid}")
        grade = gs.get("grade", 0)
        ht = HULL_TYPES.get(gs.get("hull_type", -1), "?")
        mt = gs.get("max_tier", 0)
        ml = gs.get("max_level", 0)
        t = s.get("tier", 0)
        lv = s.get("level", 0)
        old_pair = prev_ship_by_hull.get(hid)
        delta_str = ""
        if old_pair is None and prev is not None and grade >= 5:
            delta_str = "NEW"
            ship_deltas.append({"name": name, "old_tier": 0, "new_tier": t, "old_level": 0, "new_level": lv})
        elif old_pair is not None and (t > old_pair[0] or lv > old_pair[1]):
            if hid not in seen_hull_best or (t, lv) > seen_hull_best[hid][:2]:
                seen_hull_best[hid] = (t, lv, name)
            delta_str = f"T{old_pair[0]}->T{t}" if t != old_pair[0] else f"L{old_pair[1]}->L{lv}"

        item = {
            "name": name,
            "grade": grade,
            "hull_type": ht,
            "tier": t,
            "max_tier": mt,
            "level": lv,
            "max_level": ml,
            "delta": delta_str,
            "tag": "",
            "note": "",
        }
        up = name.upper()
        if grade >= 6 and ht != "Surv":
            if "TITAN" in up:
                item["tag"] = "ANCHOR"
                item["note"] = f"6★ BB Parts {ship_parts['bb_unc']:,}U/{ship_parts['bb_rare']:,}R; Ore-gated"
            elif "NEGH" in up:
                item["tag"] = "HOLD"
                item["note"] = "Stop Ore spend; Titan is Ops 66+ Rare BB anchor"
            else:
                item["tag"] = "PARK"
                item["note"] = "Secondary G6 hull"
            anchors.append(item)
        elif grade >= 6 and ht == "Surv":
            item["tag"] = "MINER"
            item["note"] = "Mine 6★ Ore / 6★ Crystal (skip Gas)"
            miners.append(item)
        elif any(k in up for k in ("GS-31", "DAUNTLESS", "SQUALL", "VINDICATOR", "BORG CUBE", "TITAN-A", "BORG SPHERE", "EXCELSIOR")):
            if t >= mt and mt > 0:
                completed_ships.append(item)
            else:
                if "GS-31" in up:
                    item["tag"] = "PUSH #1"
                    item["note"] = f"Parts:{res_by_name.get('GS-31 Parts',0):,} Keys:{res_by_name.get('Section 31 Access Key',0):,} Recyc:{res_by_name.get('GS-31 Recycle Token',0):,}"
                elif "DAUNTLESS" in up:
                    item["tag"] = "PUSH #2"
                    item["note"] = f"Parts:{res_by_name.get('U.S.S. Dauntless Parts',0):,} Proto:{res_by_name.get('U.S.S. Dauntless Prototype Data',0):,}"
                elif "SQUALL" in up:
                    item["tag"] = "FINISH"
                    item["note"] = f"{mt - t} tiers from cap; BM Schem:{res_by_name.get('Black Market Schematics',0):,}"
                elif "CUBE" in up:
                    item["tag"] = "EVENT"
                    item["note"] = f"Adv Cyb:{res_by_name.get('Advanced Cybernetics',0):,}"
                else:
                    item["tag"] = "EVENT"
                catchup.append(item)
        elif grade >= 4 and mt > 0 and t >= mt:
            completed_ships.append(item)

    for hid, (nt, nl, nm) in seen_hull_best.items():
        ot, ol = prev_ship_by_hull[hid]
        ship_deltas.append({"name": nm, "old_tier": ot, "new_tier": nt, "old_level": ol, "new_level": nl})
    anchors.sort(key=lambda x: (-x["grade"], -x["tier"], x["name"]))
    catchup.sort(key=lambda x: (0 if "PUSH" in x["tag"] else 1 if x["tag"] == "FINISH" else 2, -x["tier"], x["name"]))
    miners.sort(key=lambda x: (-x["tier"], x["name"]))

    # Officers & Tech
    r5_epics: list[str] = []
    prev_r5: set[int] = set()
    if prev:
        for po in prev.get("officers", []):
            go = gd_off.get(po["id"], {})
            if int(go.get("rarity", 0)) == 4 and po.get("rank", 0) == 5:
                prev_r5.add(po["id"])
    new_r5_epics: list[str] = []
    ready_promote = []
    close_r5 = []
    r4_epics_count = 0

    for o in export.get("officers", []):
        oid = o["id"]
        go = gd_off.get(oid, {})
        rar = int(go.get("rarity", 0))
        rk = o.get("rank", 0)
        lv = o.get("level", 0)
        sh = o.get("shards", 0)
        name = t_off.get(str(oid), f"Officer#{oid}")
        if rar == 4:
            if rk == 5:
                r5_epics.append(name)
                if prev is not None and oid not in prev_r5:
                    new_r5_epics.append(name)
            elif rk == 4:
                r4_epics_count += 1
        for rinfo in go.get("ranks", []):
            if rinfo.get("rank") == rk + 1 and rk < 5:
                req = rinfo.get("shards_required", 999999)
                if sh >= req:
                    ready_promote.append(
                        {"name": name, "rarity": rar, "rank": rk, "next_rank": rk + 1, "level": lv, "shards": sh, "req": req}
                    )
                elif rar == 4 and rk == 4 and 0 < (req - sh) <= 300:
                    close_r5.append({"name": name, "shards": sh, "req": req, "missing": req - sh})
    ready_promote.sort(key=lambda x: (-x["rarity"], -x["rank"], x["name"]))
    close_r5.sort(key=lambda x: (x["missing"], x["name"]))

    tech_list = export.get("tech", [])
    tech_summary = {
        "total": len(tech_list),
        "t12_count": sum(1 for t in tech_list if t.get("tier", 0) >= 12),
        "t9_11_count": sum(1 for t in tech_list if 9 <= t.get("tier", 0) <= 11),
        "t1_8_count": sum(1 for t in tech_list if 1 <= t.get("tier", 0) <= 8),
        "unbuilt_count": sum(1 for t in tech_list if t.get("tier", 0) == 0),
        "unbuilt_ready": [
            {"id": t["id"], "shards": t.get("shards", 0)}
            for t in tech_list
            if t.get("tier", 0) == 0 and t.get("shards", 0) >= 80
        ],
        "chaos_catalysts": res_by_name.get("Chaos Tech Tier-Up Catalyst", 0),
        "chaosmatter": res_by_name.get("Chaosmatter", 0),
        "ft_catalysts": res_by_name.get("Forbidden Tech Tier-Up Catalyst", 0),
        "ft_protomatter": res_by_name.get("Forbidden Tech Protomatter", 0),
        "ft_rods": res_by_name.get("Forbidden Tech Fusion Rods", 0),
        "ft_reactors": res_by_name.get("Forbidden Tech Reactor", 0),
    }

    # Research: Prime currencies, FC SP, affordable high-ROI Primes & Ops 55+ / specialty nodes
    prime_currencies = [
        {"name": "Prime Dolamide Particle", "amount": res_by_name.get("Prime Dolamide Particle", 0), "hint": "Fleet Readiness -> Syndicate Spike -> Ship Eng"},
        {"name": "Prime Valor Emblem", "amount": res_by_name.get("Prime Valor Emblem", 0), "hint": "Prime FC Gift (0.8d, 1000)"},
        {"name": "Radiogenic Particle", "amount": res_by_name.get("Radiogenic Particle", 0), "hint": "G6+ Station Crit Mit / Athena Regen (1000)"},
        {"name": "Repair Prime Particle", "amount": res_by_name.get("Repair Prime Particle", 0), "hint": "Need 1000 for Prime Repair CE"},
        {"name": "Prime Orbit Medallion", "amount": res_by_name.get("Prime Orbit Medallion", 0), "hint": "Hold for 1000 (skip G3/G4/G5 Station)"},
        {"name": "Ship Parts Prime Particle", "amount": res_by_name.get("Ship Parts Prime Particle", 0), "hint": "Hold (skip G4/G5 Parts)"},
        {"name": "Aggregation Smuggled Studies", "amount": res_by_name.get("Aggregation Smuggled Studies", 0), "hint": "Wave Defense Apex/Crit & FT Opt"},
        {"name": "Black Market Schematics", "amount": res_by_name.get("Black Market Schematics", 0), "hint": "Squall/Transogen tree"},
        {"name": "Omega Mirror Dust", "amount": res_by_name.get("Omega Mirror Dust", 0), "hint": "Mirror tree quick clicks"},
        {"name": "Vanguard Prism", "amount": res_by_name.get("Vanguard Prism", 0), "hint": "Vanguard TC Prisms CE (620)"},
    ]
    fc_sp_keys = [
        "Khan Skill Points", "Sisko Skill Points", "Locutus Skill Points",
        "Kirk Skill Points", "Janeway Skill Points", "Sloan Skill Points",
        "Spock Skill Points", "Lorca Skill Points",
        "Uncommon Commander Skill Points", "Rare Commander Skill Points",
        "Rare Skill Point Fragments",
    ]
    fc_skill_points = [
        {"name": k, "amount": res_by_name.get(k, 0)}
        for k in fc_sp_keys
        if res_by_name.get(k, 0) > 0
    ]

    # Map key research names -> current level for auto-checklist verification
    r_level_by_name: dict[str, int] = {}
    for rid, lv in r_map.items():
        nm = t_rname.get(str(rid), "")
        if nm:
            r_level_by_name[nm] = max(r_level_by_name.get(nm, 0), lv)

    top_primes = []
    top_ops_research = []
    dead_prime_patterns = ("g3 prime", "g4 prime", "g5 prime")

    for rid, gr in gd_res.items():
        cur = r_map.get(rid, 0)
        levels = gr.get("levels", [])
        nxt = next((l for l in levels if l.get("id") == cur + 1), None)
        if not nxt:
            continue
        unlock = gr.get("unlock_level", 0)
        if unlock > ops:
            continue
        reqs_ok = True
        for req in nxt.get("requirements", []):
            rt = req.get("requirement_type")
            req_id = req.get("requirement_id", 0)
            req_lv = req.get("requirement_level", 0)
            if rt == 1 and b_map.get(req_id, 0) < req_lv:
                reqs_ok = False
                break
            if rt == 2 and r_map.get(req_id, 0) < req_lv:
                reqs_ok = False
                break
        if not reqs_ok:
            continue
        rc = nxt.get("resource_cost", {})
        if not rc:
            continue
        afford = True
        costs_list = []
        cost_names_lower = ""
        for cid_s, amt in rc.items():
            cid = int(cid_s)
            have = res_map.get(cid, 0)
            cname = t_mat.get(cid_s, f"Res#{cid}")
            if have < amt:
                afford = False
                break
            costs_list.append(f"{cname}: {amt:,}")
            cost_names_lower += " " + cname.lower()
        if not afford:
            continue

        name = t_rname.get(str(rid), f"Research#{rid}")
        desc = t_rdesc.get(str(rid), "")
        nlow = name.lower()
        tdays = round(nxt.get("research_time_in_seconds", 0) / 86400.0, 1)

        # Skip dead old-grade primes at Ops 60+
        if ops >= 60 and any(p in nlow for p in dead_prime_patterns):
            continue

        is_prime_or_special_cur = (
            "prime" in nlow
            or "dolamide" in cost_names_lower
            or "valor emblem" in cost_names_lower
            or "radiogenic" in cost_names_lower
        )
        entry = {
            "name": name,
            "next_level": cur + 1,
            "max_level": len(levels),
            "unlock_ops": unlock,
            "days": tdays,
            "cost": "; ".join(costs_list),
            "desc": desc[:100],
            "score": 0,
        }
        if is_prime_or_special_cur:
            score = unlock
            if "fleet readiness" in nlow:
                score += 200
            elif "fleet commander gift" in nlow:
                score += 180
            elif "syndicate spike" in nlow:
                score += 160
            elif "efficient ship engineering" in nlow or "efficient ship parts" in nlow:
                score += 150
            elif "radiogenic" in cost_names_lower:
                score += 130
            entry["score"] = score
            top_primes.append(entry)
        elif unlock >= 51 or any(
            k in cost_names_lower
            for k in ("aggregation", "hazard", "vanguard", "black market", "omega mirror", "maverick", "cybernetics")
        ):
            if "skill point" in cost_names_lower:
                continue
            score = unlock * 2
            if any(k in nlow for k in ("wave defense", "forbidden tech", "tc prisms ce", "overdrive", "isolytic", "apex", "weakpoints")):
                score += 60
            if tdays <= 60:
                score += 20
            entry["score"] = score
            top_ops_research.append(entry)

    top_primes.sort(key=lambda x: (-x["score"], x["days"], x["name"]))
    top_ops_research.sort(key=lambda x: (-x["score"], x["days"], x["name"]))

    # Buildings: stragglers + lagging specialty + changed since prev
    prev_b = {b["id"]: b["level"] for b in prev.get("buildings", [])} if prev else {}
    bldg_deltas = []
    stragglers = []
    lagging_specialty = []
    for b in export.get("buildings", []):
        bid, lv = b["id"], b["level"]
        gb = gd_bldg.get(bid, {})
        name = t_bldg.get(str(bid), f"Building#{bid}")
        mlv = max((x["id"] for x in gb.get("levels", [])), default=80)
        is_basic = any(k in name.upper() for k in ("GENERATOR", "WAREHOUSE", "VAULT"))
        if prev is not None and lv > prev_b.get(bid, 0) and not is_basic:
            bldg_deltas.append({"name": name, "old": prev_b.get(bid, 0), "new": lv})
        if is_basic or lv >= min(ops, mlv):
            continue
        row = {"name": name, "level": lv, "max_level": mlv}
        if lv == ops - 1:
            stragglers.append(row)
        else:
            lagging_specialty.append(row)
    stragglers.sort(key=lambda x: x["name"])
    lagging_specialty.sort(key=lambda x: (x["level"], x["name"]))
    bldg_deltas.sort(key=lambda x: (-x["new"], x["name"]))

    fkr = [
        {"faction": "Federation", "rep": res_by_name.get("Federation Points", 0), "credits": res_by_name.get("Federation Credits", 0)},
        {"faction": "Klingon", "rep": res_by_name.get("Klingon Points", 0), "credits": res_by_name.get("Klingon Credits", 0)},
        {"faction": "Romulan", "rep": res_by_name.get("Romulan Points", 0), "credits": res_by_name.get("Romulan Credits", 0)},
    ]

    # Auto-verified + manually toggleable Do-This-First checklist
    manual_state = load_json(CHECKLIST_STATE_PATH, {})
    fleet_readiness_done = r_level_by_name.get("Fleet Readiness", 0) >= 1
    kirk_ore_done = r_level_by_name.get("Ore Adhesives", 0) >= 1
    fc_gift_done = r_level_by_name.get("Prime Fleet Commander Gift", 0) >= 1
    syndicate_spike_done = r_level_by_name.get("Syndicate Spike", 0) >= 1
    ship_eng_done = r_level_by_name.get("Prime Efficient Ship Engineering", 0) >= 7
    repair_prime_done = r_level_by_name.get("Prime Repair Cost Efficiency", 0) >= 1
    vanguard_ce_done = r_level_by_name.get("Vanguard TC Prisms CE", 0) >= 1
    fc_sp_remaining = (
        res_by_name.get("Khan Skill Points", 0)
        + res_by_name.get("Sisko Skill Points", 0)
        + res_by_name.get("Locutus Skill Points", 0)
        + res_by_name.get("Kirk Skill Points", 0)
    )

    raw_checklist = [
        ("fleet_readiness", 1, "Research Fleet Readiness L1/1 (1,200 Dolamide)",
         f"Do BEFORE spending FC SP! Have {res_by_name.get('Prime Dolamide Particle',0):,} Dolamide.",
         fleet_readiness_done, "research"),
        ("kirk_ore_adhesives", 2, "Spend Kirk SP on Ore Adhesives (cuts 6★ Ore ship cost)",
         f"Kirk SP: {res_by_name.get('Kirk Skill Points',0):,}. Run right after Fleet Readiness.",
         kirk_ore_done, "fc"),
        ("spend_fc_sp", 3, "Spend sitting Khan/Sisko/Locutus/Janeway Skill Points",
         f"Total sitting SP across Khan+Sisko+Locutus+Kirk: {fc_sp_remaining:,}.",
         fc_sp_remaining < 500, "fc"),
        ("prime_fc_gift", 4, "Research Prime Fleet Commander Gift L1/1 (1,000 Valor, 0.8d)",
         f"Have {res_by_name.get('Prime Valor Emblem',0):,} Valor Emblems. Adds Rare SP & shards daily.",
         fc_gift_done, "research"),
        ("syndicate_spike", 5, "Research Syndicate Spike L1/1 (1,200 Dolamide, 30d base)",
         f"Accelerates Syndicate {loyalty.get('syndicate', 0)}+ daily claim.",
         syndicate_spike_done, "research"),
        ("prime_ship_eng", 6, "Research Prime Efficient Ship Engineering L7/10 (1,200 Dolamide)",
         "Cuts Σ-Tritanium & Σ-Dilithium ship costs.",
         ship_eng_done, "research"),
        ("promote_officers", 7, f"Promote {len(ready_promote)} ready officers during Officer SLB",
         ", ".join(f"{o['name']} R{o['rank']}->R{o['next_rank']}" for o in ready_promote[:4]) or "All caught up!",
         len(ready_promote) == 0, "officers"),
        ("prime_repair_ce", 8, f"Get last {max(0, 1000 - res_by_name.get('Repair Prime Particle', 0))} Repair Prime Particles -> Prime Repair CE",
         f"Have {res_by_name.get('Repair Prime Particle',0):,}/1,000.",
         repair_prime_done, "research"),
        ("vanguard_ce", 9, "Research Vanguard TC Prisms CE L1/6 (620 Vanguard Prisms)",
         f"Have {res_by_name.get('Vanguard Prism',0):,} Vanguard Prisms; do before spending Sector Prisms.",
         vanguard_ce_done, "research"),
        ("ops_next_gate", 10, f"Build 6★ Ore & Σ-Tritanium for Ops {next_ops} (keep Titan anchor)",
         f"Rare Ore {res_by_name.get('6★ Rare Refined Ore',0):,} | Unc Ore {res_by_name.get('6★ Uncommon Refined Ore',0):,} | Σ-Trit {sigma_res['tritanium']['total']:,}",
         ops_next["verdict"] == "READY", "ops"),
    ]
    checklist = []
    for cid, prio, title, detail, auto_done, cat in raw_checklist:
        manual = manual_state.get(cid)
        done = bool(auto_done or manual)
        checklist.append(
            {
                "id": cid,
                "priority": prio,
                "title": title,
                "detail": detail,
                "done": done,
                "auto_verified": bool(auto_done),
                "manual_override": bool(manual),
                "category": cat,
            }
        )

    # Update persistent snapshot history
    history: list[dict[str, Any]] = load_json(HISTORY_PATH, [])
    ship_tier_by_key = {}
    for s in export.get("ships", []):
        nm = t_ships.get(str(s.get("hull_id", 0)), "").upper()
        for key in ("U.S.S. TITAN", "GS-31", "U.S.S. DAUNTLESS", "SERENE SQUALL"):
            if nm == key:
                ship_tier_by_key[key] = max(ship_tier_by_key.get(key, 0), s.get("tier", 0))

    date_key = synced_at[:10]
    hist_entry = {
        "date": date_key,
        "synced_at": synced_at,
        "ops": ops,
        "titan_tier": ship_tier_by_key.get("U.S.S. TITAN", 0),
        "gs31_tier": ship_tier_by_key.get("GS-31", 0),
        "dauntless_tier": ship_tier_by_key.get("U.S.S. DAUNTLESS", 0),
        "squall_tier": ship_tier_by_key.get("SERENE SQUALL", 0),
        "rare_ore": res_by_name.get("6★ Rare Refined Ore", 0),
        "unc_ore": res_by_name.get("6★ Uncommon Refined Ore", 0),
        "sigma_trit_total": sigma_res["tritanium"]["total"],
        "r5_epics": len(r5_epics),
        "std_speedups_d": speedups["standard_days"],
    }
    # Upsert by date_key
    idx = next((i for i, h in enumerate(history) if h.get("date") == date_key), None)
    if idx is not None:
        history[idx] = hist_entry
    else:
        history.append(hist_entry)
    history.sort(key=lambda h: h.get("date", ""))
    save_json(HISTORY_PATH, history)

    prev_ops = prev_b.get(0, ops) if prev else ops
    prev_res_count = len(prev.get("research", [])) if prev else len(export.get("research", []))

    return {
        "meta": {
            "generated_at": datetime.datetime.now(datetime.timezone.utc).isoformat(),
            "synced_at": synced_at,
            "previous_snapshot_at": prev_ts,
            "source_file": source_desc,
            "ops_level": ops,
            "next_ops": next_ops,
            "syndicate": loyalty.get("syndicate", 0),
            "emerald_chain": loyalty.get("emerald_chain", 0),
            "haven_prosperity": export.get("haven_prosperity", 0),
            "haven_structures": len(export.get("haven_structures", [])),
            "total_ships": len(export.get("ships", [])),
            "total_officers": len(export.get("officers", [])),
            "r5_epics": len(r5_epics),
            "r4_epics": r4_epics_count,
            "total_research": len(export.get("research", [])),
            "ultra_recruit_tokens": res_by_name.get("Ultra Recruit Token", 0),
        },
        "ops_next": ops_next,
        "speedups": speedups,
        "materials": {
            "triad": mat_triad,
            "ship_parts": ship_parts,
            "sigma": sigma_res,
        },
        "checklist": checklist,
        "deltas": {
            "ops_delta": ops - prev_ops,
            "research_delta": len(export.get("research", [])) - prev_res_count,
            "buildings_upgraded": bldg_deltas[:15],
            "ships_upgraded": ship_deltas[:15],
            "new_r5_epics": sorted(new_r5_epics),
        },
        "fleet": {
            "anchors": anchors,
            "catchup": catchup,
            "miners": miners,
            "completed_count": len(completed_ships),
            "completed_names": [s["name"] for s in completed_ships],
        },
        "research": {
            "prime_currencies": prime_currencies,
            "fc_skill_points": fc_skill_points,
            "top_primes": top_primes[:12],
            "top_ops_research": top_ops_research[:15],
        },
        "officers": {
            "ready_promote": ready_promote,
            "close_r5": close_r5,
            "tech": tech_summary,
        },
        "buildings": {
            "stragglers": stragglers,
            "lagging_specialty": lagging_specialty,
            "fkr": fkr,
        },
        "history": history,
    }


def write_progress_markdown(dash: dict[str, Any]) -> None:
    m = dash["meta"]
    ops_n = dash["ops_next"]
    sp = dash["speedups"]
    lines = [
        "# STFC Progress & Action Tracker",
        "",
        f"> Auto-updated by `scripts/stfc_update.py` | Synced: **{m['synced_at']}** | Ops **{m['ops_level']}** | Syndicate **{m['syndicate']}** | Emerald Chain **{m['emerald_chain']}** | Haven **{m['haven_prosperity']:,}**",
        "",
        f"## Ops {ops_n['target_ops']} Readiness — **{ops_n['verdict']}**",
        "",
        "| Requirement / Resource | Need | Have (Loose + Tokens) | Gap | % |",
        "| :--- | ---: | ---: | ---: | ---: |",
    ]
    for p in ops_n["prereqs"]:
        lines.append(
            f"| Building: {p['name']} | L{p['required']} | L{p['current']} | {'OK' if p['met'] else 'SHORT'} | {'100%' if p['met'] else '0%'} |"
        )
    for c in ops_n["costs"]:
        tok_note = f" (+{c['owned_tokens']:,} tok)" if c["owned_tokens"] else ""
        lines.append(
            f"| {c['name']} | {c['need']:,} | {c['total_owned']:,}{tok_note} | {c['short']:,} | {c['pct']}% |"
        )

    lines += [
        "",
        "## Do-This-First Checklist",
        "",
    ]
    for item in dash["checklist"]:
        box = "x" if item["done"] else " "
        tag = " *(auto-verified)*" if item["auto_verified"] else ""
        lines.append(f"- [{box}] **{item['title']}**{tag} — {item['detail']}")

    lines += [
        "",
        "## Key Balances & Speedups",
        "",
        f"- **Speedups:** Standard **{sp['standard_days']:,.1f}d** | Σ **{sp['sigma_days']:,.1f}d** | Repair **{sp['repair_days']:,.1f}d** | Σ-Repair **{sp['sigma_repair_days']:,.1f}d**",
        f"- **Officers:** {m['total_officers']} owned | **{m['r5_epics']} R5 Epics** | **{len(dash['officers']['ready_promote'])} ready to promote** | **{m['ultra_recruit_tokens']:,} Ultra Recruit Tokens**",
        "",
        "| 6★ Material | Raw | Common | Uncommon | Rare | Status |",
        "| :--- | ---: | ---: | ---: | ---: | :--- |",
    ]
    for row in dash["materials"]["triad"]:
        lines.append(
            f"| {row['name']} | {row['raw']:,} | {row['common']:,} | {row['uncommon']:,} | {row['rare']:,} | **{row['status']}** |"
        )

    lines += [
        "",
        "## Snapshot History",
        "",
        "| Date | Ops | Titan | GS-31 | Dauntless | Squall | 6★ Rare Ore | 6★ Unc Ore | Σ-Trit (Total) | R5 Epics | Std Speedups |",
        "| :--- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |",
    ]
    for h in dash["history"]:
        lines.append(
            f"| {h['date']} | {h['ops']} | T{h['titan_tier']} | T{h['gs31_tier']} | T{h['dauntless_tier']} | T{h['squall_tier']} | "
            f"{h['rare_ore']:,} | {h['unc_ore']:,} | {h['sigma_trit_total']:,} | {h['r5_epics']} | {h['std_speedups_d']:,.0f}d |"
        )
    lines.append("")
    PROGRESS_MD_PATH.write_text("\n".join(lines), encoding="utf-8")


def print_summary(dash: dict[str, Any]) -> None:
    m = dash["meta"]
    ops_n = dash["ops_next"]
    d = dash["deltas"]
    print(f"Ops {m['ops_level']} | Synced {m['synced_at']} | Source: {m['source_file']}")
    print(f"Ops {ops_n['target_ops']} Verdict: {ops_n['verdict']} | Speedups: {dash['speedups']['standard_days']:.0f}d Std, {dash['speedups']['sigma_days']:.0f}d Sigma")
    done_cnt = sum(1 for c in dash["checklist"] if c["done"])
    print(f"Checklist: {done_cnt}/{len(dash['checklist'])} done | Ready Officer Promotions: {len(dash['officers']['ready_promote'])}")
    if d["ships_upgraded"] or d["new_r5_epics"] or d["ops_delta"]:
        print(f"Delta vs {m['previous_snapshot_at']}: Ops +{d['ops_delta']}, Research +{d['research_delta']}, Ships upgraded: {len(d['ships_upgraded'])}, New R5 Epics: {len(d['new_r5_epics'])}")


def main() -> int:
    parser = argparse.ArgumentParser(description="Update STFCTool dashboard from Spock's Club export.")
    parser.add_argument("--file", help="Path to a Spock's Club JSON export file")
    parser.add_argument("--clipboard", action="store_true", help="Read Spock's Club JSON export from clipboard")
    parser.add_argument("--refresh-game-data", action="store_true", help="Refresh static game_data from api.spocks.club")
    parser.add_argument("--toggle-task", help="Toggle manual completion of a checklist task ID")
    parser.add_argument("--summary", action="store_true", help="Print compact summary to stdout")
    args = parser.parse_args()

    if args.toggle_task:
        state = load_json(CHECKLIST_STATE_PATH, {})
        state[args.toggle_task] = not bool(state.get(args.toggle_task, False))
        save_json(CHECKLIST_STATE_PATH, state)

    if args.refresh_game_data:
        fetched = refresh_game_data()
        print(f"Refreshed {fetched}/{len(API_ENDPOINTS)} game_data files from api.spocks.club")

    export, source_desc = ingest_export(args)
    synced_at = (export.get("meta") or {}).get("last_synced_at", "")
    prev, prev_ts = load_previous_snapshot(synced_at)
    dash = build_dashboard(export, prev, prev_ts, source_desc)
    save_json(DASHBOARD_PATH, dash)
    write_progress_markdown(dash)

    if args.summary or True:
        print_summary(dash)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
