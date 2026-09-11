#pragma once

#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>
#include <map>
#include <unordered_map>
#include <optional>
#include <chrono>

namespace stfc {

// Hash function for std::pair<int64_t, int64_t> (for trait indices)
struct hash_pair {
    size_t operator()(const std::pair<int64_t, int64_t>& p) const {
        return std::hash<int64_t>()(p.first) ^ (std::hash<int64_t>()(p.second) << 1);
    }
};

// ---------------------------------------------------------------------------
// Static game data (from api.spocks.club)
// ---------------------------------------------------------------------------

struct OfficerStats {
    int level = 0;
    double attack = 0.0;
    double defense = 0.0;
    double health = 0.0;
};

struct OfficerRank {
    int rank = 0;
    // Rank costs, shard requirements, etc. added later
};

struct AbilityValue {
    double value = 0.0;
    double chance = 0.0;
};

struct OfficerAbility {
    int64_t id = 0;
    bool value_is_percentage = false;
    std::vector<AbilityValue> values;
};

struct Officer {
    int64_t id = 0;
    int art_id = 0;
    int loca_id = 0;
    int64_t faction = 0;
    int officer_class = 0;    // 1=command, 2=science, 3=engineering
    int rarity = 0;           // 1=common, 2=uncommon, 3=rare, 4=epic
    int64_t synergy_id = 0;
    int max_rank = 0;
    OfficerAbility ability;
    OfficerAbility captain_ability;
    OfficerAbility below_decks_ability;   // BDA — only present on below-deck officers
    bool has_bda = false;                 // true when below_decks_ability is populated
    std::vector<OfficerStats> stats;
    std::vector<int> level_xp;       // XP per level
    std::vector<OfficerRank> ranks;

    // Translated fields (populated from translations endpoint)
    std::string name;
    std::string short_name;
    std::string description;
    std::string flavor_text;
    std::string group_name;       // synergy group name
};

// ---------------------------------------------------------------------------
// Ship data
// ---------------------------------------------------------------------------

struct ShipBuildCost {
    int64_t resource_id = 0;
    int64_t amount = 0;
};

struct ShipLevel {
    int level = 0;
    int xp = 0;
    double shield = 0.0;
    double health = 0.0;
};

struct ShipCrewSlot {
    int slots = 0;
    int unlock_level = 0;
};

struct Ship {
    int64_t id = 0;
    int art_id = 0;
    int loca_id = 0;
    int max_tier = 0;
    int rarity = 0;
    int grade = 0;
    int scrap_level = -1;
    int build_time_seconds = 0;
    int64_t faction = -1;
    int blueprints_required = 0;
    int hull_type = 0;           // 0=interceptor, 1=survey, 2=explorer, 3=battleship
    int max_level = 0;
    std::vector<ShipBuildCost> build_cost;
    std::vector<ShipCrewSlot> crew_slots;
    std::vector<ShipLevel> levels;

    // Translated
    std::string name;
    std::string description;
    std::string ability_name;
    std::string ability_description;
};

// ---------------------------------------------------------------------------
// Research data
// ---------------------------------------------------------------------------

struct ResearchBuff {
    int64_t id = 0;
    bool value_is_percentage = false;
    std::vector<AbilityValue> values;
};

struct ResearchCost {
    int64_t resource_id = 0;
    int64_t amount = 0;
};

struct ResearchRequirement {
    int requirement_type = 0;      // 1=building, 2=research; other values are kept as opaque blockers
    int64_t requirement_id = 0;
    int requirement_level = 0;
};

struct ResearchLevel {
    int id = 0;                    // Level number for this research node
    int generation = 0;
    int grade = 0;
    int64_t military_might = 0;
    int research_time_seconds = 0;
    int hard_currency_cost = 0;
    std::vector<ResearchCost> costs;
    std::vector<ResearchRequirement> requirements;
};

struct Research {
    int64_t id = 0;
    int art_id = 0;
    int loca_id = 0;
    int view_level = 0;
    int unlock_level = 0;
    int64_t research_tree = 0;
    int generation = 0;
    int row = 0;
    int column = 0;
    bool doubler = false;
    std::vector<ResearchBuff> buffs;
    std::vector<ResearchLevel> levels;

    // Translated
    std::string name;
    std::string description;
};

// ---------------------------------------------------------------------------
// Building data
// ---------------------------------------------------------------------------

struct BuildingRequirement {
    std::string requirement_type;
    int requirement_id = 0;
    int requirement_level = 0;
};

struct BuildingLevel {
    int id = 0;
    int64_t player_strength = 0;
    int64_t strength = 0;
    int generation = 0;
    int build_time_seconds = 0;
    std::vector<ShipBuildCost> costs;
    int hard_currency_cost = 0;
    std::vector<BuildingRequirement> requirements;
};

struct Building {
    int64_t id = 0;
    std::vector<BuildingLevel> levels;

    // Translated
    std::string name;
    std::string description;
};

// ---------------------------------------------------------------------------
// Resource data
// ---------------------------------------------------------------------------

struct Resource {
    int64_t id = 0;
    std::string name;
    std::string description;
};

// ---------------------------------------------------------------------------
// Hostile data
// ---------------------------------------------------------------------------

struct Hostile {
    int64_t id = 0;
    std::string name;
    std::string description;
};

// ---------------------------------------------------------------------------
// Player data (from community mod sync)
// ---------------------------------------------------------------------------

struct PlayerOfficer {
    int64_t officer_id = 0;
    int level = 0;
    int rank = 0;
    int shard_count = 0;
    double attack = 0.0;
    double defense = 0.0;
    double health = 0.0;
    std::string name;  // resolved from game data
};

struct PlayerShip {
    int64_t ship_id = 0;  // psid from mod
    int64_t hull_id = 0;
    int tier = 0;
    int level = 0;
    double level_percentage = 0.0;
    std::vector<int64_t> components;  // installed ship component IDs
    std::string name;  // resolved from game data
};

struct PlayerResearch {
    int64_t research_id = 0;
    int level = 0;
    std::string name;  // resolved from game data
};

struct PlayerBuilding {
    int64_t building_id = 0;
    int level = 0;
    std::string name;  // resolved from game data
};

struct PlayerResource {
    int64_t resource_id = 0;
    int64_t amount = 0;
    std::string name;  // resolved from game data
};

struct PlayerBuff {
    int64_t buff_id = 0;
    int level = 0;
    std::optional<int64_t> expiry_time;  // nullopt = permanent, value = unix timestamp
    bool expired = false;
};

struct PlayerJob {
    std::string uuid;
    int job_type = 0;
    int64_t start_time = 0;
    int duration = 0;        // seconds
    int reduction = 0;       // seconds reduced
    int64_t research_id = 0; // associated research if applicable
    int64_t building_id = 0; // associated building if applicable
    int level = 0;
    bool completed = false;
};

struct PlayerInventoryItem {
    int item_type = 0;
    int64_t ref_id = 0;
    int64_t count = 0;
};

struct PlayerSlot {
    int64_t slot_id = 0;
    int slot_type = 0;
    int64_t spec_id = 0;
    int64_t item_id = 0;
    std::optional<int64_t> expiry_time;  // from params.expiry_time if present
};

struct PlayerTrait {
    int64_t officer_id = 0;
    int64_t trait_id = 0;
    int level = 0;
};

struct PlayerTech {
    int64_t tech_id = 0;
    int tier = 0;
    int level = 0;
    int shard_count = 0;
};

struct PlayerMission {
    int64_t mission_id = 0;
    bool active = false;   // true = in-progress, false = completed
};

struct PlayerEmeraldChain {
    int level = 0;
};

// ---------------------------------------------------------------------------
// Event data (from platform events sync — solo events, battlepasses, etc.)
// ---------------------------------------------------------------------------

enum class EventCategory {
    Standard = 0,
    DailyGoals = 1,
    DailyMilestone = 2,
    Leaderboard = 3,
    Stat = 4,
    BattlePassSeason = 5,
    BattlePassEvent = 6,
    TreasuryProgress = 7,
    TreasuryReward = 8,
    ServerClashEvent = 9,
    WebStoreEvent = 10,
    PlayerLifecycle = 11,
    FieldTraining = 12,
    FtCategory = 13,
    Cutscenes = 14,
    MinigameCategory = 15,
    MinigameStage = 16,
    WarChest = 17,
    AllianceGame = 18,
    AllianceGameTask = 19,
    MetaEventCategory = 20,
    MetaEventObjective = 21,
    Invasion = 22,
    LoopMuseum = 23,
    LoopMuseumTask = 24,
    PlcBpSeason = 25,
    PlcBpEvent = 26,
    ProgressionReward = 27,
    SpecialEvent = 28,
};

inline const char* event_category_str(EventCategory cat) {
    switch (cat) {
        case EventCategory::Standard: return "Solo Event";
        case EventCategory::DailyGoals: return "Daily Goals";
        case EventCategory::DailyMilestone: return "Daily Milestone";
        case EventCategory::Leaderboard: return "Leaderboard";
        case EventCategory::Stat: return "Stat";
        case EventCategory::BattlePassSeason: return "Battle Pass Season";
        case EventCategory::BattlePassEvent: return "Battle Pass Event";
        case EventCategory::TreasuryProgress: return "Treasury Progress";
        case EventCategory::TreasuryReward: return "Treasury Reward";
        case EventCategory::ServerClashEvent: return "Server Clash";
        case EventCategory::WebStoreEvent: return "Web Store";
        case EventCategory::PlayerLifecycle: return "Player Lifecycle";
        case EventCategory::FieldTraining: return "Field Training";
        case EventCategory::FtCategory: return "FT Category";
        case EventCategory::Cutscenes: return "Cutscenes";
        case EventCategory::MinigameCategory: return "Minigame";
        case EventCategory::MinigameStage: return "Minigame Stage";
        case EventCategory::WarChest: return "War Chest";
        case EventCategory::AllianceGame: return "Alliance Game";
        case EventCategory::AllianceGameTask: return "Alliance Task";
        case EventCategory::MetaEventCategory: return "Meta Event";
        case EventCategory::MetaEventObjective: return "Meta Objective";
        case EventCategory::Invasion: return "Invasion";
        case EventCategory::LoopMuseum: return "Loop Museum";
        case EventCategory::LoopMuseumTask: return "Loop Museum Task";
        case EventCategory::PlcBpSeason: return "PLC BP Season";
        case EventCategory::PlcBpEvent: return "PLC BP Event";
        case EventCategory::ProgressionReward: return "Progression Reward";
        case EventCategory::SpecialEvent: return "Special Event";
        default: return "Unknown";
    }
}

struct EventSchedule {
    int64_t announce = 0;    // unix timestamp
    int64_t start = 0;
    int64_t display = 0;
    int64_t delay = 0;
    int64_t end = 0;
    int64_t next_start = 0;
    int round_number = 0;
    std::string term;
};

struct EventRanking {
    std::string id;
    int position = 0;
    int rank = 0;
    double score = 0.0;
    int delta = 0;
    int relative_position = 0;
};

struct EventEntryData {
    bool is_registered = false;
    bool can_claim = false;
    int last_claimed_reward_index = -1;
    int join_forbidden = 0;           // 0=none, 1=event in progress
};

struct EventReward {
    std::vector<int64_t> position;    // milestone thresholds
    int64_t amount = 0;
    std::string type;                 // e.g. "chest_15271138"
    std::string level;
};

struct EventSegment {
    int type = 0;                     // SegmentType enum (0=all, 1=range, 7=rangemulti, etc.)
    std::vector<int64_t> values;
    std::vector<EventReward> rewards;
};

struct EventMetadata {
    bool is_auto_register = false;
    bool auto_reward = false;
    bool immediate_reward = false;
    bool is_cross_server = false;
    int64_t cta = 0;
    int64_t priority = 0;
    std::string icon_asset_id;
    std::string battle_pass_link;
    std::string battle_pass_resource_id;
    int battle_pass_type = 0;
    int meta_event_day = 0;
    int meta_event_section = 0;
    struct ScoringInfo {
        int id = 0;
        std::string icon;
    };
    std::vector<ScoringInfo> scoring_info;
};

struct PlayerEvent {
    std::string config_id;
    std::string source;
    std::string event_type;           // e.g. "tournament"
    EventCategory category = EventCategory::Standard;
    int placement_type = 0;           // 0=position, 1=milestone, 2=relative
    std::string group_name;
    std::string category_group_id;

    EventSchedule schedule;
    EventRanking ranking;
    EventEntryData entry_data;
    EventMetadata metadata;
    std::vector<EventSegment> segments;

    // Computed helpers
    bool is_active() const {
        auto now = std::chrono::duration_cast<std::chrono::seconds>(
            std::chrono::system_clock::now().time_since_epoch()).count();
        return schedule.start > 0 && schedule.end > 0 &&
               now >= schedule.start && now < schedule.end;
    }

    int remaining_seconds() const {
        auto now = std::chrono::duration_cast<std::chrono::seconds>(
            std::chrono::system_clock::now().time_since_epoch()).count();
        if (schedule.end <= 0) return -1;
        return static_cast<int>(schedule.end - now);
    }

    int reward_tier_count() const {
        int count = 0;
        for (const auto& segment : segments) {
            count += static_cast<int>(segment.rewards.size());
        }
        return count;
    }

    bool has_manual_claimable_reward(int64_t now_epoch = 0) const {
        if (!entry_data.can_claim) return false;
        if (metadata.auto_reward || metadata.immediate_reward) return false;
        if (reward_tier_count() <= 0) return false;

        if (now_epoch <= 0) {
            now_epoch = std::chrono::duration_cast<std::chrono::seconds>(
                std::chrono::system_clock::now().time_since_epoch()).count();
        }
        if (schedule.start > 0 && now_epoch < schedule.start) return false;
        if (schedule.end > 0 && now_epoch > schedule.end + 24LL * 3600) return false;
        return true;
    }
};

// ---------------------------------------------------------------------------
// Aggregate game data cache
// ---------------------------------------------------------------------------

struct EventDataStatus {
    int64_t checked_at = 0;
    int cache_age_hours = -1;
    int consumable_count = 0;
    bool checked = false;
    bool stale = true;
    bool fallback_names = true;
    bool reward_definitions_available = false;
    std::string source;
    std::string warning;
};

struct GameData {
    std::map<int64_t, Officer> officers;
    std::map<int64_t, Ship> ships;
    std::map<int64_t, Research> researches;
    std::map<int64_t, Building> buildings;
    std::map<int64_t, Resource> resources;
    std::map<int64_t, Hostile> hostiles;

    // Translation maps: id -> {key -> text}
    std::map<std::string, std::map<std::string, std::string>> officer_translations;
    std::map<std::string, std::map<std::string, std::string>> ship_translations;
    std::map<std::string, std::map<std::string, std::string>> research_translations;
    std::map<std::string, std::map<std::string, std::string>> building_translations;

    EventDataStatus event_data_status;
    std::map<std::string, std::string> event_label_overrides;
};

struct PlayerData {
    std::vector<PlayerOfficer> officers;
    std::vector<PlayerShip> ships;
    std::vector<PlayerResearch> researches;
    std::vector<PlayerBuilding> buildings;
    std::vector<PlayerResource> resources;
    std::vector<PlayerBuff> buffs;
    std::vector<PlayerJob> jobs;
    std::vector<PlayerInventoryItem> inventory;
    std::vector<PlayerSlot> slots;
    std::vector<PlayerTrait> traits;
    std::vector<PlayerTech> techs;
    std::vector<PlayerMission> missions;
    std::vector<PlayerEvent> events;
    PlayerEmeraldChain emerald_chain;
    int ops_level = 0;
    std::string player_name;
    std::chrono::system_clock::time_point last_sync;
    std::chrono::system_clock::time_point last_job_sync;

    // Stream version tracking for first-sync handling (DATA LOSS FIX)
    // Instead of clearing all data on X-PRIME-SYNC header, we track versions
    // to allow multiple concurrent streams safely
    int64_t officer_stream_version = 0;
    int64_t ship_stream_version = 0;
    int64_t research_stream_version = 0;
    int64_t building_stream_version = 0;
    int64_t resource_stream_version = 0;
    int64_t buff_stream_version = 0;
    int64_t job_stream_version = 0;
    int64_t event_stream_version = 0;

    // Index maps for O(1) lookups during upsert (PERF FIX)
    std::unordered_map<int64_t, size_t> officer_id_to_idx;
    std::unordered_map<int64_t, size_t> ship_id_to_idx;
    std::unordered_map<int64_t, size_t> research_id_to_idx;
    std::unordered_map<int64_t, size_t> building_id_to_idx;
    std::unordered_map<int64_t, size_t> resource_id_to_idx;
    std::unordered_map<int64_t, size_t> buff_id_to_idx;
    std::unordered_map<int64_t, size_t> tech_id_to_idx;
    std::unordered_map<std::string, size_t> job_uuid_to_idx;
    std::unordered_map<std::string, size_t> event_config_id_to_idx;
    std::unordered_map<std::pair<int64_t, int64_t>, size_t, hash_pair> trait_key_to_idx;
    std::unordered_map<int64_t, size_t> slot_id_to_idx;
    std::unordered_map<int64_t, size_t> mission_id_to_idx;

    // Rebuild all indices from current vectors (call after loading or during sync)
    void rebuild_indices() {
        officer_id_to_idx.clear();
        for (size_t i = 0; i < officers.size(); ++i) {
            officer_id_to_idx[officers[i].officer_id] = i;
        }
        ship_id_to_idx.clear();
        for (size_t i = 0; i < ships.size(); ++i) {
            ship_id_to_idx[ships[i].ship_id] = i;
        }
        research_id_to_idx.clear();
        for (size_t i = 0; i < researches.size(); ++i) {
            research_id_to_idx[researches[i].research_id] = i;
        }
        building_id_to_idx.clear();
        for (size_t i = 0; i < buildings.size(); ++i) {
            building_id_to_idx[buildings[i].building_id] = i;
        }
        resource_id_to_idx.clear();
        for (size_t i = 0; i < resources.size(); ++i) {
            resource_id_to_idx[resources[i].resource_id] = i;
        }
        buff_id_to_idx.clear();
        for (size_t i = 0; i < buffs.size(); ++i) {
            buff_id_to_idx[buffs[i].buff_id] = i;
        }
        tech_id_to_idx.clear();
        for (size_t i = 0; i < techs.size(); ++i) {
            tech_id_to_idx[techs[i].tech_id] = i;
        }
        job_uuid_to_idx.clear();
        for (size_t i = 0; i < jobs.size(); ++i) {
            job_uuid_to_idx[jobs[i].uuid] = i;
        }
        event_config_id_to_idx.clear();
        for (size_t i = 0; i < events.size(); ++i) {
            event_config_id_to_idx[events[i].config_id] = i;
        }
        trait_key_to_idx.clear();
        for (size_t i = 0; i < traits.size(); ++i) {
            auto key = std::make_pair(traits[i].officer_id, traits[i].trait_id);
            trait_key_to_idx[key] = i;
        }
        slot_id_to_idx.clear();
        for (size_t i = 0; i < slots.size(); ++i) {
            slot_id_to_idx[slots[i].slot_id] = i;
        }
        mission_id_to_idx.clear();
        for (size_t i = 0; i < missions.size(); ++i) {
            mission_id_to_idx[missions[i].mission_id] = i;
        }
    }
};

inline int player_research_level(const PlayerData& pd, int64_t research_id) {
    for (const auto& research : pd.researches) {
        if (research.research_id == research_id) return research.level;
    }
    return -1;
}

inline int player_building_level(const PlayerData& pd, int64_t building_id) {
    for (const auto& building : pd.buildings) {
        if (building.building_id == building_id) return building.level;
    }
    return -1;
}

inline bool completed_job_already_reflected(const PlayerData& pd, const PlayerJob& job) {
    if (!job.completed) return false;
    if (job.research_id != 0) {
        int current = player_research_level(pd, job.research_id);
        if (current >= job.level) return true;
    }
    if (job.building_id != 0) {
        int current = player_building_level(pd, job.building_id);
        if (current >= job.level) return true;
    }
    return false;
}

inline bool has_actionable_completed_job_claim(const PlayerData& pd,
                                               const PlayerJob& job,
                                               int64_t now_epoch) {
    if (!job.completed) return false;
    if (job.start_time < now_epoch - 24LL * 3600) return false;
    if (completed_job_already_reflected(pd, job)) return false;
    return true;
}

inline int64_t player_last_sync_epoch(const PlayerData& pd) {
    if (pd.last_sync == std::chrono::system_clock::time_point{}) return 0;
    return std::chrono::duration_cast<std::chrono::seconds>(
        pd.last_sync.time_since_epoch()).count();
}

inline int64_t player_last_job_sync_epoch(const PlayerData& pd) {
    if (pd.last_job_sync == std::chrono::system_clock::time_point{}) return 0;
    return std::chrono::duration_cast<std::chrono::seconds>(
        pd.last_job_sync.time_since_epoch()).count();
}

inline int64_t job_finish_epoch(const PlayerJob& job) {
    return job.start_time + job.duration - job.reduction;
}

inline bool unfinished_job_is_stale(const PlayerData& pd,
                                    const PlayerJob& job,
                                    int64_t now_epoch) {
    if (job.completed) return false;
    if (job.start_time <= 0 || job.duration <= 0) return false;
    int64_t reference = player_last_sync_epoch(pd);
    if (reference <= 0) reference = now_epoch;
    if (reference <= 0) return false;
    return job_finish_epoch(job) < reference - 3600;
}

inline bool has_live_unfinished_job(const PlayerData& pd,
                                    const PlayerJob& job,
                                    int64_t now_epoch) {
    return !job.completed && !unfinished_job_is_stale(pd, job, now_epoch);
}

// ---------------------------------------------------------------------------
// Community data (from StewieDoo Officer Tool spreadsheet)
// ---------------------------------------------------------------------------

// Officer score/rating from the community spreadsheet
struct CommunityOfficerScore {
    std::string name;
    std::string rarity;           // "C", "U", "R", "E"
    std::string notes;            // StewieDoo's notes about this officer
    double immediate_value = 0.0; // 1-5 rating: how useful right now
    double upgrade_value = 0.0;   // 1-5 rating: how useful when upgraded
    double overall_score = 0.0;   // 1-5 rating: overall value
    std::map<std::string, double> scores; // per-column scores (col_3..col_19)
};

// Officer skill data from the community spreadsheet
struct CommunityOfficerSkill {
    std::string name;
    std::string alternate_name;
    std::string officer_ability;    // OA text description
    std::vector<double> oa_values;  // OA value per rank [rank1..rank5]
    std::string captain_maneuver;   // CM text description
    double cm_value = 0.0;          // CM primary value
    std::string officer_group;      // synergy group name
    std::string officer_type;       // "Command", "Science", "Engineering"
    double synergy_full = 0.0;      // full synergy multiplier
    double synergy_half = 0.0;      // half synergy multiplier
    bool is_bda = false;

    // State interactions
    bool cause_burning = false;
    bool use_burning = false;
    bool cause_breach = false;
    bool use_breach = false;
    bool cause_morale = false;
    bool use_morale = false;
    bool cause_assimilate = false;
    bool use_assimilate = false;

    // Stat boosts (OA)
    bool oa_attack_bridge = false;
    bool oa_attack_all = false;
    bool oa_defence_bridge = false;
    bool oa_defence_all = false;
    bool oa_health_bridge = false;
    bool oa_health_all = false;

    // Stat boosts (CM)
    bool cm_attack_bridge = false;
    bool cm_attack_all = false;
    bool cm_defence_bridge = false;
    bool cm_defence_all = false;
    bool cm_health_bridge = false;
    bool cm_health_all = false;
};

// Preset crew composition from the community spreadsheet
struct PresetCrew {
    std::string name;              // crew name/label
    std::string captain;           // captain officer name
    double captain_rank = 0.0;     // minimum rank for captain
    std::string officer1;          // bridge officer 1
    double officer1_rank = 0.0;    // minimum rank
    std::string officer2;          // bridge officer 2
    double officer2_rank = 0.0;    // minimum rank
    std::string notes;             // usage notes

    // Scenario tags
    bool pvp = false;
    bool hostiles = false;
    bool mining = false;
    bool bases = false;
    bool mission_boss = false;
    bool swarms = false;
    bool eclipse = false;
    bool probes = false;
    bool xp_grinding = false;
    bool armada_normal = false;
    bool armada_eclipse = false;
    bool armada_swarm = false;
    bool armada_borg = false;
    bool for_explorer = false;
    bool for_interceptor = false;
    bool for_battleship = false;
    bool vs_explorer = false;
    bool vs_interceptor = false;
    bool vs_battleship = false;
    bool vs_survey = false;
};

// All community data in one place
struct CommunityData {
    std::string version;
    std::vector<CommunityOfficerScore> officer_scores;
    std::vector<CommunityOfficerSkill> officer_skills;
    std::vector<PresetCrew> preset_crews;

    // Name-indexed lookups (populated by load)
    std::map<std::string, const CommunityOfficerScore*> score_by_name;
    std::map<std::string, const CommunityOfficerSkill*> skill_by_name;
};

// ---------------------------------------------------------------------------
// Hull type helpers (API values: 0=interceptor, 1=survey, 2=explorer, 3=battleship)
inline const char* hull_type_str(int hull_type) {
    switch (hull_type) {
        case 0: return "Interceptor";
        case 1: return "Survey";
        case 2: return "Explorer";
        case 3: return "Battleship";
        default: return "Unknown";
    }
}

inline const char* rarity_str(int rarity) {
    switch (rarity) {
        case 1: return "Common";
        case 2: return "Uncommon";
        case 3: return "Rare";
        case 4: return "Epic";
        default: return "Unknown";
    }
}

inline const char* officer_class_str(int cls) {
    switch (cls) {
        case 1: return "Command";
        case 2: return "Science";
        case 3: return "Engineering";
        default: return "Unknown";
    }
}

// ---------------------------------------------------------------------------
// Name resolution: cross-reference Player* IDs against GameData
// Call after sync callback and after loading cached player data.
// ---------------------------------------------------------------------------

inline void resolve_player_names(PlayerData& pd, const GameData& gd) {
    for (auto& po : pd.officers) {
        auto it = gd.officers.find(po.officer_id);
        if (it != gd.officers.end()) {
            po.name = it->second.name.empty() ? it->second.short_name : it->second.name;
        } else {
            po.name = "Officer#" + std::to_string(po.officer_id);
        }
    }
    for (auto& ps : pd.ships) {
        auto it = gd.ships.find(ps.hull_id);
        if (it != gd.ships.end()) {
            ps.name = it->second.name;
        } else {
            ps.name = "Ship#" + std::to_string(ps.hull_id);
        }
    }
    for (auto& pr : pd.researches) {
        auto it = gd.researches.find(pr.research_id);
        if (it != gd.researches.end()) {
            pr.name = it->second.name;
        } else {
            pr.name = "Research#" + std::to_string(pr.research_id);
        }
    }
    for (auto& pb : pd.buildings) {
        auto it = gd.buildings.find(pb.building_id);
        if (it != gd.buildings.end()) {
            pb.name = it->second.name;
        } else {
            pb.name = "Building#" + std::to_string(pb.building_id);
        }
    }
    for (auto& pr : pd.resources) {
        auto it = gd.resources.find(pr.resource_id);
        if (it != gd.resources.end()) {
            pr.name = it->second.name;
        } else {
            pr.name = "Resource#" + std::to_string(pr.resource_id);
        }
    }
}

// ---------------------------------------------------------------------------
// Job type helpers (from community mod job_type values)
// ---------------------------------------------------------------------------

inline const char* job_type_str(int job_type) {
    switch (job_type) {
        case 0: return "Ship Build";
        case 1: return "Component";
        case 2: return "Ship Refit";
        case 3: return "Research";
        case 4: return "Building";
        case 5: return "Fleet Repair";
        case 6: return "Refinery";
        case 7: return "Base Repair";
        case 8: return "Battle Report";
        case 9: return "Mission";
        case 10: return "Alliance Cooldown";
        case 11: return "Ship Tier Up";
        case 12: return "Ship Scrap";
        case 13: return "Away Team";
        case 14: return "IPVP Repair";
        case 1000: return "Module Production";
        case 1001: return "Mine Production";
        default: return "Unknown";
    }
}

// ---------------------------------------------------------------------------
// Time formatting helpers
// ---------------------------------------------------------------------------

inline std::string format_duration_hms(int total_seconds) {
    if (total_seconds <= 0) return "Done";
    int hours = total_seconds / 3600;
    int mins = (total_seconds % 3600) / 60;
    int secs = total_seconds % 60;
    if (hours > 0) {
        char buf[32];
        std::snprintf(buf, sizeof(buf), "%dh %02dm %02ds", hours, mins, secs);
        return buf;
    }
    if (mins > 0) {
        char buf[16];
        std::snprintf(buf, sizeof(buf), "%dm %02ds", mins, secs);
        return buf;
    }
    return std::to_string(secs) + "s";
}

inline std::string format_duration_short(int total_seconds) {
    if (total_seconds <= 0) return "Done";
    int days = total_seconds / 86400;
    int hours = (total_seconds % 86400) / 3600;
    int mins = (total_seconds % 3600) / 60;
    if (days > 0) {
        char buf[32];
        std::snprintf(buf, sizeof(buf), "%dd %dh", days, hours);
        return buf;
    }
    if (hours > 0) {
        char buf[16];
        std::snprintf(buf, sizeof(buf), "%dh %dm", hours, mins);
        return buf;
    }
    return std::to_string(mins) + "m";
}

// Compute remaining seconds for a job (negative = overdue)
inline int job_remaining_seconds(const PlayerJob& job) {
    auto now = std::chrono::system_clock::now();
    auto now_epoch = std::chrono::duration_cast<std::chrono::seconds>(
        now.time_since_epoch()).count();
    int64_t finish_time = job.start_time + job.duration - job.reduction;
    return static_cast<int>(finish_time - now_epoch);
}

} // namespace stfc
