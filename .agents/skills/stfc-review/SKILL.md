---
name: stfc-review
description: >-
  Review the user's Star Trek Fleet Command (STFC) account, ingest a fresh Spock's Club
  JSON export, audit progress and drift against STFC_PROGRESS.md, or update the STFC
  action plan and dashboard.
---

# STFC Account Review & Progress Tracker

Run a tight, data-backed STFC account review against the live Spock's Club snapshot and keep `STFC_PROGRESS.md` and `data/player_data/dashboard.json` on track.

## Procedure

1. **Ingest & compute current state.**
   Run `python3 scripts/stfc_update.py --summary` (pass `--clipboard` if the user copied JSON, `--file <path>` if they named a file, or `--refresh-game-data` when `data/game_data/` is older than 7 days or contains unresolved `Building#`/`Hull#` labels).
   *Done when:* `data/player_data/dashboard.json` and `STFC_PROGRESS.md` regenerate cleanly and stdout prints the current `Synced` timestamp.

2. **Read the computed dashboard and tracker.**
   Read `STFC_PROGRESS.md` and inspect `data/player_data/dashboard.json` for exact numbers across:
   - Ops N+1 readiness (prereqs + costs including Σ-tokens)
   - Speedups (Standard, Σ, Repair)
   - 6★ Ore / Crystal / Gas raw & refined balance and 6★ Ship Parts
   - Unspent Prime currencies and Fleet Commander Skill Points
   - Ranked affordable Prime and Ops 51+/Specialty research
   - Ready officer promotions, R4 Epics close to R5, and Forbidden/Chaos Tech headroom
   - Fleet anchors, catch-up ships, and deltas since the previous snapshot
   *Done when:* Every figure you plan to cite is verified directly from `dashboard.json`.

3. **Audit progress & drift.**
   Compare `deltas` and `checklist` against prior goals in `STFC_PROGRESS.md`:
   - Call out completed checklist items, ship tier gains, new R5 Epics, and building jumps.
   - Flag resource drift: 6★ Ore spent on retired hulls (e.g., Negh'Var instead of Titan/Ops), FC Skill Points spent before `Fleet Readiness`, or mining a surplus material while another is short.
   - Verify whether Ops N+1 verdict changed from `HOLD` to `READY`.
   *Done when:* Every open checklist item and bottleneck is accounted for.

4. **Deliver the actionable review.**
   Report concisely in four blocks:
   1. **Progress Since Last Snapshot** (concrete wins + any drift flagged)
   2. **Ops N+1 Verdict & Top Bottlenecks** (exact loose + token balances)
   3. **Ordered Do-This-First Actions** (respecting sequencing like `Fleet Readiness` -> FC Skill Points, FT Optimization -> FT upgrades)
   4. **Fleet / Research / Officers / Buildings Focus** (only items that move a real bottleneck)

   Remind the user they can press `u` inside `./build/linux/x86_64/release/stfctool` (or `c` for clipboard) to view the refreshed 6-tab TUI immediately.
   *Done when:* User receives a concise, fully cited review with zero unverified guesses.

5. **Persist updates (only when changes are authorized).**
   Follow repo Prime Directives: when the user asks to update tracked goals or commit `STFC_PROGRESS.md`, update `STFC_PROGRESS.md`, confirm `git status` is clean, commit, and push.
