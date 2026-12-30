#pragma once
// ---------------------------------------------------------------------------
// Overview Tab — Ops N+1 readiness, speedups, interactive checklist, deltas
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

struct OverviewTabState {
    int selected = 0;
};

inline std::string fmt_days_d(double d) {
    char buf[32];
    if (d >= 1000.0) std::snprintf(buf, sizeof(buf), "%.0fd", d);
    else std::snprintf(buf, sizeof(buf), "%.1fd", d);
    return buf;
}

inline Element render_overview_tab(const DashboardModel& dm, const AiStrategy& ai, OverviewTabState& st) {
    if (!dm.loaded) {
        return ui::panel("Overview — No Snapshot Loaded", {
            text("  Press [u] to pull newest Spock's Club export from ~/Downloads") | color(Color::Yellow),
            text("  or [c] to import JSON from clipboard.") | dim,
        });
    }

    // Header strip
    std::string sync_short = dm.synced_at.size() >= 16 ? dm.synced_at.substr(0, 16) : dm.synced_at;
    Color verdict_col = dm.ops_verdict == "READY" ? Color::Green : Color::Yellow;
    auto header = hbox({
        text(" Ops " + std::to_string(dm.ops_level)) | bold | color(Color::Yellow),
        text(" -> " + std::to_string(dm.target_ops) + " ") | dim,
        text("[" + dm.ops_verdict + "]") | bold | color(verdict_col),
        text("  Syn " + std::to_string(dm.syndicate) + "  EC " + std::to_string(dm.emerald_chain) +
             "  Haven " + ui::fmt_num(dm.haven_prosperity)) | dim,
        filler(),
        text("Synced " + sync_short + "Z ") | color(Color::Green),
    });

    // Ops N+1 readiness bars
    Elements ops_rows;
    std::string prereq_str = "  Prereqs: ";
    for (size_t i = 0; i < dm.ops_prereqs.size(); ++i) {
        if (i > 0) prereq_str += " | ";
        const auto& p = dm.ops_prereqs[i];
        prereq_str += ui::trunc(p.name, 16) + " L" + std::to_string(p.current) + "/" + std::to_string(p.required) +
                      (p.met ? " OK" : " SHORT");
    }
    ops_rows.push_back(text(prereq_str) | color(Color::Green));
    for (const auto& c : dm.ops_costs) {
        float frac = static_cast<float>(std::clamp(c.pct / 100.0, 0.0, 1.0));
        Color bar_col = c.short_amt == 0 ? Color::Green : (c.pct >= 50.0 ? Color::Yellow : Color::Red);
        std::string tok_s = c.owned_tokens > 0 ? " (+" + ui::fmt_num(c.owned_tokens) + " tok)" : "";
        std::string stat = ui::fmt_num(c.total_owned) + "/" + ui::fmt_num(c.need) + tok_s;
        ops_rows.push_back(hbox({
            text("  " + ui::pad(ui::trunc(c.name, 22), 23)),
            gauge(frac) | color(bar_col) | size(WIDTH, EQUAL, 16),
            text(" " + ui::pad(std::to_string(static_cast<int>(c.pct)) + "%", 5)) | color(bar_col),
            text(" " + stat) | dim,
        }));
    }

    // Speedups + Delta strip
    auto speedups_line = hbox({
        text("  Std ") | dim, text(fmt_days_d(dm.sp_standard_days)) | bold | color(Color::Cyan),
        text("  Sigma ") | dim, text(fmt_days_d(dm.sp_sigma_days)) | bold | color(Color::Cyan),
        text("  Repair ") | dim, text(fmt_days_d(dm.sp_repair_days)) | dim,
        text("  S-Rep ") | dim, text(fmt_days_d(dm.sp_sigma_repair_days)) | dim,
        filler(),
        text("Delta: Ops+" + std::to_string(dm.ops_delta) +
             " Res+" + std::to_string(dm.research_delta) +
             " Ships:" + std::to_string(dm.ships_upgraded_count) +
             " NewR5:" + std::to_string(dm.new_r5_epics.size()) + " ") | color(Color::Magenta),
    });

    // Interactive Do-This-First checklist
    int n = static_cast<int>(dm.checklist.size());
    if (n > 0) st.selected = std::clamp(st.selected, 0, n - 1);
    else st.selected = 0;

    Elements ck_rows;
    int done_count = 0;
    for (int i = 0; i < n; ++i) {
        const auto& item = dm.checklist[i];
        if (item.done) done_count++;
        bool sel = (i == st.selected);
        std::string box = item.done ? "[x] " : "[ ] ";
        std::string prefix = sel ? "> " : "  ";
        auto line = hbox({
            text(prefix + box) | bold | color(item.done ? Color::Green : Color::Yellow),
            text(ui::trunc(item.title, 72)) | (item.done ? dim : bold),
        });
        if (sel) line = line | inverted;
        ck_rows.push_back(std::move(line));
    }

    Element detail_el = text("  Select a task with j/k, press Space to toggle") | dim;
    if (n > 0) {
        const auto& cur = dm.checklist[st.selected];
        std::string badge = cur.auto_verified ? " [auto-verified]" : (cur.manual_override ? " [manual]" : "");
        detail_el = hbox({
            text("  Detail: ") | bold | color(Color::Cyan),
            text(cur.detail + badge),
        });
    }

    // Compact agy strategy brief
    Elements ai_strip;
    if (ai.has_strategy) {
        bool stale = !dm.synced_at.empty() && ai.synced_at != dm.synced_at;
        ai_strip.push_back(hbox({
            text("  [agy] ") | bold | color(Color::Magenta),
            text(ui::trunc(ai.headline, 95)) | color(Color::Yellow) | flex,
            text(stale ? " [STALE: press a] " : " [6:Advisor] ") | (stale ? color(Color::Yellow) : dim),
        }));
        if (!ai.drift_alerts.empty()) {
            std::string extra = ai.drift_alerts.size() > 1
                ? " (+" + std::to_string(ai.drift_alerts.size() - 1) + " more)"
                : "";
            ai_strip.push_back(hbox({
                text("  Drift: ") | bold | color(Color::Red),
                text(ui::trunc(ai.drift_alerts[0], 92) + extra) | color(Color::Yellow),
            }));
        }
    } else {
        ai_strip.push_back(hbox({
            text("  [agy] ") | bold | color(Color::Magenta),
            text("Press [a] for live AI strategy review or [/] to ask a question") | dim,
        }));
    }

    return vbox({
        header,
        separator(),
        ui::panel("Ops " + std::to_string(dm.target_ops) + " Readiness (Base " + fmt_days_d(dm.base_build_days) + ")", std::move(ops_rows)),
        separator(),
        speedups_line,
        separator(),
        vbox(std::move(ai_strip)),
        separator(),
        ui::panel("Do-This-First Checklist (" + std::to_string(done_count) + "/" + std::to_string(n) + ")  [Space: toggle]", std::move(ck_rows)) | flex,
        separator(),
        detail_el,
    });
}

inline bool handle_overview_input(Event event, OverviewTabState& st, int count) {
    if (count <= 0) return false;
    if (event == Event::ArrowDown) { st.selected = std::min(st.selected + 1, count - 1); return true; }
    if (event == Event::ArrowUp) { st.selected = std::max(st.selected - 1, 0); return true; }
    if (event == Event::Home) { st.selected = 0; return true; }
    if (event == Event::End) { st.selected = count - 1; return true; }
    return false;
}

} // namespace stfc
