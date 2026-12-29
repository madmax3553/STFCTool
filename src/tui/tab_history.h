#pragma once
// ---------------------------------------------------------------------------
// Buildings & History Tab — Stragglers, lagging specialty, FKR, history table
// ---------------------------------------------------------------------------

#include <cstdio>
#include <string>

#include "ftxui/dom/elements.hpp"
#include "tui/dashboard_model.h"
#include "tui/ui_common.h"

namespace stfc {

using namespace ftxui;

inline Element render_history_tab(const DashboardModel& dm) {
    if (!dm.loaded) {
        return ui::panel("Buildings & History — No Snapshot Loaded", {text("  Press [u] to load dashboard.") | dim});
    }

    // Left: Lagging Specialty Buildings | Right: L(Ops-1) Stragglers + FKR
    Elements left_b, right_b;
    for (size_t i = 0; i < dm.bldg_lagging.size() && i < 12; ++i) {
        const auto& b = dm.bldg_lagging[i];
        left_b.push_back(hbox({
            text("  " + ui::pad(ui::trunc(b.name, 30), 32)),
            text("L" + std::to_string(b.level) + "/" + std::to_string(b.max_level)) | color(Color::Yellow),
        }));
    }
    if (left_b.empty()) left_b.push_back(text("  All specialty buildings caught up!") | color(Color::Green));

    right_b.push_back(text("  Quick L" + std::to_string(dm.ops_level - 1) + " -> L" + std::to_string(dm.ops_level) + " Stragglers:") | bold | color(Color::Cyan));
    std::string strag;
    for (size_t i = 0; i < dm.bldg_stragglers.size(); ++i) {
        if (i > 0) strag += ", ";
        strag += dm.bldg_stragglers[i].name;
    }
    right_b.push_back(paragraph("  " + (strag.empty() ? "None" : strag)) | dim);
    right_b.push_back(separator());
    right_b.push_back(text("  FKR Reputation & Credits:") | bold | color(Color::Cyan));
    for (const auto& f : dm.fkr) {
        right_b.push_back(hbox({
            text("  " + ui::pad(f.faction, 12)) | bold,
            text(ui::pad(ui::fmt_num(f.rep), 10)) | color(Color::Yellow),
            text("  Cr: " + ui::fmt_num(f.credits)) | color(Color::Green),
        }));
    }

    auto top_split = hbox({
        ui::panel("Lagging Specialty Buildings", std::move(left_b)) | flex,
        separator(),
        ui::panel("Core Stragglers & FKR", std::move(right_b)) | flex,
    });

    // Bottom: Snapshot History Table
    Elements hist_rows;
    hist_rows.push_back(ui::tbl_header({
        {"  Date", 13}, {"Ops", 5}, {"Titan", 7}, {"GS31", 6}, {"Daunt", 7},
        {"Squall", 8}, {"6*R Ore", 9}, {"6*U Ore", 9}, {"S-Trit", 9}, {"R5", 5}, {"StdSpd", 8},
    }));
    for (auto it = dm.history.rbegin(); it != dm.history.rend(); ++it) {
        const auto& h = *it;
        char sbuf[16];
        std::snprintf(sbuf, sizeof(sbuf), "%.0fd", h.std_speedups_d);
        hist_rows.push_back(hbox({
            text("  " + ui::pad(h.date, 11)) | bold,
            text(ui::pad(std::to_string(h.ops), 5)) | color(Color::Yellow),
            text(ui::pad("T" + std::to_string(h.titan_tier), 7)) | color(Color::Cyan),
            text(ui::pad("T" + std::to_string(h.gs31_tier), 6)),
            text(ui::pad("T" + std::to_string(h.dauntless_tier), 7)),
            text(ui::pad("T" + std::to_string(h.squall_tier), 8)),
            text(ui::pad(ui::fmt_num(h.rare_ore), 9)) | color(h.rare_ore < 5000 ? Color::Red : Color::Green),
            text(ui::pad(ui::fmt_num(h.unc_ore), 9)),
            text(ui::pad(ui::fmt_num(h.sigma_trit_total), 9)),
            text(ui::pad(std::to_string(h.r5_epics), 5)) | color(Color::Green),
            text(ui::pad(sbuf, 8)) | dim,
        }));
    }

    return vbox({
        top_split | flex,
        separator(),
        ui::panel("Snapshot Progress History (" + std::to_string(dm.history.size()) + " snapshots)", std::move(hist_rows)),
    });
}

} // namespace stfc
