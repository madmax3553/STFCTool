#pragma once
// ---------------------------------------------------------------------------
// Fleet & Mining Tab — G6 anchors, specialty catch-up, 6★ material triad
// ---------------------------------------------------------------------------

#include <algorithm>
#include <string>

#include "ftxui/component/event.hpp"
#include "ftxui/dom/elements.hpp"
#include "tui/dashboard_model.h"
#include "tui/ui_common.h"

namespace stfc {

using namespace ftxui;

struct FleetTabState {
    int selected = 0;
};

inline Color fleet_tag_color(const std::string& tag) {
    if (tag == "ANCHOR" || tag == "PUSH #1") return Color::Green;
    if (tag == "PUSH #2" || tag == "FINISH") return Color::Cyan;
    if (tag == "HOLD") return Color::Red;
    if (tag == "MINER") return Color::Yellow;
    return Color::GrayLight;
}

inline Element render_ship_row(const DashShip& s, bool selected) {
    std::string tier_s = "T" + std::to_string(s.tier) + "/" + std::to_string(s.max_tier);
    std::string lvl_s = "L" + std::to_string(s.level) + "/" + std::to_string(s.max_level);
    auto row = hbox({
        text(selected ? "> " : "  "),
        text(ui::pad(ui::trunc(s.name, 19), 20)) | bold,
        text(ui::pad(tier_s, 7)) | color(Color::Yellow),
        text(ui::pad(lvl_s, 7)) | dim,
        text(ui::pad(s.tag, 9)) | bold | color(fleet_tag_color(s.tag)),
        text(ui::pad(s.delta, 8)) | color(Color::Magenta),
        text(ui::trunc(s.note, 46)) | dim,
    });
    return selected ? (row | inverted) : row;
}

inline Element render_fleet_tab(const DashboardModel& dm, FleetTabState& st) {
    if (!dm.loaded) {
        return ui::panel("Fleet — No Snapshot Loaded", {text("  Press [u] to load dashboard.") | dim});
    }

    int total = static_cast<int>(dm.fleet_anchors.size() + dm.fleet_catchup.size() + dm.fleet_miners.size());
    if (total > 0) st.selected = std::clamp(st.selected, 0, total - 1);
    else st.selected = 0;

    Elements rows;
    int idx = 0;
    rows.push_back(text(" G6 Combat Anchors") | bold | color(Color::Cyan));
    for (const auto& s : dm.fleet_anchors) {
        rows.push_back(render_ship_row(s, idx++ == st.selected));
    }
    rows.push_back(text(" Active Specialty / Catch-Up  (" + std::to_string(dm.completed_ships_count) + " maxed parked)") | bold | color(Color::Cyan));
    for (const auto& s : dm.fleet_catchup) {
        rows.push_back(render_ship_row(s, idx++ == st.selected));
    }
    rows.push_back(text(" G6 Miners") | bold | color(Color::Cyan));
    for (const auto& s : dm.fleet_miners) {
        rows.push_back(render_ship_row(s, idx++ == st.selected));
    }

    // 6-star materials + ship parts panel
    Elements mat_rows;
    mat_rows.push_back(ui::tbl_header({
        {"  Material", 14}, {"Raw", 10}, {"Common", 10}, {"Uncommon", 10}, {"Rare", 9}, {"Mining / Refine Call", 22},
    }));
    for (const auto& m : dm.mat_triad) {
        Color sc = (m.status.find("BOTTLENECK") != std::string::npos || m.status.find("MINE") != std::string::npos)
            ? Color::Red : (m.status == "SURPLUS" ? Color::Green : Color::Yellow);
        mat_rows.push_back(hbox({
            text("  " + ui::pad(m.name, 12)) | bold,
            text(ui::pad(ui::fmt_num(m.raw), 10)),
            text(ui::pad(ui::fmt_num(m.common), 10)) | dim,
            text(ui::pad(ui::fmt_num(m.uncommon), 10)),
            text(ui::pad(ui::fmt_num(m.rare), 9)) | bold | color(sc),
            text(m.status) | bold | color(sc),
        }));
    }
    mat_rows.push_back(text(
        "  6* Parts: BB " + ui::fmt_num(dm.bb_unc) + "U/" + ui::fmt_num(dm.bb_rare) + "R  |  " +
        "Exp " + ui::fmt_num(dm.exp_unc) + "U/" + ui::fmt_num(dm.exp_rare) + "R  |  " +
        "Int " + ui::fmt_num(dm.int_unc) + "U/" + ui::fmt_num(dm.int_rare) + "R  |  " +
        "Surv " + ui::fmt_num(dm.surv_unc) + "U/" + ui::fmt_num(dm.surv_rare) + "R") | dim);

    return vbox({
        ui::panel("Fleet Roster (" + std::to_string(dm.total_ships) + " ships)", std::move(rows)) | flex,
        separator(),
        ui::panel("6-Star Materials & Ship Parts", std::move(mat_rows)),
    });
}

inline bool handle_fleet_input(Event event, FleetTabState& st, int total) {
    if (total <= 0) return false;
    if (event == Event::ArrowDown) { st.selected = std::min(st.selected + 1, total - 1); return true; }
    if (event == Event::ArrowUp) { st.selected = std::max(st.selected - 1, 0); return true; }
    if (event == Event::Home) { st.selected = 0; return true; }
    if (event == Event::End) { st.selected = total - 1; return true; }
    return false;
}

} // namespace stfc
