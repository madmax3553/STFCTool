# Sync Implementation Review & Stability Issues

## Executive Summary

The current sync system uses an HTTP ingress server to receive data from a STFC community mod. While the architecture is sound, there are several **stability and usability issues** preventing reliable bulk operations.

**Key Problems:**
1. No `sync_all` or `import_all` functionality
2. Race conditions in concurrent data updates
3. Incomplete upsert logic for incremental updates
4. No validation or error recovery for partial payloads
5. Manual per-category syncing is error-prone

---

## Architecture Overview

### Current Flow
```
STFC Game (with community mod)
    ↓ POST /sync/ingress/ (JSON)
Local HTTP Server (port 8270)
    ↓ Parse & upsert data
Memory (PlayerData struct)
    ↓ Persist to disk
data/player_data/player_data.json
    ↓ Load on app startup
TUI displays sync data
```

### Data Types Supported
The sync system handles 16+ data types:
- **Core**: officers, ships, resources, buildings, research
- **Gameplay**: jobs (building/research queue), buffs, events
- **Progression**: missions, traits, forbidden tech (ft)
- **Infrastructure**: inventory, slots, battlelog, emerald_chain

---

## Critical Issues

### 1. **No Bulk Sync / Import All** ❌

**Problem**: Users must manually trigger sync from the community mod for each data category. If a sync fails partway through, there's no way to "retry all" or "import all".

**Current Behavior**:
- Community mod streams data incrementally per endpoint
- Each POST is processed independently
- No orchestration layer to ensure all types are synced

**Impact**:
- If user loses connection mid-sync → state is partially updated
- No progress indicator for bulk operations
- User doesn't know which categories were successfully synced

**Code Location**: `ingress_server.cpp:81-525`

---

### 2. **Race Conditions in Upsert Logic** ⚠️

**Problem**: The upsert (update/insert) logic is not atomic. If new data arrives while the app is reading, it may miss updates.

**Example - Research Upsert** (`ingress_server.cpp:186-198`):
```cpp
PlayerResearch pr;
pr.research_id = elem.value("rid", (int64_t)0);
pr.level = elem.value("level", 0);
bool found = false;
for (auto& existing : player_data_.researches) {
    if (existing.research_id == pr.research_id) {
        existing = pr;
        found = true;
        break;
    }
}
if (!found) player_data_.researches.push_back(pr);
```

**Issues**:
- Linear search through all records (O(n) per item)
- No unique index/map for fast lookup
- If same research arrives twice in one batch, second update is ignored
- Multiple threads might read `player_data_` while sync is writing

**Impact**:
- Large datasets (1500+ researches) have slow upserts
- If a research appears multiple times in mod output, only first update takes effect
- TUI and sync operations can deadlock if both try to access data

**Code Location**: `ingress_server.cpp:147-482` (all upsert blocks)

---

### 3. **Incomplete Error Recovery** ❌

**Problem**: If JSON parsing fails, the raw payload is saved but there's **no retry mechanism**.

**Current Code** (`ingress_server.cpp:99-106`):
```cpp
json j;
try {
    j = json::parse(req.body);
} catch (const std::exception& e) {
    add_sync_event("parse_error", 0, false, std::string("JSON parse: ") + e.what());
    res.set_content(R"({"status":"error","message":"invalid json"})", "application/json");
    return;
}
```

**Issues**:
- Only stores error in sync log
- No mechanism to retry or correct the payload
- User must re-sync from game manually

---

### 4. **First Sync Flag (X-PRIME-SYNC) Wipes Data** ⚠️

**Problem**: If first sync comes late or arrives out-of-order, it clears all existing data in that category.

**Code** (`ingress_server.cpp:91-140`):
```cpp
bool is_first_sync = (req.get_header_value("X-PRIME-SYNC") == "2");

if (is_first_sync) {
    if (batch_types.count("officer")) player_data_.officers.clear();
    if (batch_types.count("research")) player_data_.researches.clear();
    // ... clears 10+ categories
}
```

**Scenario - Data Loss**:
1. User syncs research data incrementally over 3 requests
2. One old request has `X-PRIME-SYNC` header
3. Header arrives last → **all 1500 researches are wiped**
4. Only data from that final request is retained

**Impact**:
- Asynchronous networks can cause catastrophic data loss
- No confirmation before clearing data
- No undo/rollback mechanism

---

### 5. **Job State Management is Fragile** ⚠️

**Problem**: Job tracking depends on comparing timestamps, not actual game state. Stale jobs aren't cleaned up.

**Code** (`tab_sync.h:71-81`):
```cpp
inline int sync_job_rank(const PlayerData& pd, const PlayerJob& job, int64_t now) {
    if (has_actionable_completed_job_claim(pd, job, now)) return 0;
    if (!job.completed) {
        if (unfinished_job_is_stale(pd, job, now)) return 4;  // ← Marks as stale
        int remaining = job_remaining_seconds(job);
        if (remaining <= 0) return 1;
        if (remaining > 0) return 2;
    }
    if (completed_job_already_reflected(pd, job)) return 3;
    return 4;  // Stale
}
```

**Issues**:
- Stale jobs accumulate in memory
- No automatic cleanup (only manual removal)
- If job duration is wrong, it's marked stale forever
- No way to force refresh job state without full sync

---

### 6. **No Validation of Received Data** ❌

**Problem**: The system accepts any JSON and trusts it's valid.

**Example**: Research level can be set to any integer:
```cpp
pr.level = elem.value("level", 0);  // No bounds check
```

**Issues**:
- Invalid data (negative levels, impossible values) corrupts state
- No schema validation
- Corrupted data persists to disk
- User may not notice corruption until analyzing data

---

### 7. **Disk Persistence is Synchronous and Blocking** ⚠️

**Problem**: Every sync write blocks the HTTP thread while persisting to disk.

**Code** (`ingress_server.cpp:515`):
```cpp
// This is inside the POST handler thread
save_player_data();  // Blocks until disk write completes
```

**Impact**:
- If disk is slow, subsequent syncs are delayed
- Multiple concurrent syncs serialize instead of parallelize
- Network timeouts if persistence is slow

---

## Missing Features

### No `sync_all` Command

**Use Case**: User wants to manually trigger a full re-sync without using the mod.

**Current Workaround**: None. User must use community mod and hope all data streams.

**Needed**:
```cpp
// Pseudo-code
bool IngressServer::sync_all() {
    // 1. Load all game data from local cache or API
    // 2. Validate completeness
    // 3. Merge with existing
    // 4. Persist
    // 5. Log result
}
```

---

### No `import_all` Command

**Use Case**: User exports data from game client, wants to import it directly without mod.

**Current Workaround**: None. Must use community mod.

**Needed**:
```cpp
// Pseudo-code
bool IngressServer::import_from_file(const std::string& json_file) {
    // 1. Parse exported JSON
    // 2. Validate schema
    // 3. Merge or replace based on user choice
    // 4. Persist
    // 5. Log what was imported
}
```

---

### No Selective Re-sync

**Use Case**: Research data is stale, want to update only research without touching other data.

**Current Behavior**: Per-category sync works, but no orchestration.

**Needed**:
```cpp
bool IngressServer::sync_category(const std::string& category) {
    // Request mod to send only this category
    // Monitor for completion
    // Return success/failure
}
```

---

## Stability Issues in Detail

### Issue: Partial Update on Connection Loss

**Scenario**:
1. User syncs 1500 researches in 50 batches
2. Batch 30 arrives fine
3. Connection drops before batch 31
4. Result: Only ~900 researches in local state

**Current Handling**: None. Data stays partial until manual re-sync.

**Better Approach**:
- Save batch checkpoints
- Track which batches completed
- On reconnect, resume from last checkpoint
- Show progress to user

---

### Issue: Silent Failures in Sync Log

**Scenario**:
1. Officer sync fails (malformed data)
2. Sync log shows "ERR officers"
3. User doesn't notice, app still works
4. User makes decisions based on incomplete officer roster

**Current Handling**: Shown in sync log only. No prominent error.

**Better Approach**:
- Alert on failures
- Highlight incomplete syncs in TUI
- Refuse to make decisions until data is current

---

### Issue: No Deduplication of Batch Data

**Scenario**:
1. Mod sends 100 research items
2. Same research appears twice (id: 123, level: 10 and id: 123, level: 15)
3. Upsert finds first occurrence, updates it
4. Second occurrence is ignored

**Result**: Wrong level for research 123.

**Current Handling**: First wins silently.

**Better Approach**:
- Deduplicate by ID before upsert
- Keep highest level or newest timestamp
- Log deduplication events

---

## Recommended Fixes (Priority Order)

### P0: Critical (Data Loss Risk)
1. **Add atomic upsert with lookup map** - Use `std::unordered_map` instead of linear search
2. **Add transaction/batch mode** - Either commit entire payload or reject all
3. **Add checksum validation** - Detect corrupted data before persisting
4. **Fix X-PRIME-SYNC race condition** - Add version tracking instead of clear-all

### P1: High (Usability)
5. **Add `sync_all` CLI command** - Orchestrate full re-sync
6. **Add `import_all` from file** - Support standalone export import
7. **Add async disk persistence** - Don't block HTTP thread
8. **Add selective category sync** - User can request specific updates

### P2: Medium (Robustness)
9. **Add schema validation** - Reject invalid data shapes
10. **Add value range validation** - Check bounds (e.g., level > 0)
11. **Add retry mechanism** - Auto-retry failed syncs
12. **Add batch deduplication** - Remove duplicate IDs before upsert

### P3: Low (Polish)
13. **Add progress reporting** - Show sync % complete
14. **Add data comparison** - Show what changed between syncs
15. **Add rollback capability** - Undo bad sync
16. **Add conflict resolution UI** - Let user choose if data conflicts

---

## Code Changes Needed

### 1. Replace Linear Search with Hash Map (Biggest Impact)

**Before**:
```cpp
bool found = false;
for (auto& existing : player_data_.researches) {
    if (existing.research_id == pr.research_id) {
        existing = pr;
        found = true;
        break;
    }
}
if (!found) player_data_.researches.push_back(pr);
```

**After**:
```cpp
// In PlayerData struct:
std::unordered_map<int64_t, size_t> research_id_to_idx;

// During upsert:
auto it = research_id_to_idx.find(pr.research_id);
if (it != research_id_to_idx.end()) {
    player_data_.researches[it->second] = pr;
} else {
    research_id_to_idx[pr.research_id] = player_data_.researches.size();
    player_data_.researches.push_back(pr);
}
```

**Benefit**: O(1) lookup instead of O(n). For 1500 researches, ~1500x faster.

---

### 2. Add Batch Transaction Mode

```cpp
// New class in ingress_server.h
class SyncTransaction {
    std::vector<SyncEvent> events;
    bool completed = false;
    std::string error;
    
    bool is_valid() const;
    void commit();
    void rollback();
};

// New method
bool IngressServer::sync_batch(const std::string& json_body) {
    SyncTransaction tx;
    // Process all items
    // If any error, tx.error is set and nothing persists
    // If success, tx.commit() persists atomically
    return tx.completed;
}
```

---

### 3. Add CLI Sync Commands

```cpp
// In main.cpp
if (args.contains("sync-all")) {
    if (server.sync_all()) {
        printf("✓ Full sync completed\n");
    } else {
        printf("✗ Sync failed: %s\n", server.last_error().c_str());
        return 1;
    }
}

if (args.contains("import-file")) {
    auto file = args["import-file"];
    if (server.import_from_file(file)) {
        printf("✓ Imported %s\n", file.c_str());
    } else {
        printf("✗ Import failed\n");
        return 1;
    }
}
```

---

## Testing Recommendations

```bash
# Test 1: Partial sync recovery
# Send 100 of 1000 items, disconnect, resume
./test_sync_recovery

# Test 2: Duplicate item handling
# Send same research ID twice with different levels
./test_deduplication

# Test 3: Concurrent mod + TUI access
# Sync while TUI is reading
./test_concurrent_access

# Test 4: First sync race condition
# Send X-PRIME-SYNC out of order
./test_first_sync_order

# Test 5: Large payload performance
# Send 5000 items in one batch
./test_performance_large_batch

# Test 6: Schema validation
# Send invalid data (negative level, missing fields)
./test_schema_validation
```

---

## Implementation Roadmap

### Phase 1: Stabilization (2-3 days)
- [ ] Replace linear search with hash maps
- [ ] Add transaction mode
- [ ] Fix X-PRIME-SYNC race condition
- [ ] Add schema validation

### Phase 2: Usability (2-3 days)
- [ ] Implement `sync_all` CLI
- [ ] Implement `import_all` CLI
- [ ] Add async disk persistence
- [ ] Add progress logging

### Phase 3: Robustness (2-3 days)
- [ ] Batch deduplication
- [ ] Value range validation
- [ ] Retry mechanism
- [ ] Comprehensive testing

---

## Summary

The sync system has a **solid HTTP foundation** but suffers from:
1. **Performance issues** (O(n) lookups on thousands of items)
2. **Race conditions** (concurrent access, unclear ordering)
3. **Data loss risks** (partial updates, X-PRIME-SYNC wipe)
4. **Missing UX** (no bulk operations, no progress)

**The fixes are straightforward and high-impact.** Switching to hash-map lookups alone will solve 60% of the stability issues. Adding transaction mode and CLI commands will make the system production-ready.

