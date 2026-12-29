#pragma once
// ---------------------------------------------------------------------------
// Officers & Tech Tab — Ready promotions, close R5s, Forbidden & Chaos Tech
// ---------------------------------------------------------------------------

#include <string>

#include "ftxui/dom/elements.hpp"
#include "tui/dashboard_model.h"
#include "tui/ui_common.h"

namespace stfc {

using namespace ftxui;

inline Element render_officers_tab(const DashboardModel& dm) {
    if (!dm.loaded) {
        return ui::panel("Officers & Tech — No Snapshot Loaded", {text("  Press [u] to load dashboard.") | dim});
    }

    auto summary = hbox({
        text("  Owned: " + std::to_string(dm.total_officers)) | bold,
        text("  |  R5 Epics: ") | dim, text(std::to_string(dm.r5_epics)) | bold | color(Color::Green),
        text("  |  R4 Epics: ") | dim, text(std::to_string(dm.r4_epics)) | bold | color(Color::Yellow),
        text("  |  Ultra Recruits: ") | dim, text(ui::fmt_num(dm.ultra_recruit_tokens)) | bold | color(Color::Cyan),
    });

    Elements promo_rows;
    if (dm.ready_promote.empty()) {
        promo_rows.push_back(text("  All officers promoted!") | color(Color::Green));
    } else {
        promo_rows.push_back(ui::tbl_header({
            {"  Officer", 26}, {"Rarity", 8}, {"Upgrade", 10}, {"Lvl", 6}, {"Shards", 14},
        }));
        for (const auto& o : dm.ready_promote) {
            std::string rar = o.rarity == 4 ? "Epic" : (o.rarity == 3 ? "Rare" : (o.rarity == 2 ? "Unc" : "Com"));
            std::string upg = "R" + std::to_string(o.rank) + "->R" + std::to_string(o.next_rank);
            Color rc = o.rarity == 4 ? Color::Magenta : (o.rarity == 3 ? Color::Cyan : Color::White);
            promo_rows.push_back(hbox({
                text("  " + ui::pad(ui::trunc(o.name, 23), 24)) | bold,
                text(ui::pad(rar, 8)) | color(rc),
                text(ui::pad(upg, 10)) | bold | color(Color::Green),
                text(ui::pad("L" + std::to_string(o.level), 6)) | dim,
                text(std::to_string(o.shards) + "/" + std::to_string(o.req)) | color(Color::Yellow),
            }));
        }
    }

    Elements close_rows;
    for (const auto& o : dm.close_r5) {
        close_rows.push_back(hbox({
            text("  " + ui::pad(ui::trunc(o.name, 22), 24)),
            text(std::to_string(o.shards) + "/" + std::to_string(o.req) + "  (need " + std::to_string(o.missing) + ")") | dim,
        }));
    }
    if (close_rows.empty()) {
        close_rows.push_back(text("  None within 300 shards of R5.") | dim);
    }

    Elements tech_rows;
    tech_rows.push_back(hbox({
        text("  Tracked: " + std::to_string(dm.tech_total)) | bold,
        text("  |  T12/L60: " + std::to_string(dm.tech_t12)) | color(Color::Green),
        text("  |  T9-11: " + std::to_string(dm.tech_t9_11)) | color(Color::Cyan),
        text("  |  T1-8: " + std::to_string(dm.tech_t1_8)) | dim,
        text("  |  Unbuilt: " + std::to_string(dm.tech_unbuilt)) | dim,
        dm.tech_unbuilt_ready_count > 0
            ? text(" (" + std::to_string(dm.tech_unbuilt_ready_count) + " w/ 80+ shards!)") | bold | color(Color::Yellow)
            : text(""),
    }));
    tech_rows.push_back(text(
        "  Chaos Mats: Catalysts " + ui::fmt_num(dm.chaos_catalysts) +
        "  |  Chaosmatter " + ui::fmt_num(dm.chaosmatter) + "   [HIGH HEADROOM]") | color(Color::Green));
    tech_rows.push_back(text(
        "  FT Mats:    Catalysts " + ui::fmt_num(dm.ft_catalysts) +
        "  |  Rods " + ui::fmt_num(dm.ft_rods) +
        "  |  Reactors " + ui::fmt_num(dm.ft_reactors) +
        "  |  Protomatter " + ui::fmt_num(dm.ft_protomatter)) |
        (dm.ft_protomatter < 25000 ? color(Color::Yellow) : color(Color::White)));

    return vbox({
        summary,
        separator(),
        ui::panel("Ready to Promote RIGHT NOW (Hold for Officer SLB/SMS)", std::move(promo_rows)) | flex,
        separator(),
        ui::panel("R4 Epics Close to R5 (<300 shards)", std::move(close_rows)),
        separator(),
        ui::panel("Forbidden & Chaos Tech", std::move(tech_rows)),
    });
}

} // namespace stfc
