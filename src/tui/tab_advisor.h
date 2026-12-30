#pragma once
// ---------------------------------------------------------------------------
// Advisor Tab — Live Antigravity (agy) Strategy, Drift Alerts & Ad-Hoc Q&A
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

struct AdvisorTabState {
    int selected_action = 0;
    int qa_index = -1; // -1 = newest Q&A entry
    bool input_mode = false;
    std::string input_buf;
};

inline Element render_advisor_tab(const DashboardModel& dm,
                                  const AiStrategy& ai,
                                  AdvisorTabState& st,
                                  bool busy) {
    // Header strip
    std::string gen_short = ai.generated_at.size() >= 16 ? ai.generated_at.substr(0, 16) + "Z" : ai.generated_at;
    bool stale = ai.has_strategy && dm.loaded && !dm.synced_at.empty() && ai.synced_at != dm.synced_at;

    Element freshness_badge;
    if (busy) {
        freshness_badge = text(" [agy thinking...] ") | bold | color(Color::Yellow);
    } else if (!ai.has_strategy) {
        freshness_badge = text(" [NOT GENERATED — press a] ") | bold | color(Color::Yellow);
    } else if (stale) {
        freshness_badge = text(" [STALE — press a to refresh] ") | bold | color(Color::Yellow);
    } else {
        freshness_badge = text(" [SYNCED " + gen_short + "] ") | bold | color(Color::Green);
    }

    auto header = hbox({
        text(" agy Strategic Advisor") | bold | color(Color::Magenta),
        text(ai.ops_level > 0 ? ("  Ops " + std::to_string(ai.ops_level) + " -> " + std::to_string(ai.target_ops)) : "") | dim,
        filler(),
        freshness_badge,
    });

    // Strategy body
    Elements top_sections;
    if (ai.has_strategy) {
        top_sections.push_back(hbox({
            text(" Verdict: ") | bold | color(Color::Cyan),
            paragraph(ai.headline) | bold | color(Color::Yellow) | flex,
        }));
        top_sections.push_back(separator());

        // Left: Focus Lanes
        Elements lane_rows;
        lane_rows.push_back(hbox({text(" Active:   ") | bold | color(Color::Green), paragraph(ai.lane_active) | flex}));
        lane_rows.push_back(hbox({text(" Fallback: ") | bold | color(Color::Cyan), paragraph(ai.lane_fallback) | flex}));
        lane_rows.push_back(hbox({text(" Passive:  ") | bold | dim, paragraph(ai.lane_passive) | flex}));
        lane_rows.push_back(hbox({text(" Avoid:    ") | bold | color(Color::Red), paragraph(ai.lane_avoid) | flex}));

        // Right: Progress & Drift Alerts
        Elements intel_rows;
        for (const auto& p : ai.progress_summary) {
            intel_rows.push_back(hbox({text(" + ") | bold | color(Color::Green), paragraph(p) | flex}));
        }
        if (ai.drift_alerts.empty()) {
            intel_rows.push_back(text(" OK: No strategy drift detected") | color(Color::Green));
        } else {
            for (const auto& d : ai.drift_alerts) {
                intel_rows.push_back(hbox({text(" ! ") | bold | color(Color::Red), paragraph(d) | color(Color::Yellow) | flex}));
            }
        }

        top_sections.push_back(hbox({
            ui::panel("Focus Lanes", std::move(lane_rows)) | flex,
            separator(),
            ui::panel("Progress & Drift Alerts", std::move(intel_rows)) | flex,
        }));
    } else {
        top_sections.push_back(vbox({
            text("  No agy strategy generated yet.") | color(Color::Yellow),
            text("  Press [a] to inject your live dashboard.json into agy and generate an ordered strategy,") | dim,
            text("  or press [/] right now to ask an ad-hoc question against your live account data.") | dim,
        }));
    }

    // Ordered Action Plan
    int n_act = static_cast<int>(ai.actions.size());
    if (n_act > 0) st.selected_action = std::clamp(st.selected_action, 0, n_act - 1);
    else st.selected_action = 0;

    Elements act_rows;
    for (int i = 0; i < n_act; ++i) {
        const auto& a = ai.actions[i];
        bool sel = (i == st.selected_action);
        std::string prefix = sel ? "> " : "  ";
        std::string pri = "#" + std::to_string(a.priority > 0 ? a.priority : (i + 1)) + " ";
        std::string cat = a.category.empty() ? "" : ("[" + a.category + "] ");
        auto row = hbox({
            text(prefix + pri) | bold | color(Color::Cyan),
            text(ui::pad(cat, 11)) | dim,
            text(ui::trunc(a.title, 76)) | (sel ? bold : nothing),
        });
        if (sel) row = row | inverted;
        act_rows.push_back(std::move(row));
    }
    if (act_rows.empty()) {
        act_rows.push_back(text("  (Press [a] to populate AI action plan)") | dim);
    }

    Element action_detail = text("  Select an action with j/k | [a] refresh strategy | [/] ask agy") | dim;
    if (n_act > 0) {
        action_detail = hbox({
            text("  Detail: ") | bold | color(Color::Cyan),
            paragraph(ai.actions[st.selected_action].detail) | flex,
        });
    }

    // Live Q&A panel
    Elements qa_rows;
    if (st.input_mode) {
        qa_rows.push_back(hbox({
            text(" Ask agy > ") | bold | color(Color::Black) | bgcolor(Color::Cyan),
            text(" " + st.input_buf + "_") | bold | color(Color::Yellow) | flex,
            text(" [Enter: send | Esc: cancel] ") | dim,
        }));
    }

    int n_qa = static_cast<int>(ai.qa_history.size());
    if (n_qa > 0) {
        int idx = (st.qa_index < 0 || st.qa_index >= n_qa) ? (n_qa - 1) : st.qa_index;
        st.qa_index = idx;
        const auto& q = ai.qa_history[idx];
        std::string ts = q.timestamp.size() >= 16 ? q.timestamp.substr(0, 16) + "Z" : q.timestamp;
        qa_rows.push_back(hbox({
            text(" Q (" + std::to_string(idx + 1) + "/" + std::to_string(n_qa) + " " + ts + "): ") | bold | color(Color::Cyan),
            paragraph(q.question) | bold | flex,
        }));
        qa_rows.push_back(hbox({
            text(" A: ") | bold | color(Color::Green),
            paragraph(q.answer) | flex,
        }));
        for (const auto& b : q.bullets) {
            qa_rows.push_back(hbox({
                text("   - ") | dim,
                paragraph(b) | flex,
            }));
        }
    } else if (!st.input_mode) {
        qa_rows.push_back(text("  Press [/] to ask agy anything about your live account (e.g. 'What should I spend on next SLB?')") | dim);
    }

    std::string qa_title = "Live Q&A with agy  [/]: ask" +
                           (n_qa > 1 ? std::string("  [h/l]: browse (" + std::to_string(n_qa) + ")") : std::string(""));

    return vbox({
        header,
        separator(),
        vbox(std::move(top_sections)),
        separator(),
        ui::panel("AI Action Plan (" + std::to_string(n_act) + ")  [j/k: select | a: refresh]", std::move(act_rows)) | flex,
        action_detail,
        separator(),
        ui::panel(qa_title, std::move(qa_rows)),
    });
}

inline bool handle_advisor_input(Event event, AdvisorTabState& st, int action_count, int qa_count) {
    if (event == Event::ArrowDown && action_count > 0) {
        st.selected_action = std::min(st.selected_action + 1, action_count - 1);
        return true;
    }
    if (event == Event::ArrowUp && action_count > 0) {
        st.selected_action = std::max(st.selected_action - 1, 0);
        return true;
    }
    if (event == Event::Home && action_count > 0) {
        st.selected_action = 0;
        return true;
    }
    if (event == Event::End && action_count > 0) {
        st.selected_action = action_count - 1;
        return true;
    }
    if (event == Event::ArrowLeft && qa_count > 1) {
        int cur = (st.qa_index < 0 || st.qa_index >= qa_count) ? (qa_count - 1) : st.qa_index;
        st.qa_index = std::max(0, cur - 1);
        return true;
    }
    if (event == Event::ArrowRight && qa_count > 1) {
        int cur = (st.qa_index < 0 || st.qa_index >= qa_count) ? (qa_count - 1) : st.qa_index;
        st.qa_index = std::min(qa_count - 1, cur + 1);
        return true;
    }
    return false;
}

} // namespace stfc
