#pragma once
// ---------------------------------------------------------------------------
// Research & Primes Tab — Prime currencies, FC SP, ranked Ops 61+/Prime nodes
// ---------------------------------------------------------------------------

#include <algorithm>
#include <cstdio>
#include <string>

#include "ftxui/component/event.hpp"
#include "ftxui/dom/elements.hpp"
#include "tui/dashboard_model.h"
#include "tui/ui_common.h"

namespace stfc {

using namespace ftxui;

struct ResearchTabState {
    int pane = 0;      // 0 = Primes, 1 = Ops/Specialty Research
    int selected = 0;
};

inline Element render_research_tab(const DashboardModel& dm, ResearchTabState& st) {
    if (!dm.loaded) {
        return ui::panel("Research — No Snapshot Loaded", {text("  Press [u] to load dashboard.") | dim});
    }

    // Top banner: Prime Currencies (left) + FC Skill Points (right)
    Elements left_cur, right_fc;
    for (size_t i = 0; i < dm.prime_currencies.size() && i < 6; ++i) {
        const auto& c = dm.prime_currencies[i];
        left_cur.push_back(hbox({
            text("  " + ui::pad(ui::trunc(c.name, 26), 27)),
            text(ui::pad(ui::fmt_num(c.amount), 8)) | bold | color(c.amount >= 1000 ? Color::Green : Color::Yellow),
        }));
    }
    for (size_t i = 0; i < dm.fc_skill_points.size() && i < 6; ++i) {
        const auto& c = dm.fc_skill_points[i];
        right_fc.push_back(hbox({
            text("  " + ui::pad(ui::trunc(c.name, 24), 25)),
            text(ui::pad(ui::fmt_num(c.amount), 8)) | bold | color(Color::Cyan),
        }));
    }
    auto top_split = hbox({
        ui::panel("Prime & Special Currencies", std::move(left_cur)) | flex,
        separator(),
        ui::panel("Unspent FC Skill Points (Do Fleet Readiness 1st!)", std::move(right_fc)) | flex,
    });

    const auto& list = (st.pane == 0) ? dm.top_primes : dm.top_ops_research;
    int n = static_cast<int>(list.size());
    if (n > 0) st.selected = std::clamp(st.selected, 0, n - 1);
    else st.selected = 0;

    std::string p0 = (st.pane == 0 ? "[Primes (" : " Primes (") + std::to_string(dm.top_primes.size()) + (st.pane == 0 ? ")]" : ") ");
    std::string p1 = (st.pane == 1 ? "[Ops 51+/Specialty (" : " Ops 51+/Specialty (") + std::to_string(dm.top_ops_research.size()) + (st.pane == 1 ? ")]" : ") ");

    Elements rows;
    rows.push_back(hbox({
        text("  " + p0) | (st.pane == 0 ? (bold | color(Color::Cyan)) : dim),
        text("   "),
        text(p1) | (st.pane == 1 ? (bold | color(Color::Cyan)) : dim),
        filler(),
        text("[h/l] switch  [j/k] scroll ") | dim,
    }));
    rows.push_back(ui::tbl_header({
        {"  Research", 40}, {"Lvl", 8}, {"Ops", 5}, {"Base", 8}, {"Cost", 36},
    }));

    int start = std::max(0, st.selected - 5);
    int end = std::min(n, start + 10);
    for (int i = start; i < end; ++i) {
        const auto& r = list[i];
        bool sel = (i == st.selected);
        char dbuf[16];
        std::snprintf(dbuf, sizeof(dbuf), "%.1fd", r.days);
        std::string lv = "L" + std::to_string(r.next_level) + "/" + std::to_string(r.max_level);
        auto line = hbox({
            text(sel ? "> " : "  "),
            text(ui::pad(ui::trunc(r.name, 37), 38)) | bold,
            text(ui::pad(lv, 8)) | color(Color::Yellow),
            text(ui::pad(std::to_string(r.unlock_ops), 5)) | dim,
            text(ui::pad(dbuf, 8)) | color(Color::Cyan),
            text(ui::trunc(r.cost, 44)) | dim,
        });
        if (sel) line = line | inverted;
        rows.push_back(std::move(line));
    }

    Element detail = text("  No affordable nodes in this bucket.") | dim;
    if (n > 0) {
        const auto& cur = list[st.selected];
        detail = vbox({
            hbox({text("  Effect: ") | bold | color(Color::Cyan), text(cur.desc)}),
            hbox({text("  Cost:   ") | bold | color(Color::Cyan), text(cur.cost) | dim}),
        });
    }

    return vbox({
        top_split,
        separator(),
        ui::panel("Ranked Affordable Research (Filtered — No G3/G4/Ops25 Clutter)", std::move(rows)) | flex,
        separator(),
        detail,
    });
}

inline bool handle_research_input(Event event, ResearchTabState& st, const DashboardModel& dm) {
    if (event == Event::ArrowLeft || event == Event::ArrowRight) {
        st.pane = 1 - st.pane;
        st.selected = 0;
        return true;
    }
    int n = static_cast<int>((st.pane == 0) ? dm.top_primes.size() : dm.top_ops_research.size());
    if (n <= 0) return false;
    if (event == Event::ArrowDown) { st.selected = std::min(st.selected + 1, n - 1); return true; }
    if (event == Event::ArrowUp) { st.selected = std::max(st.selected - 1, 0); return true; }
    if (event == Event::Home) { st.selected = 0; return true; }
    if (event == Event::End) { st.selected = n - 1; return true; }
    return false;
}

} // namespace stfc
