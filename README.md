# STFCTool

Data-driven Mission Control TUI (C++17 / FTXUI) and automated progress audit toolkit for **Star Trek Fleet Command (STFC)**, powered by one-click **Spock’s Club (`next.spocks.club`)** JSON exports plus optional live local ingress for Events.

## Quick Workflow (One-Click Sync → TUI + `agy` Review)

1. **Sync game → Spock’s Club Beta:** Configure STFC Community Mod `v2.0.0` with `[sync.targets.spocksclub-next]` (template in [community/community_patch_settings.toml](community/community_patch_settings.toml); keep your real token in gitignored `community/community_patch_settings.local.toml` or your STFC game folder).
2. **Export snapshot (1 click):** Open `https://next.spocks.club/syncing/` → **Export Data → JSON → Download** (or **Copy to Clipboard**).
3. **Update dashboard & launch TUI:**
   ```bash
   # Pull newest ~/Downloads/spocksclub-data-export_*.json -> updates dashboard.json & STFC_PROGRESS.md
   python3 scripts/stfc_update.py

   # Launch redesigned 6-tab FTXUI Mission Control
   ./build/linux/x86_64/release/stfctool
   ```
   Inside the TUI:
   - **`1`–`6` / `Tab`**: Switch tabs (**Overview**, **Fleet**, **Research**, **Officers**, **Buildings & History**, **Events**)
   - **`u`**: Auto-pull newest `~/Downloads/spocksclub-data-export_*.json` and reload live
   - **`c`**: Import Spock’s Club JSON directly from clipboard (`wl-paste`/`xclip`) and reload live
   - **`Space`**: Toggle selected checklist item on Overview tab
   - **`R` (Shift+R)**: Refresh static `data/game_data/` from `api.spocks.club` and reload
   - **`s`**: Toggle optional local ingress server on port `8270` (for live Events capture)
   - **`j`/`k`/`h`/`l`/`g`/`G`**: Vim navigation | **`?`**: Help | **`q`**: Quit

4. **AI Strategic Review (`agy`):**
   Open `agy` in this workspace and say **"review my stfc"** — the workspace skill [`.agents/skills/stfc-review/SKILL.md`](.agents/skills/stfc-review/SKILL.md) automatically runs `scripts/stfc_update.py`, diffs against your previous snapshot, checks for drift against [STFC_PROGRESS.md](STFC_PROGRESS.md), and produces an ordered action plan.

## Build (C++17 / xmake)

```bash
xmake f -m release
xmake build stfctool
```

Optional standalone headless ingress listener (port `8270`):
```bash
xmake build ingress
./build/linux/x86_64/release/ingress
```

## CLI Shortcuts

```bash
# Auto-ingest newest Downloads export (or re-evaluate existing spocks_export.json)
python3 scripts/stfc_update.py

# Import from Wayland/X11 clipboard
python3 scripts/stfc_update.py --clipboard

# Refresh static game definitions from api.spocks.club
python3 scripts/stfc_update.py --refresh-game-data

# Import a specific JSON file via stfctool CLI
./build/linux/x86_64/release/stfctool import ~/Downloads/spocksclub-data-export_latest.json

# Print compact non-interactive dashboard summary
./build/linux/x86_64/release/stfctool --dump-dashboard
```

## Key Files

- [scripts/stfc_update.py](scripts/stfc_update.py) — Zero-dependency Python audit, snapshot archiver, diff engine, and `dashboard.json` / `STFC_PROGRESS.md` generator
- [STFC_PROGRESS.md](STFC_PROGRESS.md) — Living Ops progression checklist and Snapshot History table
- [.agents/skills/stfc-review/SKILL.md](.agents/skills/stfc-review/SKILL.md) — Antigravity (`agy`) workspace skill for automated STFC account reviews
- [src/main.cpp](src/main.cpp) & `src/tui/tab_*.h` — Redesigned 6-tab FTXUI TUI
- [src/data/ingress_server.cpp](src/data/ingress_server.cpp) — Null-safe local Community Mod ingress server (port `8270`)
- [community/community_patch_settings.toml](community/community_patch_settings.toml) — STFC Community Mod `v2.0.0` sync template (no secrets)
