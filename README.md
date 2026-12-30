# STFCTool

Data-driven Mission Control TUI (C++17 / FTXUI) and automated progress audit toolkit for **Star Trek Fleet Command (STFC)**, powered by one-click **Spock’s Club (`next.spocks.club`)** JSON exports plus optional live local ingress for Events.

## Quick Workflow (One-Click Sync → TUI + `agy` Review)

1. **Sync game → Spock’s Club Beta:** Configure STFC Community Mod `v2.0.0` with `[sync.targets.spocksclub-next]` (template in [community/community_patch_settings.toml](community/community_patch_settings.toml); keep your real token in gitignored `community/community_patch_settings.local.toml` or your STFC game folder).
2. **Export snapshot (1 click):** Open `https://next.spocks.club/syncing/` → **Export Data → JSON → Download** (or **Copy to Clipboard**).
3. **Update dashboard & launch TUI:**
   ```bash
   # Pull newest ~/Downloads/spocksclub-data-export_*.json -> updates dashboard.json & STFC_PROGRESS.md
   python3 scripts/stfc_update.py

   # Launch redesigned 7-tab FTXUI Mission Control
   ./build/linux/x86_64/release/stfctool
   ```
   Inside the TUI:
   - **`1`–`7` / `Tab`**: Switch tabs (**Overview**, **Fleet**, **Research**, **Officers**, **Buildings & History**, **Advisor**, **Events**)
   - **`u`**: Auto-pull newest `~/Downloads/spocksclub-data-export_*.json` and reload live
   - **`c`**: Import Spock’s Club JSON directly from clipboard (`wl-paste`/`xclip`) and reload live
   - **`a`**: Run headless `agy` in the background against live `dashboard.json` + prior strategy, write `ai_strategy.json`, and auto-reload TUI
   - **`/`**: Jump to **Advisor** tab and ask `agy` an ad-hoc question against your live account data (`Enter` to send, `Esc` to cancel; `h`/`l` browse Q&A history)
   - **`Space`**: Toggle selected checklist item on Overview tab
   - **`R` (Shift+R)**: Refresh static `data/game_data/` from `api.spocks.club` and reload
   - **`s`**: Toggle optional local ingress server on port `8270` (for live Events capture)
   - **`j`/`k`/`h`/`l`/`g`/`G`**: Vim navigation | **`?`**: Help | **`q`**: Quit

4. **AI Strategic Review (`agy`):**
   - **Hands-off inside the TUI:** Press **`a`** from any tab to inject your current `dashboard.json` + previous strategy into headless `agy --output-format json --json-schema scripts/strategy_schema.json`, updating the **Overview** brief and **[6] Advisor** tab automatically. Press **`/`** from any tab to ask ad-hoc questions grounded in your live snapshot.
   - **Interactive chat review:** Open `agy` in this workspace and say **"review my stfc"** — the workspace skill [`.agents/skills/stfc-review/SKILL.md`](.agents/skills/stfc-review/SKILL.md) runs `scripts/stfc_update.py`, diffs against your previous snapshot, checks for drift against [STFC_PROGRESS.md](STFC_PROGRESS.md), and produces an ordered action plan.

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

# Refresh AI strategy or ask an ad-hoc question via headless agy
./build/linux/x86_64/release/stfctool --advisor
./build/linux/x86_64/release/stfctool --ask "What should I prioritize on the next Ship Upgrade SLB?"

# Print compact non-interactive dashboard + agy strategy summary
./build/linux/x86_64/release/stfctool --dump-dashboard
```

## Key Files

- [scripts/stfc_update.py](scripts/stfc_update.py) — Zero-dependency Python audit, snapshot archiver, diff engine, and `dashboard.json` / `STFC_PROGRESS.md` generator
- [scripts/stfc_agy_advisor.py](scripts/stfc_agy_advisor.py) & [scripts/strategy_schema.json](scripts/strategy_schema.json) — Headless `agy` strategy & live Q&A bridge generating schema-validated `data/player_data/ai_strategy.json`
- [STFC_PROGRESS.md](STFC_PROGRESS.md) — Living Ops progression checklist and Snapshot History table
- [.agents/skills/stfc-review/SKILL.md](.agents/skills/stfc-review/SKILL.md) — Antigravity (`agy`) workspace skill for automated STFC account reviews
- [src/main.cpp](src/main.cpp) & `src/tui/tab_*.h` — Redesigned 7-tab FTXUI TUI (including [src/tui/tab_advisor.h](src/tui/tab_advisor.h))
- [src/data/ingress_server.cpp](src/data/ingress_server.cpp) — Null-safe local Community Mod ingress server (port `8270`)
- [community/community_patch_settings.toml](community/community_patch_settings.toml) — STFC Community Mod `v2.0.0` sync template (no secrets)
