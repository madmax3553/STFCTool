#include "data/ingress_server.h"

#include <algorithm>
#include <fstream>
#include <filesystem>
#include <set>

#define CPPHTTPLIB_OPENSSL_SUPPORT
#include "httplib.h"
#include "json.hpp"

namespace fs = std::filesystem;
using json = nlohmann::json;

namespace stfc {

// Null- and type-safe JSON field extractors (prevents nlohmann::json::value() throws on null)
template <typename T>
static T jval(const json& obj, const char* key, T fallback) {
    if (!obj.is_object()) return fallback;
    auto it = obj.find(key);
    if (it == obj.end() || it->is_null()) return fallback;
    try {
        return it->get<T>();
    } catch (...) {
        return fallback;
    }
}

static std::string jstr(const json& obj, const char* key, const char* fallback = "") {
    if (!obj.is_object()) return fallback;
    auto it = obj.find(key);
    if (it == obj.end() || it->is_null()) return fallback;
    if (it->is_string()) return it->get<std::string>();
    return fallback;
}

// ───────────────────────────────────────────────────────────────────────────
// Schema Validation Functions (DATA INTEGRITY FIX)
// ───────────────────────────────────────────────────────────────────────────

struct ValidationError {
    std::string field;
    std::string message;
};

// Validate research data before accepting
static std::vector<ValidationError> validate_research(const json& elem) {
    std::vector<ValidationError> errors;
    
    if (!elem.contains("rid") || !elem["rid"].is_number()) {
        errors.push_back({"rid", "Missing or invalid research ID"});
    }
    
    if (elem.contains("level")) {
        try {
            int level = elem["level"].get<int>();
            if (level < 0) {
                errors.push_back({"level", "Research level cannot be negative"});
            }
            if (level > 100) {
                errors.push_back({"level", "Research level exceeds maximum (100)"});
            }
        } catch (...) {
            errors.push_back({"level", "Invalid level value"});
        }
    }
    
    return errors;
}

// Validate officer data before accepting
static std::vector<ValidationError> validate_officer(const json& elem) {
    std::vector<ValidationError> errors;
    
    if (!elem.contains("oid") || !elem["oid"].is_number()) {
        errors.push_back({"oid", "Missing or invalid officer ID"});
    }
    
    if (elem.contains("level")) {
        try {
            int level = elem["level"].get<int>();
            if (level < 0 || level > 200) {
                errors.push_back({"level", "Officer level out of range (0-200)"});
            }
        } catch (...) {
            errors.push_back({"level", "Invalid level value"});
        }
    }
    
    if (elem.contains("rank")) {
        try {
            int rank = elem["rank"].get<int>();
            if (rank < 0 || rank > 30) {
                errors.push_back({"rank", "Officer rank out of range (0-30)"});
            }
        } catch (...) {
            errors.push_back({"rank", "Invalid rank value"});
        }
    }
    
    return errors;
}

// Validate building data before accepting
static std::vector<ValidationError> validate_building(const json& elem) {
    std::vector<ValidationError> errors;
    
    if (!elem.contains("bid") || !elem["bid"].is_number()) {
        errors.push_back({"bid", "Missing or invalid building ID"});
    }
    
    if (elem.contains("level")) {
        try {
            int level = elem["level"].get<int>();
            if (level < 0 || level > 100) {
                errors.push_back({"level", "Building level out of range (0-100)"});
            }
        } catch (...) {
            errors.push_back({"level", "Invalid level value"});
        }
    }
    
    return errors;
}

// Validate ship data before accepting
static std::vector<ValidationError> validate_ship(const json& elem) {
    std::vector<ValidationError> errors;
    
    if (!elem.contains("psid") || !elem["psid"].is_number()) {
        errors.push_back({"psid", "Missing or invalid ship ID"});
    }
    
    if (elem.contains("level")) {
        try {
            int level = elem["level"].get<int>();
            if (level < 1 || level > 100) {
                errors.push_back({"level", "Ship level out of range (1-100)"});
            }
        } catch (...) {
            errors.push_back({"level", "Invalid level value"});
        }
    }
    
    return errors;
}

// Run appropriate validation based on type
static std::vector<ValidationError> validate_element(const json& elem) {
    if (!elem.contains("type") || !elem["type"].is_string()) {
        return {{"type", "Missing or invalid type field"}};
    }
    
    std::string etype = elem["type"].get<std::string>();
    
    if (etype == "research") {
        return validate_research(elem);
    } else if (etype == "officer") {
        return validate_officer(elem);
    } else if (etype == "module") {
        return validate_building(elem);
    } else if (etype == "ship") {
        return validate_ship(elem);
    }
    
    // Other types have minimal validation for now
    return {};
}

IngressServer::IngressServer(const std::string& data_dir, int port)
    : data_dir_(data_dir), port_(port) {
    fs::create_directories(data_dir_);
    load_player_data();
}

IngressServer::~IngressServer() {
    stop();
}

bool IngressServer::validate_token(const std::string& provided_token) {
    if (token_.empty()) return true;  // No token set = accept all
    return provided_token == token_;
}

bool IngressServer::save_sync_data(const std::string& data_type, const std::string& json_body) {
    auto path = fs::path(data_dir_) / (data_type + ".json");
    std::ofstream f(path);
    if (!f) return false;
    f << json_body;
    return true;
}

PlayerData IngressServer::get_player_data() {
    std::lock_guard<std::mutex> lock(data_mutex_);
    return player_data_;
}

std::vector<SyncEvent> IngressServer::get_sync_log() {
    std::lock_guard<std::mutex> lock(data_mutex_);
    return sync_log_;
}

void IngressServer::add_sync_event(const std::string& data_type, int count, bool success, const std::string& error) {
    std::lock_guard<std::mutex> lock(data_mutex_);
    SyncEvent ev;
    ev.timestamp = std::chrono::system_clock::now();
    ev.data_type = data_type;
    ev.record_count = count;
    ev.success = success;
    ev.error = error;
    sync_log_.push_back(ev);
    // Keep at most 50 events
    if (sync_log_.size() > 50) {
        sync_log_.erase(sync_log_.begin());
    }
}

void IngressServer::run_server() {
    httplib::Server svr;

    // Allow stop() to terminate the server from another thread
    stop_requested_ = false;
    server_ptr_ = &svr;

    // Health check
    svr.Get("/", [](const httplib::Request&, httplib::Response& res) {
        res.set_content(R"({"status":"ok","service":"stfctool-ingress"})", "application/json");
    });

    // Sync ingress endpoint - receives data from community mod
    // Format: POST with bare JSON array [{type:"officer",...}, {type:"ship",...}]
    // Each element has a "type" field identifying the data type.
    // A single POST may contain mixed types.
    svr.Post("/sync/ingress/", [this](const httplib::Request& req, httplib::Response& res) {
        // Validate token
        auto token_header = req.get_header_value("stfc-sync-token");
        if (!validate_token(token_header)) {
            res.status = 401;
            res.set_content(R"({"error":"invalid token"})", "application/json");
            add_sync_event("auth_fail", 0, false, "invalid token from: " + token_header);
            return;
        }

        // Check for X-PRIME-SYNC header (first sync indicator)
        bool is_first_sync = (req.get_header_value("X-PRIME-SYNC") == "2");

        // Save raw JSON to disk
        save_sync_data("raw_" + std::to_string(
            std::chrono::system_clock::now().time_since_epoch().count()), req.body);

        // Parse the JSON body
        json j;
        try {
            j = json::parse(req.body);
        } catch (const std::exception& e) {
            add_sync_event("parse_error", 0, false, std::string("JSON parse: ") + e.what());
            res.set_content(R"({"status":"error","message":"invalid json"})", "application/json");
            return;
        }

        // The mod sends a bare JSON array: [{type:"officer",...}, ...]
        // Group elements by type and process
        std::map<std::string, int> type_counts;
        std::vector<std::pair<std::string, std::string>> deferred_errors;

        auto process_array = [&](const json& arr) {
            const auto received_at = std::chrono::system_clock::now();
            bool saw_job_payload = false;
            std::set<std::string> batch_types;
            for (const auto& elem : arr) {
                if (elem.contains("type") && elem["type"].is_string()) {
                    batch_types.insert(elem["type"].get<std::string>());
                }
            }
            std::lock_guard<std::mutex> lock(data_mutex_);

            // Community Mod marks first sync per stream via X-PRIME-SYNC header.
            // Instead of clearing data (DATA LOSS FIX), we increment version numbers.
            // This allows multiple concurrent streams and prevents data loss from
            // late-arriving headers. Old items with stale versions can be filtered in queries.
            static int64_t global_stream_version = 0;
            if (is_first_sync) {
                int64_t new_version = ++global_stream_version;
                if (batch_types.count("officer")) player_data_.officer_stream_version = new_version;
                if (batch_types.count("ship")) player_data_.ship_stream_version = new_version;
                if (batch_types.count("research")) player_data_.research_stream_version = new_version;
                if (batch_types.count("module")) player_data_.building_stream_version = new_version;
                if (batch_types.count("resource")) player_data_.resource_stream_version = new_version;
                if (batch_types.count("buff") || batch_types.count("expired_buff")) player_data_.buff_stream_version = new_version;
                if (batch_types.count("job") || batch_types.count("completed_job")) player_data_.job_stream_version = new_version;
                if (batch_types.count("platform_event")) player_data_.event_stream_version = new_version;
            }

             for (auto& elem : arr) {
                 if (!elem.contains("type") || !elem["type"].is_string()) continue;
                 std::string etype = elem["type"].get<std::string>();
                 type_counts[etype]++;

                 // Validate element before processing (DATA INTEGRITY FIX)
                 auto validation_errors = validate_element(elem);
                 if (!validation_errors.empty()) {
                     // Skip invalid elements - don't process them
                     std::string error_msg = "Validation failed for type=" + etype + ": ";
                     for (const auto& err : validation_errors) {
                         error_msg += err.field + "=" + err.message + "; ";
                     }
                     deferred_errors.emplace_back(etype + "_validation_error", error_msg);
                     continue;
                 }

                 try {
                 if (etype == "officer") {
                    PlayerOfficer po;
                    po.officer_id = elem.value("oid", (int64_t)0);
                    po.rank = elem.value("rank", 0);
                    po.level = elem.value("level", 0);
                    po.shard_count = elem.value("shard_count", 0);
                    // Upsert by officer_id (using hash map for O(1) lookup)
                    auto it = player_data_.officer_id_to_idx.find(po.officer_id);
                    if (it != player_data_.officer_id_to_idx.end()) {
                        player_data_.officers[it->second] = po;
                    } else {
                        player_data_.officer_id_to_idx[po.officer_id] = player_data_.officers.size();
                        player_data_.officers.push_back(po);
                    }

                } else if (etype == "ship") {
                    PlayerShip ps;
                    ps.ship_id = elem.value("psid", (int64_t)0);
                    ps.hull_id = elem.value("hull_id", (int64_t)0);
                    ps.tier = elem.value("tier", 0);
                    ps.level = elem.value("level", 0);
                    ps.level_percentage = elem.value("level_percentage", 0.0);
                    if (elem.contains("components") && elem["components"].is_array()) {
                        for (auto& comp : elem["components"]) {
                            if (comp.is_number()) ps.components.push_back(comp.get<int64_t>());
                        }
                    }
                    // Upsert by ship_id (using hash map for O(1) lookup)
                    auto it = player_data_.ship_id_to_idx.find(ps.ship_id);
                    if (it != player_data_.ship_id_to_idx.end()) {
                        player_data_.ships[it->second] = ps;
                    } else {
                        player_data_.ship_id_to_idx[ps.ship_id] = player_data_.ships.size();
                        player_data_.ships.push_back(ps);
                    }

                } else if (etype == "research") {
                    PlayerResearch pr;
                    pr.research_id = elem.value("rid", (int64_t)0);
                    pr.level = elem.value("level", 0);
                    // Upsert by research_id (using hash map for O(1) lookup)
                    auto it = player_data_.research_id_to_idx.find(pr.research_id);
                    if (it != player_data_.research_id_to_idx.end()) {
                        player_data_.researches[it->second] = pr;
                    } else {
                        player_data_.research_id_to_idx[pr.research_id] = player_data_.researches.size();
                        player_data_.researches.push_back(pr);
                    }

                } else if (etype == "module") {
                    // "module" = building in STFC mod terminology
                    PlayerBuilding pb;
                    pb.building_id = elem.value("bid", (int64_t)0);
                    pb.level = elem.value("level", 0);
                    // Upsert by building_id (using hash map for O(1) lookup)
                    auto it = player_data_.building_id_to_idx.find(pb.building_id);
                    if (it != player_data_.building_id_to_idx.end()) {
                        player_data_.buildings[it->second] = pb;
                    } else {
                        player_data_.building_id_to_idx[pb.building_id] = player_data_.buildings.size();
                        player_data_.buildings.push_back(pb);
                    }

                } else if (etype == "resource") {
                    PlayerResource pr;
                    pr.resource_id = elem.value("rid", (int64_t)0);
                    pr.amount = elem.value("amount", (int64_t)0);
                    // Upsert by resource_id (using hash map for O(1) lookup)
                    auto it = player_data_.resource_id_to_idx.find(pr.resource_id);
                    if (it != player_data_.resource_id_to_idx.end()) {
                        player_data_.resources[it->second] = pr;
                    } else {
                        player_data_.resource_id_to_idx[pr.resource_id] = player_data_.resources.size();
                        player_data_.resources.push_back(pr);
                    }

                } else if (etype == "buff") {
                    PlayerBuff pb;
                    pb.buff_id = elem.value("bid", (int64_t)0);
                    pb.level = elem.value("level", 0);
                    if (elem.contains("expiry_time") && elem["expiry_time"].is_number()) {
                        pb.expiry_time = elem["expiry_time"].get<int64_t>();
                    }
                    // else: expiry_time stays nullopt (permanent buff)
                    pb.expired = false;
                    // Upsert by buff_id (using hash map for O(1) lookup)
                    auto it = player_data_.buff_id_to_idx.find(pb.buff_id);
                    if (it != player_data_.buff_id_to_idx.end()) {
                        player_data_.buffs[it->second] = pb;
                    } else {
                        player_data_.buff_id_to_idx[pb.buff_id] = player_data_.buffs.size();
                        player_data_.buffs.push_back(pb);
                    }

                } else if (etype == "expired_buff") {
                    int64_t bid = elem.value("bid", (int64_t)0);
                    // Lookup by buff_id (using hash map for O(1) lookup)
                    auto it = player_data_.buff_id_to_idx.find(bid);
                    if (it != player_data_.buff_id_to_idx.end()) {
                        player_data_.buffs[it->second].expired = true;
                    }

                } else if (etype == "job") {
                    saw_job_payload = true;
                    PlayerJob pj;
                    pj.uuid = elem.value("uuid", "");
                    pj.job_type = elem.value("job_type", 0);
                    pj.start_time = elem.value("start_time", (int64_t)0);
                    pj.duration = elem.value("duration", 0);
                    pj.reduction = elem.value("reduction", 0);
                    pj.research_id = elem.value("rid", (int64_t)0);
                    pj.building_id = elem.value("bid", (int64_t)0);
                    pj.level = elem.value("level", 0);
                    pj.completed = false;
                    // Upsert by uuid (using hash map for O(1) lookup)
                    auto it = player_data_.job_uuid_to_idx.find(pj.uuid);
                    if (it != player_data_.job_uuid_to_idx.end()) {
                        player_data_.jobs[it->second] = pj;
                    } else {
                        player_data_.job_uuid_to_idx[pj.uuid] = player_data_.jobs.size();
                        player_data_.jobs.push_back(pj);
                    }

                } else if (etype == "completed_job") {
                    saw_job_payload = true;
                    std::string uuid = elem.value("uuid", "");
                    // Lookup by uuid (using hash map for O(1) lookup)
                    auto it = player_data_.job_uuid_to_idx.find(uuid);
                    if (it != player_data_.job_uuid_to_idx.end()) {
                        player_data_.jobs[it->second].completed = true;
                    }

                } else if (etype == "inventory") {
                    PlayerInventoryItem pi;
                    pi.item_type = elem.value("item_type", 0);
                    pi.ref_id = elem.value("refid", (int64_t)0);
                    pi.count = elem.value("count", (int64_t)0);
                    bool found = false;
                    for (auto& existing : player_data_.inventory) {
                        if (existing.ref_id == pi.ref_id && existing.item_type == pi.item_type) {
                            existing = pi;
                            found = true;
                            break;
                        }
                    }
                    if (!found) player_data_.inventory.push_back(pi);

                } else if (etype == "slot") {
                    PlayerSlot ps;
                    ps.slot_id = elem.value("sid", (int64_t)0);
                    ps.slot_type = elem.value("slot_type", 0);
                    ps.spec_id = elem.value("spec_id", (int64_t)0);
                    ps.item_id = elem.value("item_id", (int64_t)0);
                    if (elem.contains("params") && elem["params"].is_object()) {
                        auto& params = elem["params"];
                        if (params.contains("expiry_time") && params["expiry_time"].is_number()) {
                            ps.expiry_time = params["expiry_time"].get<int64_t>();
                        }
                    }
                    // Upsert by slot_id (using hash map for O(1) lookup)
                    auto it = player_data_.slot_id_to_idx.find(ps.slot_id);
                    if (it != player_data_.slot_id_to_idx.end()) {
                        player_data_.slots[it->second] = ps;
                    } else {
                        player_data_.slot_id_to_idx[ps.slot_id] = player_data_.slots.size();
                        player_data_.slots.push_back(ps);
                    }

                } else if (etype == "trait") {
                    PlayerTrait pt;
                    pt.officer_id = elem.value("oid", (int64_t)0);
                    pt.trait_id = elem.value("tid", (int64_t)0);
                    pt.level = elem.value("level", 0);
                    // Upsert by (officer_id, trait_id) pair (using hash map for O(1) lookup)
                    auto key = std::make_pair(pt.officer_id, pt.trait_id);
                    auto it = player_data_.trait_key_to_idx.find(key);
                    if (it != player_data_.trait_key_to_idx.end()) {
                        player_data_.traits[it->second] = pt;
                    } else {
                        player_data_.trait_key_to_idx[key] = player_data_.traits.size();
                        player_data_.traits.push_back(pt);
                    }

                } else if (etype == "ft") {
                    // Forbidden tech / chaos tech
                    PlayerTech pt;
                    pt.tech_id = elem.value("fid", (int64_t)0);
                    pt.tier = elem.value("tier", 0);
                    pt.level = elem.value("level", 0);
                    pt.shard_count = elem.value("shard_count", 0);
                    // Upsert by tech_id (using hash map for O(1) lookup)
                    auto it = player_data_.tech_id_to_idx.find(pt.tech_id);
                    if (it != player_data_.tech_id_to_idx.end()) {
                        player_data_.techs[it->second] = pt;
                    } else {
                        player_data_.tech_id_to_idx[pt.tech_id] = player_data_.techs.size();
                        player_data_.techs.push_back(pt);
                    }

                } else if (etype == "mission" || etype == "active_mission") {
                    PlayerMission pm;
                    pm.mission_id = elem.value("mid", (int64_t)0);
                    pm.active = (etype == "active_mission");
                    // Upsert by mission_id (using hash map for O(1) lookup)
                    auto it = player_data_.mission_id_to_idx.find(pm.mission_id);
                    if (it != player_data_.mission_id_to_idx.end()) {
                        player_data_.missions[it->second] = pm;
                    } else {
                        player_data_.mission_id_to_idx[pm.mission_id] = player_data_.missions.size();
                        player_data_.missions.push_back(pm);
                    }

                } else if (etype == "battlelog") {
                    // Save raw to disk but don't parse into memory
                    save_sync_data("battlelog", elem.dump());

                } else if (etype == "emerald_chain") {
                    player_data_.emerald_chain.level = elem.value("level", 0);

                } else if (etype == "platform_event") {
                    PlayerEvent pe;
                    pe.config_id = jstr(elem, "config_id");
                    pe.source = jstr(elem, "source");
                    pe.event_type = jstr(elem, "event_type");
                    pe.category = static_cast<EventCategory>(jval<int>(elem, "category", 0));
                    pe.placement_type = jval<int>(elem, "placement_type", 0);
                    pe.group_name = jstr(elem, "group_name");
                    pe.category_group_id = jstr(elem, "category_group_id");

                    if (elem.contains("schedule") && elem["schedule"].is_object()) {
                        auto& s = elem["schedule"];
                        pe.schedule.announce = jval<int64_t>(s, "announce", 0);
                        pe.schedule.start = jval<int64_t>(s, "start", 0);
                        pe.schedule.display = jval<int64_t>(s, "display", 0);
                        pe.schedule.delay = jval<int64_t>(s, "delay", 0);
                        pe.schedule.end = jval<int64_t>(s, "end", 0);
                        pe.schedule.next_start = jval<int64_t>(s, "next_start", 0);
                        pe.schedule.round_number = jval<int>(s, "round_number", 0);
                        pe.schedule.term = jstr(s, "term");
                    }

                    if (elem.contains("ranking") && elem["ranking"].is_object()) {
                        auto& r = elem["ranking"];
                        pe.ranking.id = jstr(r, "id");
                        pe.ranking.position = jval<int>(r, "position", 0);
                        pe.ranking.rank = jval<int>(r, "rank", 0);
                        pe.ranking.score = jval<double>(r, "score", 0.0);
                        pe.ranking.delta = jval<int>(r, "delta", 0);
                        pe.ranking.relative_position = jval<int>(r, "relative_position", 0);
                    }

                    if (elem.contains("entry_data") && elem["entry_data"].is_object()) {
                        auto& e = elem["entry_data"];
                        pe.entry_data.is_registered = jval<bool>(e, "is_registered", false);
                        pe.entry_data.can_claim = jval<bool>(e, "can_claim", false);
                        pe.entry_data.last_claimed_reward_index = jval<int>(e, "last_claimed_reward_index", -1);
                        pe.entry_data.join_forbidden = jval<int>(e, "join_forbidden", 0);
                    }

                    if (elem.contains("metadata") && elem["metadata"].is_object()) {
                        auto& m = elem["metadata"];
                        pe.metadata.is_auto_register = jval<bool>(m, "is_auto_register", false);
                        pe.metadata.auto_reward = jval<bool>(m, "auto_reward", false);
                        pe.metadata.immediate_reward = jval<bool>(m, "immediate_reward", false);
                        pe.metadata.is_cross_server = jval<bool>(m, "is_cross_server", false);
                        pe.metadata.cta = jval<int64_t>(m, "cta", 0);
                        pe.metadata.priority = jval<int64_t>(m, "priority", 0);
                        pe.metadata.icon_asset_id = jstr(m, "icon_asset_id");
                        pe.metadata.battle_pass_link = jstr(m, "battle_pass_link");
                        pe.metadata.battle_pass_resource_id = jstr(m, "battle_pass_resource_id");
                        pe.metadata.battle_pass_type = jval<int>(m, "battle_pass_type", 0);
                        pe.metadata.meta_event_day = jval<int>(m, "meta_event_day", 0);
                        pe.metadata.meta_event_section = jval<int>(m, "meta_event_section", 0);
                        if (m.contains("scoring_info") && m["scoring_info"].is_array()) {
                            for (auto& info : m["scoring_info"]) {
                                EventMetadata::ScoringInfo si;
                                si.id = jval<int>(info, "id", 0);
                                si.icon = jstr(info, "icon");
                                pe.metadata.scoring_info.push_back(std::move(si));
                            }
                        }
                    }

                    if (elem.contains("segments") && elem["segments"].is_array()) {
                        for (auto& seg : elem["segments"]) {
                            EventSegment es;
                            es.type = jval<int>(seg, "type", 0);
                            if (seg.contains("values") && seg["values"].is_array()) {
                                for (auto& v : seg["values"]) {
                                    if (v.is_number()) es.values.push_back(v.get<int64_t>());
                                }
                            }
                            if (seg.contains("rewards") && seg["rewards"].is_array()) {
                                for (auto& rew : seg["rewards"]) {
                                    EventReward er;
                                    er.amount = jval<int64_t>(rew, "amount", 0);
                                    er.type = jstr(rew, "type");
                                    er.level = jstr(rew, "level");
                                    if (rew.contains("position") && rew["position"].is_array()) {
                                        for (auto& p : rew["position"]) {
                                            if (p.is_number()) er.position.push_back(p.get<int64_t>());
                                        }
                                    }
                                    es.rewards.push_back(std::move(er));
                                }
                            }
                            pe.segments.push_back(std::move(es));
                        }
                    }

                    // Upsert by config_id (using hash map for O(1) lookup)
                    auto it = player_data_.event_config_id_to_idx.find(pe.config_id);
                    if (it != player_data_.event_config_id_to_idx.end()) {
                        player_data_.events[it->second] = std::move(pe);
                    } else {
                        player_data_.event_config_id_to_idx[pe.config_id] = player_data_.events.size();
                        player_data_.events.push_back(std::move(pe));
                    }
                }
                // else: unknown type, counted but not processed
                 } catch (const std::exception& e) {
                     deferred_errors.emplace_back(etype + "_parse_error", e.what());
                 }
            }

            player_data_.last_sync = received_at;
            if (saw_job_payload) {
                player_data_.last_job_sync = received_at;
            }
        };

        if (j.is_array()) {
            process_array(j);
        } else if (j.is_object()) {
            // Some endpoints might wrap in an object — handle both
            if (j.contains("data") && j["data"].is_array()) {
                process_array(j["data"]);
            } else {
                // Single object — wrap in array
                json arr = json::array();
                arr.push_back(j);
                process_array(arr);
            }
        }

        // Log deferred errors (outside data_mutex_ to prevent deadlock)
        for (const auto& [etype_err, msg] : deferred_errors) {
            add_sync_event(etype_err, 1, false, msg);
        }

        // Log events per type
        for (auto& [t, c] : type_counts) {
            add_sync_event(t, c, true);
        }
        if (type_counts.empty()) {
            add_sync_event("empty", 0, true, "no typed records in payload");
        }

        // Persist player data to disk
        save_player_data();

        // Notify callback for each type received
        if (data_cb_) {
            for (auto& [t, c] : type_counts) {
                data_cb_(t);
            }
        }

        res.set_content(R"({"status":"ok"})", "application/json");
    });

    // Also handle without trailing slash
    svr.Post("/sync/ingress", [&svr](const httplib::Request& req, httplib::Response& res) {
        // Forward to the slash version
        res.status = 308;
        res.set_header("Location", "/sync/ingress/");
    });

    running_ = true;
    svr.listen("0.0.0.0", port_);
    server_ptr_ = nullptr;
    running_ = false;
}

bool IngressServer::start() {
    if (running_) return true;
    stop_requested_ = false;
    server_thread_ = std::thread([this]() { run_server(); });
    // Wait briefly for server to start
    for (int i = 0; i < 50 && !running_; i++) {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    return running_;
}

void IngressServer::stop() {
    stop_requested_ = true;
    // Tell httplib::Server to stop accepting connections
    if (server_ptr_) {
        static_cast<httplib::Server*>(server_ptr_)->stop();
    }
    // Wait for the server thread to finish cleanly
    if (server_thread_.joinable()) {
        server_thread_.join();
    }
    running_ = false;
}

void IngressServer::save_player_data() {
    // Called under data_mutex_ lock from the POST handler
    auto path = fs::path(data_dir_) / "player_data.json";

    // Derive ops_level from Operations Center (building_id 0) if not already set
    if (player_data_.ops_level <= 0) {
        for (const auto& b : player_data_.buildings) {
            if (b.building_id == 0 && b.level > 0) {
                player_data_.ops_level = b.level;
                break;
            }
        }
    }

    try {
        json j;
        j["ops_level"] = player_data_.ops_level;
        j["player_name"] = player_data_.player_name;

        // Persist last_sync as a unix timestamp (seconds since epoch)
        if (player_data_.last_sync != std::chrono::system_clock::time_point{}) {
            j["last_sync"] = std::chrono::duration_cast<std::chrono::seconds>(
                player_data_.last_sync.time_since_epoch()).count();
        }
        if (player_data_.last_job_sync != std::chrono::system_clock::time_point{}) {
            j["last_job_sync"] = std::chrono::duration_cast<std::chrono::seconds>(
                player_data_.last_job_sync.time_since_epoch()).count();
        }

        json officers = json::array();
        for (auto& o : player_data_.officers) {
            officers.push_back({{"oid", o.officer_id}, {"level", o.level},
                {"rank", o.rank}, {"shard_count", o.shard_count}});
        }
        j["officers"] = officers;

        json ships = json::array();
        for (auto& s : player_data_.ships) {
            json sj = {{"psid", s.ship_id}, {"hull_id", s.hull_id},
                {"tier", s.tier}, {"level", s.level}, {"level_pct", s.level_percentage}};
            if (!s.components.empty()) {
                sj["components"] = s.components;
            }
            ships.push_back(sj);
        }
        j["ships"] = ships;

        json research = json::array();
        for (auto& r : player_data_.researches) {
            research.push_back({{"rid", r.research_id}, {"level", r.level}});
        }
        j["research"] = research;

        json buildings = json::array();
        for (auto& b : player_data_.buildings) {
            buildings.push_back({{"bid", b.building_id}, {"level", b.level}});
        }
        j["buildings"] = buildings;

        json resources = json::array();
        for (auto& r : player_data_.resources) {
            resources.push_back({{"rid", r.resource_id}, {"amount", r.amount}});
        }
        j["resources"] = resources;

        json buffs = json::array();
        for (auto& b : player_data_.buffs) {
            json bj = {{"bid", b.buff_id}, {"level", b.level}, {"expired", b.expired}};
            if (b.expiry_time.has_value()) {
                bj["expiry"] = b.expiry_time.value();
            }
            buffs.push_back(bj);
        }
        j["buffs"] = buffs;

        json jobs = json::array();
        for (auto& jb : player_data_.jobs) {
            jobs.push_back({{"uuid", jb.uuid}, {"type", jb.job_type},
                {"start", jb.start_time}, {"duration", jb.duration},
                {"reduction", jb.reduction}, {"rid", jb.research_id},
                {"bid", jb.building_id},
                {"level", jb.level}, {"completed", jb.completed}});
        }
        j["jobs"] = jobs;

        json inventory = json::array();
        for (auto& i : player_data_.inventory) {
            inventory.push_back({{"item_type", i.item_type},
                {"refid", i.ref_id}, {"count", i.count}});
        }
        j["inventory"] = inventory;

        json slots = json::array();
        for (auto& s : player_data_.slots) {
            json sj = {{"sid", s.slot_id}, {"slot_type", s.slot_type},
                {"spec_id", s.spec_id}, {"item_id", s.item_id}};
            if (s.expiry_time.has_value()) {
                sj["expiry"] = s.expiry_time.value();
            }
            slots.push_back(sj);
        }
        j["slots"] = slots;

        json traits = json::array();
        for (auto& t : player_data_.traits) {
            traits.push_back({{"oid", t.officer_id}, {"tid", t.trait_id}, {"level", t.level}});
        }
        j["traits"] = traits;

        json techs = json::array();
        for (auto& t : player_data_.techs) {
            techs.push_back({{"fid", t.tech_id}, {"tier", t.tier},
                {"level", t.level}, {"shards", t.shard_count}});
        }
        j["techs"] = techs;

        json missions = json::array();
        for (auto& m : player_data_.missions) {
            missions.push_back({{"mid", m.mission_id}, {"active", m.active}});
        }
        j["missions"] = missions;

        json events = json::array();
        for (auto& ev : player_data_.events) {
            json ej = {
                {"config_id", ev.config_id},
                {"source", ev.source},
                {"event_type", ev.event_type},
                {"category", static_cast<int>(ev.category)},
                {"placement_type", ev.placement_type},
                {"group_name", ev.group_name},
                {"category_group_id", ev.category_group_id},
                {"schedule", {
                    {"announce", ev.schedule.announce},
                    {"start", ev.schedule.start},
                    {"display", ev.schedule.display},
                    {"delay", ev.schedule.delay},
                    {"end", ev.schedule.end},
                    {"next_start", ev.schedule.next_start},
                    {"round_number", ev.schedule.round_number},
                    {"term", ev.schedule.term},
                }},
                {"ranking", {
                    {"id", ev.ranking.id},
                    {"position", ev.ranking.position},
                    {"rank", ev.ranking.rank},
                    {"score", ev.ranking.score},
                    {"delta", ev.ranking.delta},
                    {"relative_position", ev.ranking.relative_position},
                }},
                {"entry_data", {
                    {"is_registered", ev.entry_data.is_registered},
                    {"can_claim", ev.entry_data.can_claim},
                    {"last_claimed", ev.entry_data.last_claimed_reward_index},
                    {"join_forbidden", ev.entry_data.join_forbidden},
                }},
            };

            json scoring = json::array();
            for (auto& info : ev.metadata.scoring_info) {
                scoring.push_back({{"id", info.id}, {"icon", info.icon}});
            }
            ej["metadata"] = {
                {"is_auto_register", ev.metadata.is_auto_register},
                {"auto_reward", ev.metadata.auto_reward},
                {"immediate_reward", ev.metadata.immediate_reward},
                {"is_cross_server", ev.metadata.is_cross_server},
                {"cta", ev.metadata.cta},
                {"priority", ev.metadata.priority},
                {"icon_asset_id", ev.metadata.icon_asset_id},
                {"battle_pass_link", ev.metadata.battle_pass_link},
                {"battle_pass_resource_id", ev.metadata.battle_pass_resource_id},
                {"battle_pass_type", ev.metadata.battle_pass_type},
                {"meta_event_day", ev.metadata.meta_event_day},
                {"meta_event_section", ev.metadata.meta_event_section},
                {"scoring_info", scoring},
            };

            json segments = json::array();
            for (auto& seg : ev.segments) {
                json rewards = json::array();
                for (auto& reward : seg.rewards) {
                    rewards.push_back({
                        {"position", reward.position},
                        {"amount", reward.amount},
                        {"type", reward.type},
                        {"level", reward.level},
                    });
                }
                segments.push_back({
                    {"type", seg.type},
                    {"values", seg.values},
                    {"rewards", rewards},
                });
            }
            ej["segments"] = segments;
            events.push_back(ej);
        }
        j["events"] = events;

        j["emerald_chain_level"] = player_data_.emerald_chain.level;

        std::ofstream f(path);
        if (f) f << j.dump(2);
    } catch (...) {
        // Best effort — don't crash the server
    }
}

void IngressServer::load_player_data() {
    auto path = fs::path(data_dir_) / "player_data.json";
    if (!fs::exists(path)) return;

    try {
        std::ifstream f(path);
        if (!f) return;
        json j = json::parse(f);

        std::lock_guard<std::mutex> lock(data_mutex_);
        player_data_.ops_level = j.value("ops_level", 0);
        player_data_.player_name = j.value("player_name", "");

        // Restore last_sync timestamp
        if (j.contains("last_sync") && j["last_sync"].is_number()) {
            auto epoch_secs = j["last_sync"].get<int64_t>();
            player_data_.last_sync = std::chrono::system_clock::time_point(
                std::chrono::seconds(epoch_secs));
        }
        if (j.contains("last_job_sync") && j["last_job_sync"].is_number()) {
            auto epoch_secs = j["last_job_sync"].get<int64_t>();
            player_data_.last_job_sync = std::chrono::system_clock::time_point(
                std::chrono::seconds(epoch_secs));
        }

        if (j.contains("officers") && j["officers"].is_array()) {
            player_data_.officers.clear();
            for (auto& o : j["officers"]) {
                PlayerOfficer po;
                po.officer_id = o.value("oid", (int64_t)0);
                po.level = o.value("level", 0);
                po.rank = o.value("rank", 0);
                po.shard_count = o.value("shard_count", 0);
                player_data_.officers.push_back(po);
            }
        }
        if (j.contains("ships") && j["ships"].is_array()) {
            player_data_.ships.clear();
            for (auto& s : j["ships"]) {
                PlayerShip ps;
                ps.ship_id = s.value("psid", (int64_t)0);
                ps.hull_id = s.value("hull_id", (int64_t)0);
                ps.tier = s.value("tier", 0);
                ps.level = s.value("level", 0);
                ps.level_percentage = s.value("level_pct", 0.0);
                if (s.contains("components") && s["components"].is_array()) {
                    for (auto& comp : s["components"]) {
                        if (comp.is_number()) ps.components.push_back(comp.get<int64_t>());
                    }
                }
                player_data_.ships.push_back(ps);
            }
        }
        if (j.contains("research") && j["research"].is_array()) {
            player_data_.researches.clear();
            for (auto& r : j["research"]) {
                PlayerResearch pr;
                pr.research_id = r.value("rid", (int64_t)0);
                pr.level = r.value("level", 0);
                player_data_.researches.push_back(pr);
            }
        }
        if (j.contains("buildings") && j["buildings"].is_array()) {
            player_data_.buildings.clear();
            for (auto& b : j["buildings"]) {
                PlayerBuilding pb;
                pb.building_id = b.value("bid", (int64_t)0);
                pb.level = b.value("level", 0);
                player_data_.buildings.push_back(pb);
            }
        }
        if (j.contains("resources") && j["resources"].is_array()) {
            player_data_.resources.clear();
            for (auto& r : j["resources"]) {
                PlayerResource pr;
                pr.resource_id = r.value("rid", (int64_t)0);
                pr.amount = r.value("amount", (int64_t)0);
                player_data_.resources.push_back(pr);
            }
        }
        if (j.contains("buffs") && j["buffs"].is_array()) {
            player_data_.buffs.clear();
            for (auto& b : j["buffs"]) {
                PlayerBuff pb;
                pb.buff_id = b.value("bid", (int64_t)0);
                pb.level = b.value("level", 0);
                if (b.contains("expiry") && b["expiry"].is_number()) {
                    pb.expiry_time = b["expiry"].get<int64_t>();
                }
                pb.expired = b.value("expired", false);
                player_data_.buffs.push_back(pb);
            }
        }
        if (j.contains("jobs") && j["jobs"].is_array()) {
            player_data_.jobs.clear();
            for (auto& jb : j["jobs"]) {
                PlayerJob pj;
                pj.uuid = jb.value("uuid", "");
                pj.job_type = jb.value("type", 0);
                pj.start_time = jb.value("start", (int64_t)0);
                pj.duration = jb.value("duration", 0);
                pj.reduction = jb.value("reduction", 0);
                pj.research_id = jb.value("rid", (int64_t)0);
                pj.building_id = jb.value("bid", (int64_t)0);
                pj.level = jb.value("level", 0);
                pj.completed = jb.value("completed", false);
                player_data_.jobs.push_back(pj);
            }
            if (player_data_.last_job_sync == std::chrono::system_clock::time_point{}) {
                int64_t latest_job_start = 0;
                for (const auto& job : player_data_.jobs) {
                    latest_job_start = std::max(latest_job_start, job.start_time);
                }
                if (latest_job_start > 0) {
                    player_data_.last_job_sync = std::chrono::system_clock::time_point(
                        std::chrono::seconds(latest_job_start));
                }
            }
        }
        if (j.contains("inventory") && j["inventory"].is_array()) {
            player_data_.inventory.clear();
            for (auto& i : j["inventory"]) {
                PlayerInventoryItem pi;
                pi.item_type = i.value("item_type", 0);
                pi.ref_id = i.value("refid", (int64_t)0);
                pi.count = i.value("count", (int64_t)0);
                player_data_.inventory.push_back(pi);
            }
        }
        if (j.contains("slots") && j["slots"].is_array()) {
            player_data_.slots.clear();
            for (auto& s : j["slots"]) {
                PlayerSlot ps;
                ps.slot_id = s.value("sid", (int64_t)0);
                ps.slot_type = s.value("slot_type", 0);
                ps.spec_id = s.value("spec_id", (int64_t)0);
                ps.item_id = s.value("item_id", (int64_t)0);
                if (s.contains("expiry") && s["expiry"].is_number()) {
                    ps.expiry_time = s["expiry"].get<int64_t>();
                }
                player_data_.slots.push_back(ps);
            }
        }
        if (j.contains("traits") && j["traits"].is_array()) {
            player_data_.traits.clear();
            for (auto& t : j["traits"]) {
                PlayerTrait pt;
                pt.officer_id = t.value("oid", (int64_t)0);
                pt.trait_id = t.value("tid", (int64_t)0);
                pt.level = t.value("level", 0);
                player_data_.traits.push_back(pt);
            }
        }
        if (j.contains("techs") && j["techs"].is_array()) {
            player_data_.techs.clear();
            for (auto& t : j["techs"]) {
                PlayerTech pt;
                pt.tech_id = t.value("fid", (int64_t)0);
                pt.tier = t.value("tier", 0);
                pt.level = t.value("level", 0);
                pt.shard_count = t.value("shards", 0);
                player_data_.techs.push_back(pt);
            }
        }
        if (j.contains("missions") && j["missions"].is_array()) {
            player_data_.missions.clear();
            for (auto& m : j["missions"]) {
                PlayerMission pm;
                pm.mission_id = m.value("mid", (int64_t)0);
                pm.active = m.value("active", false);
                player_data_.missions.push_back(pm);
            }
        }
        if (j.contains("events") && j["events"].is_array()) {
            player_data_.events.clear();
            for (auto& ev : j["events"]) {
                PlayerEvent pe;
                pe.config_id = ev.value("config_id", "");
                pe.source = ev.value("source", "");
                pe.event_type = ev.value("event_type", "");
                pe.category = static_cast<EventCategory>(ev.value("category", 0));
                pe.placement_type = ev.value("placement_type", 0);
                pe.group_name = ev.value("group_name", "");
                pe.category_group_id = ev.value("category_group_id", "");
                if (ev.contains("schedule") && ev["schedule"].is_object()) {
                    auto& s = ev["schedule"];
                    pe.schedule.announce = s.value("announce", (int64_t)0);
                    pe.schedule.start = s.value("start", (int64_t)0);
                    pe.schedule.display = s.value("display", (int64_t)0);
                    pe.schedule.delay = s.value("delay", (int64_t)0);
                    pe.schedule.end = s.value("end", (int64_t)0);
                    pe.schedule.next_start = s.value("next_start", (int64_t)0);
                    pe.schedule.round_number = s.value("round_number", 0);
                    if (s.contains("term") && s["term"].is_string()) {
                        pe.schedule.term = s["term"].get<std::string>();
                    }
                }
                if (ev.contains("ranking") && ev["ranking"].is_object()) {
                    auto& r = ev["ranking"];
                    pe.ranking.id = r.value("id", "");
                    pe.ranking.position = r.value("position", 0);
                    pe.ranking.rank = r.value("rank", 0);
                    pe.ranking.score = r.value("score", 0.0);
                    pe.ranking.delta = r.value("delta", 0);
                    pe.ranking.relative_position = r.value("relative_position", 0);
                }
                if (ev.contains("entry_data") && ev["entry_data"].is_object()) {
                    auto& e = ev["entry_data"];
                    pe.entry_data.is_registered = e.value("is_registered", false);
                    pe.entry_data.can_claim = e.value("can_claim", false);
                    pe.entry_data.last_claimed_reward_index = e.value("last_claimed", -1);
                    pe.entry_data.join_forbidden = e.value("join_forbidden", 0);
                }
                pe.metadata.priority = ev.value("priority", (int64_t)0);
                if (ev.contains("metadata") && ev["metadata"].is_object()) {
                    auto& m = ev["metadata"];
                    pe.metadata.is_auto_register = m.value("is_auto_register", false);
                    pe.metadata.auto_reward = m.value("auto_reward", false);
                    pe.metadata.immediate_reward = m.value("immediate_reward", false);
                    pe.metadata.is_cross_server = m.value("is_cross_server", false);
                    pe.metadata.cta = m.value("cta", (int64_t)0);
                    pe.metadata.priority = m.value("priority", pe.metadata.priority);
                    pe.metadata.icon_asset_id = m.value("icon_asset_id", "");
                    pe.metadata.battle_pass_link = m.value("battle_pass_link", "");
                    pe.metadata.battle_pass_resource_id = m.value("battle_pass_resource_id", "");
                    pe.metadata.battle_pass_type = m.value("battle_pass_type", 0);
                    pe.metadata.meta_event_day = m.value("meta_event_day", 0);
                    pe.metadata.meta_event_section = m.value("meta_event_section", 0);
                    if (m.contains("scoring_info") && m["scoring_info"].is_array()) {
                        for (auto& info : m["scoring_info"]) {
                            EventMetadata::ScoringInfo si;
                            si.id = info.value("id", 0);
                            si.icon = info.value("icon", "");
                            pe.metadata.scoring_info.push_back(std::move(si));
                        }
                    }
                }
                if (ev.contains("segments") && ev["segments"].is_array()) {
                    for (auto& seg : ev["segments"]) {
                        EventSegment es;
                        es.type = seg.value("type", 0);
                        if (seg.contains("values") && seg["values"].is_array()) {
                            for (auto& v : seg["values"]) {
                                if (v.is_number()) es.values.push_back(v.get<int64_t>());
                            }
                        }
                        if (seg.contains("rewards") && seg["rewards"].is_array()) {
                            for (auto& rew : seg["rewards"]) {
                                EventReward er;
                                er.amount = rew.value("amount", (int64_t)0);
                                er.type = rew.value("type", "");
                                er.level = rew.value("level", "");
                                if (rew.contains("position") && rew["position"].is_array()) {
                                    for (auto& p : rew["position"]) {
                                        if (p.is_number()) er.position.push_back(p.get<int64_t>());
                                    }
                                }
                                es.rewards.push_back(std::move(er));
                            }
                        }
                        pe.segments.push_back(std::move(es));
                    }
                }
                player_data_.events.push_back(std::move(pe));
            }
        }

        player_data_.emerald_chain.level = j.value("emerald_chain_level", 0);

    } catch (...) {
        // Best effort
    }

    // Derive ops_level from Operations Center (building_id 0) if not already set
    // (the JSON may have ops_level=0 if it was saved before this derivation existed)
    if (player_data_.ops_level <= 0) {
        for (const auto& b : player_data_.buildings) {
            if (b.building_id == 0 && b.level > 0) {
                player_data_.ops_level = b.level;
                break;
            }
        }
    }

    // Rebuild indices for O(1) lookup performance (PERF FIX)
    player_data_.rebuild_indices();
}

} // namespace stfc
