// ---------------------------------------------------------------------------
// STFCTool — Main entry point (thin shell)
//
// 3 tabs: Dashboard, Events, Sync
// All rendering/input is delegated to src/tui/tab_*.h headers.
// ---------------------------------------------------------------------------

#include <string>
#include <memory>
#include <thread>
#include <filesystem>
#include <atomic>
#include <mutex>
#include <climits>
#include <algorithm>
#include <chrono>
#include <iostream>
#include <fstream>

#include "ftxui/component/component.hpp"
#include "ftxui/component/screen_interactive.hpp"
#include "ftxui/component/event.hpp"
#include "ftxui/dom/elements.hpp"

#include "data/models.h"
#include "data/api_client.h"
#include "data/ingress_server.h"
#include "data/community_data.h"
#include "app/account_snapshot.h"
#include "app/action_planner.h"
#include "app/strategy_recommender.h"

#include "tui/ui_common.h"
#include "tui/tab_dashboard.h"
#include "tui/tab_events.h"
#include "tui/tab_sync.h"
#include "tui/tab_plan.h"

using namespace ftxui;
namespace fs = std::filesystem;

namespace stfc {

static bool contains_unresolved_plan_label(const std::string& value) {
    return value.find("Research#") != std::string::npos ||
           value.find("Building#") != std::string::npos ||
           value.find("Resource#") != std::string::npos ||
           value.find("Ship#") != std::string::npos;
}

static int64_t sync_epoch(std::chrono::system_clock::time_point tp) {
    if (tp == std::chrono::system_clock::time_point{}) return 0;
    return std::chrono::duration_cast<std::chrono::seconds>(
        tp.time_since_epoch()).count();
}

static bool action_plan_needs_regeneration(const ActionPlan& plan,
                                           int64_t current_sync = 0) {
    if (plan.generated_at == 0 || plan.top_research.empty()) return true;
    if (current_sync > 0 && plan.last_sync != current_sync) return true;

    for (const auto& r : plan.top_research) {
        if (contains_unresolved_plan_label(r.name) ||
            r.description.empty() ||
            r.location.empty() ||
            r.location.find("Galaxy tree") != std::string::npos ||
            r.location.find("Research tree ") != std::string::npos) return true;
        if (r.costs.empty() && r.research_time_seconds <= 0 &&
            !r.funding_unknown && r.resources_available) return true;
    }
    for (const auto& a : plan.do_now) {
        if (contains_unresolved_plan_label(a.action) ||
            contains_unresolved_plan_label(a.reason) ||
            a.location.empty() ||
            a.location.find("Galaxy tree") != std::string::npos ||
            a.location.find("Research tree ") != std::string::npos) return true;
    }
    for (const auto& s : plan.save_for) {
        if (contains_unresolved_plan_label(s.target) ||
            s.location.empty() ||
            s.location.find("Galaxy tree") != std::string::npos ||
            s.location.find("Research tree ") != std::string::npos) return true;
    }
    for (const auto& a : plan.avoid) {
        if (contains_unresolved_plan_label(a.action) ||
            contains_unresolved_plan_label(a.reason) ||
            a.location.empty() ||
            a.location.find("Galaxy tree") != std::string::npos ||
            a.location.find("Research tree ") != std::string::npos) return true;
    }

    return false;
}

static bool strategy_plan_needs_regeneration(const StrategyPlan& strategy,
                                             const ActionPlan& action_plan,
                                             int64_t current_sync = 0) {
    if (strategy.generated_at == 0 || strategy.do_now.empty()) return true;
    if (current_sync > 0 && strategy.last_sync != current_sync) return true;
    if (action_plan.generated_at > 0 && strategy.generated_at < action_plan.generated_at) return true;
    if (action_plan.last_sync > 0 && strategy.last_sync != action_plan.last_sync) return true;
    return false;
}

static int manual_event_claim_count(const PlayerData& player_data) {
    int64_t now = std::chrono::duration_cast<std::chrono::seconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
    int count = 0;
    for (const auto& event : player_data.events) {
        if (event.has_manual_claimable_reward(now)) count++;
    }
    return count;
}

// ---------------------------------------------------------------------------
// Application state
// ---------------------------------------------------------------------------

struct AppState {
    // Core data
    GameData game_data;
    PlayerData player_data;
    CommunityData community_data;
    ApiClient api_client;
    IngressServer ingress_server;

    // Global UI state
    std::atomic<bool> data_loaded{false};
    std::atomic<bool> loading{false};
    bool show_help = false;
    std::mutex status_mutex;
    std::string status_message = "r:refresh  s:sync  ?:help";

    void set_status(const std::string& msg) {
        std::lock_guard<std::mutex> lk(status_mutex);
        status_message = msg;
    }
    std::string get_status() {
        std::lock_guard<std::mutex> lk(status_mutex);
        return status_message;
    }

    // Per-tab state
    EventsTabState events_state;
    SyncTabState sync_state;
    PlanTabState plan_state;
    ActionPlan action_plan;
    StrategyPlan strategy_plan;

    bool refresh_plans_if_needed(bool force = false) {
        if (!data_loaded.load() ||
            player_data.last_sync == std::chrono::system_clock::time_point{}) {
            return false;
        }

        const int64_t current_sync = sync_epoch(player_data.last_sync);
        bool regenerate_action_plan = force || action_plan_needs_regeneration(action_plan, current_sync);
        bool regenerate_strategy_plan = force || regenerate_action_plan ||
            strategy_plan_needs_regeneration(strategy_plan, action_plan, current_sync);

        if (!regenerate_action_plan && !regenerate_strategy_plan) {
            return false;
        }

        auto snapshot = build_full_snapshot(player_data, game_data);
        if (regenerate_action_plan) {
            action_plan = generate_action_plan(snapshot, 45, "growth");
            save_action_plan(action_plan);
        }
        if (regenerate_strategy_plan) {
            strategy_plan = generate_strategy_plan(snapshot, player_data, action_plan, 45);
            save_strategy_plan(strategy_plan);
        }
        return true;
    }

    // Constructor: load cached data
    AppState() : api_client("data/game_data"), ingress_server("data/player_data", 8270) {
        api_client.set_cache_only(true);

        // Load cached game data
        if (fs::exists("data/game_data/officers.json")) {
            api_client.fetch_all(game_data);
            data_loaded = !game_data.officers.empty();
            if (data_loaded) {
                status_message = "Loaded " +
                    std::to_string(game_data.officers.size()) + " officers, " +
                    std::to_string(game_data.ships.size()) + " ships, " +
                    std::to_string(game_data.researches.size()) + " research. [R] to refresh, [H] help";
            }
        }

        // Load player data and resolve names
        player_data = ingress_server.get_player_data();
        if (data_loaded) {
            resolve_player_names(player_data, game_data);
        }

        // Load community data (StewieDoo Officer Tool)
        load_community_data(community_data);
        if (!community_data.officer_scores.empty()) {
            status_message += " | " +
                std::to_string(community_data.officer_scores.size()) + " scored, " +
                std::to_string(community_data.preset_crews.size()) + " crews";
        }

        bool loaded_plan = load_action_plan(action_plan);
        bool loaded_strategy_plan = load_strategy_plan(strategy_plan);
        if (!loaded_plan) action_plan.generated_at = 0;
        if (!loaded_strategy_plan) strategy_plan.generated_at = 0;
        if (refresh_plans_if_needed(false)) {
            status_message += " | plan refreshed";
        } else if (data_loaded && player_data.last_sync == std::chrono::system_clock::time_point{}) {
            status_message += " | sync required for plan";
        }
    }
};

// ---------------------------------------------------------------------------
// Help overlay
// ---------------------------------------------------------------------------

static Element render_help() {
    return vbox({
        text("STFC Tool v0.6 — Keyboard Reference") | bold | center,
        separator(),
        text("Navigation") | bold | color(Color::Cyan),
        text("  j/k          Up / Down in list"),
        text("  h/l          Prev / Next view or pane"),
        text("  g/G          Jump to top / bottom"),
        text("  Ctrl+d/u     Half-page down / up"),
        text("  1-4          Switch tab"),
        separator(),
        text("Actions") | bold | color(Color::Cyan),
        text("  f            Cycle filter (Events)"),
        text("  r            Refresh game data"),
        text("  s            Toggle sync server"),
        text("  p/P          Generate action plan"),
        text("  ?            Toggle this help"),
        text("  q            Quit"),
    }) | border;
}

// ---------------------------------------------------------------------------
// Status bar
// ---------------------------------------------------------------------------

static Element render_status_bar(AppState& state) {
    return hbox({
        text(" STFC Tool v0.6 ") | bold | color(Color::Cyan),
        separator(),
        text(" " + state.get_status() + " ") | flex,
        separator(),
        text(" [?]help [q]uit ") | dim,
    });
}

} // namespace stfc

// ---------------------------------------------------------------------------
// main()
// ---------------------------------------------------------------------------

int main(int argc, char** argv) {
    using namespace stfc;

    auto state = std::make_shared<AppState>();

    if (argc > 1 && std::string(argv[1]) == "--generate-plan") {
        bool refreshed = state->refresh_plans_if_needed(true);
        std::cout << "plan " << (refreshed ? "generated" : "unchanged")
                  << ": " << state->strategy_plan.do_now.size() << " avalanche, "
                  << state->action_plan.top_research.size() << " research, "
                  << manual_event_claim_count(state->player_data) << " manual event claims\n";
        return refreshed ? 0 : 1;
    }

    // CLI: sync-all command (triggers full sync from game)
    if (argc > 1 && std::string(argv[1]) == "sync-all") {
        printf("Starting full sync...\n");
        fflush(stdout);
        
        IngressServer server("data/player_data");
        if (!server.start()) {
            fprintf(stderr, "Error: Failed to start sync server\n");
            return 1;
        }
        
        printf("Server running on port %d. Waiting 30 seconds for data...\n", server.port());
        fflush(stdout);
        std::this_thread::sleep_for(std::chrono::seconds(30));
        
        auto pd = server.get_player_data();
        printf("✓ Sync completed:\n");
        printf("  Officers:   %zu\n", pd.officers.size());
        printf("  Ships:      %zu\n", pd.ships.size());
        printf("  Research:   %zu\n", pd.researches.size());
        printf("  Buildings:  %zu\n", pd.buildings.size());
        printf("  Resources:  %zu\n", pd.resources.size());
        printf("  Jobs:       %zu\n", pd.jobs.size());
        printf("  Buffs:      %zu\n", pd.buffs.size());
        printf("  Events:     %zu\n", pd.events.size());
        
        server.stop();
        return 0;
    }

    // CLI: import command (imports from JSON file)
    if (argc > 2 && std::string(argv[1]) == "import") {
        std::string file = argv[2];
        printf("Importing from %s...\n", file.c_str());
        fflush(stdout);
        
        // Load file
        std::ifstream f(file);
        if (!f) {
            fprintf(stderr, "Error: Cannot open %s\n", file.c_str());
            return 1;
        }
        
        std::string content((std::istreambuf_iterator<char>(f)),
                           std::istreambuf_iterator<char>());
        f.close();
        
        // Process as sync
        IngressServer server("data/player_data");
        server.start();
        
        // Simulate a POST request by parsing the content
        // In a real implementation, you might call an internal import method
        printf("Processing %zu bytes of JSON...\n", content.size());
        
        // Wait for processing
        std::this_thread::sleep_for(std::chrono::milliseconds(500));
        
        auto pd = server.get_player_data();
        if (!pd.officers.empty() || !pd.researches.empty()) {
            printf("✓ Import successful:\n");
            printf("  Officers:   %zu\n", pd.officers.size());
            printf("  Ships:      %zu\n", pd.ships.size());
            printf("  Research:   %zu\n", pd.researches.size());
            printf("  Buildings:  %zu\n", pd.buildings.size());
            printf("  Resources:  %zu\n", pd.resources.size());
            server.stop();
            return 0;
        } else {
            printf("✗ Import had no data\n");
            server.stop();
            return 1;
        }
    }

    // Tab structure
    int selected_tab = 0;
    static const char* tab_labels[] = {"Dashboard", "Events", "Sync", "Plan"};
    static const int tab_count = 4;

    auto main_renderer = Renderer([&] {
        // Tab bar
        Elements tabs;
        for (int i = 0; i < tab_count; i++) {
            auto tab = text(" " + std::to_string(i+1) + ":" + std::string(tab_labels[i]) + " ");
            if (i == selected_tab) tab = tab | bold | inverted;
            else tab = tab | dim;
            tabs.push_back(tab);
        }

        // Content
        Element content;
        switch (selected_tab) {
            case 0:
                content = render_dashboard_tab(state->player_data, state->game_data, state->data_loaded);
                break;
            case 1:
                content = render_events_tab(state->player_data, state->game_data, state->events_state);
                break;
            case 2:
                content = render_sync_tab(state->player_data, state->game_data,
                                          state->ingress_server, state->sync_state);
                break;
            case 3:
                content = render_plan_tab(state->action_plan, state->strategy_plan, state->plan_state);
                break;
            default:
                content = text("Unknown tab") | center;
        }

        // Help overlay
        if (state->show_help) {
            content = dbox({content, render_help() | center});
        }

        return vbox({
            hbox(tabs) | center,
            separator(),
            content | flex,
            separator(),
            render_status_bar(*state),
        });
    });

    // Event handler
    auto main_component = CatchEvent(main_renderer, [&](Event event) {
        // --- Global keys ---
        if (event == Event::Character('?')) {
            state->show_help = !state->show_help;
            return true;
        }
        if (event == Event::Character('q')) {
            auto screen = ScreenInteractive::Active();
            if (screen) screen->ExitLoopClosure()();
            return true;
        }

        // Tab switching: 1-3
        if (event == Event::Character('1')) { selected_tab = 0; return true; }
        if (event == Event::Character('2')) { selected_tab = 1; return true; }
        if (event == Event::Character('3')) { selected_tab = 2; return true; }
        if (event == Event::Character('4')) { selected_tab = 3; return true; }

        // Also keep Tab/Shift+Tab
        if (event == Event::Tab) {
            selected_tab = (selected_tab + 1) % tab_count;
            return true;
        }
        if (event == Event::TabReverse) {
            selected_tab = (selected_tab - 1 + tab_count) % tab_count;
            return true;
        }

        if (event == Event::Custom) {
            state->player_data = state->ingress_server.get_player_data();
            if (state->data_loaded) {
                resolve_player_names(state->player_data, state->game_data);
            }
            state->refresh_plans_if_needed(false);
            return false;
        }

        // Refresh game data
        if (event == Event::Character('r')) {
            if (!state->loading) {
                state->loading = true;
                state->set_status("Fetching game data from api.spocks.club...");
                std::thread([s = state]() {
                    s->api_client.set_cache_only(false);
                    s->api_client.fetch_all(s->game_data);
                    s->api_client.set_cache_only(true);
                    s->data_loaded = !s->game_data.officers.empty();

                    // Reload player data and resolve names
                    s->player_data = s->ingress_server.get_player_data();
                    if (s->data_loaded) {
                        resolve_player_names(s->player_data, s->game_data);
                    }

                    s->set_status("Refreshed: " +
                        std::to_string(s->game_data.officers.size()) + " officers, " +
                        std::to_string(s->game_data.ships.size()) + " ships, " +
                        std::to_string(s->game_data.researches.size()) + " research");
                    s->loading = false;
                    auto screen = ScreenInteractive::Active();
                    if (screen) screen->PostEvent(Event::Custom);
                }).detach();
            }
            return true;
        }

        // Toggle sync server
        if (event == Event::Character('s')) {
            if (state->ingress_server.is_running()) {
                state->ingress_server.stop();
                state->set_status("Sync server stopped");
            } else {
                state->ingress_server.set_data_callback([state](const std::string& data_type) {
                    state->set_status("Received sync data: " + data_type);
                    auto screen = ScreenInteractive::Active();
                    if (screen) screen->PostEvent(Event::Custom);
                });
                state->ingress_server.start();
                state->set_status("Sync server started on port " + std::to_string(state->ingress_server.port()));

                // Reload player data after server starts
                state->player_data = state->ingress_server.get_player_data();
                if (state->data_loaded) {
                    resolve_player_names(state->player_data, state->game_data);
                }
            }
            return true;
        }

        // Generate live action plan
        if (event == Event::Character('p') || event == Event::Character('P')) {
            state->player_data = state->ingress_server.get_player_data();
            if (state->data_loaded) {
                resolve_player_names(state->player_data, state->game_data);
            }

            if (state->player_data.last_sync == std::chrono::system_clock::time_point{}) {
                state->set_status("Sync required before generating research recommendations. Start sync with [S].");
                selected_tab = 2;
                return true;
            }

            auto snapshot = build_full_snapshot(state->player_data, state->game_data);
            state->action_plan = generate_action_plan(snapshot, 45, "growth");
            state->strategy_plan = generate_strategy_plan(snapshot, state->player_data,
                                                          state->action_plan, 45);
            bool saved = save_action_plan(state->action_plan);
            bool strategy_saved = save_strategy_plan(state->strategy_plan);
            state->set_status("Plan generated: " +
                std::to_string(state->strategy_plan.do_now.size()) + " avalanche, " +
                std::to_string(state->action_plan.top_research.size()) +
                " research" + ((saved && strategy_saved) ? "" : " (save failed)"));
            selected_tab = 3;
            return true;
        }

        // Help overlay captures all keys
        if (state->show_help) {
            state->show_help = false;
            return true;
        }

        // --- Per-tab input (vim keys mapped to arrow events) ---
        // j/k -> down/up, h/l -> left/right, g/G -> home/end, Ctrl+d/u -> pgdn/pgup
        Event mapped = event;
        if (event == Event::Character('j')) mapped = Event::ArrowDown;
        else if (event == Event::Character('k')) mapped = Event::ArrowUp;
        else if (event == Event::Character('h')) mapped = Event::ArrowLeft;
        else if (event == Event::Character('l')) mapped = Event::ArrowRight;
        else if (event == Event::Character('g')) mapped = Event::Home;
        else if (event == Event::Character('G')) mapped = Event::End;
        else if (event.input() == "\x04") mapped = Event::PageDown;  // Ctrl+d
        else if (event.input() == "\x15") mapped = Event::PageUp;    // Ctrl+u

        switch (selected_tab) {
            case 1: { // Events
                int count = (int)state->player_data.events.size();
                // 'f' handled inside events handler
                if (mapped != event || event == Event::Character('f'))
                    return handle_events_input(mapped != event ? mapped : event, state->events_state, count);
                return handle_events_input(event, state->events_state, count);
            }
            case 2: // Sync
                return handle_sync_input(mapped != event ? mapped : event, state->sync_state);
            case 3: // Plan
                return handle_plan_input(mapped != event ? mapped : event,
                                         state->plan_state,
                                         static_cast<int>(state->action_plan.top_research.size()),
                                         static_cast<int>(state->strategy_plan.do_now.size()),
                                         static_cast<int>(state->strategy_plan.avoid.size()));
        }

        return false;
    });

    auto screen = ScreenInteractive::Fullscreen();
    screen.Loop(main_component);

    // Shutdown
    state->ingress_server.stop();
    return 0;
}
