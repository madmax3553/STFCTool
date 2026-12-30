// ---------------------------------------------------------------------------
// STFCTool v1.0 — Data-Driven Mission Control TUI (FTXUI)
//
// 7 tabs:
//   [1] Overview   — Ops N+1 readiness, speedups, agy brief, interactive checklist
//   [2] Fleet      — G6 anchors, catch-up lanes, 6* Ore/Crystal/Gas balance
//   [3] Research   — Prime currencies, FC Skill Points, ranked Ops 51+/Primes
//   [4] Officers   — Ready promotions, close R5s, Forbidden/Chaos Tech
//   [5] Buildings  — Core stragglers, lagging specialty, FKR, snapshot history
//   [6] Advisor    — Live Antigravity (agy) strategy, drift alerts, and Q&A
//   [7] Events     — Optional live Events capture via local ingress ([s])
//
// Hotkeys:
//   u: pull newest ~/Downloads Spock's Club export & reload dashboard
//   c: import Spock's Club JSON from clipboard & reload dashboard
//   a: refresh live AI strategy via headless agy & reload TUI
//   /: ask agy a live question against current account data (opens Advisor tab)
//   R: refresh api.spocks.club game_data & reload dashboard
//   Space: toggle selected checklist item (Overview tab)
//   s: toggle local ingress server on port 8270 (live Events)
//   1-7 / Tab: switch tabs | j/k/h/l/g/G: navigate | ?: help | q: quit
// ---------------------------------------------------------------------------

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

#include "ftxui/component/component.hpp"
#include "ftxui/component/event.hpp"
#include "ftxui/component/screen_interactive.hpp"
#include "ftxui/dom/elements.hpp"

#include "data/api_client.h"
#include "data/ingress_server.h"
#include "data/models.h"

#include "tui/dashboard_model.h"
#include "tui/tab_advisor.h"
#include "tui/tab_events.h"
#include "tui/tab_fleet.h"
#include "tui/tab_history.h"
#include "tui/tab_officers.h"
#include "tui/tab_overview.h"
#include "tui/tab_research.h"
#include "tui/ui_common.h"

using namespace ftxui;
namespace fs = std::filesystem;

namespace stfc {

static std::string shell_quote(const std::string& s) {
    std::string out = "'";
    for (char ch : s) {
        if (ch == '\'') out += "'\\''";
        else out += ch;
    }
    out += "'";
    return out;
}

static int run_python_script(const std::string& script_path, const std::string& args, std::string& last_line_out) {
    std::string cmd = "python3 " + script_path + (args.empty() ? "" : (" " + args)) + " 2>&1";
    FILE* pipe = popen(cmd.c_str(), "r");
    if (!pipe) {
        last_line_out = "Failed to launch " + script_path;
        return -1;
    }
    char buf[512];
    std::string last_line;
    while (std::fgets(buf, sizeof(buf), pipe) != nullptr) {
        std::string line(buf);
        while (!line.empty() && (line.back() == '\n' || line.back() == '\r')) line.pop_back();
        if (!line.empty()) last_line = line;
    }
    int rc = pclose(pipe);
    last_line_out = last_line;
    return rc;
}

static int run_updater_script(const std::string& args, std::string& out) {
    return run_python_script("scripts/stfc_update.py", args, out);
}

static int run_advisor_script(const std::string& args, std::string& out) {
    return run_python_script("scripts/stfc_agy_advisor.py", args, out);
}

struct AppState {
    GameData game_data;
    PlayerData player_data;
    ApiClient api_client;
    IngressServer ingress_server;

    std::mutex dash_mutex;
    DashboardModel dashboard;
    AiStrategy ai_strategy;

    std::atomic<bool> data_loaded{false};
    std::atomic<bool> busy{false};
    bool show_help = false;

    std::mutex status_mutex;
    std::string status_message = "[u]pull  [c]clip  [a]agy strategy  [/]ask agy  [s]ingress  [?]help";

    OverviewTabState overview_state;
    FleetTabState fleet_state;
    ResearchTabState research_state;
    AdvisorTabState advisor_state;
    EventsTabState events_state;

    void set_status(const std::string& msg) {
        std::lock_guard<std::mutex> lk(status_mutex);
        status_message = msg;
    }

    std::string get_status() {
        std::lock_guard<std::mutex> lk(status_mutex);
        return status_message;
    }

    void reload_dashboard() {
        auto fresh = load_dashboard_model("data/player_data/dashboard.json");
        std::lock_guard<std::mutex> lk(dash_mutex);
        dashboard = std::move(fresh);
    }

    void reload_ai_strategy() {
        auto fresh = load_ai_strategy("data/player_data/ai_strategy.json");
        std::lock_guard<std::mutex> lk(dash_mutex);
        ai_strategy = std::move(fresh);
    }

    DashboardModel get_dashboard_copy() {
        std::lock_guard<std::mutex> lk(dash_mutex);
        return dashboard;
    }

    AiStrategy get_ai_strategy_copy() {
        std::lock_guard<std::mutex> lk(dash_mutex);
        return ai_strategy;
    }

    AppState() : api_client("data/game_data"), ingress_server("data/player_data", 8270) {
        api_client.set_cache_only(true);
        if (fs::exists("data/game_data/officers.json")) {
            api_client.fetch_all(game_data);
            data_loaded = !game_data.officers.empty();
        }
        player_data = ingress_server.get_player_data();
        if (data_loaded) {
            resolve_player_names(player_data, game_data);
        }
        reload_dashboard();
        reload_ai_strategy();
        if (dashboard.loaded) {
            set_status("Ops " + std::to_string(dashboard.ops_level) + " | " +
                       std::to_string(dashboard.total_ships) + " ships | " +
                       std::to_string(dashboard.ready_promote.size()) + " promos | [u]pull [a]agy [/]ask");
        } else {
            set_status("No dashboard.json yet — press [u] to ingest ~/Downloads or [c] for clipboard");
        }
    }
};

static Element render_help() {
    return vbox({
        text("STFC Tool v1.0 — Keyboard Reference") | bold | center,
        separator(),
        text("Navigation") | bold | color(Color::Cyan),
        text("  1-7 / Tab    Switch tabs (Overview, Fleet, Research, Officers, Buildings, Advisor, Events)"),
        text("  j/k          Up / Down in list"),
        text("  h/l          Switch pane (Research) / browse Q&A history (Advisor)"),
        text("  g/G          Jump to top / bottom"),
        separator(),
        text("Actions") | bold | color(Color::Cyan),
        text("  u            Pull newest ~/Downloads Spock's Club export & reload"),
        text("  c            Import Spock's Club JSON from clipboard & reload"),
        text("  a            Refresh AI strategy via headless agy & auto-reload TUI"),
        text("  /            Ask agy a live question against your account (Enter=send, Esc=cancel)"),
        text("  Space        Toggle checklist item done/undone (Overview tab)"),
        text("  R (Shift+R)  Refresh static game_data from api.spocks.club & reload"),
        text("  s            Toggle local ingress server on port 8270 (live Events)"),
        text("  f            Cycle filter (Events tab)"),
        text("  ?            Toggle this help"),
        text("  q            Quit"),
    }) | border;
}

static Element render_status_bar(AppState& state) {
    bool ing = state.ingress_server.is_running();
    return hbox({
        text(" STFCTool v1.0 ") | bold | color(Color::Cyan),
        separator(),
        text(ing ? " [8270 ON] " : " [8270 OFF] ") | (ing ? (bold | color(Color::Green)) : dim),
        separator(),
        text(" " + state.get_status() + " ") | flex,
        separator(),
        text(" [?]help [q]uit ") | dim,
    });
}

} // namespace stfc

int main(int argc, char** argv) {
    using namespace stfc;

    if (argc > 1) {
        std::string cmd = argv[1];
        if (cmd == "--update") {
            std::string out;
            int rc = run_updater_script("", out);
            std::cout << out << "\n";
            return rc == 0 ? 0 : 1;
        }
        if (cmd == "import" && argc > 2) {
            std::string out;
            int rc = run_updater_script("--file " + shell_quote(argv[2]), out);
            std::cout << out << "\n";
            return rc == 0 ? 0 : 1;
        }
        if (cmd == "--advisor") {
            std::string out;
            int rc = run_advisor_script("", out);
            std::cout << out << "\n";
            return rc == 0 ? 0 : 1;
        }
        if (cmd == "--ask" && argc > 2) {
            std::string out;
            int rc = run_advisor_script("--ask " + shell_quote(argv[2]), out);
            std::cout << out << "\n";
            return rc == 0 ? 0 : 1;
        }
        if (cmd == "--dump-dashboard") {
            auto dm = load_dashboard_model("data/player_data/dashboard.json");
            if (!dm.loaded) {
                std::cerr << "dashboard.json not found — run python3 scripts/stfc_update.py first\n";
                return 1;
            }
            auto ai = load_ai_strategy("data/player_data/ai_strategy.json");
            int done = 0;
            for (const auto& c : dm.checklist) if (c.done) done++;
            std::cout << "Ops " << dm.ops_level << " -> " << dm.target_ops
                      << " [" << dm.ops_verdict << "] | Synced: " << dm.synced_at << "\n"
                      << "Fleet: " << dm.total_ships << " ships (" << dm.fleet_anchors.size()
                      << " anchors, " << dm.fleet_catchup.size() << " catchup, "
                      << dm.fleet_miners.size() << " miners)\n"
                      << "Research: " << dm.top_primes.size() << " primes, "
                      << dm.top_ops_research.size() << " ops/specialty | "
                      << dm.fc_skill_points.size() << " FC SP balances\n"
                      << "Officers: " << dm.total_officers << " owned, " << dm.r5_epics
                      << " R5 Epics, " << dm.ready_promote.size() << " ready to promote\n"
                      << "Checklist: " << done << "/" << dm.checklist.size()
                      << " | History: " << dm.history.size() << " snapshot(s)\n";
            if (ai.has_strategy) {
                std::cout << "agy Strategy (" << ai.actions.size() << " actions, "
                          << ai.drift_alerts.size() << " drift alerts, "
                          << ai.qa_history.size() << " Q&A): " << ai.headline << "\n";
            } else {
                std::cout << "agy Strategy: not generated yet (run --advisor or press [a])\n";
            }
            return 0;
        }
    }

    auto state = std::make_shared<AppState>();
    int selected_tab = 0;
    const std::vector<std::string> tab_names = {
        "1:Overview", "2:Fleet", "3:Research", "4:Officers", "5:Buildings", "6:Advisor", "7:Events"
    };
    const int tab_count = static_cast<int>(tab_names.size());

    auto launch_update = [state](const std::string& args, const std::string& label) {
        if (state->busy.exchange(true)) return;
        state->set_status(label + "...");
        std::thread([state, args, label]() {
            std::string summary;
            int rc = run_updater_script(args, summary);
            state->reload_dashboard();
            if (rc == 0) {
                state->set_status(label + " OK: " + summary);
            } else {
                state->set_status(label + " FAILED: " + summary);
            }
            state->busy = false;
            auto screen = ScreenInteractive::Active();
            if (screen) screen->PostEvent(Event::Custom);
        }).detach();
    };

    auto launch_advisor = [state](const std::string& args, const std::string& label) {
        if (state->busy.exchange(true)) {
            state->set_status("Busy — wait for current background task to finish");
            return;
        }
        state->set_status(label + " (running headless agy)...");
        auto screen_start = ScreenInteractive::Active();
        if (screen_start) screen_start->PostEvent(Event::Custom);
        std::thread([state, args, label]() {
            std::string summary;
            int rc = run_advisor_script(args, summary);
            state->reload_ai_strategy();
            if (rc == 0) {
                state->set_status(summary);
            } else {
                state->set_status(label + " FAILED: " + summary);
            }
            state->busy = false;
            auto screen = ScreenInteractive::Active();
            if (screen) screen->PostEvent(Event::Custom);
        }).detach();
    };

    auto renderer = Renderer([&]() -> Element {
        auto dm = state->get_dashboard_copy();
        auto ai = state->get_ai_strategy_copy();

        Elements tabs;
        for (int i = 0; i < tab_count; ++i) {
            if (i == selected_tab) {
                tabs.push_back(text(" " + tab_names[i] + " ") | bold | inverted | color(Color::Cyan));
            } else {
                tabs.push_back(text(" " + tab_names[i] + " ") | dim);
            }
        }
        auto tab_bar = hbox({
            hbox(std::move(tabs)),
            filler(),
            text("[u]pull [a]agy [/]ask [s]sync ") | dim,
        });

        Element body;
        switch (selected_tab) {
            case 0: body = render_overview_tab(dm, ai, state->overview_state); break;
            case 1: body = render_fleet_tab(dm, state->fleet_state); break;
            case 2: body = render_research_tab(dm, state->research_state); break;
            case 3: body = render_officers_tab(dm); break;
            case 4: body = render_history_tab(dm); break;
            case 5: body = render_advisor_tab(dm, ai, state->advisor_state, state->busy.load()); break;
            case 6: body = render_events_tab(state->player_data, state->game_data, state->events_state); break;
            default: body = text(""); break;
        }

        auto layout = vbox({
            tab_bar,
            separator(),
            body | flex,
            separator(),
            render_status_bar(*state),
        });

        if (state->show_help) {
            return dbox({layout, render_help() | clear_under | center});
        }
        return layout;
    });

    auto main_component = CatchEvent(renderer, [&](Event event) {
        if (event == Event::Custom) {
            state->player_data = state->ingress_server.get_player_data();
            if (state->data_loaded) {
                resolve_player_names(state->player_data, state->game_data);
            }
            return false;
        }

        // Advisor live Q&A prompt input mode captures all keyboard input
        if (selected_tab == 5 && state->advisor_state.input_mode) {
            if (event == Event::Escape) {
                state->advisor_state.input_mode = false;
                state->set_status("Cancelled agy question");
                return true;
            }
            if (event == Event::Return) {
                std::string q = state->advisor_state.input_buf;
                state->advisor_state.input_buf.clear();
                state->advisor_state.input_mode = false;
                state->advisor_state.qa_index = -1;
                if (!q.empty()) {
                    launch_advisor("--ask " + shell_quote(q), "Ask agy");
                }
                return true;
            }
            if (event == Event::Backspace) {
                if (!state->advisor_state.input_buf.empty()) {
                    state->advisor_state.input_buf.pop_back();
                }
                return true;
            }
            if (event.is_character()) {
                const std::string& ch = event.character();
                if (!ch.empty() && static_cast<unsigned char>(ch[0]) >= 32) {
                    state->advisor_state.input_buf += ch;
                }
                return true;
            }
            return true;
        }

        if (event == Event::Character('q')) {
            if (state->show_help) {
                state->show_help = false;
                return true;
            }
            auto screen = ScreenInteractive::Active();
            if (screen) screen->Exit();
            return true;
        }
        if (event == Event::Character('?')) {
            state->show_help = !state->show_help;
            return true;
        }
        if (state->show_help) {
            state->show_help = false;
            return true;
        }

        // Tab switching
        for (int i = 0; i < tab_count; ++i) {
            if (event == Event::Character(static_cast<char>('1' + i))) {
                selected_tab = i;
                return true;
            }
        }
        if (event == Event::Tab) {
            selected_tab = (selected_tab + 1) % tab_count;
            return true;
        }
        if (event == Event::TabReverse) {
            selected_tab = (selected_tab - 1 + tab_count) % tab_count;
            return true;
        }

        // Pull newest export from ~/Downloads
        if (event == Event::Character('u')) {
            launch_update("", "Pull export");
            return true;
        }
        // Import from clipboard
        if (event == Event::Character('c')) {
            launch_update("--clipboard", "Clipboard import");
            return true;
        }
        // Refresh AI strategy via headless agy
        if (event == Event::Character('a')) {
            launch_advisor("", "Refresh agy strategy");
            return true;
        }
        // Ask agy a live question (opens Advisor tab input bar)
        if (event == Event::Character('/')) {
            selected_tab = 5;
            state->advisor_state.input_mode = true;
            state->advisor_state.input_buf.clear();
            state->set_status("Type question for agy, then press Enter (Esc to cancel)");
            return true;
        }
        // Refresh static game_data from api.spocks.club
        if (event == Event::Character('R')) {
            launch_update("--refresh-game-data", "Refresh game_data");
            return true;
        }
        // Toggle local ingress server (port 8270) for live Events
        if (event == Event::Character('s')) {
            if (state->ingress_server.is_running()) {
                state->ingress_server.stop();
                state->set_status("Local ingress (8270) stopped");
            } else {
                state->ingress_server.set_data_callback([state](const std::string& data_type) {
                    state->set_status("Ingress received: " + data_type);
                    auto screen = ScreenInteractive::Active();
                    if (screen) screen->PostEvent(Event::Custom);
                });
                state->ingress_server.start();
                state->set_status("Local ingress listening on port " + std::to_string(state->ingress_server.port()));
            }
            return true;
        }

        // Space toggles selected checklist task on Overview tab
        if (selected_tab == 0 && event == Event::Character(' ')) {
            auto dm = state->get_dashboard_copy();
            int n = static_cast<int>(dm.checklist.size());
            if (n > 0) {
                int idx = std::clamp(state->overview_state.selected, 0, n - 1);
                launch_update("--toggle-task " + shell_quote(dm.checklist[idx].id), "Toggle task");
            }
            return true;
        }

        // Vim navigation mapping
        Event mapped = event;
        if (event == Event::Character('j')) mapped = Event::ArrowDown;
        else if (event == Event::Character('k')) mapped = Event::ArrowUp;
        else if (event == Event::Character('h')) mapped = Event::ArrowLeft;
        else if (event == Event::Character('l')) mapped = Event::ArrowRight;
        else if (event == Event::Character('g')) mapped = Event::Home;
        else if (event == Event::Character('G')) mapped = Event::End;

        auto dm = state->get_dashboard_copy();
        auto ai = state->get_ai_strategy_copy();
        switch (selected_tab) {
            case 0:
                return handle_overview_input(mapped, state->overview_state, static_cast<int>(dm.checklist.size()));
            case 1:
                return handle_fleet_input(mapped, state->fleet_state,
                    static_cast<int>(dm.fleet_anchors.size() + dm.fleet_catchup.size() + dm.fleet_miners.size()));
            case 2:
                return handle_research_input(mapped, state->research_state, dm);
            case 5:
                return handle_advisor_input(mapped, state->advisor_state,
                    static_cast<int>(ai.actions.size()), static_cast<int>(ai.qa_history.size()));
            case 6:
                return handle_events_input(event == Event::Character('f') ? event : mapped,
                                           state->events_state, static_cast<int>(state->player_data.events.size()));
            default:
                return false;
        }
    });

    auto screen = ScreenInteractive::Fullscreen();
    screen.Loop(main_component);
    state->ingress_server.stop();
    return 0;
}
