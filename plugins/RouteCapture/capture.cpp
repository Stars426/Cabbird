// Kibo capture and route features executed through verified native SDK metadata.
#include "azur/kibo_points.hpp"
#include "azur/teleport.hpp"
#include "cabbird/plugin_support/spatial.hpp"
#include "cabbird/plugin_support/feature_hotkeys.hpp"
#include "cabbird/sdk/profile.hpp"
#include "cabbird/sdk/services/game_lifecycle.h"
#include "cabbird/sdk/services/il2cpp.h"
#include "cabbird/sdk/services/player_motion.h"
#include "cabbird/sdk/services/plugin_state.h"
#include "automation.hpp"
#include "route_files.hpp"
#include "settings.hpp"
#if defined(AZUR_WORK_KIBO)
#include "../WorkKibo/work_kibo.hpp"
#endif
#include "native_route.hpp"
#include "native_mining.hpp"
#include "native_transfer.hpp"
#include "toast_filter.hpp"

#include <windows.h>

#include <algorithm>
#include <array>
#include <charconv>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <exception>
#include <map>
#include <memory>
#include <ctime>
#include <mutex>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace {
using namespace cabbird::sdk;
using namespace cabbird::plugins;
using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;

#if defined(AZUR_ROUTE_CAPTURE)
constexpr bool kRoute = true;
constexpr std::string_view kContract = "sakuya.route-capture.v1", kId = "sakuya.route-capture",
                           kName = "RouteCapture", kConfigId = "route-capture-settings",
                           kWindowId = "azur-route-capture";
#elif defined(AZUR_WORK_KIBO)
constexpr bool kRoute = true;
constexpr std::string_view kContract = "lienchu.work-kibo.v1", kId = "lienchu.work-kibo",
                           kName = "WorkKibo", kConfigId = "work-kibo-settings",
                           kWindowId = "lienchu-work-kibo";
#elif defined(AZUR_BOSS_KIBO)
constexpr bool kRoute = true;
constexpr std::string_view kContract = "sakuya.boss-kibo.v1", kId = "sakuya.boss-kibo", kName = "BossKibo",
                           kConfigId = "boss-kibo-settings", kWindowId = "sakuya-boss-kibo";
#else
constexpr bool kRoute = false;
constexpr std::string_view kContract = "sakuya.capture.v1", kId = "sakuya.capture", kName = "Capture",
                           kConfigId = "capture-settings", kWindowId = "azur-capture";
#endif
constexpr std::string_view kVersion = route_capture::kWorkKibo ? "0.1.1" : route_capture::kBossKibo ? "0.1.0" : "0.4.5";
// The builds whose stops come from a fixed choice instead of the route planner and the name lists.
constexpr bool kFixedRoute = route_capture::kWorkKibo || route_capture::kBossKibo;
constexpr std::string_view kAuthor = route_capture::kWorkKibo ? "Sakuya, Lienchu" : "Sakuya";
constexpr int kSpotMode = 5;
constexpr std::size_t kMaximumTargets = 40;
constexpr std::size_t kNameBytes = 64;
constexpr std::size_t kMaximumSpots = 500;
constexpr std::size_t kMaximumWorkPicks = 300;
constexpr int kMaximumWorkPick = 99 * route_capture::kWorkPickStep;
constexpr std::size_t kMaximumRouteFamilies = 64;
constexpr std::size_t kMaximumBossSkip = 64;
constexpr int kMaximumCraftThreshold = 999999;
constexpr double kCoordinateLimit = 1000000.0;
constexpr auto kTickInterval = 200ms;
constexpr auto kScanInterval = 100ms;  // between the parts of a scan for deposits; a map has thousands of objects
constexpr double kArriveRadius = 6.0;
// smallWindow: the window used while capturing (UnityEngine.FullScreenMode.Windowed = 3).
constexpr std::int32_t kSmallWidth = 800, kSmallHeight = 600, kWindowedMode = 3;

// The maps of the two-map rotation, and the maps a transfer may start from (not from instances).
constexpr std::array<std::int32_t, 2> kRotation{100, 101};
bool Transferable(std::int32_t world) { return world == 100 || world == 101 || world == 200; }
constexpr auto kMiningTrip = 60s;   // a transfer to mine needs at least this much mining time
constexpr auto kTransferRetry = 15s;  // asks again when the game has not begun to leave the map by then
constexpr int kTransferTries = 3;

// Star knot cards on the JP client (common_item type 410). Names come from the locale.
constexpr std::array<std::uint32_t, 10> kCardIds{1000001, 1000002, 1000003, 1000004, 1000005,
                                                 1000006, 1000007, 1000008, 1000009, 1000091};
struct StatusText {
    const char* key;
    const char* english;
};

constexpr StatusText kCardNames[] = {
    {"card.1000001", "Ordinary card"}, {"card.1000002", "Curious card"},  {"card.1000003", "Precious card"},
    {"card.1000004", "Shining card"},  {"card.1000005", "Gilded card"},   {"card.1000006", "Superb card"},
    {"card.1000007", "Exquisite card"}, {"card.1000008", "Outstanding card"}, {"card.1000009", "Card 1000009"},
    {"card.1000091", "Prismatic card"}};
static_assert(std::size(kCardNames) == kCardIds.size());

constexpr std::array<int, 6> kModes{0, 1, 2, 4, 5, 6};  // Kibo traversal mode identifiers

// ---------------------------------------------------------------------------------------------
// Settings

using route_capture::Spot;
using route_capture::Settings;
using route_capture::VisitSettings;

Json RouteDocument(const Settings& settings);

Json IntegerSchema(std::int64_t low, std::int64_t high) {
    return {{"type", "integer"}, {"minimum", low}, {"maximum", high}};
}

Json Schema() {
    const auto coordinate = NumberSchema(-kCoordinateLimit, kCoordinateLimit);
    const Json spot = ObjectSchema({{"scene", IntegerSchema(0, 2147483647)}, {"x", coordinate}, {"y", coordinate},
                                    {"z", coordinate}});
    auto schema = ObjectSchema({
        {"mode", IntegerSchema(0, 6)}, {"purpose", IntegerSchema(0, 1)}, {"radius", NumberSchema(5, 120)}, {"waitSeconds", IntegerSchema(1, 30)},
        {"mapRadius", NumberSchema(5, 120)}, {"dexRadius", NumberSchema(5, 120)},
        {"mapWait", IntegerSchema(1, 30)}, {"dexWait", IntegerSchema(1, 30)},
        {"spotKillRadius", NumberSchema(5, 120)}, {"spotKillHits", IntegerSchema(1, 64)},
        {"ballList", {{"type", "string"}, {"maxLength", 512}}},
        {"catalogPetId", IntegerSchema(0, 2147483647)},
        {"weakenBoss", ToggleSchema()}, {"hpPercent", NumberSchema(5, 60)}, {"allowUnknown", ToggleSchema()},
        {"ball", IntegerSchema(0, 99999999)}, {"allowedBalls", IntegerSchema(0, 1023)}, {"shinyPrismatic", ToggleSchema()},
        {"tpDelay", NumberSchema(0, 15)}, {"tpLoadSeconds", NumberSchema(2, 30)}, {"tpRetries", IntegerSchema(1, 100)},
        {"tpRetryGap", NumberSchema(0, 15)}, {"smallWindow", ToggleSchema()}, {"capDelay", NumberSchema(0, 60)}, {"skipAir", ToggleSchema()},
        {"skipBoss", ToggleSchema()}, {"pointOnce", ToggleSchema()}, {"livePoints", ToggleSchema()},
        {"killNonSpecial", ToggleSchema()}, {"killDexFull", ToggleSchema()}, {"mapUnfilled", ToggleSchema()},
        {"requireCatchable", ToggleSchema()}, {"muteToasts", ToggleSchema()}, {"killOthers", ToggleSchema()},
        {"killSkipUnfilled", ToggleSchema()}, {"skipSpecial", ToggleSchema()}, {"killHits", IntegerSchema(1, 64)},
        {"skipSpecialTypes", ToggleSchema()}, {"specialMask", IntegerSchema(0, 31)},
        {"killRadius", NumberSchema(5, 60)}, {"killOnFull", ToggleSchema()}, {"respawnSeconds", IntegerSchema(0, 7200)},
        {"spotSettleSeconds", IntegerSchema(2, 60)}, {"spotRadius", IntegerSchema(5, 500)},
        {"resumeTimer", ToggleSchema()},
        {"autoEnter", ToggleSchema()}, {"autoRelease", ToggleSchema()}, {"autoCraft", ToggleSchema()},
        {"idleMine", ToggleSchema()}, {"idleMineReturn", IntegerSchema(5, 120)},
        {"releaseThreshold", IntegerSchema(0, 600)}, {"craftThreshold", IntegerSchema(0, kMaximumCraftThreshold)},
        {"releaseCommand", {{"type", "string"}, {"maxLength", 512}}},
        {"craftCommand", {{"type", "string"}, {"maxLength", 512}}},
        {"releaseTalents", {{"type", "string"}, {"maxLength", 32}}},
        {"dexLimit", IntegerSchema(1, 20)}, {"verifyCapture", ToggleSchema()},
        {"spotAttempts", IntegerSchema(1, 100)}, {"spotBatch", ToggleSchema()},
        {"groupKill", ToggleSchema()}, {"spotStagger", NumberSchema(0.1, 10)},
        {"targets", {{"type", "array"}, {"maxItems", kMaximumTargets},
                     {"items", {{"type", "string"}, {"minLength", 1}, {"maxLength", kNameBytes}}}}},
        {"killTargets", {{"type", "array"}, {"maxItems", kMaximumTargets},
                         {"items", {{"type", "string"}, {"minLength", 1}, {"maxLength", kNameBytes}}}}},
        {"spots", {{"type", "array"}, {"maxItems", kMaximumSpots}, {"items", spot}}},
        {"waitPoints", {{"type", "array"}, {"maxItems", kMaximumSpots}, {"items", spot}}},
        {"targetFilter", {{"type", "string"}, {"maxLength", kNameBytes - 1}}},
        {"routeFilter", {{"type", "string"}, {"maxLength", kNameBytes - 1}}}, {"addToKill", ToggleSchema()},
        {"routeMode", IntegerSchema(0, 2)}, {"routeFamily", IntegerSchema(-1, 100000)},
        {"routeFamilies", {{"type", "array"}, {"maxItems", kMaximumRouteFamilies}, {"items", IntegerSchema(0, 100000)}}},
        {"routeElement", IntegerSchema(0, 9)}, {"routeKinds", IntegerSchema(1, 15)}, {"routeLine", ToggleSchema()},
        {"routeTargets", ToggleSchema()}, {"routeAction", IntegerSchema(0, 1)},
        {"hideDamageText", ToggleSchema()}, {"skipMonthCard", ToggleSchema()}, {"spotLandSeconds", NumberSchema(0, 15)},
        {"scanGapSeconds", NumberSchema(0.2, 10)}, {"scanBatch", IntegerSchema(1, 32)},
        {"captureLimit", IntegerSchema(0, 9999)}, {"releaseCaught", ToggleSchema()},
        {"craftQuick", ToggleSchema()}, {"craftItem", IntegerSchema(0, 99999999)},
        {"dualMap", ToggleSchema()}, {"mineMap", {{"type", "integer"}, {"enum", {0, kRotation[0], kRotation[1]}}}},
        {"mineOres", IntegerSchema(0, route_capture::kAllOres)}, {"minePause", IntegerSchema(0, 10)},
        {"mapTrip", IntegerSchema(10, 120)},
        {"mineSettle", IntegerSchema(1, 30)}, {"mineTimeout", IntegerSchema(30, 300)}, {"mineArrive", ToggleSchema()},
        {"mapSettle", IntegerSchema(1, 30)}, {"mapTimeout", IntegerSchema(30, 300)},
        {"mapArrive", ToggleSchema()}});
    if constexpr (route_capture::kWorkKibo) {
        auto& properties = schema["properties"];
        properties["workWorld"] = IntegerSchema(0, 4);
        properties["workMinScore"] = IntegerSchema(0, 100);
        properties["workRelease"] = ToggleSchema();
        properties["workKeepRank"] = IntegerSchema(7, 9);
        properties["workKeepSpecial"] = ToggleSchema();
        properties["workKeepRare"] = ToggleSchema();
        properties["workPicks"] = {{"type", "array"}, {"maxItems", kMaximumWorkPicks}, {"items", IntegerSchema(1, kMaximumWorkPick)}};
    }
    schema["properties"]["releaseKeepRank"] = IntegerSchema(7, 9);
    if constexpr (route_capture::kBossKibo) {
        auto& properties = schema["properties"];
        properties["bossRounds"] = IntegerSchema(1, 99);
        properties["bossKill"] = ToggleSchema();
        properties["bossLinger"] = IntegerSchema(0, 60);
        properties["bossStall"] = IntegerSchema(5, 300);
        properties["bossSearch"] = IntegerSchema(20, 150);
        properties["bossDaily"] = ToggleSchema();
        properties["bossGod"] = ToggleSchema();
        properties["bossSkip"] = {{"type", "array"}, {"maxItems", kMaximumBossSkip}, {"items", IntegerSchema(1, 2147483647)}};
        properties["bossSpecies"] = {{"type", "array"}, {"maxItems", kMaximumBossSkip}, {"items", IntegerSchema(1, 2147483647)}};
    }
    // Existing 0.3 settings predate these fields; Settings supplies their defaults on read.
    constexpr std::string_view added[] = {"autoEnter", "autoRelease", "autoCraft", "idleMine", "idleMineReturn",
        "releaseThreshold", "craftThreshold", "releaseCommand", "craftCommand", "releaseTalents", "dexLimit",
        "verifyCapture", "spotAttempts", "spotBatch", "groupKill", "spotStagger", "waitPoints", "targetFilter",
        "routeFilter", "addToKill", "skipSpecialTypes", "specialMask", "mapRadius", "dexRadius", "mapWait",
        "dexWait", "spotKillRadius", "spotKillHits", "ballList", "catalogPetId", "hideDamageText", "skipMonthCard", "spotLandSeconds",
        "scanGapSeconds", "scanBatch", "captureLimit", "releaseCaught", "craftQuick", "craftItem", "tpLoadSeconds", "shinyPrismatic",
        "tpRetries", "tpRetryGap", "smallWindow", "dualMap", "mineMap", "mineOres",
        "minePause", "mapTrip", "mapSettle", "mapTimeout", "mapArrive",
        "mineSettle", "mineTimeout", "mineArrive", "releaseKeepRank"};
    auto& required = schema["required"];
    std::erase_if(required.get_ref<Json::array_t&>(), [&](const Json& key) {
        return std::find(std::begin(added), std::end(added), key.get<std::string>()) != std::end(added);
    });
    return schema;
}

bool Valid(const Settings& s) {
    const auto toggles = {s.weakenBoss, s.allowUnknown, s.shinyPrismatic, s.smallWindow, s.skipAir, s.skipBoss, s.pointOnce, s.livePoints,
                          s.killNonSpecial, s.killDexFull, s.mapUnfilled, s.requireCatchable, s.muteToasts,
                          s.killOthers, s.killSkipUnfilled, s.skipSpecial, s.killOnFull, s.resumeTimer,
                          s.routeLine, s.routeTargets, s.autoEnter, s.autoRelease, s.autoCraft,
                          s.idleMine, s.verifyCapture, s.spotBatch, s.groupKill, s.addToKill, s.skipSpecialTypes,
                          s.hideDamageText, s.skipMonthCard, s.releaseCaught, s.craftQuick, s.dualMap, s.mapArrive, s.mineArrive, s.workRelease,
                          s.workKeepSpecial, s.workKeepRare,
                          s.bossKill, s.bossDaily, s.bossGod};
    if (!std::all_of(toggles.begin(), toggles.end(), Toggle)) return false;
    if (std::find(kModes.begin(), kModes.end(), s.mode) == kModes.end()) return false;
    if (!Range(s.radius, 5, 120) || s.waitSeconds < 1 || s.waitSeconds > 30 || !Range(s.hpPercent, 5, 60) ||
        s.ball > 99999999 || s.allowedBalls > 1023 || !Range(s.tpDelay, 0, 15) || !Range(s.tpLoadSeconds, 2, 30) || !Range(s.capDelay, 0, 60) ||
        s.tpRetries < 1 || s.tpRetries > 100 || !Range(s.tpRetryGap, 0, 15) ||
        s.killHits < 1 || s.killHits > 64 || !Range(s.killRadius, 5, 60) || s.respawnSeconds < 0 ||
        s.respawnSeconds > 7200 || s.spotSettleSeconds < 2 || s.spotSettleSeconds > 60 || s.spotRadius < 5 ||
        s.spotRadius > 500 || s.targets.size() > kMaximumTargets || s.spots.size() > kMaximumSpots ||
        s.routeMode < 0 || s.routeMode > 2 || s.routeFamily < -1 || s.routeFamily > 100000 || s.routeElement < 0 ||
        s.routeElement > 9 || s.routeKinds < 1 || s.routeKinds > 15 || s.purpose < 0 || s.purpose > 1 ||
        s.routeFamilies.size() > kMaximumRouteFamilies || s.killTargets.size() > kMaximumTargets ||
        s.routeAction < 0 || s.routeAction > 1 || s.idleMineReturn < 5 || s.idleMineReturn > 120 ||
        s.releaseThreshold < 0 || s.releaseThreshold > 600 || s.releaseKeepRank < 7 || s.releaseKeepRank > 9 || s.craftThreshold < 0 ||
        s.craftThreshold > kMaximumCraftThreshold || s.releaseCommand.size() > 512 || s.craftCommand.size() > 512 ||
        s.releaseTalents.size() > 32 || s.dexLimit < 1 || s.dexLimit > 20 ||
        s.spotAttempts < 1 || s.spotAttempts > 100 || !Range(s.spotStagger, 0.1, 10) ||
        s.waitPoints.size() > kMaximumSpots || s.targetFilter.size() >= kNameBytes || s.routeFilter.size() >= kNameBytes ||
        s.specialMask > 31 || !Range(s.mapRadius, 5, 120) || !Range(s.dexRadius, 5, 120) ||
        !Range(s.spotKillRadius, 5, 120) || s.mapWait < 1 || s.mapWait > 30 || s.dexWait < 1 || s.dexWait > 30 ||
        s.spotKillHits < 1 || s.spotKillHits > 64 || s.ballList.size() > 512 || s.catalogPetId > 2147483647u ||
        !Range(s.spotLandSeconds, 0, 15) || !Range(s.scanGapSeconds, 0.2, 10) || s.scanBatch < 1 || s.scanBatch > 32 ||
        s.captureLimit < 0 || s.captureLimit > 9999 || s.craftItem > 99999999 ||
        (s.mineMap != 0 && s.mineMap != kRotation[0] && s.mineMap != kRotation[1]) || s.mineOres > route_capture::kAllOres ||
        s.minePause < 0 || s.minePause > 10 || s.mapTrip < 10 || s.mapTrip > 120 || s.mapSettle < 1 || s.mapSettle > 30 || s.mapTimeout < 30 || s.mapTimeout > 300 ||
        s.mineSettle < 1 || s.mineSettle > 30 || s.mineTimeout < 30 || s.mineTimeout > 300 ||
        s.workWorld < 0 || s.workWorld > 4 || s.workMinScore < 0 || s.workMinScore > 100 || s.workPicks.size() > kMaximumWorkPicks ||
        s.workKeepRank < 7 || s.workKeepRank > 9 ||
        s.bossRounds < 1 || s.bossRounds > 99 || s.bossLinger < 0 || s.bossLinger > 60 || s.bossStall < 5 || s.bossStall > 300 || s.bossSearch < 20 || s.bossSearch > 150 || s.bossSkip.size() > kMaximumBossSkip || s.bossSpecies.size() > kMaximumBossSkip)
        return false;
    for (const auto family : s.routeFamilies)
        if (family < 0 || family > 100000) return false;
    for (const auto pick : s.workPicks)
        if (pick < 1 || pick > kMaximumWorkPick) return false;
    for (const auto* list : {&s.bossSkip, &s.bossSpecies})
        for (const auto species : *list)
            if (species < 1) return false;
    for (const auto* list : {&s.targets, &s.killTargets})
        for (const auto& name : *list)
            if (name.empty() || name.size() > kNameBytes) return false;
    for (const auto& spot : s.spots)
        if (spot.scene < 0 || !Range(spot.x, -kCoordinateLimit, kCoordinateLimit) ||
            !Range(spot.y, -kCoordinateLimit, kCoordinateLimit) || !Range(spot.z, -kCoordinateLimit, kCoordinateLimit))
            return false;
    for (const auto& spot : s.waitPoints)
        if (spot.scene < 0 || !Range(spot.x, -kCoordinateLimit, kCoordinateLimit) ||
            !Range(spot.y, -kCoordinateLimit, kCoordinateLimit) || !Range(spot.z, -kCoordinateLimit, kCoordinateLimit))
            return false;
    return true;
}

struct HotkeyToggle {
    int Settings::* member;
    const char* id;
    const char* key;
    const char* english;
};
constexpr HotkeyToggle kToggleHotkeys[] = {
    {&Settings::weakenBoss, "weaken-boss", "set.weaken_boss", "Weaken bosses first"},
    {&Settings::allowUnknown, "allow-unknown", "set.allow_unknown", "Try when the dex count is unknown"},
    {&Settings::skipAir, "skip-air", "set.skip_air", "Skip airborne kibo (height difference over 12 m)"},
    {&Settings::skipBoss, "skip-boss", "set.skip_boss", "Never capture bosses"},
    {&Settings::pointOnce, "point-once", "set.point_once", "Mark a point visited as soon as it is reached"},
    {&Settings::livePoints, "live-points", "set.live_points", "Also use loaded kibo as points"},
    {&Settings::killNonSpecial, "kill-non-special", "set.kill_non_special", "Kill non-special kibo"},
    {&Settings::killDexFull, "kill-dex-full", "set.kill_dex_full", "Kill dex-full kibo"},
    {&Settings::mapUnfilled, "map-unfilled", "set.map_unfilled", "Whole map: also capture unfinished dex entries"},
    {&Settings::requireCatchable, "require-catchable", "set.require_catchable", "Only submit when the client says catchable"},
    {&Settings::muteToasts, "mute-toasts", "set.mute_toasts", "Mute game toast popups while capturing"},
    {&Settings::killOthers, "kill-others", "set.kill_others", "Whole map: kill non-target, dex-full or non-special kibo"},
    {&Settings::killSkipUnfilled, "kill-skip-unfilled", "set.kill_skip_unfilled", "Kill only kibo whose dex entry is full"},
    {&Settings::skipSpecial, "skip-special", "set.skip_special", "Record specials only (no capture, no kill)"},
    {&Settings::killOnFull, "kill-on-full", "set.kill_on_full", "Switch to killing when storage is full"},
    {&Settings::resumeTimer, "resume-timer", "set.resume_timer", "Keep the round countdown when stopped"},
    {&Settings::autoEnter, "auto-enter", "set.auto_enter", "Enter the game automatically"},
    {&Settings::autoRelease, "auto-release", "set.auto_release", "Release selected kibo when storage is full"},
    {&Settings::autoCraft, "auto-craft", "set.auto_craft", "Craft cards when the count is low"},
    {&Settings::idleMine, "idle-mine", "set.idle_mine", "Mine while waiting for respawn"},
    {&Settings::verifyCapture, "verify-capture", "set.verify_capture", "Confirm the capture result"},
    {&Settings::spotBatch, "spot-batch", "set.spot_batch", "Batch capture at stops"},
    {&Settings::groupKill, "group-kill", "set.group_kill", "Kill all listed targets at the stop"},
    {&Settings::skipSpecialTypes, "skip-special-types", "set.skip_special_types", "Record selected special types only"},
    {&Settings::hideDamageText, "hide-damage-text", "set.hide_damage_text", "Hide damage numbers while capturing"},
    {&Settings::skipMonthCard, "skip-month-card", "set.skip_month_card", "Skip the month card animation and reward window while capturing"},
    {&Settings::releaseCaught, "release-caught", "set.release_caught", "Release this run's ordinary captures"},
};

struct ModeHotkey { const char* id; const char* key; const char* english; int mode, purpose; };
constexpr ModeHotkey kModeHotkeys[] = {
    {"nearby-mode", "mode.near", "Nearby", 0, 0}, {"map-mode", "mode.map", "Whole map", 1, 0},
    {"dex-mode", "mode.dex", "Dex unfinished", 2, 0}, {"list-mode", "mode.list", "List", 4, 0},
    {"spot-mode", "mode.spot_capture", "Capture at stops", 5, 0},
    {"kill-mode", "mode.spot_kill", "Kill at stops", 5, 1}};

struct SettingsEdits {
    std::vector<std::pair<int Settings::*, int>> scalars;
    std::optional<std::vector<Spot>> spots, wait_points;
    std::optional<std::vector<std::string>> targets, kill_targets;
    std::optional<std::vector<int>> boss_species;
};

// ---------------------------------------------------------------------------------------------
// Context

// Localized text; member calls so the i18n checker sees every key.
struct Words {
    const Localizer* t{};
    std::string Text(std::string_view key, std::string_view english) const { return t->Text(key, english); }
    std::string Format(std::string_view key, std::string_view english,
                       std::initializer_list<std::string_view> arguments) const {
        return t->Format(key, english, std::span<const std::string_view>(arguments.begin(), arguments.size()));
    }
};

// Cabbird player-motion hold (same as azur.teleport), keyed by the controlled entity.
class MotionHold final : public azur::PositionHold {
public:
    const CabbirdUnityPlayerServiceV1* player{};
    const CabbirdUnityPlayerMotionServiceV1* motion{};
    void Acquire() override {
        if (handle_.id != 0) return;
        Take();
        wanted_ = true;
    }
    bool Maintain() noexcept {
        if (!wanted_) return true;
        if (motion && handle_.id != 0 && Succeeded(motion->update(motion->user, handle_, &request_))) return true;
        Release();
        return false;
    }
    void KeepSampled() const noexcept {
        if (!player) return;
        CabbirdUnityPlayerSnapshotV1 snapshot{sizeof(snapshot)};
        static_cast<void>(player->snapshot(player->user, &snapshot));
    }
    void Release() noexcept override {
        wanted_ = false;
        if (handle_.id == 0 || !motion) return;
        try { static_cast<void>(motion->release(motion->user, handle_)); } catch (...) {}
        handle_ = {};
    }

private:
    void Take() {
        azur::Require(player && motion, "Player motion service is unavailable");
        CabbirdUnityPlayerSnapshotV1 snapshot{sizeof(snapshot)};
        if (!Succeeded(player->snapshot(player->user, &snapshot)) ||
            !(snapshot.flags & CABBIRD_UNITY_PLAYER_V1_VALID) || snapshot.entity_id == 0) {
            snapshot.reason[sizeof(snapshot.reason) - 1] = 0;
            azur::Fail(std::string("No live player for the position hold: ") + snapshot.reason);
        }
        CabbirdUnityPlayerMotionRequestV1 request{sizeof(request)};
        request.mode = CABBIRD_UNITY_PLAYER_MOTION_V1_HOLD_POSITION;
        request.entity_id = snapshot.entity_id;
        CabbirdGenerationHandleV1 handle{};
        const auto status = motion->acquire(motion->user, &request, &handle);
        if (!Succeeded(status)) azur::Fail("Position hold was refused (status " + std::to_string(status.code) + ")");
        handle_ = handle;
        request_ = request;
    }
    CabbirdGenerationHandleV1 handle_{};
    CabbirdUnityPlayerMotionRequestV1 request_{sizeof(request_)};
    bool wanted_{};
};

enum class Kind { Scan, Reset, Probe, Teleport, ClearSpecial, Release, Craft, ProbeUi, ProbeRelease, Mine, ExportSpecial, LookupDex, ClearSpots, ClearWait, ClearTargets };
struct Command {
    Kind kind{};
    azur::Vec3 target{};
    std::uint32_t id{};
};

// Game -> render.
struct View {
    bool world_ready{}, has_position{}, running{}, automation_waiting{}, automation_active{}, waiting{};
    int trip_seconds{};  // what the last change of map took, 0 = none yet
    int boss_pass{};     // BossKibo: passes over every planned boss finished this run
    std::int32_t world{};
    azur::Vec3 position{};
    std::string phase{"idle"}, status, error;
    std::shared_ptr<const Json> snapshot;
    std::uint32_t catalog_id{};
    int catalog_count{-1};
};

struct Context {
    explicit Context(const CabbirdHostApiV1* host) : text(host) { w.t = &text; engine.Bind(text); }
    Localizer text;
    Words w;
    ConfigStore config;
    FeatureHotkeys feature_hotkeys;
    const CabbirdUiServiceV1* ui{};
    const CabbirdCoreServiceV1* core{};
    const CabbirdIl2CppServiceV2* il2cpp{};
    const CabbirdWindowServiceV1* windows{};
    const CabbirdGameLifecycleServiceV1* lifecycle{};
    const CabbirdSchedulerServiceV1* scheduler{};
    const CabbirdInputServiceV1* input{};
    const CabbirdTextureServiceV1* textures{};
    std::array<CabbirdGenerationHandleV1, 2> hotkeys{};  // record a stop, record the standby point
    CabbirdGenerationHandleV1 stop_key{};                // only while there is something to stop
    Clock::time_point next_stop_key{};
    std::array<CabbirdGenerationHandleV1, kCardIds.size()> cards{};
    CabbirdGenerationHandleV1 window{}, cleanup{}, registry_task{};
    std::atomic<int> registry_ball{};
    std::int32_t collision_mask{-1};
    azur::KiboCatalog catalog;                              // immutable after Load
    std::unordered_map<std::string, std::string> zh_of_ja;  // immutable after Load
#if defined(AZUR_WORK_KIBO)
    std::vector<route_capture::WorkKibo> work;              // immutable after Load
#endif
    std::string title;

    // Render-owned.
    int work_all{};
    int work_job{};  // the job shown in the work kibo tab
    std::vector<int> work_without{};  // the jobs the one-click choice found nothing for
    Settings settings;
    View shown;
    bool enabled_ui{};
    bool settings_dirty{}, hotkeys_drawn{};
    std::array<char, kNameBytes> manual{};
    bool add_kill{};  // the targets tab adds to the kill list
    std::array<char, kNameBytes> filter{};
    std::vector<azur::KiboFamily> families;
    std::int32_t families_world{-1};
    std::array<char, kNameBytes> route_filter{};
    std::vector<azur::KiboFamily> route_families;
    std::int32_t route_families_world{-1};
    int route_families_kinds{-1}, route_families_line{-1};
    std::string route_message;
    std::vector<Command> outbox;

    // Shared; render only try_locks.
    std::mutex lock;
    std::vector<Command> inbox;
    SettingsEdits edits;
    Settings published;
    std::uint64_t revision{1};
    View view;
    std::atomic<bool> enabled{}, desired_enabled{};
    std::atomic<std::int64_t> drawn_at{};
    std::atomic<bool> close_window{};
    std::atomic<bool> cancel_task{};
    std::atomic<std::uint32_t> record_requests{};
    azur::AutomationTask automation;
    azur::RouteFiles route_files;
    std::string exchange_path, file_message;
    bool mode_changed{};

    // Game-owned.
    azur::Mover mover;
    azur::GroundTeleporter ground;
    native::Cache native_cache;
    route_capture::Engine engine;
    route_capture::Mining mining;
    route_capture::ToastFilter toasts;
    route_capture::RewardFilter rewards;
    // The error log: what went wrong since the game started, newest first. Written by any thread.
    struct Problem { std::string time, text, detail; int count{1}; };
    std::mutex problem_lock;
    std::vector<Problem> problems;
    std::string shown_error;
#if defined(AZUR_BOSS_KIBO)
    std::optional<bool> god_before;  // the game's no-damage state before the patrol turned it on
#endif
    std::optional<bool> damage_shown;  // the game's damage number state before capturing hid it
    MotionHold hold;
    Settings s;
    std::array<bool, std::size(kModeHotkeys)> mode_effective{};
    std::uint64_t seen_revision{};
    View local;
    bool running{}, stop_pending{};
    bool task_active{}, task_craft{}, task_retry{}, task_waiting{};
    Clock::time_point task_started{}, task_retry_at{}, next_enter{};
    bool mining_active{}, mining_target{}, mining_returning{}, mining_exhausted{}, wait_position_valid{}, mining_manual{};
    bool mining_scan{};  // looking for deposits
    int mined{}, unmined{};  // since the last return from mining
    // The maps mined out, until the deposits are back. Only for the deposits ticked then.
    struct MinedOut { Clock::time_point until{}; std::uint32_t ores{}; };
    std::map<std::int32_t, MinedOut> mined_out;
    std::optional<std::map<std::int32_t, std::int32_t>> bag_before;  // the bag when the mining started
    bool mine_rest{};        // a deposit broke: staying minePause seconds for its drops
    azur::Vec3 wait_position{};
    std::int32_t wait_world{};
    Clock::time_point next_mine{}, mine_timeout{};
    Clock::time_point next_month_card{};
    Clock::time_point next_bind{}, next_tick{}, next_retry{}, next_points{}, next_snapshot{}, next_position{};
    Clock::time_point pending_since{}, goto_deadline{};
    bool goto_pending{}, arrived{}, kill_switch{}, hold_lost{};
    bool goto_again{};  // the teleport to goto_target could not start yet
    Clock::time_point jump_failing{}, jump_failed{};  // the first and the last failure of one teleport
    // The screen mode taken before switching to the small capture window; restored when capture ends.
    struct Screen { bool saved{}; std::int32_t width{}, height{}, mode{}; Clock::time_point retry{}; } screen;
    Clock::time_point round_wait_until{};  // a finished round waits here for the respawn
    azur::Vec3 goto_target{};
    // Between rounds: `home` is the map whose round ended (0 = a round is running), `due` the next round of each map.
    // mining: the wait has gone to another map to mine, so the way back is part of the mining.
    struct Plan {
        std::int32_t home{};
        bool mining{}, standby_pending{};
        std::map<std::int32_t, Clock::time_point> due;
    } plan;
    // A transfer to another map on the way to a round or to mining. Only while capturing is on.
    struct Journey {
        std::int32_t target{};
        bool requested{}, kill{}, leaving{};  // leaving: the game has begun to load
        bool mining{};  // to the mining map or back from it, not the two-map rotation
        int tries{};
        Clock::time_point started{}, asked{}, deadline{}, stable{};
    } journey;
    bool work_planned{};  // WorkKibo, BossKibo: the stops of this run are planned
    int slow_ticks{};
    // BossKibo: the maps whose boss round is done in the current pass.
    std::set<std::int32_t> boss_done;
    std::int32_t points_world{-1};
    int points_skip_boss{-1};
    std::string static_points, live_points, points_text, points_error;
    std::size_t static_count{}, live_count{};
};

void AddScalarEdit(Context& c, int Settings::* member, int value) {
    for (auto& edit : c.edits.scalars) if (edit.first == member) { edit.second = value; return; }
    c.edits.scalars.emplace_back(member, value);
}

void Log(Context& c, std::uint32_t level, std::string_view message, bool problem = true) noexcept;

void PersistDesired(Context& c) {
    ++c.revision;
    if (!c.config.Queue(Json(c.published)))
        Log(c, CABBIRD_CORE_LOG_LEVEL_V1_WARNING, "RouteCapture settings could not be queued for saving");
}

void SetDesiredScalar(Context& c, int Settings::* member, int value) {
    std::scoped_lock guard(c.lock);
    c.published.*member = value;
    AddScalarEdit(c, member, value);
    PersistDesired(c);
}

void SetDesiredMode(Context& c, int mode, int purpose) {
    std::scoped_lock guard(c.lock);
    c.published.mode = mode;
    c.published.purpose = purpose;
    AddScalarEdit(c, &Settings::mode, mode);
    AddScalarEdit(c, &Settings::purpose, purpose);
    PersistDesired(c);
}

void ProcessFileResults(Context& c);
void ApplyDesiredEditsLocked(Context& c);
Json RouteDocument(const Settings& settings);

CabbirdStatusV1 BindFeatureHotkeys(Context& c, const CabbirdHostApiV1* host) {
    using Hotkeys = FeatureHotkeys;
    std::vector<Hotkeys::Entry> entries;
    entries.push_back({"capture", "hotkeys.capture", "Auto capture",
        [&c] { return c.desired_enabled.load(); },
        [&c](bool value, bool transient) {
            c.enabled.store(value);
            if (!transient) c.desired_enabled.store(value);
        }, {}, {}});
    if constexpr (!kFixedRoute) {
    for (const auto& spec : kToggleHotkeys) {
        const auto member = spec.member;
        entries.push_back({spec.id, spec.key, spec.english,
            [&c, member] { std::scoped_lock guard(c.lock); return (c.published.*member) != 0; },
            [&c, member](bool value, bool transient) {
                c.s.*member = value ? 1 : 0;
                if (!transient) SetDesiredScalar(c, member, value ? 1 : 0);
            }, {}, {}});
    }
    for (std::size_t i{}; i < std::size(kModeHotkeys); ++i) {
        const auto mode = kModeHotkeys[i];
        entries.push_back({mode.id, mode.key, mode.english,
            [&c, mode] { std::scoped_lock guard(c.lock); return c.published.mode == mode.mode && c.published.purpose == mode.purpose; },
            [&c, mode, i](bool value, bool transient) {
                if (transient) c.mode_effective[i] = value;
                else SetDesiredMode(c, value ? mode.mode : 0, value ? mode.purpose : 0);
            }, {}, {}});
    }
    const auto action = [&](const char* id, const char* key, const char* english, std::function<void()> callback) {
        entries.push_back({id, key, english, {}, {}, std::move(callback), {}});
    };
    struct ActionSpec { const char* id; const char* key; const char* english; Kind kind; };
    constexpr ActionSpec commands[] = {
        {"scan", "action.scan", "Refresh nearby", Kind::Scan},
        {"reset", "action.reset", "Reset visits and counters", Kind::Reset},
        {"probe", "action.probe", "Diagnose dex and cards", Kind::Probe},
        {"probe-ui", "action.probe_ui", "Diagnose game interface", Kind::ProbeUi},
        {"probe-release", "action.probe_release", "Diagnose release interface", Kind::ProbeRelease},
        {"release", "automation.run_release", "Release now", Kind::Release},
        {"craft", "automation.run_craft", "Craft now", Kind::Craft},
        {"mine", "mining.next", "Mine next deposit", Kind::Mine},
        {"clear-special", "records.clear_specials", "Clear", Kind::ClearSpecial},
        {"export-special", "records.export_specials", "Export special records", Kind::ExportSpecial},
        {"lookup-dex", "catalog.lookup", "Query captures", Kind::LookupDex},
        {"clear-spots", "spots.clear", "Clear this map", Kind::ClearSpots},
        {"clear-wait", "routes.wait_clear", "Clear standby point", Kind::ClearWait},
        {"clear-targets", "hotkeys.clear_targets", "Clear target lists", Kind::ClearTargets}};
    for (const auto& command : commands) {
        action(command.id, command.key, command.english, [&c, kind = command.kind] {
            std::scoped_lock guard(c.lock);
            if (kind == Kind::ClearTargets) {
                c.published.targets.clear();
                c.published.killTargets.clear();
                c.edits.targets = c.published.targets;
                c.edits.kill_targets = c.published.killTargets;
                PersistDesired(c);
            } else c.inbox.push_back({kind, {}, c.published.catalogPetId});
        });
    }
    action("record-spot", "spots.record", "Record current position", [&c] { c.record_requests.fetch_or(1); });
    action("record-wait", "routes.wait_record", "Record standby point (F6)", [&c] { c.record_requests.fetch_or(2); });
    action("cancel", "automation.cancel", "Cancel automation", [&c] { c.desired_enabled.store(false); c.cancel_task.store(true); });
    action("export-spots", "routes.export", "Export routes", [&c] {
        Settings settings;
        { std::scoped_lock guard(c.lock); settings = c.published; }
        static_cast<void>(c.route_files.Queue(false, RouteDocument(settings).dump(2)));
    });
    action("import-spots", "routes.import", "Import routes", [&c] { static_cast<void>(c.route_files.Queue(true)); });
    action("export-targets", "targets.export", "Export target lists", [&c] {
        Json document;
        { std::scoped_lock guard(c.lock); document = {{"targets", c.published.targets}, {"killTargets", c.published.killTargets}}; }
        static_cast<void>(c.route_files.Queue(false, document.dump(2), "catch-targets.json"));
    });
    action("import-targets", "targets.import", "Import target lists", [&c] { static_cast<void>(c.route_files.Queue(true, {}, "catch-targets.json")); });
    }
    return c.feature_hotkeys.Bind(host, c.text, std::move(entries));
}

constexpr std::size_t kMaximumProblems = 60;

// What a message of the code means to the player. It goes by the words of the message: one that is
// reworded has to be reworded here too, or it only reads as another problem.
std::string ProblemText(const Context& c, std::string_view message) {
    const auto has = [&](std::string_view part) { return message.find(part) != std::string_view::npos; };
    if (has("teleport is tried again"))
        return c.w.Text("problem.teleport_again", "A teleport could not start; it is tried again");
    if (has("character changed during"))
        return c.w.Text("problem.character", "The character changed during a teleport; capturing stopped");
    if (has("No live player") || has("Controlled ") || has("Position hold was refused") || has("osition component is unavailable"))
        return c.w.Text("problem.player", "Your character could not be read; the game may have hung or be loading");
    if (has("transfer to mine was refused"))
        return c.w.Text("problem.mine_trip", "The game did not let you travel to the map to mine");
    if (has("settlement or refund"))
        return c.w.Text("problem.settlement", "The last capture is not settled yet");
    if (has("No allowed capture card"))
        return c.w.Text("problem.card", "No capture card that may be used is left");
    if (has("Bag before mining") || has("Bag after mining"))
        return c.w.Text("problem.bag", "The bag could not be read; the mining log lacks what was gained");
    if (has("sakuya.capture ") || has("compatibility profile"))
        return c.w.Text("problem.files", "Files of the plugin are missing or damaged; install it again");
    if (has("could not be queued for saving"))
        return c.w.Text("problem.save", "The settings could not be saved");
    if (has("world is not loaded") || has("is unavailable") || has("NullReference"))
        return c.w.Text("problem.loading", "Data of the game could not be read; the game may be loading");
    if (has("Missing ") || has("Managed ") || has("metadata"))
        return c.w.Text("problem.version", "The plugin does not match the game; it may need an update");
    return c.w.Text("problem.other", "Something else went wrong");
}

void AddProblem(Context& c, std::string text, std::string_view detail = {}) {
    char clock[16]{};
    std::tm local{};
    const auto now = std::time(nullptr);
    if (localtime_s(&local, &now) == 0) std::strftime(clock, sizeof(clock), "%H:%M:%S", &local);
    Context::Problem problem{clock, std::move(text), std::string(detail)};
    std::scoped_lock guard(c.problem_lock);
    auto& list = c.problems;
    // The same one again only counts up.
    const auto same = std::ranges::find_if(list, [&](const auto& p) { return p.text == problem.text && p.detail == problem.detail; });
    if (same != list.end()) {
        problem.count = same->count + 1;
        list.erase(same);
    }
    list.insert(list.begin(), std::move(problem));
    if (list.size() > kMaximumProblems) list.pop_back();
}

// Warnings also go to the error log, unless `problem` is off.
void Log(Context& c, std::uint32_t level, std::string_view message, bool problem) noexcept {
    try {
        if (problem && level >= CABBIRD_CORE_LOG_LEVEL_V1_WARNING) AddProblem(c, ProblemText(c, message), message);
        if (c.core && c.core->log) c.core->log(c.core->user, level, StringView(message));
    } catch (...) {}
}

// Errors shown in the window go to the error log too. Those that only point to it are there already.
void LogShownError(Context& c) {
    if (c.local.error == c.shown_error) return;
    c.shown_error = c.local.error;
    if (c.shown_error.empty() || c.shown_error == c.w.Text("error.runtime", "Capture is unavailable; see the error log in the Records tab") ||
        c.shown_error == c.w.Text("mining.failed", "Mining is unavailable; see the error log in the Records tab")) return;
    AddProblem(c, c.shown_error);
}

std::int64_t NowMs() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now().time_since_epoch()).count();
}

std::string Fixed(double value, int digits = 2) {
    char text[48]{};
    std::snprintf(text, sizeof(text), "%.*f", digits, value);
    return text;
}

std::string Display(const Context& c, const std::string& name) {
    const auto found = c.zh_of_ja.find(name);
    if (found == c.zh_of_ja.end() || found->second.empty() || found->second == name) return name;
    return found->second + " (" + name + ")";
}

// ---------------------------------------------------------------------------------------------
// Game: inputs for the state machine

// The game stores the last used card per account in PlayerPrefs; use it as the last
// fallback. Kibo read the TW key (manjuu\AzurPromilia); the JP client writes YostarJP\AzurPromiliaJP.
int ReadRegistryBall() {
    for (const auto* path : {L"Software\\YostarJP\\AzurPromiliaJP", L"Software\\manjuu\\AzurPromilia"}) {
        HKEY key{};
        if (RegOpenKeyExW(HKEY_CURRENT_USER, path, 0, KEY_READ, &key) != ERROR_SUCCESS) continue;
        int plain = 0, realtime = 0;
        wchar_t name[512]{};
        for (DWORD index = 0;; ++index) {
            DWORD length = static_cast<DWORD>(std::size(name)), type = 0, data = 0, size = sizeof(data);
            const auto status = RegEnumValueW(key, index, name, &length, nullptr, &type,
                                              reinterpret_cast<LPBYTE>(&data), &size);
            if (status == ERROR_NO_MORE_ITEMS) break;
            if (status != ERROR_SUCCESS || type != REG_DWORD) continue;
            const std::wstring_view view{name, length};
            if (view.find(L"LastUsedRealTimePetCatchBallId") != std::wstring_view::npos) realtime = static_cast<int>(data);
            else if (view.find(L"LastUsedPetCatchBallId") != std::wstring_view::npos) plain = static_cast<int>(data);
        }
        RegCloseKey(key);
        if (plain > 0 || realtime > 0) return plain > 0 ? plain : realtime;
    }
    return 0;
}

void CABBIRD_CALL RefreshRegistryBall(void* raw, CabbirdGenerationHandleV1) noexcept {
    auto& c = *static_cast<Context*>(raw);
    try {
        c.registry_ball.store(ReadRegistryBall());
        static_cast<void>(c.scheduler->schedule(c.scheduler->user, 30000, RefreshRegistryBall, &c, &c.registry_task));
    } catch (...) {}
}

int RegistryBall(Context& c, Clock::time_point) {
    return c.registry_ball.load();
}

std::string BallsText(const Settings& s) {
    if (!s.ballList.empty()) return s.ballList;
    std::string text;
    for (std::size_t i = 0; i < kCardIds.size(); ++i) {
        if (!(s.allowedBalls & (1u << i))) continue;
        if (!text.empty()) text += ',';
        text += std::to_string(kCardIds[i]);
    }
    return text;
}

std::string TargetsText(const Settings& s) {
    std::string text;
    for (const auto& name : s.targets) {
        if (!text.empty()) text += '\n';
        text += name;
    }
    return text;
}

// The traversal the user picked (the old recorded points kill mode 6 is now mode 5 plus a kill list).
int Traversal(int mode) { return mode == 6 ? 5 : mode; }
// Capture and kill are selected per creature using the two user lists.
int Mode(const Context& c) {
    const auto mode = Traversal(c.s.mode);
    return mode == 5 && (c.kill_switch || c.s.purpose) ? 6 : mode;
}
bool SpotLike(int mode) { return mode == 5 || mode == 6; }

std::string SpotsText(const Context& c, std::int32_t world) {
    std::string text;
    for (const auto& spot : c.s.spots)
        if (spot.scene == world) text += "P|" + Fixed(spot.x, 3) + "|" + Fixed(spot.y, 3) + "|" + Fixed(spot.z, 3) + "\n";
    return text;
}

std::string Clean(std::string text) {
    std::replace_if(text.begin(), text.end(), [](char ch) { return ch == '|' || ch == '\n' || ch == '\r'; }, ' ');
    return text;
}

const char* KindName(std::uint32_t kind) {
    switch (kind) {
    case azur::kKiboFixed: return "FixedEnemies";
    case azur::kKiboRandom: return "RandomEnemies";
    case azur::kKiboBoss: return "AffixBoss";
    default: return "Wild";
    }
}

// Static points of the map from the catalog ("name|x|y|z|id|static|pet|kind"), ids = index + 1.
void BuildStatic(Context& c, std::int32_t world) {
    const int skip = c.s.skipBoss ? 1 : 0;
    if (c.points_world == world && c.points_skip_boss == skip) return;
    c.points_world = world;
    c.points_skip_boss = skip;
    c.static_points.clear();
    c.static_count = 0;
    const auto& points = c.catalog.Points();
    for (std::size_t i = 0; i < points.size(); ++i) {
        const auto& p = points[i];
        if (p.scene != world || (skip && p.kind == azur::kKiboBoss)) continue;
        const auto name = Clean(p.name_ja.empty() ? p.name_zh : p.name_ja);
        if (name.empty()) continue;
        c.static_points += name + "|" + Fixed(p.position.x) + "|" + Fixed(p.position.y) + "|" + Fixed(p.position.z) +
                           "|" + std::to_string(i + 1) + "|static|" + std::to_string(p.species) + "|" +
                           KindName(p.kind) + "\n";
        ++c.static_count;
    }
}

void RefreshPoints(Context& c, native::Runtime&, std::int32_t world, Clock::time_point now) {
    if (now < c.next_points) return;
    c.next_points = now + 3s;
    BuildStatic(c, world);
    c.live_points = c.s.livePoints ? c.engine.LivePoints() : std::string{};
    c.live_count = std::count(c.live_points.begin(), c.live_points.end(), '\n');
    c.points_text = c.static_points + c.live_points;
    c.points_error.clear();
    if (c.static_count + c.live_count == 0)
        c.points_error = c.w.Text("points.empty", "This map has no kibo spawn points in the catalog");
}

void SetError(Context& c, std::string text, Clock::time_point now) {
    c.local.error = std::move(text);
    c.next_retry = now + 1s;
}

void RuntimeFailure(Context& c, std::string_view detail, Clock::time_point now, bool problem = true) {
    if (now >= c.next_retry) Log(c, CABBIRD_CORE_LOG_LEVEL_V1_WARNING, detail, problem);
    SetError(c, c.w.Text("error.runtime", "Capture is unavailable; see the error log in the Records tab"), now);
}

void StopCapture(Context& c, const azur::Managed& m, native::Runtime& r);

void DisableCapture(Context& c) noexcept {
    c.desired_enabled.store(false);
    static_cast<void>(c.feature_hotkeys.ReleaseHolds());
    c.enabled.store(false);
}


void FinishTaskClock(Context& c) {
    if (!c.task_active) return;
    c.engine.TaskFinished(Clock::now() - c.task_started);
}

void StartTask(Context& c, const azur::Managed& m, native::Runtime& r, bool craft, Clock::time_point now) {
    if (c.task_active) return;
    const auto& command = craft ? c.s.craftCommand : c.s.releaseCommand;
    if (command.find_first_not_of(" \t\r\n") == std::string::npos) {
        DisableCapture(c);
        StopCapture(c, m, r);
        c.local.error = c.w.Text("automation.configuration_error", "Check the external command and automation settings, then start capturing again");
        return;
    }
    if (!craft) {
        try { c.engine.OpenPetBox(r); }
        catch (const std::exception& error) { Log(c, CABBIRD_CORE_LOG_LEVEL_V1_WARNING, error.what()); }
    }
    c.close_window.store(true);
    c.task_craft = craft;
    c.task_started = now;
    c.task_retry = false;
    c.task_active = c.task_waiting = true;
    c.local.status = c.w.Text("automation.return_to_game", "Close the management interface and return to the game to continue");
}

bool PollTask(Context& c, const azur::Managed& m, native::Runtime& r, Clock::time_point now) {
    if (!c.task_active) return false;
    if (c.task_waiting) {
        CabbirdInputSnapshotV1 input{sizeof(input)};
        DWORD foreground_process{};
        GetWindowThreadProcessId(GetForegroundWindow(), &foreground_process);
        if (!Succeeded(c.input->snapshot(c.input->user, &input)) || foreground_process != GetCurrentProcessId() ||
            input.capture_flags != 0) {
            c.local.status = c.w.Text("automation.return_to_game", "Close the management interface and return to the game to continue");
            return true;
        }
        c.task_waiting = false;
        if (!c.automation.Request(c.task_craft ? c.s.craftCommand : c.s.releaseCommand,
                                   c.s.releaseTalents)) {
            c.local.error = c.w.Text("automation.schedule_failed", "Could not schedule automation");
            c.task_retry = true;
            c.task_retry_at = now + 60s;
        }
        return true;
    }
    if (c.task_retry) {
        if (now < c.task_retry_at) return true;
        c.task_retry = false;
        c.task_waiting = true;
        return true;
    }
    const auto result = c.automation.Snapshot();
    if (result.state == azur::AutomationState::Pending || result.state == azur::AutomationState::Running) {
        c.local.phase = "busy";
        c.local.status = c.task_craft ? c.w.Text("automation.crafting", "Crafting cards")
                                     : c.w.Text("automation.releasing", "Releasing selected kibo");
        return true;
    }
    if (!result.detail.empty()) Log(c, CABBIRD_CORE_LOG_LEVEL_V1_INFO, result.detail);
    if (result.state == azur::AutomationState::Complete || result.state == azur::AutomationState::ConfigurationError) {
        FinishTaskClock(c);
        c.task_active = false;
        if (result.state == azur::AutomationState::ConfigurationError) {
            DisableCapture(c);
            StopCapture(c, m, r);
            c.local.error = c.w.Text("automation.configuration_error", "Check the external command and automation settings, then start capturing again");
        } else {
            c.local.status = c.task_craft ? c.w.Text("automation.crafted", "Card crafting finished")
                                         : c.w.Text("automation.released", "Kibo release finished");
        }
        return true;
    }
    c.task_retry = true;
    c.task_retry_at = now + 60s;
    c.local.error = c.w.Format("automation.failed", "Automation failed (error {0}); retrying in 60 seconds",
                               {std::to_string(result.system_error)});
    return true;
}

// Damage numbers through the game's own switch (as WorldTools): hidden while capturing, then restored.
void DamageNumbers(Context& c, native::Runtime& r, bool hide) {
    if (!hide && !c.damage_shown) return;
    constexpr std::string_view ui = "Lens.Gameplay.Modules.BigWorld.UI.UIManager";
    const auto current = r.Value<bool>(r.Invoke(r.Method(ui, "get_s_damage_text_show", "System.Boolean", {}, true)));
    const auto* set = r.Method(ui, "SetDamageTextState", "System.Void", {"System.Boolean"}, true);
    if (hide) {
        if (!c.damage_shown) c.damage_shown = current;
        if (current) { bool value{}; r.Invoke(set, nullptr, {&value}); }
        return;
    }
    if (*c.damage_shown && !current) { bool value = true; r.Invoke(set, nullptr, {&value}); }
    c.damage_shown.reset();
}

// The month card's daily page sends its reward claim as it opens; closing it once shown skips the
// card animation and the reward window that follow its continue button.
// A side setting: a failure is logged and retried on its own, it does not hold up capturing.
void SkipMonthCard(Context& c, native::Runtime& r, Clock::time_point now) {
    if (now < c.next_month_card) return;
    c.next_month_card = now + 1s;
    try {
        constexpr std::string_view ui = "Azur.Gameplay.UI.UIManager";
        auto* page = r.String("pageMonthCardDailyReward");  // game page name: data
        if (!r.Value<bool>(r.Invoke(r.Method(ui, "IsPageShowed", "System.Boolean", {"System.String"}, true), nullptr, {page}))) return;
        bool immediate{};
        r.Invoke(r.Method(ui, "Close", "System.Void", {"System.String", "Azur.Gameplay.UI.UIOptions", "System.Action", "System.Boolean"}, true),
                 nullptr, {page, nullptr, nullptr, &immediate});
        Log(c, CABBIRD_CORE_LOG_LEVEL_V1_INFO, std::string(kName) + ": " + c.w.Text("note.month_card", "Closed the month card reward page"));
    } catch (const std::exception& error) {
        c.next_month_card = now + 60s;
        Log(c, CABBIRD_CORE_LOG_LEVEL_V1_WARNING, std::string("Month card page: ") + error.what());
    }
}

// Mining ends here without going back; what it had counted so far goes with it.
void ResetMining(Context& c) noexcept {
    c.mining.Cancel();
    c.mining_active = c.mining_target = c.mining_returning = c.mining_manual = c.mining_scan = c.mine_rest = false;
    c.mined = c.unmined = 0;
    c.bag_before.reset();
}

#if defined(AZUR_BOSS_KIBO)
void Invincible(Context& c, native::Runtime& r, bool on);  // BossKibo/boss_plan.hpp
#endif

void StopCapture(Context& c, const azur::Managed& m, native::Runtime& r) {
    c.stop_pending = true;
    c.running = false;
    std::exception_ptr failure;
    const auto attempt = [&](auto&& operation) {
        try { operation(); } catch (...) { if (!failure) failure = std::current_exception(); }
    };
    if (c.task_active) {
        c.automation.Cancel();
        attempt([&] { FinishTaskClock(c); });
        c.task_active = c.task_retry = c.task_waiting = false;
    }
    attempt([&] { azur::Require(c.engine.Stop(r, c.s), "Capture settlement or refund is still pending"); });
    ResetMining(c);
    attempt([&] { azur::Require(c.toasts.Stop(), "Native toast restoration failed"); });
    attempt([&] { azur::Require(c.rewards.Stop(), "Native reward window restoration failed"); });
    attempt([&] { DamageNumbers(c, r, false); });
#if defined(AZUR_BOSS_KIBO)
    attempt([&] { Invincible(c, r, false); });
#endif
    c.goto_pending = c.goto_again = c.arrived = c.kill_switch = false;
    c.slow_ticks = 0;
    if (!c.s.resumeTimer) {
        c.round_wait_until = {};
        if (!c.journey.target) c.plan = {};
    }
    if (c.ground.Bound()) attempt([&] { c.ground.Cancel(m, c.hold); });
    if (failure) std::rethrow_exception(failure);
    c.local.phase = "idle";
    c.local.status.clear(); c.local.error.clear(); c.stop_pending = false;
}

// smallWindow: windowed 800 x 600 while capturing is on; the width, height and mode taken before go back after it.
// The window size is a side setting: a failure is logged and retried on its own, it does not hold up capturing.
void SyncScreen(Context& c, const azur::Managed& m, bool small, Clock::time_point now) {
    if (small == c.screen.saved || now < c.screen.retry) return;
    try {
        constexpr auto kInt = "System.Int32", kMode = "UnityEngine.FullScreenMode";
        auto* screen = m.RequireClass("UnityEngine", "Screen");
        const auto* set = m.RequireMethod(screen, "SetResolution", {kInt, kInt, kMode}, "System.Void", true);
        if (small) {
            const auto width = m.Call<std::int32_t>(m.RequireMethod(screen, "get_width", {}, kInt, true), kInt);
            const auto height = m.Call<std::int32_t>(m.RequireMethod(screen, "get_height", {}, kInt, true), kInt);
            const auto mode = m.Call<std::int32_t>(m.RequireMethod(screen, "get_fullScreenMode", {}, kMode, true), kMode);
            azur::Require(width > 0 && height > 0, "The window size is unavailable");
            std::int32_t smallWidth = kSmallWidth, smallHeight = kSmallHeight, smallMode = kWindowedMode;
            m.Call(set, nullptr, {&smallWidth, &smallHeight, &smallMode});
            c.screen.width = width; c.screen.height = height; c.screen.mode = mode;
            c.screen.saved = true;
            return;
        }
        m.Call(set, nullptr, {&c.screen.width, &c.screen.height, &c.screen.mode});
        c.screen.saved = false;
    } catch (const std::exception& error) {
        c.screen.retry = now + 5s;
        Log(c, CABBIRD_CORE_LOG_LEVEL_V1_WARNING, error.what());
    }
}

void Goto(Context& c, const azur::Managed& m, azur::Vec3 target, Clock::time_point now) {
    azur::Require(c.collision_mask >= 0, "The capture compatibility profile is unavailable");
    if (!c.ground.Bound()) c.ground.Bind(m, c.collision_mask);
    if (c.ground.Active()) c.ground.Cancel(m, c.hold);
    c.ground.Start(m, c.mover, c.hold, target, true, 200.f, c.s.tpLoadSeconds);
    c.jump_failed = {};
    c.goto_pending = true;
    c.arrived = false;
    c.goto_target = target;
    // Landing may take the whole load wait; the arrival check gets a few seconds more on top.
    c.goto_deadline = now + std::chrono::duration_cast<Clock::duration>(std::chrono::duration<float>(c.s.tpLoadSeconds + 5.f));
}

// True while a teleport that could not start is to be tried again: after a hitch of the game the controlled
// character is unknown for a moment. For 3 s at most.
bool JumpAgain(Context& c, const std::exception& error, Clock::time_point now) {
    if (now - c.jump_failed > 2s) {
        c.jump_failing = now;
        Log(c, CABBIRD_CORE_LOG_LEVEL_V1_WARNING, std::string(kName) + ": the teleport is tried again: " + error.what());
    }
    const bool again = now - c.jump_failing < 3s;
    c.jump_failed = again ? now : Clock::time_point{};
    return again;
}

void Travel(Context& c, const azur::Managed& m, native::Runtime& r, azur::Vec3 target, Clock::time_point now) {
    c.goto_again = false;
    try {
        Goto(c, m, target, now);
    } catch (const std::exception& error) {
        if (!JumpAgain(c, error, now)) {
            DisableCapture(c);
            StopCapture(c, m, r);
            AddProblem(c, c.w.Text("problem.stopped", "The teleport kept failing; capturing stopped"), error.what());
            return RuntimeFailure(c, error.what(), now, false);
        }
        c.goto_again = true;
        c.arrived = false;
        c.goto_target = target;
    }
    c.local.phase = "travel";
    c.local.status = c.w.Format("status.goto", "Going to {0}, {1}, {2}",
                                {Fixed(target.x, 1), Fixed(target.y, 1), Fixed(target.z, 1)});
}

void PollArrival(Context& c, const azur::Managed& m, Clock::time_point now) {
    if (!c.goto_pending) return;
    try {
        const auto p = c.mover.Position(m, c.mover.Controlled(m));
        const double dx = p.x - c.goto_target.x, dz = p.z - c.goto_target.z, dy = p.y - c.goto_target.y;
        if (std::sqrt(dx * dx + dz * dz) <= kArriveRadius && std::fabs(dy) <= 80.0) {
            c.goto_pending = false;
            c.arrived = true;
            c.local.position = p;
            c.local.has_position = true;
            c.local.status = c.w.Text("status.arrived", "Arrived at the target point");
            return;
        }
    } catch (const azur::ManagedError&) {}
    if (now >= c.goto_deadline) {
        // Not there in time: the route decides (teleport again or skip the stop) instead of stopping the run.
        c.goto_pending = false;
        c.arrived = true;
        c.local.status = c.w.Text("status.goto_timeout", "Teleport wait timed out; checking the stop again");
    }
}

bool ParseGoto(std::string_view text, azur::Vec3& out) {
    std::array<float, 3> values{};
    text.remove_prefix(5);
    for (std::size_t i = 0; i < values.size(); ++i) {
        const auto bar = text.find('|');
        const std::string part(text.substr(0, bar));
        char* end{};
        values[i] = std::strtof(part.c_str(), &end);
        if (part.empty() || end != part.c_str() + part.size() || !std::isfinite(values[i])) return false;
        if (i + 1 < values.size()) {
            if (bar == std::string_view::npos) return false;
            text.remove_prefix(bar + 1);
        }
    }
    out = {values[0], values[1], values[2]};
    return true;
}

std::string MapName(const Context& c, std::int32_t map);

// Everything in the bag: item and amount.
std::map<std::int32_t, std::int32_t> BagItems(native::Runtime& r) {
    auto* bag = r.Invoke(r.Method("Lens.Gameplay.Modules.Azur.AzurWorld", "get_BagMgr", "Azur.Gameplay.PlayerModule.BagManager", {}, true));
    native::Require(bag != nullptr, "The bag is unavailable");
    auto* type = r.Api().v1.il2cpp_object_get_class(bag);
    auto* all = r.Invoke(r.Method(type, "getAllItem",
        "System.Collections.Generic.Dictionary<System.Int32,Azur.Gameplay.PlayerModule.BagManager.BagItemData>"), bag);
    std::map<std::int32_t, std::int32_t> items;
    for (auto* key : r.Keys(all, 4096))
        if (const auto id = r.Value<std::int32_t>(key); id > 0) items[id] = 0;
    const auto* amount = r.Method(type, "getItemNumByItemId", "System.Int32", {"System.Int32"});
    for (auto& [id, count] : items) {
        auto item = id;
        count = r.Value<std::int32_t>(r.Invoke(amount, bag, {&item}));
    }
    return items;
}

std::string ItemName(native::Runtime& r, std::int32_t id) {
    constexpr auto kRow = "Azur.Gameplay.Table.TDCommonItem";
    constexpr auto kText = "Lens.Gameplay.Modules.BigWorld.Config.LangString";
    bool errors{};
    auto* row = r.Invoke(r.Method("Azur.Gameplay.Table.TDCommonItemTable", "GetData", kRow, {"System.Int32", "System.Boolean"}, true),
        nullptr, {&id, &errors});
    std::string name;
    if (row && r.Read<std::int32_t>(row, "rowOffset", "System.Int32") > 0) {
        const auto& api = r.Api().v1;
        auto* text = r.Invoke(r.Method(api.il2cpp_object_get_class(row), "get_name", kText), row);
        auto* value = text ? r.Invoke(r.Method(api.il2cpp_object_get_class(text), "get_value", "System.String"), text) : nullptr;
        if (value) name = r.View().ReadString(value).value_or(std::string{});
    }
    return name.empty() ? "#" + std::to_string(id) : name;
}

void StartMineLog(Context& c, native::Runtime& r) {
    c.mined = c.unmined = 0;
    c.mining.Begin();
    c.bag_before.reset();
    try { c.bag_before = BagItems(r); }
    catch (const std::exception& error) { Log(c, CABBIRD_CORE_LOG_LEVEL_V1_WARNING, std::string("Bag before mining: ") + error.what()); }
}

// What the mining brought: what is in the bag now that was not there before it.
void LogMined(Context& c, native::Runtime& r) {
    if (c.mined || c.unmined) {
        Log(c, CABBIRD_CORE_LOG_LEVEL_V1_INFO, std::string(kName) + ": mined " + std::to_string(c.mined) +
            " deposits on map " + std::to_string(c.local.world) + ", gave up on " + std::to_string(c.unmined));
        const auto map = MapName(c, c.local.world), mined = std::to_string(c.mined);
        try {
            if (!c.bag_before) c.engine.AddMineNote(c.w.Format("log.mine_done", "Mined {0} deposits on {1}", {mined, map}));
            else {
                std::string gained;
                for (const auto& [id, count] : BagItems(r)) {
                    const auto found = c.bag_before->find(id);
                    const auto more = count - (found == c.bag_before->end() ? 0 : found->second);
                    if (more > 0) gained += (gained.empty() ? "" : ", ") + ItemName(r, id) + " x" + std::to_string(more);
                }
                c.engine.AddMineNote(gained.empty()
                    ? c.w.Format("log.mine_bag_none", "Mined {0} deposits on {1}; nothing new in the bag", {mined, map})
                    : c.w.Format("log.mine_bag", "Mined {0} deposits on {1}; new in the bag: {2}", {mined, map, gained}));
            }
        } catch (const std::exception& error) {
            Log(c, CABBIRD_CORE_LOG_LEVEL_V1_WARNING, std::string("Bag after mining: ") + error.what());
        }
    }
    c.mined = c.unmined = 0;
    c.bag_before.reset();
    c.mine_rest = false;
}

std::optional<azur::Vec3> StandbyPoint(const Settings& s, std::int32_t world) {
    for (const auto& point : s.waitPoints)
        if (point.scene == world) return azur::Vec3{float(point.x), float(point.y), float(point.z)};
    return std::nullopt;
}

void GoToWaitPoint(Context& c, const azur::Managed& m, azur::Vec3 point) {
    if (!c.ground.Bound()) c.ground.Bind(m, c.collision_mask);
    c.ground.Start(m, c.mover, c.hold, point, true, 200.f, c.s.tpLoadSeconds);
}

void ReturnFromMining(Context& c, const azur::Managed& m, native::Runtime& r) {
    LogMined(c, r);
    c.mining.Cancel();
    if (c.ground.Active()) c.ground.Cancel(m, c.hold);
    c.mining_target = c.mining_scan = false;
    c.mining_exhausted = true;
    if (c.mining_active && c.wait_position_valid && c.local.world == c.wait_world) {
        GoToWaitPoint(c, m, c.wait_position);
        c.mining_returning = true;
    }
    c.mining_active = false;
    c.mining_manual = false;
}

// The maps to mine on, best first: the chosen one (or the current one), then the other large map.
// A map mined out is left out until its deposits are back.
std::vector<std::int32_t> OreMaps(Context& c, std::int32_t world, Clock::time_point now) {
    std::vector<std::int32_t> maps{c.s.mineMap && Transferable(world) ? c.s.mineMap : world};
    if (Transferable(world)) for (const auto map : kRotation) if (map != maps.front()) maps.push_back(map);
    std::erase_if(maps, [&](auto map) {
        const auto out = c.mined_out.find(map);
        if (out == c.mined_out.end()) return false;
        if (now < out->second.until && out->second.ores == c.s.mineOres) return true;
        if (now >= out->second.until) c.mining.Reset();
        c.mined_out.erase(out);
        return false;
    });
    return maps;
}

// Nothing left to mine on this map: the next one is taken, or the rest of the wait is for waiting only.
void MinedOutHere(Context& c, const azur::Managed& m, native::Runtime& r, bool verified, Clock::time_point now) {
    std::chrono::seconds left = 10min;  // the game did not say it, so it is looked at again soon
    if (verified) {
        try { left = route_capture::Mining::UntilReset(r); }
        catch (const std::exception& error) { Log(c, CABBIRD_CORE_LOG_LEVEL_V1_WARNING, error.what()); left = 1h; }
    }
    const auto world = c.local.world;
    const bool manual = c.mining_manual;
    c.mined_out[world] = {now + left, c.s.mineOres};
    LogMined(c, r);
    c.engine.AddMineNote(c.w.Format("log.mine_empty", "No deposit is left on {0}; it is skipped for {1} h {2} min",
        {MapName(c, world), std::to_string(left / 1h), std::to_string(left % 1h / 1min)}));
    ReturnFromMining(c, m, r);
    if (manual) return;
    c.mining_exhausted = false;
    if (OreMaps(c, world, now).empty())
        c.engine.AddMineNote(c.w.Text("log.mine_all_empty", "No deposit is left to mine; waiting for the respawn"));
}

void TickMining(Context& c, const azur::Managed& m, native::Runtime& r, Clock::time_point now) {
    if (c.local.world != c.wait_world) {
        ReturnFromMining(c, m, r);
        c.round_wait_until = now;
        c.wait_position_valid = false;
        return;
    }
    if (c.mining_returning) {
        if (!c.ground.Active()) c.mining_returning = false;
        return;
    }
    if (!c.mining_manual && (!c.s.idleMine || c.round_wait_until - now <= std::chrono::seconds(c.s.idleMineReturn))) {
        if (c.mining_active) ReturnFromMining(c, m, r);
        return;
    }
    // The stay is on the ground: a transfer still landing does not count.
    if (c.mine_rest && c.ground.Active()) c.next_mine = now + std::chrono::seconds(c.s.minePause);
    if (c.mining_exhausted || now < c.next_mine) return;
    c.mine_rest = false;
    c.next_mine = now + 500ms;
    const native::CapturePosition origin{c.local.position.x, c.local.position.y, c.local.position.z};
    if (c.mining_target) {
        using State = route_capture::Mining::State;
        const auto state = c.mining.Complete(r, c.local.world, origin);
        if (state != State::Waiting || now >= c.mine_timeout) {
            if (state == State::Waiting) { c.mining.Fail(); ++c.unmined; }
            else if (state == State::Mined) ++c.mined;
            c.mining_target = false;
            if (state == State::Gone) return;  // nothing was mined here
            if (state == State::Mined && c.s.minePause) {
                c.mine_rest = true;
                c.next_mine = now + std::chrono::seconds(c.s.minePause);
            }
            if (c.mining_manual) {
                c.mining_manual = c.mining_active = false;
                c.local.status = c.w.Text("mining.complete", "Mining finished");
            }
        }
        return;
    }
    if (!c.mining_active && !c.mining_scan) StartMineLog(c, r);
    const auto result = c.mining.Advance(r, c.local.world, origin, c.s.mineOres);
    const bool scanned = c.mining_scan && !result.scanning;
    c.mining_scan = result.scanning;
    if (result.scanning) { c.next_mine = now + kScanInterval; return; }
    if (scanned && result.found) c.engine.AddMineNote(
        c.w.Format("log.mine_found", "Found {0} deposits on {1}; mining them", {std::to_string(result.found), MapName(c, c.local.world)}));
    if (!result.position) {
        // All of them are done: one more look before the map counts as mined out.
        if (result.found) { c.mining_scan = true; c.next_mine = now + kScanInterval; }
        else MinedOutHere(c, m, r, result.verified, now);
        return;
    }
    const auto p = *result.position;
    if (!c.ground.Bound()) c.ground.Bind(m, c.collision_mask);
    try {
        c.ground.Start(m, c.mover, c.hold, {p.x, p.y, p.z}, true, 200.f, c.s.tpLoadSeconds);
    } catch (const std::exception& error) {
        if (!JumpAgain(c, error, now)) throw;
        c.mining.Again();
        return;
    }
    c.jump_failed = {};
    c.mining_active = c.mining_target = true;
    c.mine_timeout = now + 20s;
}

std::string MapName(const Context& c, std::int32_t map) {
    switch (map) {
    case 100: return c.w.Text("map.sprout", "Sprout Valley");
    case 101: return c.w.Text("map.flis", "Flis City");
    case 200: return c.w.Text("map.halo", "Halo Village");
    default: return c.w.Format("map.number", "Map {0}", {std::to_string(map)});
    }
}

std::int64_t StopCount(const Settings& s, std::int32_t map) {
    return std::count_if(s.spots.begin(), s.spots.end(), [&](const Spot& spot) { return spot.scene == map; });
}

// The map of the next round: the rotation goes to a map not done yet, then to the one that respawns first.
std::int32_t NextMap(const Context& c) {
    if (!c.s.dualMap || !SpotLike(Mode(c)) || !Transferable(c.plan.home) ||
        std::any_of(kRotation.begin(), kRotation.end(), [&](auto map) { return StopCount(c.s, map) == 0; }))
        return c.plan.home;
    std::int32_t next{};
    Clock::time_point first{};
    for (const auto map : kRotation) {
        const auto due = c.plan.due.find(map);
        if (due == c.plan.due.end()) return map;
        if (!next || due->second < first) { next = map; first = due->second; }
    }
    return next;
}

// The map to mine on now, 0 when the time left is for waiting only.
std::int32_t MineMap(Context& c, std::int32_t world, std::int32_t next, Clock::duration left, Clock::time_point now) {
    if (!c.s.idleMine || !c.s.mineOres || c.mining_exhausted) return 0;
    const auto maps = OreMaps(c, world, now);
    if (maps.empty()) return 0;
    const auto map = maps.front();
    Clock::duration needed = std::chrono::seconds(c.s.idleMineReturn);
    const auto trip = std::chrono::seconds(c.s.mapTrip);
    if (next != map) needed += trip;
    if (world != map) needed += trip + kMiningTrip;
    return left > needed ? map : 0;
}

void StartJourney(Context& c, const azur::Managed& m, native::Runtime& r, std::int32_t map, bool mining, Clock::time_point now) {
    LogMined(c, r);
    c.mining.Cancel();
    c.mining_active = c.mining_target = c.mining_returning = c.mining_scan = false;
    if (c.ground.Bound()) c.ground.Cancel(m, c.hold);
    c.journey = {};
    c.journey.target = map;
    c.journey.kill = c.kill_switch;
    c.journey.mining = mining;
    c.journey.started = now;
    c.journey.deadline = now + std::chrono::seconds(mining ? c.s.mineTimeout : c.s.mapTimeout);
    if (mining) c.engine.AddMineNote(c.w.Format("log.mine_go", "Leaving for {0}", {MapName(c, map)}));
    Log(c, CABBIRD_CORE_LOG_LEVEL_V1_INFO, std::string(kName) + ": going to map " + std::to_string(map));
}

void AskForMap(Context& c, native::Runtime& r, Clock::time_point now) {
    ++c.journey.tries;
    c.journey.asked = now;
    try { route_capture::RequestMap(r, c.journey.target); }
    catch (const std::exception& error) { Log(c, CABBIRD_CORE_LOG_LEVEL_V1_WARNING, error.what()); }
}

void JourneyTick(Context& c, native::Runtime& r, std::int32_t world, Clock::time_point now) {
    auto& journey = c.journey;
    c.local.phase = "travel";
    c.local.status = c.w.Format("status.travel_map", "Going to {0}", {MapName(c, journey.target)});
    if (!journey.requested) {
        // Everything the engine holds on this map is settled before leaving it.
        if (c.ground.Active() || !c.engine.Stop(r, c.s)) return;
        journey.requested = true;
        AskForMap(c, r, now);
        return;
    }
    bool ready{};
    try { ready = c.local.has_position && route_capture::Mining::Ready(r); }
    catch (const std::exception&) {}  // still loading
    if (!ready || world == journey.target) journey.leaving = true;
    // Still on the old map and nothing loads: the game turned the request down (in battle, for example).
    if (!journey.leaving && journey.tries < kTransferTries && now - journey.asked >= kTransferRetry) {
        AskForMap(c, r, now);
        return;
    }
    ready = ready && world == journey.target;
    if (!ready) {
        journey.stable = {};
        return;
    }
    if (journey.stable == Clock::time_point{}) journey.stable = now;
    if (now - journey.stable < std::chrono::seconds(journey.mining ? c.s.mineSettle : c.s.mapSettle)) return;
    c.local.trip_seconds = static_cast<int>(std::chrono::duration_cast<std::chrono::seconds>(now - journey.started).count());
    Log(c, CABBIRD_CORE_LOG_LEVEL_V1_INFO, std::string(kName) + ": arrived on map " + std::to_string(world) + " after " +
        std::to_string(c.local.trip_seconds) + " s, at " + Fixed(c.local.position.x, 0) + ", " +
        Fixed(c.local.position.y, 0) + ", " + Fixed(c.local.position.z, 0));
    c.kill_switch = journey.kill;
    const bool mining = journey.mining;
    journey = {};
    if (mining) c.engine.AddMineNote(c.w.Format("log.mine_there", "Arrived on {0} after {1} s", {MapName(c, world), std::to_string(c.local.trip_seconds)}));
    if (mining ? c.s.mineArrive : c.s.mapArrive) c.engine.MapChanged(mining ? c.s.mineTimeout : c.s.mapTimeout);
    c.wait_world = world;
    c.wait_position = c.local.position;
    c.wait_position_valid = true;
    c.next_mine = now;
}

// Between rounds: waits for the next one, mines meanwhile and changes maps. False when a round can run.
bool WaitTick(Context& c, const azur::Managed& m, native::Runtime& r, std::int32_t world, Clock::time_point now) {
    if (c.journey.target) {
        JourneyTick(c, r, world, now);
        return true;
    }
    if (!c.plan.home && c.s.dualMap && SpotLike(Mode(c)) && Transferable(world) && StopCount(c.s, world) == 0)
        for (const auto map : kRotation)
            if (!c.plan.home && StopCount(c.s, map)) c.plan.home = map;
    if (!c.plan.home) return false;
    const auto next = NextMap(c);
    const auto due = c.plan.due.find(next);
    c.round_wait_until = due == c.plan.due.end() ? now : due->second;
    const auto mine = MineMap(c, world, next, c.round_wait_until - now, now);
    if (const auto place = mine ? mine : next; place != world) {
        if (!mine) c.mining_exhausted = true;  // the mining of this wait is over
        StartJourney(c, m, r, place, mine || c.plan.mining, now);
        c.plan.mining = mine != 0;
        return true;
    }
    if (now < c.round_wait_until) {
        // Only the map we actually wait on gets a standby trip, once per round.
        if (c.local.has_position && std::exchange(c.plan.standby_pending, false) && !c.s.idleMine && !c.ground.Active()) {
            const auto point = StandbyPoint(c.s, world);
            const auto& p = c.local.position;
            if (point && std::hypot(p.x - point->x, p.y - point->y, p.z - point->z) > kArriveRadius) {
                try { GoToWaitPoint(c, m, *point); }
                catch (const std::exception& error) { Log(c, CABBIRD_CORE_LOG_LEVEL_V1_WARNING, error.what()); }
            }
        }
        const auto left = std::chrono::duration_cast<std::chrono::seconds>(c.round_wait_until - now).count();
        const auto minutes = std::to_string(left / 60), seconds = (left % 60 < 10 ? "0" : "") + std::to_string(left % 60);
        c.local.phase = "wait";
        c.local.status = next == world
            ? c.w.Format("status.round_wait", "Round finished; next round in {0}:{1}", {minutes, seconds})
            : c.w.Format("status.round_wait_map", "Round finished; next round on {0} in {1}:{2}", {MapName(c, next), minutes, seconds});
        c.next_tick = now + 1s;
        try {
            if (mine || c.mining_returning) TickMining(c, m, r, now);
            else if (c.mining_active) ReturnFromMining(c, m, r);
            else c.mining_scan = false;
            if (c.mining_scan || c.mining_target || c.mine_rest)
                c.local.status = c.mining_scan
                    ? c.w.Format("status.mine_scan", "Looking for deposits on {0}; next round in {1}:{2}", {MapName(c, world), minutes, seconds})
                    : c.w.Format("status.mine", "Mining on {0}; next round in {1}:{2}", {MapName(c, world), minutes, seconds});
            else if (!mine && c.s.idleMine && c.s.mineOres && next == world && OreMaps(c, world, now).empty())
                c.local.status = c.w.Format("status.mine_empty", "No deposit is left to mine; next round in {0}:{1}", {minutes, seconds});
            if (c.mining_scan) c.next_tick = now + kScanInterval;
        } catch (const std::exception& error) {
            Log(c, CABBIRD_CORE_LOG_LEVEL_V1_WARNING, error.what());
            c.local.error = c.w.Text("mining.failed", "Mining is unavailable; see the error log in the Records tab");
            ReturnFromMining(c, m, r);
        }
        return true;
    }
    if (c.mining_active) ReturnFromMining(c, m, r);
    if (c.ground.Active()) return true;
    c.plan.home = 0;
    c.plan.due.erase(world);
    c.round_wait_until = {};
    c.mining_returning = false;
    c.engine.Resume();
    return false;
}

#if defined(AZUR_BOSS_KIBO)
void BossRoundDone(Context& c, const azur::Managed& m, native::Runtime& r);  // BossKibo/boss_plan.hpp
#endif

void Directive(Context& c, const azur::Managed& m, native::Runtime& r, const std::string& directive, Clock::time_point now) {
    c.local.error.clear();
    const std::string_view d = directive;
    if (d == "busy" || d == "idle") {
        c.arrived = false;
        c.local.phase = d == "busy" ? "busy" : "idle";
        c.local.status.clear();
        return;
    }
    if (d.starts_with("goto|")) {
        azur::Vec3 target{};
        if (!ParseGoto(d, target)) return SetError(c, c.w.Text("error.bad_target", "The target coordinates are invalid"), now);
        return Travel(c, m, r, target, now);
    }
    c.arrived = false;
    const auto after = [&](std::size_t prefix) { return std::string(d.substr(std::min(prefix, d.size()))); };
    if (d.starts_with("killmode|")) {
        // The pet box is full and "switch to kill" is on.
        c.kill_switch = true;
        const auto rest = after(9);
        const auto bar = rest.find('|');
        c.local.status = bar == std::string::npos ? rest : rest.substr(bar + 1);
        c.local.phase = "busy";
        return;
    }
    if (d.starts_with("wait|")) {
        // "wait|<seconds>|<message>": the script has closed the round; hold here until the respawn
        // wait is over instead of ticking again (the next tick would start the next round at once).
        const auto rest = after(5);
        const auto bar = rest.find('|');
        int seconds = 0;
        const auto digits = rest.substr(0, bar);
        std::from_chars(digits.data(), digits.data() + digits.size(), seconds);
        seconds = std::clamp(seconds, 0, 7200);
        c.round_wait_until = now + std::chrono::seconds(seconds);
        c.plan.home = c.local.world;
        c.plan.mining = false;
        c.plan.standby_pending = !kFixedRoute && SpotLike(Mode(c));
        c.plan.due[c.local.world] = c.round_wait_until;
        c.wait_position = c.local.position;
        c.wait_world = c.local.world;
        c.wait_position_valid = c.local.has_position;
        c.mining_exhausted = false;
        c.next_mine = now;
        c.local.status = bar == std::string::npos ? rest : rest.substr(bar + 1);
        c.local.phase = "wait";
        c.next_tick = now + 1s;
#if defined(AZUR_BOSS_KIBO)
        BossRoundDone(c, m, r);
#endif
        return;
    }
    if (d.starts_with("rescan")) {
        c.next_points = {};
        c.local.phase = "rescan";
        c.local.status = d.size() > 7 ? after(7) : c.w.Text("status.rescan", "All points visited; scanning again");
        return;
    }
    if (d.starts_with("busy|")) {
        c.local.phase = "busy";
        c.local.status = after(5);
        return;
    }
    if (d.starts_with("stop|")) {
        // The capture limit of this run is reached.
        DisableCapture(c);
        StopCapture(c, m, r);
        c.local.status = after(5);
        return;
    }
    if (d.starts_with("release|") || d.starts_with("craft|")) {
        c.local.phase = "busy";
        StartTask(c, m, r, d.starts_with("craft|"), now);
        return;
    }
    if (d.starts_with("idle")) {
        c.local.phase = "idle";
        c.local.status = d.size() > 5 ? after(5) : c.w.Text("status.idle", "Idle");
        return;
    }
    if (d.starts_with("ERR|")) {
        c.local.phase = "idle";
        return SetError(c, after(4), now);
    }
    c.local.phase = "idle";
    c.local.status = directive;
}

void CaptureTick(Context& c, const azur::Managed& m, native::Runtime& r, std::int32_t world, Clock::time_point now) {
    if (PollTask(c, m, r, now)) return;
    if (c.ground.Active()) {
        if (c.pending_since == Clock::time_point{}) c.pending_since = now;
        else if (now - c.pending_since > std::chrono::duration<float>(c.s.tpLoadSeconds + 3.f)) {
            // A transfer that never lands would keep the player pinned.
            c.ground.Cancel(m, c.hold);
            c.pending_since = {};
            c.local.status = c.w.Text("status.pending_cancelled", "The teleport took too long and was cancelled");
        }
    } else {
        c.pending_since = {};
    }
    if (now < c.next_retry || now < c.next_tick) return;
    c.next_tick = now + kTickInterval;
    if (WaitTick(c, m, r, world, now)) return;
    // Held in the air until landing: arrival only counts on the ground.
    if (!c.ground.Active()) PollArrival(c, m, now);
    if (!c.running) return;
    if (c.goto_pending || c.ground.Active()) {
        c.local.phase = "travel";
        return;
    }
    if (c.goto_again) return Travel(c, m, r, c.goto_target, now);
    if (!SpotLike(Mode(c))) RefreshPoints(c, r, world, now);
    const auto started = Clock::now();
    const auto directive = c.engine.Tick(r, c.s, c.arrived);
    // Watchdog (Kibo): a tick over 2 s means a scan held the game thread; pause, and stop after three.
    const auto cost = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - started).count();
    if (cost > 2000) {
        ++c.slow_ticks;
        c.next_tick = Clock::now() + 5s;
        c.local.status = c.w.Format("status.slow", "A capture tick took {0} ms; pausing 5 s",
                                    {std::to_string(cost)});
        if (c.slow_ticks >= 3) {
            DisableCapture(c);
            c.local.error = c.w.Text("error.slow", "Capture stopped after repeated slow ticks");
        }
        return;
    }
    if (cost < 500) c.slow_ticks = 0;
    Directive(c, m, r, directive, now);
}

// ---------------------------------------------------------------------------------------------
// Game: snapshot for the window

void Snapshot(Context& c, const azur::Managed&, native::Runtime& r, std::int32_t world, Clock::time_point now) {
    if (!c.running) RefreshPoints(c, r, world, now);
    auto document = c.engine.Snapshot(r, c.s);
    document["staticPoints"] = c.static_count;
    document["livePoints"] = c.live_count;
    document["pointsError"] = c.points_error;
    document["registryBall"] = c.registry_ball.load();
    c.local.snapshot = std::make_shared<const Json>(std::move(document));
}

// ---------------------------------------------------------------------------------------------
// Game: commands and the frame callback

void Execute(Context& c, const azur::Managed& m, native::Runtime& r, const Command& command, Clock::time_point now) {
    std::string result, error;
    switch (command.kind) {
    case Kind::Scan:
        c.engine.Refresh(r);
        c.next_points = {};
        c.next_snapshot = {};
        c.local.status = c.w.Text("status.scan", "Refreshing nearby kibo");
        break;
    case Kind::Reset:
        azur::Require(c.engine.Reset(r, c.s), "Capture settlement or refund is still pending");
        c.next_points = {};
        c.next_snapshot = {};
        c.local.phase = "idle";
        c.local.status.clear();
        c.local.error.clear();
        break;
    case Kind::Probe:
        Log(c, CABBIRD_CORE_LOG_LEVEL_V1_INFO, c.engine.Probe(r));
        c.next_snapshot = {};
        break;
    case Kind::ProbeUi:
    case Kind::ProbeRelease:
        result = c.engine.Probe(r, command.kind == Kind::ProbeUi, command.kind == Kind::ProbeRelease);
        Log(c, CABBIRD_CORE_LOG_LEVEL_V1_INFO, result);
        static_cast<void>(c.route_files.Queue(false, result,
            command.kind == Kind::ProbeUi ? "ui-probe.txt" : "release-probe.txt"));
        break;
    case Kind::ExportSpecial:
        static_cast<void>(c.route_files.Queue(false, c.engine.ExportSpecial(), "special-records.txt"));
        break;
    case Kind::ClearSpots:
    case Kind::ClearWait:
    case Kind::ClearTargets: {
        std::scoped_lock guard(c.lock);
        if (command.kind == Kind::ClearSpots) {
            std::erase_if(c.published.spots, [&](const Spot& point) { return point.scene == c.local.world; });
            c.edits.spots = c.published.spots;
        } else if (command.kind == Kind::ClearWait) {
            std::erase_if(c.published.waitPoints, [&](const Spot& point) { return point.scene == c.local.world; });
            c.edits.wait_points = c.published.waitPoints;
        } else {
            c.published.targets.clear();
            c.published.killTargets.clear();
            c.edits.targets = c.published.targets;
            c.edits.kill_targets = c.published.killTargets;
        }
        PersistDesired(c);
        break;
    }
    case Kind::LookupDex:
        c.local.catalog_id = command.id;
        c.local.catalog_count = c.engine.LookupDex(r, command.id);
        break;
    case Kind::Mine:
        if (c.running || c.task_active) {
            error = c.w.Text("mining.stop_first", "Stop capturing before mining");
            break;
        }
        c.wait_position = c.local.position;
        c.wait_world = c.local.world;
        c.wait_position_valid = c.local.has_position;
        c.mining_exhausted = false;
        c.mining_manual = true;
        c.next_mine = now;
        break;
    case Kind::Teleport:
        Goto(c, m, command.target, now);
        c.goto_pending = false;  // a manual jump is not a capture target
        c.local.status = c.w.Text("status.teleported", "Teleporting to the point");
        c.next_tick = now + 1500ms;
        break;
    case Kind::ClearSpecial:
        c.engine.ClearSpecial();
        c.next_snapshot = {};
        break;
    case Kind::Release:
    case Kind::Craft:
        StartTask(c, m, r, command.kind == Kind::Craft, now);
        break;
    }
    if (!error.empty()) c.local.error = error;
}

#if defined(AZUR_WORK_KIBO)
bool PlanRun(Context& c, std::int32_t world);  // WorkKibo/work_plan.hpp
#elif defined(AZUR_BOSS_KIBO)
bool BossRun(Context& c, std::int32_t world);  // BossKibo/boss_plan.hpp
#endif

CabbirdStatusV1 CABBIRD_CALL Work(void* raw, const CabbirdIl2CppApiV2* api) noexcept {
    auto& c = *static_cast<Context*>(raw);
    try {
        std::vector<Command> work;
        const bool mode_changed = std::exchange(c.mode_changed, false);
        {
            std::scoped_lock guard(c.lock);
            work.swap(c.inbox);
        }
        if (!api || api->struct_size < sizeof(*api) || api->api_version != 2)
            return Status(CABBIRD_STATUS_V1_UNAVAILABLE);
        native::Runtime r(*api, &c.native_cache);
        const azur::Runtime runtime(api->v1);
        const azur::Managed m(runtime);
        const auto now = Clock::now();
        // Before any stop: a map change still under way would keep the plan of the rounds.
        if (!c.enabled.load() || c.cancel_task.load()) c.journey = {};
        if (c.stop_pending) StopCapture(c, m, r);
        const auto recording = c.record_requests.exchange(0);
        const bool cancelled = c.cancel_task.exchange(false);
        if (cancelled) {
            DisableCapture(c);
        }
        if ((mode_changed && (c.running || c.task_active)) || cancelled) StopCapture(c, m, r);
        if (mode_changed) { c.round_wait_until = {}; c.plan = {}; c.journey = {}; c.engine.Resume(); }
        if (c.journey.target && now >= c.journey.deadline) {
            const auto map = MapName(c, c.journey.target);
            const bool mining = c.journey.mining;
            if (mining && !c.journey.leaving && c.journey.target != c.plan.home && c.local.world == c.plan.home) {
                // The game does not let the player go there to mine: capturing goes on here without it.
                c.mined_out[c.journey.target] = {now + 1h, c.s.mineOres};
                c.kill_switch = c.journey.kill;
                c.journey = {};
                c.plan.mining = false;
                c.engine.AddMineNote(c.w.Format("log.mine_no_trip", "{0} cannot be reached; it is skipped for 1 h", {map}));
                Log(c, CABBIRD_CORE_LOG_LEVEL_V1_WARNING, std::string(kName) + ": the map transfer to mine was refused");
                return Ok();
            }
            c.journey = {};
            DisableCapture(c);
            StopCapture(c, m, r);
            c.local.error = c.w.Format("error.travel_map", "{0} was not reached; capturing stopped", {map});
            if (mining) c.engine.AddMineNote(c.local.error);
            Log(c, CABBIRD_CORE_LOG_LEVEL_V1_WARNING, std::string(kName) + ": the map transfer did not finish", false);
            return Ok();
        }
        if (c.hold_lost) {
            DisableCapture(c);
            StopCapture(c, m, r);
            c.hold_lost = false;
            Log(c, CABBIRD_CORE_LOG_LEVEL_V1_WARNING, std::string(kName) + ": the character changed during a teleport");
            return Ok();
        }
        if (!c.mover.Bound()) {
            if (now < c.next_bind) return Ok();
            try {
                c.mover.Bind(m);
            } catch (const std::exception& error) {
                c.next_bind = now + 1s;
                // Before the world is loaded the first time this is no error.
                RuntimeFailure(c, error.what(), now, c.enabled.load());
                return Ok();
            }
            if (c.next_bind != Clock::time_point{}) {
                c.next_bind = {};
                c.local.error.clear();
                Log(c, CABBIRD_CORE_LOG_LEVEL_V1_INFO, "RouteCapture: movement metadata binding recovered");
            }
        }
        if (c.ground.Active()) {
            try { c.ground.Tick(m, c.mover, c.hold); }
            catch (const std::exception& error) { RuntimeFailure(c, error.what(), now); }
        }
        SyncScreen(c, m, c.enabled.load() && c.s.smallWindow, now);
        c.local.world_ready = c.mover.WorldReady(m);
        if (!c.local.world_ready) {
            if (c.running) StopCapture(c, m, r);
            c.journey.stable = {};
            if (c.journey.requested) c.journey.leaving = true;
            if (c.s.autoEnter && !c.journey.target && now >= c.next_enter) {
                c.next_enter = now + 1500ms;
                try {
                    c.engine.TryEnter(r);
                } catch (const std::exception& error) {
                    Log(c, CABBIRD_CORE_LOG_LEVEL_V1_WARNING, error.what());
                }
            }
            return Ok();
        }
        const auto world = c.mover.CurrentWorld(m);
        if (world != c.local.world) {
            // A new map: rebuild points right away and give the scene a moment to stream in.
            c.next_points = {};
            if (c.local.world != 0) {
                c.round_wait_until = {};
                if (!c.journey.target) c.plan.home = 0;
                c.goto_pending = c.goto_again = c.arrived = c.kill_switch = false;
                ResetMining(c);
                if (c.task_active) { c.automation.Cancel(); FinishTaskClock(c); c.task_active = c.task_waiting = c.task_retry = false; }
                if (c.ground.Bound()) c.ground.Cancel(m, c.hold);
                if (c.running) c.next_tick = now + 3s;
            }
        }
        c.local.world = world;
        if (now >= c.next_position || recording) {
            c.next_position = now + 250ms;
            try {
                c.local.position = c.mover.Position(m, c.mover.Controlled(m));
                c.local.has_position = true;
            } catch (const std::exception&) { c.local.has_position = false; }
        }
        if (recording && c.local.has_position) {
            std::scoped_lock guard(c.lock);
            const Spot point{world, c.local.position.x, c.local.position.y, c.local.position.z};
            bool changed{};
            if ((recording & 1) && c.published.spots.size() < kMaximumSpots) {
                c.published.spots.push_back(point);
                c.edits.spots = c.published.spots;
                changed = true;
            }
            if (recording & 2) {
                std::erase_if(c.published.waitPoints, [&](const Spot& previous) { return previous.scene == world; });
                c.published.waitPoints.push_back(point);
                c.edits.wait_points = c.published.waitPoints;
                changed = true;
            }
            if (changed) PersistDesired(c);
        }
        // Not while the game leaves this map: nothing of it may be read or captured any more.
        if (c.local.has_position && !c.journey.requested) c.engine.Pump(r, c.s, world,
            {c.local.position.x, c.local.position.y, c.local.position.z}, Mode(c), RegistryBall(c, now), c.catalog);
        for (const auto& command : work) {
            try { Execute(c, m, r, command, now); }
            catch (const std::exception& error) { RuntimeFailure(c, error.what(), now); }
        }
#if defined(AZUR_WORK_KIBO)
        if (c.enabled.load() && !c.running && !c.journey.target && !PlanRun(c, world)) DisableCapture(c);
#elif defined(AZUR_BOSS_KIBO)
        if (c.enabled.load() && !c.running && !c.journey.target && !BossRun(c, world)) DisableCapture(c);
#endif
        const bool want = c.enabled.load();
        if (want && !c.running) {
            c.running = true;
            c.next_tick = now;
            c.slow_ticks = 0;
            c.local.error.clear();
            // Coming back from our own map transfer is the same run.
            if (!c.journey.target) c.engine.Enabled();
        } else if (!want && c.running) {
            StopCapture(c, m, r);
        }
        if (c.running) {
            try {
                c.toasts.Set(r, c.s.muteToasts != 0);
                DamageNumbers(c, r, c.s.hideDamageText != 0);
                if (c.s.skipMonthCard) SkipMonthCard(c, r, now);
#if defined(AZUR_BOSS_KIBO)
                Invincible(c, r, c.s.bossGod != 0);
#endif
                CaptureTick(c, m, r, world, now);
                // After the tick: a release request sent in it may be answered before the next one.
                c.rewards.Set(r, c.engine.RewardMuting(now));
            }
            catch (const std::exception& error) { RuntimeFailure(c, error.what(), now); }
        }
        else if (c.task_active) static_cast<void>(PollTask(c, m, r, now));
        else if (c.mining_manual) TickMining(c, m, r, now);
        for (const auto& line : c.engine.TakeNotes())
            Log(c, CABBIRD_CORE_LOG_LEVEL_V1_INFO, std::string(kName) + ": " + line);
        for (auto& [text, detail] : c.engine.TakeProblems()) AddProblem(c, std::move(text), detail);
        const bool visible = NowMs() - c.drawn_at.load() < 1000;
        if (visible && now >= c.next_snapshot) {
            c.next_snapshot = now + 500ms;
            try { Snapshot(c, m, r, world, now); }
            catch (const std::exception& error) { RuntimeFailure(c, error.what(), now); }
        }
        return Ok();
    } catch (const std::exception& error) {
        try { RuntimeFailure(c, error.what(), Clock::now()); } catch (...) {}
        return Status(CABBIRD_STATUS_V1_FAILED);
    } catch (...) {
        return Status(CABBIRD_STATUS_V1_FAILED);
    }
}

void CABBIRD_CALL StopKey(void* raw, CabbirdGenerationHandleV1, const CabbirdInputSnapshotV1*) noexcept {
    auto& c = *static_cast<Context*>(raw);
    c.enabled.store(false);
    c.desired_enabled.store(false);
    c.cancel_task.store(true);
}

// The host gives a key to one plugin only, and both plugins made of this code stop with End: each takes it
// while it has something to stop. When another one has it the key is read every frame instead.
void UpdateStopKey(Context& c, Clock::time_point now) {
    const bool needed = c.enabled.load() || c.running || c.task_active || c.mining_manual;
    if (!needed) {
        if (c.stop_key.id) static_cast<void>(c.input->release_hotkey(c.input->user, c.stop_key));
        c.stop_key = {};
        c.next_stop_key = {};
        return;
    }
    if (c.stop_key.id) return;
    std::int32_t pressed{};
    if (Succeeded(c.input->was_pressed(c.input->user, VK_END, &pressed)) && pressed) return StopKey(&c, {}, nullptr);
    if (now < c.next_stop_key) return;
    c.next_stop_key = now + 1s;
    CabbirdHotkeySpecV1 hotkey{sizeof(hotkey)};
    hotkey.virtual_key = VK_END;
    hotkey.id = StringView("stop-capture");
    hotkey.flags = CABBIRD_HOTKEY_V1_ALLOW_WHILE_UI_CAPTURED;
    if (!Succeeded(c.input->register_hotkey(c.input->user, &hotkey, StopKey, &c, &c.stop_key))) c.stop_key = {};
}

void CABBIRD_CALL Update(void* raw, double) noexcept {
    auto& c = *static_cast<Context*>(raw);
    try {
        ProcessFileResults(c);
        const auto old_mode = c.s.mode, old_purpose = c.s.purpose;
        const auto old_skip_boss = c.s.skipBoss;
        {
            std::scoped_lock guard(c.lock);
            if (c.seen_revision != c.revision) {
                // A stop with no listed kibo may have one on the new list.
                if (c.s.targets != c.published.targets || c.s.killTargets != c.published.killTargets ||
                    c.s.workPicks != c.published.workPicks)
                    c.engine.ForgetEmptyStops();
                c.s = c.published;
                c.seen_revision = c.revision;
            }
            for (const auto& toggle : kToggleHotkeys) c.s.*toggle.member = c.published.*toggle.member;
            c.s.mode = c.published.mode;
            c.s.purpose = c.published.purpose;
        }
        c.enabled.store(c.desired_enabled.load());
        c.mode_effective.fill(false);
        static_cast<void>(c.feature_hotkeys.Update());
        if (!c.enabled.load()) c.work_planned = false;
        UpdateStopKey(c, Clock::now());
        {
            std::scoped_lock guard(c.lock);
            c.s.mode = c.published.mode;
            c.s.purpose = c.published.purpose;
            // Each mode owns its temporary flag. Resolve them after every release
            // has run, so releasing one mode cannot overwrite another held mode.
            // Multiple temporary choices use the same fixed order as the menu.
            for (std::size_t i{}; i < std::size(kModeHotkeys); ++i) {
                const auto& mode = kModeHotkeys[i];
                if (c.mode_effective[i] && (mode.mode != c.published.mode || mode.purpose != c.published.purpose)) {
                    c.s.mode = mode.mode;
                    c.s.purpose = mode.purpose;
                }
            }
        }
        if (old_skip_boss != c.s.skipBoss) c.points_world = -1;
        if (!c.s.resumeTimer && !c.running) {
            c.round_wait_until = {};
            if (!c.journey.target) c.plan = {};
        }
        if (old_mode != c.s.mode || old_purpose != c.s.purpose) {
            c.mode_changed = true;
            c.kill_switch = false;
        }
        bool pending{};
        {
            std::scoped_lock guard(c.lock);
            pending = !c.inbox.empty() || c.mode_changed;
        }
        const bool visible = NowMs() - c.drawn_at.load() < 1000;
        if (!pending && !c.enabled.load() && !c.running && !c.task_active && !c.mining_manual && !c.s.autoEnter &&
            !c.cancel_task.load() && c.record_requests.load() == 0 &&
            !c.ground.Active() && !c.stop_pending && !c.engine.Owned() && !c.screen.saved && !visible) return;
        c.hold.KeepSampled();
        if (!c.hold.Maintain()) c.hold_lost = true;
        const auto status = c.il2cpp->with_runtime_v2(c.il2cpp->user, Work, &c);
        if (!Succeeded(status)) c.local.has_position = false;
        LogShownError(c);
        c.local.running = c.running;
        c.local.automation_waiting = c.task_active && c.task_waiting;
        c.local.automation_active = c.task_active;
        c.local.waiting = c.plan.home != 0;
        std::scoped_lock guard(c.lock);
        c.view = c.local;
    } catch (...) {}
}

CabbirdStatusV1 CABBIRD_CALL CleanupWork(void* raw, const CabbirdIl2CppApiV2* api) noexcept {
    auto& c = *static_cast<Context*>(raw);
    try {
        if (!api || api->struct_size < sizeof(*api) || api->api_version != 2) return Status(CABBIRD_STATUS_V1_UNAVAILABLE);
        native::Runtime r(*api, &c.native_cache);
        const azur::Runtime runtime(api->v1);
        const azur::Managed m(runtime);
        c.journey = {};
        StopCapture(c, m, r);
        c.screen.retry = {};
        SyncScreen(c, m, false, Clock::now());
        return Ok();
    } catch (...) { return Status(CABBIRD_STATUS_V1_FAILED); }
}

CabbirdStatusV1 CABBIRD_CALL Cleanup(void* raw) noexcept {
    auto& c = *static_cast<Context*>(raw);
    try {
        const bool holds = c.feature_hotkeys.ReleaseHolds();
        c.automation.StopProcess();
        c.desired_enabled.store(false);
        c.enabled.store(false);
        const auto status = c.il2cpp->with_runtime_v2(c.il2cpp->user, CleanupWork, &c);
        c.hold.Release();
        return holds || !Succeeded(status) ? status : Status(CABBIRD_STATUS_V1_FAILED);
    } catch (...) { return Status(CABBIRD_STATUS_V1_FAILED); }
}

// ---------------------------------------------------------------------------------------------
// UI

const Json& Empty() {
    static const Json value = Json::object();
    return value;
}

std::string Str(const Json& j, const char* key) {
    const auto it = j.find(key);
    return it != j.end() && it->is_string() ? it->get<std::string>() : std::string{};
}
double Num(const Json& j, const char* key) {
    const auto it = j.find(key);
    return it != j.end() && it->is_number() ? it->get<double>() : 0.0;
}
bool Flag(const Json& j, const char* key) {
    const auto it = j.find(key);
    return it != j.end() && it->is_boolean() && it->get<bool>();
}
const Json& Array(const Json& j, const char* key) {
    static const Json empty = Json::array();
    const auto it = j.find(key);
    return it != j.end() && it->is_array() ? *it : empty;
}

std::string CardName(const Context& c, std::uint32_t id) {
    for (std::size_t i = 0; i < kCardIds.size(); ++i)
        if (kCardIds[i] == id) return c.text.Text(kCardNames[i].key, kCardNames[i].english);
    return std::to_string(id);
}

void Text(Context& c, const std::string& text) { c.ui->text(c.ui->user, StringView(text)); }
void Wrapped(Context& c, const std::string& text) { c.ui->text_wrapped(c.ui->user, StringView(text)); }
bool Button(Context& c, const std::string& label, bool enabled = true) {
    return c.ui->button_enabled(c.ui->user, StringView(label), 0, 0, enabled ? 1 : 0) != 0;
}
bool Selected(Context& c, const std::string& label, bool selected) {
    const auto* ui = c.ui;
    return ui->button_selected ? ui->button_selected(ui->user, StringView(label), 0, 0, selected, 1) != 0
                               : ui->button(ui->user, StringView((selected ? "> " : "") + label), 0, 0) != 0;
}
void SameLine(Context& c) { c.ui->same_line(c.ui->user, 0, -1); }
void Check(Context& c, const std::string& label, int& value) { c.ui->checkbox(c.ui->user, StringView(label), &value); }
void Slider(Context& c, const std::string& label, float& value, float low, float high) {
    c.ui->set_next_item_width(c.ui->user, 200);
    c.ui->slider_float(c.ui->user, StringView(label), &value, low, high);
    value = std::clamp(value, low, high);
}
void SliderInt(Context& c, const std::string& label, int& value, int low, int high) {
    float temporary = static_cast<float>(value);
    Slider(c, label, temporary, static_cast<float>(low), static_cast<float>(high));
    value = static_cast<int>(std::lround(temporary));
}
void Cell(Context& c, const std::string& text) {
    c.ui->table_next_column(c.ui->user);
    Text(c, text);
}

// Adds to the capture or the kill list; a name lives in one list only.
bool AddTarget(Context& c, std::string name, bool kill) {
    while (!name.empty() && (name.back() == ' ' || name.back() == '\t')) name.pop_back();
    while (!name.empty() && (name.front() == ' ' || name.front() == '\t')) name.erase(name.begin());
    if (name.empty() || name.size() > kNameBytes) return false;
    auto& targets = kill ? c.settings.killTargets : c.settings.targets;
    auto& other = kill ? c.settings.targets : c.settings.killTargets;
    if (std::find(targets.begin(), targets.end(), name) != targets.end() || targets.size() >= kMaximumTargets)
        return false;
    std::erase(other, name);
    targets.push_back(std::move(name));
    return true;
}
bool Listed(const Context& c, const std::string& name) {
    const auto& s = c.settings;
    return std::find(s.targets.begin(), s.targets.end(), name) != s.targets.end() ||
           std::find(s.killTargets.begin(), s.killTargets.end(), name) != s.killTargets.end();
}

float WindowWidth(Context& c) {
    float width{}, height{};
    if (c.ui->get_window_size) c.ui->get_window_size(c.ui->user, &width, &height);
    return width;
}

// Stops of the two maps of the rotation.
void DrawRotation(Context& c) {
    const auto& s = c.settings;
    const auto first = StopCount(s, kRotation[0]), second = StopCount(s, kRotation[1]);
    Text(c, c.w.Format("dual.stops", "Two maps: {0} {1} stops, {2} {3} stops",
        {MapName(c, kRotation[0]), std::to_string(first), MapName(c, kRotation[1]), std::to_string(second)}));
    if (!first || !second) Wrapped(c, c.w.Text("dual.need_stops", "Both maps need stops; until then there is no rotation"));
}

#if defined(AZUR_WORK_KIBO)
#include "../WorkKibo/work_plan.hpp"
#elif defined(AZUR_BOSS_KIBO)
#include "../BossKibo/boss_plan.hpp"
#endif

// Fixed top area (Gemini 04): start/stop + state, traversal modes, route summary, conflict note,
// target and card, counters, error.
void DrawHeader(Context& c, const Json& snap) {
    const auto& v = c.shown;
    auto& s = c.settings;
    const float width = WindowWidth(c);
    [[maybe_unused]] const auto stops = StopCount(s, v.world);  // not shown by the boss build
    const bool spotMode = Traversal(s.mode) == 5;
    std::string blocked;
    if (!v.world_ready) blocked = c.w.Text("status.no_world", "Enter the open world before capturing");
#if defined(AZUR_WORK_KIBO)
    else blocked = WorkBlocked(c);
#elif defined(AZUR_BOSS_KIBO)
    else blocked = BossBlocked(c);
#else
    else if (spotMode && stops == 0 && !v.waiting && !(s.dualMap && Transferable(v.world) &&
             std::any_of(kRotation.begin(), kRotation.end(), [&](auto map) { return StopCount(s, map) > 0; })))
        blocked = c.w.Text("route.no_stops", "▲ This map has no stops yet: plan them in the Route tab");
    else if (spotMode && s.purpose == 1 && s.killTargets.empty())
        blocked = c.w.Text("targets.no_kill", "Add kibo to the kill list before starting this mode");
    else if (spotMode && s.targets.empty() && s.killTargets.empty()) blocked = c.w.Text("targets.none", "▲ Add kibo to capture or kill in the Targets tab");
#endif
    if (c.enabled_ui) {
        if (Button(c, c.w.Text("button.stop", "Stop") + "##run")) c.enabled_ui = false;
    } else if (Button(c, c.w.Text("button.start", "Start") + "##run", blocked.empty())) {
        c.enabled_ui = true;
    }
    // BossKibo: the status of the last pass stays after the run ends; a stop clears it.
    if ((v.running || route_capture::kBossKibo) && !v.status.empty()) {
        if (width >= 460) SameLine(c);
        Wrapped(c, v.status);
    }
    if constexpr (!kFixedRoute) {
    // Traversal: nearby / whole map / dex unfinished / route (recorded points).
    const std::array<std::string, 5> names{c.w.Text("mode.near", "Nearby"), c.w.Text("mode.map", "Whole map"),
        c.w.Text("mode.dex", "Dex unfinished"), c.w.Text("mode.list", "List"), c.w.Text("mode.route", "Route")};
    constexpr std::array<int, 5> modes{0, 1, 2, 4, 5};
    if (c.ui->begin_table(c.ui->user, StringView("modes"), 5, 0, 0, 0)) {
        c.ui->table_next_row(c.ui->user);
        for (std::size_t i = 0; i < modes.size(); ++i) {
            c.ui->table_next_column(c.ui->user);
            if (Selected(c, names[i] + "##mode" + std::to_string(i), Traversal(s.mode) == modes[i])) s.mode = modes[i];
        }
        c.ui->end_table(c.ui->user);
    }
    }
#if defined(AZUR_BOSS_KIBO)
    DrawBossSummary(c);
#else
    if (spotMode && s.dualMap) DrawRotation(c);
    else if (spotMode)
        Text(c, c.w.Format("route.summary", "Route on map {0}: {1} stops", {std::to_string(v.world), std::to_string(stops)}));
#endif
    if (spotMode && !kFixedRoute) {
        if (Selected(c, c.w.Text("mode.spot_capture", "Capture at stops") + "##purpose0", s.purpose == 0)) s.purpose = 0;
        SameLine(c);
        if (Selected(c, c.w.Text("mode.spot_kill", "Kill at stops") + "##purpose1", s.purpose == 1)) s.purpose = 1;
    }
    if (!blocked.empty() && !c.enabled_ui) Wrapped(c, blocked);
#if defined(AZUR_WORK_KIBO)
    DrawWorkCounts(c, snap);
#endif
    const auto& target = snap.contains("target") && snap["target"].is_object() ? snap["target"] : Empty();
    if (!target.empty() && v.running)
        Text(c, c.w.Format("overview.target", "Target: {0}  dex {1}",
            {Display(c, Str(target, "name")), target.contains("dex") && target["dex"].is_number()
                ? std::to_string(target["dex"].get<int>()) : std::string("?")}));
    const auto ball = static_cast<std::uint32_t>(Num(snap, "ball"));
    if (ball) Text(c, c.w.Format("header.card", "Card: {0} x{1}",
        {CardName(c, ball), std::to_string(static_cast<int>(Num(snap, "ballCount")))}));
    // Counters: attempts / ok / failed / kills, 4 columns or 2x2 in a narrow window.
    const auto& stats = snap.contains("stats") && snap["stats"].is_object() ? snap["stats"] : Empty();
    const std::array<std::string, 4> cells{
        c.w.Format("stat.attempt", "Attempts {0}", {std::to_string(static_cast<int>(Num(stats, "attempt")))}),
        c.w.Format("stat.ok", "Caught {0}", {std::to_string(static_cast<int>(Num(stats, "ok")))}),
        c.w.Format("stat.fail", "Failed {0}", {std::to_string(static_cast<int>(Num(stats, "fail")))}),
        c.w.Format("stat.kill", "Killed {0}", {std::to_string(static_cast<int>(Num(snap, "killCount")))})};
    const int columns = width >= 440 ? 4 : 2;
    if ((Num(stats, "attempt") > 0 || Num(snap, "killCount") > 0) &&
        c.ui->begin_table(c.ui->user, StringView("header-stats"), columns, 0, 0, 0)) {
        for (std::size_t i = 0; i < cells.size(); ++i) {
            if (i % static_cast<std::size_t>(columns) == 0) c.ui->table_next_row(c.ui->user);
            c.ui->table_next_column(c.ui->user);
            Text(c, cells[i]);
        }
        c.ui->end_table(c.ui->user);
    }
    if (!v.error.empty()) Wrapped(c, "! " + v.error);
    if (!c.route_message.empty()) Wrapped(c, c.route_message);
    c.ui->separator(c.ui->user);
}

void DrawOverview(Context& c, const Json& snap) {
    const bool files_ready = !c.route_files.Busy();
    auto& pet_id = c.settings.catalogPetId;
    c.ui->input_uint32(c.ui->user, StringView(c.w.Text("catalog.pet_id", "Kibo ID")), &pet_id, 1, 10);
    pet_id = std::min(pet_id, 2147483647u);
    SameLine(c);
    if (Button(c, c.w.Text("catalog.lookup", "Query captures"), pet_id != 0 && c.shown.world_ready))
        c.outbox.push_back({Kind::LookupDex, {}, pet_id});
    if (c.shown.catalog_id) {
        if (c.shown.catalog_count >= 0)
            Text(c, c.w.Format("catalog.count", "Kibo {0}: {1} captures",
                {std::to_string(c.shown.catalog_id), std::to_string(c.shown.catalog_count)}));
        else Text(c, c.w.Format("catalog.unknown", "No catalog count for Kibo {0}", {std::to_string(c.shown.catalog_id)}));
    }
    if (!Str(snap, "capError").empty()) Wrapped(c, "! " + Str(snap, "capError"));
    if (snap.contains("killNames") && snap["killNames"].is_object() && !snap["killNames"].empty()) {
        // Kills per kibo since the last counter reset, most first.
        std::vector<std::pair<int, std::string>> kills;
        for (const auto& [name, count] : snap["killNames"].items()) kills.emplace_back(count.get<int>(), name);
        std::stable_sort(kills.begin(), kills.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
        std::string text;
        for (const auto& [count, name] : kills) text += (text.empty() ? "" : "  ") + name + " x" + std::to_string(count);
        Wrapped(c, c.w.Format("overview.kill_names", "Kills by kibo: {0}", {text}));
    }
    Text(c, c.w.Format("overview.points", "Map {0}: {1} spawn points, {2} loaded kibo",
                       {std::to_string(c.shown.world), std::to_string(static_cast<int>(Num(snap, "staticPoints"))),
                        std::to_string(static_cast<int>(Num(snap, "livePoints")))}));
    if (!Str(snap, "pointsError").empty()) Wrapped(c, "! " + Str(snap, "pointsError"));
    if (!Str(snap, "scanError").empty()) Wrapped(c, "! " + Str(snap, "scanError"));
    c.ui->separator(c.ui->user);
    if (Button(c, c.w.Text("action.scan", "Refresh nearby"))) c.outbox.push_back({Kind::Scan});
    SameLine(c);
    if (Button(c, c.w.Text("action.reset", "Reset visits and counters"))) c.outbox.push_back({Kind::Reset});
    if (c.ui->developer_mode_enabled && c.ui->developer_mode_enabled(c.ui->user)) {
        SameLine(c);
        if (Button(c, c.w.Text("action.probe", "Diagnose dex and cards"))) c.outbox.push_back({Kind::Probe});
        if (Button(c, c.w.Text("action.probe_ui", "Diagnose game interface"), files_ready)) c.outbox.push_back({Kind::ProbeUi});
        SameLine(c);
        if (Button(c, c.w.Text("action.probe_release", "Diagnose release interface"), files_ready)) c.outbox.push_back({Kind::ProbeRelease});
    }
}

void DrawTargets(Context& c) {
    auto& s = c.settings;
    const bool files_ready = !c.route_files.Busy();
    if (Button(c, c.w.Text("targets.export", "Export target lists"), files_ready))
        static_cast<void>(c.route_files.Queue(false,
            Json{{"targets", s.targets}, {"killTargets", s.killTargets}}.dump(2), "catch-targets.json"));
    SameLine(c);
    if (Button(c, c.w.Text("targets.import", "Import target lists"), !c.enabled_ui && files_ready))
        static_cast<void>(c.route_files.Queue(true, {}, "catch-targets.json"));
    // One table per list: name, move to the other list, remove.
    const auto list = [&](std::vector<std::string>& names, bool kill) {
        Text(c, kill ? c.w.Format("targets.kill_count", "Kill list ({0}/{1})",
                                  {std::to_string(names.size()), std::to_string(kMaximumTargets)})
                     : c.w.Format("targets.capture_count", "Capture list ({0}/{1})",
                                  {std::to_string(names.size()), std::to_string(kMaximumTargets)}));
        SameLine(c);
        const std::string tag = kill ? "k" : "c";
        if (Button(c, c.w.Text("targets.clear", "Clear") + "##clear" + tag, !names.empty())) names.clear();
        if (names.empty() || !c.ui->begin_table(c.ui->user, StringView("targets-" + tag), 3, 0, 0, 0)) return;
        for (std::size_t i = 0; i < names.size(); ++i) {
            c.ui->table_next_row(c.ui->user);
            Cell(c, Display(c, names[i]));
            c.ui->table_next_column(c.ui->user);
            const auto move = kill ? c.w.Text("targets.to_capture", "To capture") : c.w.Text("targets.to_kill", "To kill");
            if (Button(c, move + "##m" + tag + std::to_string(i))) {
                const auto name = names[i];
                if (AddTarget(c, name, !kill)) break;
            }
            c.ui->table_next_column(c.ui->user);
            if (Button(c, c.w.Text("targets.remove", "Remove") + "##r" + tag + std::to_string(i))) {
                names.erase(names.begin() + static_cast<std::ptrdiff_t>(i));
                break;
            }
        }
        c.ui->end_table(c.ui->user);
    };
    list(s.targets, false);
    list(s.killTargets, true);
    c.ui->separator(c.ui->user);
    Text(c, c.w.Text("targets.add_to", "Add to"));
    SameLine(c);
    if (Selected(c, c.w.Text("targets.add_capture", "Capture list") + "##addc", !c.add_kill)) c.add_kill = false;
    SameLine(c);
    if (Selected(c, c.w.Text("targets.add_kill", "Kill list") + "##addk", c.add_kill)) c.add_kill = true;
    auto& targets = c.add_kill ? s.killTargets : s.targets;
    c.ui->separator(c.ui->user);
    c.ui->set_next_item_width(c.ui->user, 200);
    c.ui->input_text(c.ui->user, StringView(c.w.Text("targets.manual", "Name") + "##manual"), c.manual.data(),
                     c.manual.size(), 0);
    SameLine(c);
    if (Button(c, c.w.Text("targets.add", "Add") + "##manual") && AddTarget(c, c.manual.data(), c.add_kill))
        c.manual.fill(0);
    c.ui->separator(c.ui->user);
    Text(c, c.w.Text("targets.catalog", "Kibo of this map"));
    if (c.families_world != c.shown.world) {
        c.families = c.catalog.Families(c.shown.world, azur::kKiboWild | azur::kKiboFixed | azur::kKiboRandom |
                                                           azur::kKiboBoss);
        c.families_world = c.shown.world;
    }
    c.ui->set_next_item_width(c.ui->user, 200);
    c.ui->input_text(c.ui->user, StringView(c.w.Text("targets.filter", "Search") + "##filter"), c.filter.data(),
                     c.filter.size(), 0);
    const std::string_view filter = c.filter.data();
    if (c.ui->begin_child(c.ui->user, StringView("families"), 0, 220, 0)) {
        for (const auto& row : c.families) {
            const auto name = row.name_zh + (row.name_ja.empty() ? "" : " (" + row.name_ja + ")");
            if (!filter.empty() && name.find(filter) == std::string::npos) continue;
            const auto key = row.name_ja.empty() ? row.name_zh : row.name_ja;
            const bool chosen = std::find(targets.begin(), targets.end(), key) != targets.end();
            if (Button(c, c.w.Text("targets.add", "Add") + "##f" + std::to_string(row.family), !chosen)) AddTarget(c, key, c.add_kill);
            SameLine(c);
            Text(c, "#" + std::to_string(row.family) + " " + name + "  x" + std::to_string(row.count));
        }
    }
    c.ui->end_child(c.ui->user);
}

void DrawNearby(Context& c, const Json& snap) {
    if (Button(c, c.w.Text("action.scan", "Refresh nearby"))) c.outbox.push_back({Kind::Scan});
    const auto& nearby = Array(snap, "near");
    if (nearby.empty()) Text(c, c.w.Text("near.empty", "No kibo nearby"));
    else if (c.ui->begin_table(c.ui->user, StringView("near"), 7, 0, 0, 0)) {
        c.ui->table_next_row(c.ui->user);
        Cell(c, c.w.Text("near.name", "Name"));
        Cell(c, c.w.Text("near.distance", "Distance"));
        Cell(c, c.w.Text("near.dex", "Dex"));
        Cell(c, c.w.Text("near.hp", "HP"));
        Cell(c, c.w.Text("near.flags", "Flags"));
        Cell(c, c.w.Text("near.done", "Done"));
        Cell(c, "");
        int index = 0;
        for (const auto& row : nearby) {
            if (!row.is_object()) continue;
            c.ui->table_next_row(c.ui->user);
            const auto name = Str(row, "name");
            Cell(c, Display(c, name));
            Cell(c, Fixed(Num(row, "dist"), 0) + "m");
            Cell(c, row.contains("dex") && row["dex"].is_number() ? std::to_string(row["dex"].get<int>()) : "?");
            const auto hp = row.find("hpPercent");
            Cell(c, hp != row.end() && hp->is_number() ? Fixed(hp->get<double>(), 0) + "%" : "-");
            std::string flags;
            if (Flag(row, "boss")) flags += c.w.Text("near.boss", "Boss") + " ";
            if (!Flag(row, "catchable")) flags += c.w.Text("near.not_catchable", "Not catchable");
            Cell(c, flags);
            Cell(c, Flag(row, "visited") ? c.w.Text("yes", "Yes") : "");
            c.ui->table_next_column(c.ui->user);
            if (Button(c, c.w.Text("near.add_capture", "Capture") + "##nc" + std::to_string(index),
                       !Listed(c, name) && !name.empty()))
                AddTarget(c, name, false);
            SameLine(c);
            if (Button(c, c.w.Text("near.add_kill", "Kill") + "##nk" + std::to_string(index++),
                       !Listed(c, name) && !name.empty()))
                AddTarget(c, name, true);
        }
        c.ui->end_table(c.ui->user);
    }
    c.ui->separator(c.ui->user);
    Text(c, c.w.Text("points.title", "Nearest spawn points"));
    const auto& points = Array(snap, "pointList");
    if (!points.empty() && c.ui->begin_table(c.ui->user, StringView("points"), 3, 0, 0, 0)) {
        for (const auto& row : points) {
            if (!row.is_object()) continue;
            c.ui->table_next_row(c.ui->user);
            Cell(c, Display(c, Str(row, "name")));
            Cell(c, Fixed(Num(row, "dist"), 0) + "m");
            Cell(c, Flag(row, "visited") ? c.w.Text("points.visited", "Visited") : "");
        }
        c.ui->end_table(c.ui->user);
    }
}

std::string KindLabel(Context& c, std::uint32_t kind) {
    switch (kind) {
    case azur::kKiboWild: return c.w.Text("route.kind.wild", "wild");
    case azur::kKiboFixed: return c.w.Text("route.kind.fixed", "enemy");
    case azur::kKiboRandom: return c.w.Text("route.kind.random", "random enemy");
    default: return c.w.Text("route.kind.boss", "boss");
    }
}

// Route tab (sakuya.route-capture): plans the recorded points of this map from the spawn catalog.
void DrawRoutePlanner(Context& c) {
    const auto* ui = c.ui;
    auto& s = c.settings;
    const auto& v = c.shown;
    if (s.routeFamilies.empty() && s.routeFamily >= 0) s.routeFamilies.push_back(s.routeFamily);
    s.routeFamily = -1;
    const std::array<std::string, 3> modes{c.w.Text("route.mode.family", "By family"),
                                           c.w.Text("route.mode.element", "By element"),
                                           c.w.Text("route.mode.all", "Whole map")};
    if (ui->begin_table(ui->user, StringView("route-modes"), 3, 0, 0, 0)) {
        ui->table_next_row(ui->user);
        for (int index = 0; index < 3; ++index) {
            ui->table_next_column(ui->user);
            if (Selected(c, modes[static_cast<std::size_t>(index)] + "##route-mode", s.routeMode == index))
                s.routeMode = index;
        }
        ui->end_table(ui->user);
    }
    Text(c, c.w.Text("route.kinds", "Spawn kinds (at least one)"));
    int wild = (s.routeKinds & azur::kKiboWild) != 0;
    int enemy = (s.routeKinds & (azur::kKiboFixed | azur::kKiboRandom)) != 0;
    int boss = (s.routeKinds & azur::kKiboBoss) != 0;
    Check(c, c.w.Text("route.kinds.wild", "Wild roaming"), wild);
    SameLine(c);
    Check(c, c.w.Text("route.kinds.enemy", "Enemy form"), enemy);
    SameLine(c);
    Check(c, c.w.Text("route.kinds.boss", "Bosses"), boss);
    const int kinds = (wild ? azur::kKiboWild : 0) | (enemy ? azur::kKiboFixed | azur::kKiboRandom : 0) |
                      (boss ? azur::kKiboBoss : 0);
    if (kinds) s.routeKinds = kinds;
    if (s.routeMode == 0) {
        int line = s.routeLine;
        Check(c, c.w.Text("route.line", "Whole evolution line (without leader forms and bosses)"), line);
        if ((line != 0) != (s.routeLine != 0)) s.routeFamilies.clear();
        s.routeLine = line ? 1 : 0;
        if (c.route_families_world != v.world || c.route_families_kinds != s.routeKinds ||
            c.route_families_line != s.routeLine) {
            c.route_families = c.catalog.Families(v.world, static_cast<std::uint32_t>(s.routeKinds), s.routeLine != 0);
            c.route_families_world = v.world;
            c.route_families_kinds = s.routeKinds;
            c.route_families_line = s.routeLine;
        }
        ui->set_next_item_width(ui->user, -1);
        ui->input_text(ui->user, StringView("##route-filter"), c.route_filter.data(), c.route_filter.size(), 0);
        const std::string_view filter = c.route_filter.data();
        // Several families / evolution lines can be ticked; the ones on this map count.
        std::size_t ticked = 0;
        for (const auto& row : c.route_families)
            if (std::find(s.routeFamilies.begin(), s.routeFamilies.end(), row.family) != s.routeFamilies.end()) ++ticked;
        Text(c, s.routeLine ? c.w.Format("route.picked_lines", "{0} evolution lines picked (several allowed)",
                                         {std::to_string(ticked)})
                            : c.w.Format("route.picked_families", "{0} families picked (several allowed)",
                                         {std::to_string(ticked)}));
        SameLine(c);
        if (Button(c, c.w.Text("route.pick_clear", "Clear picks") + "##route-clear", !s.routeFamilies.empty()))
            s.routeFamilies.clear();
        if (ui->begin_child(ui->user, StringView("route-families"), 0, 180, 0)) {
            for (const auto& row : c.route_families) {
                const auto name = row.name_zh + (row.name_ja.empty() ? "" : " (" + row.name_ja + ")");
                if (!filter.empty() && name.find(filter) == std::string::npos &&
                    std::to_string(row.family).find(filter) == std::string::npos)
                    continue;
                const auto found = std::find(s.routeFamilies.begin(), s.routeFamilies.end(), row.family);
                int on = found != s.routeFamilies.end();
                const auto label = "#" + std::to_string(row.family) + " " + name + "  x" + std::to_string(row.count) +
                                   "##rf" + std::to_string(row.family);
                Check(c, label, on);
                if (on && found == s.routeFamilies.end() && s.routeFamilies.size() < kMaximumRouteFamilies)
                    s.routeFamilies.push_back(row.family);
                else if (!on && found != s.routeFamilies.end())
                    s.routeFamilies.erase(found);
            }
        }
        ui->end_child(ui->user);
    } else if (s.routeMode == 1) {
        const std::array<std::string, 10> names{
            c.w.Text("element.0", "None"),  c.w.Text("element.1", "Fire"),    c.w.Text("element.2", "Wind"),
            c.w.Text("element.3", "Earth"), c.w.Text("element.4", "Wood"),    c.w.Text("element.5", "Ice"),
            c.w.Text("element.6", "Water"), c.w.Text("element.7", "Thunder"), c.w.Text("element.8", "Light"),
            c.w.Text("element.9", "Dark")};
        if (ui->begin_table(ui->user, StringView("route-elements"), 5, 0, 0, 0)) {
            for (int index = 0; index < 10; ++index) {
                if (index % 5 == 0) ui->table_next_row(ui->user);
                ui->table_next_column(ui->user);
                if (Selected(c, names[static_cast<std::size_t>(index)] + "##element" + std::to_string(index),
                             s.routeElement == index))
                    s.routeElement = index;
            }
            ui->end_table(ui->user);
        }
    } else {
    }
    std::vector<std::size_t> selected;
    if (v.has_position && v.world_ready) {
        if (s.routeMode == 0) {
            for (const auto family : s.routeFamilies) {
                auto part = c.catalog.Select(v.world, static_cast<std::uint32_t>(s.routeKinds), family, -1, s.routeLine != 0);
                selected.insert(selected.end(), part.begin(), part.end());
            }
            std::sort(selected.begin(), selected.end());
            selected.erase(std::unique(selected.begin(), selected.end()), selected.end());
        } else {
            selected = c.catalog.Select(v.world, static_cast<std::uint32_t>(s.routeKinds), -1,
                                        s.routeMode == 1 ? s.routeElement : -1, false);
        }
    }
    Text(c, c.w.Format("route.matches", "{0} points on this map", {std::to_string(selected.size())}));
    ui->separator(ui->user);

    Check(c, c.w.Text("route.set_targets", "Also put these kibo on a list (40 names at most)"), s.routeTargets);
    if (s.routeTargets) {
        Text(c, c.w.Text("route.action", "Put them on"));
        SameLine(c);
        if (Selected(c, c.w.Text("targets.add_capture", "Capture list") + "##ra0", s.routeAction == 0)) s.routeAction = 0;
        SameLine(c);
        if (Selected(c, c.w.Text("targets.add_kill", "Kill list") + "##ra1", s.routeAction == 1)) s.routeAction = 1;
    }
    const bool running = c.enabled_ui;
    if (running) Wrapped(c, c.w.Text("route.stop_first", "Stop capturing before planning the stops again"));
    else if (selected.empty() && v.world_ready)
        Wrapped(c, c.w.Text("route.no_points", "The current choice has no spawn points on this map"));
    ui->set_next_item_width(ui->user, -1);
    if (Button(c, c.w.Text("route.plan", "Plan from here (replaces this map's stops)"), !selected.empty() && !running)) {
        auto& spots = s.spots;
        std::erase_if(spots, [&](const Spot& spot) { return spot.scene == v.world; });
        std::vector<std::string> names;
        for (const auto index : c.catalog.Route(selected, v.position)) {
            if (spots.size() >= kMaximumSpots) break;
            const auto& point = c.catalog.Points()[index];
            spots.push_back({v.world, point.position.x, point.position.y, point.position.z});
            const auto& name = point.name_ja.empty() ? point.name_zh : point.name_ja;
            if (!name.empty() && name.size() <= kNameBytes && std::find(names.begin(), names.end(), name) == names.end())
                names.push_back(name);
        }
        const auto planned = std::to_string(std::count_if(spots.begin(), spots.end(),
                                                          [&](const Spot& spot) { return spot.scene == v.world; }));
        auto& chosen = s.routeAction == 1 ? s.killTargets : s.targets;
        auto& other = s.routeAction == 1 ? s.targets : s.killTargets;
        // With the two-map rotation a listed kibo that appears on this map stays only when it has a stop
        // on another map; those that do not appear here stay.
        if (s.dualMap) {
            for (const auto& name : chosen) {
                if (std::find(names.begin(), names.end(), name) != names.end()) continue;
                bool here = false, elsewhere = false;
                for (const auto& point : c.catalog.Points()) {
                    if (point.name_ja != name && point.name_zh != name) continue;
                    if (point.scene == v.world) here = true;
                    else elsewhere = elsewhere || std::any_of(spots.begin(), spots.end(), [&](const Spot& spot) {
                        return spot.scene == point.scene && static_cast<float>(spot.x) == point.position.x &&
                               static_cast<float>(spot.y) == point.position.y && static_cast<float>(spot.z) == point.position.z;
                    });
                }
                if (!here || elsewhere) names.push_back(name);
            }
        }
        if (!s.routeTargets) {
            c.route_message = c.w.Format("route.result_unchanged", "Planned {0} stops; the lists are unchanged", {planned});
        } else if (names.size() > kMaximumTargets) {
            c.route_message = c.w.Format("route.result_too_many",
                                         "Planned {0} stops; over 40 kibo, so the lists are unchanged", {planned});
        } else {
            // The planned kibo replace the chosen list and leave the other one.
            chosen = names;
            for (const auto& name : names) std::erase(other, name);
            c.route_message = s.routeAction == 1
                ? c.w.Format("route.result_kill", "Planned {0} stops; the kill list now has {1} kibo",
                             {planned, std::to_string(names.size())})
                : c.w.Format("route.result_synced", "Planned {0} stops; the capture list now has {1} kibo",
                             {planned, std::to_string(names.size())});
        }
    }

    ui->separator(ui->user);

    ui->separator(ui->user);
}

void DrawSpots(Context& c) {
    const auto& v = c.shown;
    auto& spots = c.settings.spots;
    const auto count = std::count_if(spots.begin(), spots.end(), [&](const Spot& s) { return s.scene == v.world; });
    Text(c, c.w.Format("spots.count", "Map {0}: {1} recorded points", {std::to_string(v.world), std::to_string(count)}));
    if (Button(c, c.w.Text("spots.record", "Record current position"), v.has_position && v.world_ready &&
                                                                           spots.size() < kMaximumSpots))
        spots.push_back({v.world, v.position.x, v.position.y, v.position.z});
    SameLine(c);
    if (Button(c, c.w.Text("spots.clear", "Clear this map"), count > 0 && !c.enabled_ui))
        std::erase_if(spots, [&](const Spot& s) { return s.scene == v.world; });
    const bool files_ready = !c.route_files.Busy();
    if (Button(c, c.w.Text("routes.export", "Export routes"), !spots.empty() && files_ready))
        static_cast<void>(c.route_files.Queue(false, RouteDocument(c.settings).dump(2)));
    SameLine(c);
    if (Button(c, c.w.Text("routes.import", "Import routes"), !c.enabled_ui && files_ready))
        static_cast<void>(c.route_files.Queue(true));
    if (Button(c, c.w.Text("routes.wait_record", "Record standby point (F6)"), v.has_position && v.world_ready)) {
        std::erase_if(c.settings.waitPoints, [&](const Spot& p) { return p.scene == v.world; });
        c.settings.waitPoints.push_back({v.world, v.position.x, v.position.y, v.position.z});
    }
    SameLine(c);
    const auto standby = StandbyPoint(c.settings, v.world);
    if (Button(c, c.w.Text("routes.wait_clear", "Clear standby point"), standby.has_value()))
        std::erase_if(c.settings.waitPoints, [&](const Spot& p) { return p.scene == v.world; });
    else if (standby) {
        if (Traversal(c.settings.mode) == 5 && c.settings.idleMine)
            Wrapped(c, c.w.Text("routes.wait_mining", "Turn off mining while waiting in the Mining tab to use the standby point"));
        else
            Wrapped(c, c.w.Format("routes.wait_position", "Standby point on this map: {0}, {1}, {2}",
                                  {Fixed(standby->x, 1), Fixed(standby->y, 1), Fixed(standby->z, 1)}));
    }
    if (count == 0) return;
    // Design 04: the stop list scrolls inside a fixed-height child so the buttons stay in view.
    const bool child = c.ui->begin_child(c.ui->user, StringView("spots-child"), 0, 180, 0);
    if (!child || !c.ui->begin_table(c.ui->user, StringView("spots"), 4, 0, 0, 0)) {
        c.ui->end_child(c.ui->user);
        return;
    }
    int number = 0;
    for (std::size_t i = 0; i < spots.size(); ++i) {
        const auto& spot = spots[i];
        if (spot.scene != v.world) continue;
        c.ui->table_next_row(c.ui->user);
        Cell(c, std::to_string(++number));
        Cell(c, Fixed(spot.x, 1) + ", " + Fixed(spot.y, 1) + ", " + Fixed(spot.z, 1));
        c.ui->table_next_column(c.ui->user);
        if (Button(c, c.w.Text("spots.go", "Teleport") + "##sg" + std::to_string(i)))
            c.outbox.push_back({Kind::Teleport, {static_cast<float>(spot.x), static_cast<float>(spot.y), static_cast<float>(spot.z)}});
        c.ui->table_next_column(c.ui->user);
        if (Button(c, c.w.Text("spots.delete", "Delete") + "##sd" + std::to_string(i))) {
            spots.erase(spots.begin() + static_cast<std::ptrdiff_t>(i));
            break;
        }
    }
    c.ui->end_table(c.ui->user);
    c.ui->end_child(c.ui->user);
}

void EditText(Context& c, const std::string& label, std::string& value, std::size_t maximum = 512) {
    std::array<char, 513> buffer{};
    const auto size = std::min(value.size(), maximum);
    std::memcpy(buffer.data(), value.data(), size);
    if (c.ui->input_text(c.ui->user, StringView(label), buffer.data(), maximum + 1, 0)) value = buffer.data();
}

void DrawAutoCraftThreshold(Context& c) {
    auto& s = c.settings;
    Check(c, c.w.Text("set.auto_craft", "Craft cards when the count is low"), s.autoCraft);
    if (!s.autoCraft) return;
    std::uint32_t threshold = static_cast<std::uint32_t>(s.craftThreshold);
    c.ui->set_next_item_width(c.ui->user, 160);
    // Negative input can wrap to a large unsigned value. Keep the last valid crafting goal.
    if (c.ui->input_uint32(c.ui->user, StringView(c.w.Text("set.craft_threshold", "Card threshold")), &threshold, 1, 10) &&
        threshold <= kMaximumCraftThreshold)
        s.craftThreshold = static_cast<int>(threshold);
}

void DrawCards(Context& c, const Json& snap) {
    auto& s = c.settings;
    std::unordered_map<std::uint32_t, int> counts;
    for (const auto& row : Array(snap, "balls"))
        if (row.is_object()) counts[static_cast<std::uint32_t>(Num(row, "id"))] = static_cast<int>(Num(row, "count"));
    const auto label = [&](std::size_t i) {
        const auto found = counts.find(kCardIds[i]);
        return c.w.Format("set.card_count", "{0} x{1}",
            {CardName(c, kCardIds[i]), std::to_string(found != counts.end() ? found->second : 0)});
    };
    Text(c, c.w.Text("set.ball", "Card to use"));
    if (Selected(c, c.w.Text("set.ball_auto", "Automatic") + "##ball", s.ball == 0)) s.ball = 0;
    c.ui->input_uint32(c.ui->user, StringView(c.w.Text("set.ball_id", "Manual card ID (0 is automatic)")), &s.ball, 1, 10);
    s.ball = std::min<std::uint32_t>(s.ball, 99999999);
    if (c.ui->begin_table(c.ui->user, StringView("card-choices"), 4, 0, 0, 0)) {
        for (std::size_t i = 0; i < kCardIds.size(); ++i) {
            if (i % 4 == 0) c.ui->table_next_row(c.ui->user);
            c.ui->table_next_column(c.ui->user);
            if (c.textures && c.cards[i].id) {
                static_cast<void>(c.textures->draw(c.textures->user, c.cards[i], 64, 64, 0xffffffffu));
            }
            if (Selected(c, label(i) + "##ball" + std::to_string(i), s.ball == kCardIds[i])) s.ball = kCardIds[i];
        }
        c.ui->end_table(c.ui->user);
    }
    Text(c, c.w.Text("set.allowed", "Cards automatic choice may use (none ticked = all)"));
    EditText(c, c.w.Text("set.ball_list", "Allowed card IDs (empty uses checkboxes)"), s.ballList);
    for (std::size_t i = 0; i < kCardIds.size(); ++i) {
        if (i % 3) SameLine(c);
        int on = (s.allowedBalls >> i) & 1u;
        Check(c, CardName(c, kCardIds[i]) + "##allow" + std::to_string(i), on);
        s.allowedBalls = on ? (s.allowedBalls | (1u << i)) : (s.allowedBalls & ~(1u << i));
    }
    Check(c, c.w.Text("set.shiny_prismatic",
                      "Use the prismatic card first on plain shiny kibo (experimental: untested, the developer never "
                      "meets shinies; no responsibility for any loss)"),
          s.shinyPrismatic);
    if constexpr (kFixedRoute) {
        c.ui->separator(c.ui->user);
        DrawAutoCraftThreshold(c);
    }
}

// How a change of map is done. Mining and the two-map rotation each have their own.
void DrawTravel(Context& c, int& settle, int& timeout, int& arrive) {
    SliderInt(c, c.w.Text("set.map_settle", "Wait on the new map (s)"), settle, 1, 30);
    SliderInt(c, c.w.Text("set.map_timeout", "Stop when a change of map takes longer than (s)"), timeout, 30, 300);
    Check(c, c.w.Text("set.map_arrive", "After a change of map, make sure the first stop is reached"), arrive);
    if (arrive)
        Wrapped(c, c.w.Text("map.arrive_hint", "It keeps teleporting until it is there (up to the time above), waits longer for kibo to load and does not count an empty look"));
}

void DrawMining(Context& c) {
    auto& s = c.settings;
    Check(c, c.w.Text("set.idle_mine", "Mine while waiting for respawn"), s.idleMine);
    if (s.idleMine) {
        SliderInt(c, c.w.Text("set.idle_mine_return", "Return before respawn (s)"), s.idleMineReturn, 5, 120);
        SliderInt(c, c.w.Text("set.mine_pause", "Stay after each deposit, for its drops (s)"), s.minePause, 0, 10);
        Text(c, c.w.Text("set.mine_map", "Mine on"));
        SameLine(c);
        if (Selected(c, c.w.Text("mining.map_current", "Current map") + "##mine-map", s.mineMap == 0)) s.mineMap = 0;
        for (const auto map : kRotation) {
            SameLine(c);
            if (Selected(c, MapName(c, map) + "##mine-map", s.mineMap == map)) s.mineMap = map;
        }
        Wrapped(c, c.w.Text("mining.map_hint", "With too little time left for the way there and back it waits instead"));
        Wrapped(c, c.w.Text("mining.reset_hint", "Deposits come back once a day, at 4:00 server time. With none left the other large map is mined, and with none there either it waits"));
        Text(c, c.w.Text("set.mine_ores", "Deposits to mine"));
        SameLine(c);
        if (Button(c, c.w.Text("mining.ores_all", "All") + "##ores-all")) s.mineOres = route_capture::kAllOres;
        SameLine(c);
        if (Button(c, c.w.Text("mining.ores_none", "None") + "##ores-none")) s.mineOres = 0;
        // Grouped by the map they are found on.
        constexpr auto kOther = route_capture::kOtherOre;
        const auto ores = [&](std::string label, std::initializer_list<std::size_t> bits) {
            Text(c, label);
            std::size_t column{};
            for (const auto bit : bits) {
                if (column++ % 4) SameLine(c);
                int on = (s.mineOres >> bit) & 1u;
                Check(c, (bit == kOther ? c.w.Text("ore.other", "Other deposits")
                                        : c.w.Text(route_capture::kOres[bit].key, route_capture::kOres[bit].english)) +
                             "##ore" + std::to_string(bit), on);
                s.mineOres = on ? (s.mineOres | (1u << bit)) : (s.mineOres & ~(1u << bit));
            }
        };
        ores(MapName(c, kRotation[0]), {0, 1});
        ores(MapName(c, kRotation[1]), {3, 4, 5, 6, 7});
        ores(c.w.Text("mining.ores_both", "Both maps"), {2, 8, 9, kOther});
        if (!s.mineOres) Wrapped(c, c.w.Text("mining.ores_empty", "No deposit is ticked, so nothing is mined"));
    }
    if (!s.idleMine) return;
    c.ui->separator(c.ui->user);
    Text(c, c.w.Text("group.mine_travel", "Change of map"));
    SliderInt(c, c.w.Text("set.map_trip", "Time set aside per change of map (s)"), s.mapTrip, 10, 120);
    if (c.shown.trip_seconds)
        Text(c, c.w.Format("map.last_trip", "The last change of map took {0} s", {std::to_string(c.shown.trip_seconds)}));
    DrawTravel(c, s.mineSettle, s.mineTimeout, s.mineArrive);
}

void DrawRestoreDefaults(Context& c) {
    const auto* ui = c.ui;
    if (!ui->open_popup || !ui->begin_popup_modal || !ui->end_popup || !ui->close_current_popup) return;
    const bool stopped = !c.enabled_ui && !c.enabled.load() && !c.shown.running && !c.shown.automation_active;
    const auto title = c.w.Text("action.restore_defaults", "Restore defaults");
    if (Button(c, title, stopped)) ui->open_popup(ui->user, StringView(title));
    int open = 1;
    if (!ui->begin_popup_modal(ui->user, StringView(title), &open, 0)) return;
    struct EndPopup {
        const CabbirdUiServiceV1* ui;
        ~EndPopup() { ui->end_popup(ui->user); }
    } end{ui};
    Text(c, c.w.Text("action.restore_scope",
        "Keep both target lists, route and standby points,\nthe selected card, allowed cards, commands and hotkeys.\nReset all other settings to their defaults?"));
    if (Button(c, c.w.Text("action.restore_confirm", "Restore"), stopped)) {
        auto& s = c.settings;
        Settings defaults;
        defaults.targets = std::move(s.targets);
        defaults.killTargets = std::move(s.killTargets);
        defaults.spots = std::move(s.spots);
        defaults.waitPoints = std::move(s.waitPoints);
        defaults.ball = s.ball;
        defaults.allowedBalls = s.allowedBalls;
        defaults.ballList = std::move(s.ballList);
        defaults.releaseCommand = std::move(s.releaseCommand);
        defaults.craftCommand = std::move(s.craftCommand);
        s = std::move(defaults);
        c.filter.fill(0);
        c.route_filter.fill(0);
        c.add_kill = false;
        ui->close_current_popup(ui->user);
    }
    SameLine(c);
    if (Button(c, c.w.Text("action.restore_cancel", "Cancel"))) ui->close_current_popup(ui->user);
}

void DrawSettings(Context& c) {
    if constexpr (!kFixedRoute) DrawRestoreDefaults(c);
    auto& s = c.settings;
    const auto spotGroup = [&] {
        Text(c, c.w.Text("group.route", "Route and respawn (route mode)"));
        std::uint32_t respawn = static_cast<std::uint32_t>(s.respawnSeconds);
        c.ui->set_next_item_width(c.ui->user, 160);
        c.ui->input_uint32(c.ui->user, StringView(c.w.Text("set.respawn_seconds", "Round interval from the first stop (s)")),
                           &respawn, 30, 60);
        s.respawnSeconds = static_cast<int>(std::min<std::uint32_t>(respawn, 7200));
        SliderInt(c, c.w.Text("set.spot_settle_seconds", "Wait for kibo to load (s)"), s.spotSettleSeconds, 2, 60);
        Slider(c, c.w.Text("set.spot_land_seconds", "Landing time before killing (s)"), s.spotLandSeconds, 0, 15);
        SliderInt(c, c.w.Text("set.spot_radius", "Point scan radius (m)"), s.spotRadius, 5, 500);
        Check(c, c.w.Text("set.resume_timer", "Keep the round countdown when stopped"), s.resumeTimer);
        Check(c, c.w.Text("set.dual_map", "Two-map rotation (Sprout Valley and Flis City)"), s.dualMap);
        if (s.dualMap) {
            DrawRotation(c);
            Wrapped(c, c.w.Text("dual.hint", "In the Route tab plan the stops on each map; the kibo of the other map stay on the list. Only for the stop modes"));
            DrawTravel(c, s.mapSettle, s.mapTimeout, s.mapArrive);
        }
        Slider(c, c.w.Text("set.spot_stagger", "Delay between batch throws (s)"), s.spotStagger, 0.1f, 10);
        SliderInt(c, c.w.Text("set.spot_attempts", "Attempts per target"), s.spotAttempts, 1, 100);
        Check(c, c.w.Text("set.spot_batch", "Batch capture at stops"), s.spotBatch);
        Check(c, c.w.Text("set.verify_capture", "Confirm the capture result"), s.verifyCapture);
        c.ui->separator(c.ui->user);
    };
    spotGroup();
    Text(c, c.w.Text("group.search", "Search and teleport"));
    auto& radius = s.mode == 1 ? s.mapRadius : s.mode == 2 ? s.dexRadius : s.radius;
    auto& timeout = s.mode == 1 ? s.mapWait : s.mode == 2 ? s.dexWait : s.waitSeconds;
    Slider(c, c.w.Text("set.radius", "Search radius (m)"), radius, 5, 120);
    Slider(c, c.w.Text("set.tp_delay", "Wait after teleport (s)"), s.tpDelay, 0, 15);
    Slider(c, c.w.Text("set.tp_load_seconds", "Longest wait for the target area to load (s)"), s.tpLoadSeconds, 2, 30);
    SliderInt(c, c.w.Text("set.tp_retries", "Teleports per route stop until arrived"), s.tpRetries, 1, 100);
    Slider(c, c.w.Text("set.tp_retry_gap", "Wait before teleporting again (s)"), s.tpRetryGap, 0, 15);
    Check(c, c.w.Text("set.small_window", "Windowed 800 x 600 while capturing"), s.smallWindow);
    Slider(c, c.w.Text("set.cap_delay", "Delay between captures (s)"), s.capDelay, 0, 60);
    SliderInt(c, c.w.Text("set.wait_seconds", "Protocol reply timeout (s)"), timeout, 1, 30);
    Check(c, c.w.Text("set.skip_air", "Skip airborne kibo (height difference over 12 m)"), s.skipAir);
    Check(c, c.w.Text("set.point_once", "Mark a point visited as soon as it is reached"), s.pointOnce);
    Check(c, c.w.Text("set.live_points", "Also use loaded kibo as points"), s.livePoints);
    Slider(c, c.w.Text("set.scan_gap", "Pause between scans (s)"), s.scanGapSeconds, 0.2f, 10);
    SliderInt(c, c.w.Text("set.scan_batch", "Kibo read per frame while scanning"), s.scanBatch, 1, 32);
    std::uint32_t limit = static_cast<std::uint32_t>(s.captureLimit);
    c.ui->set_next_item_width(c.ui->user, 160);
    c.ui->input_uint32(c.ui->user, StringView(c.w.Text("set.capture_limit", "Captures per run (0 is no limit)")), &limit, 1, 10);
    s.captureLimit = static_cast<int>(std::min<std::uint32_t>(limit, 9999));
    c.ui->separator(c.ui->user);

    Text(c, c.w.Text("group.filter", "Capture filters"));
    Check(c, c.w.Text("set.skip_boss", "Never capture bosses"), s.skipBoss);
    Check(c, c.w.Text("set.allow_unknown", "Try when the dex count is unknown"), s.allowUnknown);
    Check(c, c.w.Text("set.require_catchable", "Only submit when the client says catchable"), s.requireCatchable);
    Check(c, c.w.Text("set.skip_special", "Record specials only (no capture, no kill)"), s.skipSpecial);
    Check(c, c.w.Text("set.skip_special_types", "Record selected special types only"), s.skipSpecialTypes);
    if (s.skipSpecialTypes) {
        const std::array<std::string, 5> types{c.w.Text("special.colorful", "Color variant"),
            c.w.Text("special.shiny", "Shiny"), c.w.Text("special.shiny_colorful", "Shiny color variant"),
            c.w.Text("special.astral", "Astral"), c.w.Text("special.shiny_astral", "Shiny astral")};
        for (std::size_t i = 0; i < types.size(); ++i) {
            int on = (s.specialMask >> i) & 1u;
            Check(c, types[i] + "##skip-special" + std::to_string(i), on);
            if (on) s.specialMask |= 1u << i;
            else s.specialMask &= ~(1u << i);
        }
    }
    Check(c, c.w.Text("set.map_unfilled", "Whole map: also capture unfinished dex entries"), s.mapUnfilled);
    SliderInt(c, c.w.Text("set.dex_limit", "Dex capture limit"), s.dexLimit, 1, 20);
    Check(c, c.w.Text("set.weaken_boss", "Weaken bosses first"), s.weakenBoss);
    Text(c, c.w.Text("set.hp_percent", "Weaken to HP (%)"));
    c.ui->set_next_item_width(c.ui->user, -1);
    c.ui->slider_float(c.ui->user, StringView("##hp-percent"), &s.hpPercent, 5, 60);
    s.hpPercent = std::clamp(s.hpPercent, 5.f, 60.f);
    c.ui->separator(c.ui->user);
    Text(c, c.w.Text("group.kill", "▲ Kill (destructive)"));
    Check(c, c.w.Text("set.kill_others", "Whole map: kill non-target, dex-full or non-special kibo"), s.killOthers);
    if (s.killOthers)
        Check(c, c.w.Text("set.kill_skip_unfilled", "Kill only kibo whose dex entry is full"), s.killSkipUnfilled);
    SliderInt(c, c.w.Text("set.kill_hits", "Hits per kill"), s.killHits, 1, 64);
    Check(c, c.w.Text("set.kill_non_special", "Kill non-special kibo"), s.killNonSpecial);
    Check(c, c.w.Text("set.kill_dex_full", "Kill dex-full kibo"), s.killDexFull);
    Check(c, c.w.Text("set.group_kill", "Kill all listed targets at the stop"), s.groupKill);
    Slider(c, c.w.Text("set.kill_radius", "Kill radius (m)"), s.killRadius, 5, 60);
    SliderInt(c, c.w.Text("set.spot_kill_hits", "Hits per kill at stops"), s.spotKillHits, 1, 64);
    Slider(c, c.w.Text("set.spot_kill_radius", "Kill radius at stops (m)"), s.spotKillRadius, 5, 120);
    Check(c, c.w.Text("set.kill_on_full", "Switch to killing when storage is full"), s.killOnFull);
}

void DrawOther(Context& c) {
    auto& s = c.settings;
    Check(c, c.w.Text("set.mute_toasts", "Mute game toast popups while capturing"), s.muteToasts);
    Check(c, c.w.Text("set.hide_damage_text", "Hide damage numbers while capturing"), s.hideDamageText);
    Check(c, c.w.Text("set.skip_month_card", "Skip the month card animation and reward window while capturing"), s.skipMonthCard);
    Check(c, c.w.Text("set.release_caught", "Release this run's ordinary captures"), s.releaseCaught);
    if (s.releaseCaught) {
        Text(c, c.w.Text("set.release_keep_rank", "Aptitude kept when releasing"));
        struct ReleaseRankChoice { int rank; const char* label; };
        static const ReleaseRankChoice kReleaseRanks[] = {{7, "S"}, {8, "SS"}, {9, "SSS"}};
        for (const auto& choice : kReleaseRanks) {
            SameLine(c);
            const std::string label = std::string(choice.label) + "##release-keep-rank" + std::to_string(choice.rank);
            if (Selected(c, label, s.releaseKeepRank == choice.rank)) s.releaseKeepRank = choice.rank;
        }
    }
    Check(c, c.w.Text("set.auto_enter", "Enter the game automatically"), s.autoEnter);
    Check(c, c.w.Text("set.auto_release", "Release selected kibo when storage is full"), s.autoRelease);
    if (s.autoRelease || s.killOnFull)
        SliderInt(c, c.w.Text("set.release_threshold", "Storage threshold"), s.releaseThreshold, 0, 600);
    if (s.autoRelease) {
        EditText(c, c.w.Text("set.release_talents", "Talents to release"), s.releaseTalents, 32);
    }
    EditText(c, c.w.Text("set.release_command", "External release command"), s.releaseCommand);
    DrawAutoCraftThreshold(c);
    if (s.autoCraft) {
        Check(c, c.w.Text("set.craft_quick", "Use the game's quick production"), s.craftQuick);
        if (route_capture::QuickCraft(s)) {
            c.ui->set_next_item_width(c.ui->user, 160);
            c.ui->input_uint32(c.ui->user, StringView(c.w.Text("set.craft_item", "Card ID to make (0 is the card in use)")), &s.craftItem, 1, 10);
            s.craftItem = std::min<std::uint32_t>(s.craftItem, 99999999);
        }
    }
    EditText(c, c.w.Text("set.craft_command", "External crafting command"), s.craftCommand);
    if (Button(c, c.w.Text("automation.run_release", "Release now"), !c.enabled_ui && !s.releaseCommand.empty())) c.outbox.push_back({Kind::Release});
    SameLine(c);
    if (Button(c, c.w.Text("automation.run_craft", "Craft now"), !c.enabled_ui && !s.craftCommand.empty())) c.outbox.push_back({Kind::Craft});
    SameLine(c);
    if (Button(c, c.w.Text("automation.cancel", "Cancel automation"))) c.cancel_task.store(true);
    if (Button(c, c.w.Text("mining.next", "Mine next deposit"), !c.enabled_ui && !c.shown.running && !c.shown.automation_active))
        c.outbox.push_back({Kind::Mine});
}

void DrawRecords(Context& c, const Json& snap) {
    const auto& history = Array(snap, "history");
    Text(c, c.w.Text("records.history", "Capture history"));
    if (!history.empty() && c.ui->begin_child(c.ui->user, StringView("history"), 0, 180, 0)) {
        if (c.ui->begin_table(c.ui->user, StringView("history-table"), 5, 0, 0, 0)) {
            for (const auto& row : history) {
                c.ui->table_next_row(c.ui->user);
                if (!row.is_object()) {
                    Cell(c, row.is_string() ? row.get<std::string>() : "");
                    continue;
                }
                Cell(c, Str(row, "t"));
                Cell(c, Display(c, Str(row, "name")));
                Cell(c, std::to_string(static_cast<int>(Num(row, "before"))) + " -> " +
                            std::to_string(static_cast<int>(Num(row, "after"))));
                Cell(c, Flag(row, "ok") ? c.w.Text("records.ok", "OK") : c.w.Text("records.failed", "Failed"));
                Cell(c, Str(row, "ballName") + " " + Str(row, "special"));
            }
            c.ui->end_table(c.ui->user);
        }
    }
    if (!history.empty()) c.ui->end_child(c.ui->user);
    c.ui->separator(c.ui->user);

    const auto& specials = Array(snap, "specialRecords");
    Text(c, c.w.Format("records.specials", "Recorded specials ({0})", {std::to_string(specials.size())}));
    if (Button(c, c.w.Text("records.clear_specials", "Clear"), !specials.empty())) c.outbox.push_back({Kind::ClearSpecial});
    SameLine(c);
    if (Button(c, c.w.Text("records.export_specials", "Export special records"), !specials.empty() && !c.route_files.Busy()))
        c.outbox.push_back({Kind::ExportSpecial});
    if (!specials.empty() && c.ui->begin_table(c.ui->user, StringView("specials"), 4, 0, 0, 0)) {
        int index = 0;
        for (const auto& row : specials) {
            c.ui->table_next_row(c.ui->user);
            Cell(c, Display(c, Str(row, "name")));
            Cell(c, Str(row, "kind"));
            const azur::Vec3 p{static_cast<float>(Num(row, "x")), static_cast<float>(Num(row, "y")),
                               static_cast<float>(Num(row, "z"))};
            Cell(c, Fixed(p.x, 0) + ", " + Fixed(p.y, 0) + ", " + Fixed(p.z, 0));
            c.ui->table_next_column(c.ui->user);
            if (Button(c, c.w.Text("spots.go", "Teleport") + "##sp" + std::to_string(index++)))
                c.outbox.push_back({Kind::Teleport, p});
        }
        c.ui->end_table(c.ui->user);
    }
    c.ui->separator(c.ui->user);

    Text(c, c.w.Text("records.log", "Capture log"));
    if (c.ui->begin_child(c.ui->user, StringView("log"), 0, 160, 0)) {
        for (const auto& line : Array(snap, "log"))
            if (line.is_string()) Wrapped(c, line.get<std::string>());
        for (const auto& line : Array(snap, "tpLog"))
            if (line.is_string()) Wrapped(c, line.get<std::string>());
    }
    c.ui->end_child(c.ui->user);
    if constexpr (!kFixedRoute) {
        c.ui->separator(c.ui->user);
        Text(c, c.w.Text("records.mine_log", "Mining log"));
        if (c.ui->begin_child(c.ui->user, StringView("mine-log"), 0, 160, 0)) {
            for (const auto& line : Array(snap, "mineLog"))
                if (line.is_string()) Wrapped(c, line.get<std::string>());
        }
        c.ui->end_child(c.ui->user);
    }

    c.ui->separator(c.ui->user);
    std::vector<Context::Problem> problems;
    {
        std::scoped_lock guard(c.problem_lock);
        problems = c.problems;
    }
    Text(c, c.w.Format("records.problems", "Error log ({0})", {std::to_string(problems.size())}));
    if (problems.empty()) return Wrapped(c, c.w.Text("records.no_problems", "No errors since the game started"));
    if (Button(c, c.w.Text("records.clear_specials", "Clear") + "##problems")) {
        std::scoped_lock guard(c.problem_lock);
        c.problems.clear();
    }
    if (c.ui->begin_child(c.ui->user, StringView("problems"), 0, 160, 0)) {
        for (const auto& problem : problems) {
            Wrapped(c, problem.time + " " + problem.text + (problem.count > 1 ? " x" + std::to_string(problem.count) : ""));
            if (!problem.detail.empty()) Wrapped(c, c.w.Format("records.problem_detail", "Original message: {0}", {problem.detail}));
        }
    }
    c.ui->end_child(c.ui->user);
}

#if defined(AZUR_WORK_KIBO)
#include "../WorkKibo/work_ui.hpp"
#elif defined(AZUR_BOSS_KIBO)
#include "../BossKibo/boss_ui.hpp"
#endif

void DrawContent(Context& c) {
    const auto snapshot = c.shown.snapshot;
    const Json& snap = snapshot ? *snapshot : Empty();
    DrawHeader(c, snap);
    if (!c.ui->begin_tab_bar(c.ui->user, StringView("capture-tabs"), 0)) return;
    const auto tab = [&](const std::string& label, auto&& body) {
        if (c.ui->begin_tab_item(c.ui->user, StringView(label), nullptr, 0, 1)) {
            body();
            c.ui->end_tab_item(c.ui->user);
        }
    };
#if defined(AZUR_WORK_KIBO)
    DrawWorkTabs(c, snap, tab);
#elif defined(AZUR_BOSS_KIBO)
    DrawBossTabs(c, snap, tab);
#else
    tab(c.w.Text("tab.overview", "Overview"), [&] { DrawOverview(c, snap); });
    tab(c.w.Text("tab.route", "Route"), [&] {
        DrawRoutePlanner(c);
        DrawSpots(c);
    });
    tab(c.w.Text("tab.targets", "Targets"), [&] { DrawTargets(c); });
    tab(c.w.Text("tab.nearby", "Nearby"), [&] { DrawNearby(c, snap); });
    tab(c.w.Text("tab.mining", "Mining"), [&] { DrawMining(c); });
    tab(c.w.Text("group.cards", "Star knot cards"), [&] { DrawCards(c, snap); });
    tab(c.w.Text("tab.settings", "Settings"), [&] { DrawSettings(c); });
    tab(c.w.Text("group.other", "Other"), [&] { DrawOther(c); });
#endif
    tab(c.w.Text("tab.records", "Records"), [&] { DrawRecords(c, snap); });
    tab(c.w.Text("hotkeys.title", "Hotkeys"), [&] {
        c.hotkeys_drawn = true;
        c.feature_hotkeys.Draw(c.ui, false);
    });
    c.ui->end_tab_bar(c.ui->user);
}

Json RouteDocument(const Settings& settings) {
    Json worlds = Json::object();
    for (const auto& point : settings.spots) {
        auto& world = worlds[std::to_string(point.scene)];
        if (!world.is_object()) world = {{"spawns", Json::array()}};
        world["spawns"].push_back({{"x", point.x}, {"y", point.y}, {"z", point.z}});
    }
    return {{"version", 1}, {"worlds", std::move(worlds)}};
}

std::vector<Spot> ReadRouteDocument(const Json& document) {
    const auto& worlds = document.at("worlds");
    if (!worlds.is_object() || worlds.size() > kMaximumSpots) throw std::runtime_error("Invalid route worlds object");
    std::vector<Spot> points;
    for (const auto& [key, world] : worlds.items()) {
        std::int32_t scene{};
        const auto parsed = std::from_chars(key.data(), key.data() + key.size(), scene);
        if (parsed.ec != std::errc{} || parsed.ptr != key.data() + key.size() || scene <= 0)
            throw std::runtime_error("Invalid route map ID");
        const auto& spawns = world.at("spawns");
        if (!spawns.is_array() || spawns.size() > kMaximumSpots - points.size())
            throw std::runtime_error("Invalid route point count");
        for (const auto& point : spawns) {
            const double x = point.at("x").get<double>(), y = point.at("y").get<double>(), z = point.at("z").get<double>();
            if (!Range(x, -kCoordinateLimit, kCoordinateLimit) || !Range(y, -kCoordinateLimit, kCoordinateLimit) ||
                !Range(z, -kCoordinateLimit, kCoordinateLimit)) throw std::runtime_error("Invalid route coordinates");
            points.push_back({scene, x, y, z});
        }
    }
    return points;
}

void PublishRenderChanges(Context& c, const Settings& before) {
    c.settings.targetFilter = c.filter.data();
    c.settings.routeFilter = c.route_filter.data();
    c.settings.addToKill = c.add_kill ? 1 : 0;
    if (c.settings != before) {
        if (!Valid(c.settings)) c.settings = before;
        else c.settings_dirty = true;
    }
    std::unique_lock guard(c.lock, std::try_to_lock);
    if (!guard.owns_lock()) return;
    ApplyDesiredEditsLocked(c);
    c.inbox.insert(c.inbox.end(), c.outbox.begin(), c.outbox.end());
    c.outbox.clear();
    if (c.settings_dirty) {
        c.published = c.settings;
        PersistDesired(c);
        c.settings_dirty = false;
    }
}

void CABBIRD_CALL Hotkey(void* raw, CabbirdGenerationHandleV1 handle, const CabbirdInputSnapshotV1*) noexcept {
    auto& c = *static_cast<Context*>(raw);
    try {
        if (handle.id == c.hotkeys[0].id) c.record_requests.fetch_or(1);
        else if (handle.id == c.hotkeys[1].id) c.record_requests.fetch_or(2);
    } catch (...) {}
}

void ApplyDesiredEditsLocked(Context& c) {
    for (const auto& [member, value] : c.edits.scalars) c.settings.*member = value;
    c.edits.scalars.clear();
    const auto apply = [](auto& destination, auto& change) {
        if (change) { destination = std::move(*change); change.reset(); }
    };
    apply(c.settings.spots, c.edits.spots);
    apply(c.settings.waitPoints, c.edits.wait_points);
    apply(c.settings.targets, c.edits.targets);
    apply(c.settings.killTargets, c.edits.kill_targets);
    apply(c.settings.bossSpecies, c.edits.boss_species);
    if (!c.file_message.empty()) c.route_message = std::exchange(c.file_message, {});
}

void SynchronizeDesired(Context& c) {
    std::unique_lock guard(c.lock, std::try_to_lock);
    if (guard) ApplyDesiredEditsLocked(c);
}

void ProcessFileResults(Context& c) {
    auto result = c.route_files.Take();
    if (!result) return;
    std::string message;
    if (result->code != CABBIRD_STATUS_V1_OK) {
        message = c.w.Format("routes.file_failed", "Route file operation failed (status {0})", {std::to_string(result->code)});
    } else if (result->importing) {
        if (c.running || c.task_active) message = c.w.Text("files.stop_before_import", "Stop capturing before importing");
        else try {
            if (!result->parsed) throw std::runtime_error("Missing parsed import document");
            const auto& document = *result->parsed;
            std::scoped_lock guard(c.lock);
            auto proposed = c.published;
            if (result->filename == "catch-targets.json") {
                const auto& targets = document.at("targets");
                if (!targets.is_array() || targets.size() > kMaximumTargets) throw std::runtime_error("Invalid target count");
                proposed.targets = targets.get<std::vector<std::string>>();
                if (document.contains("killTargets")) {
                    const auto& kills = document.at("killTargets");
                    if (!kills.is_array() || kills.size() > kMaximumTargets) throw std::runtime_error("Invalid kill-list count");
                    proposed.killTargets = kills.get<std::vector<std::string>>();
                }
                if (!Valid(proposed)) throw std::runtime_error("Invalid imported target lists");
                c.edits.targets = proposed.targets;
                c.edits.kill_targets = proposed.killTargets;
                message = c.w.Text("targets.imported", "Target lists imported");
            } else {
                proposed.spots = ReadRouteDocument(document);
                c.edits.spots = proposed.spots;
                message = c.w.Text("routes.imported", "Routes imported");
            }
            c.published = std::move(proposed);
            PersistDesired(c);
        } catch (const std::exception& error) {
            Log(c, CABBIRD_CORE_LOG_LEVEL_V1_WARNING, error.what());
            message = c.w.Text("files.invalid", "Invalid import file");
        }
    } else message = c.w.Format("files.exported", "Saved {0}", {c.exchange_path + "/" + result->filename});
    std::scoped_lock guard(c.lock);
    c.file_message = std::move(message);
}

void CABBIRD_CALL Draw(void* raw, const CabbirdUiServiceV1*) noexcept {
    auto& c = *static_cast<Context*>(raw);
    try {
        SynchronizeDesired(c);
        c.hotkeys_drawn = false;
        const auto before = c.settings;
        struct Publish {
            Context& c;
            const Settings& before;
            ~Publish() { try { PublishRenderChanges(c, before); if (!c.hotkeys_drawn) c.feature_hotkeys.CancelCapture(); } catch (...) {} }
        } publish{c, before};
        c.enabled_ui = c.desired_enabled.load();
        const bool enabled_before = c.enabled_ui;
        {
            std::unique_lock guard(c.lock, std::try_to_lock);
            if (guard) c.shown = c.view;
        }
        if (c.shown.automation_waiting && c.ui->overlay_text && c.ui->overlay_viewport_size) {
            float width{}, height{};
            c.ui->overlay_viewport_size(c.ui->user, &width, &height);
            c.ui->overlay_text(c.ui->user, 20, std::max(20.f, height - 40), StringView(c.shown.status), 0xffffffffu, 0);
        }
        if (c.close_window.exchange(false) && c.window.id && c.windows->set_open)
            static_cast<void>(c.windows->set_open(c.windows->user, c.window, 0));
        CabbirdWindowStateV1 state{sizeof(state)};
        if (!c.window.id || !Succeeded(c.windows->state(c.windows->user, c.window, &state)) || !state.open) return;
        std::int32_t visible{};
        if (!Succeeded(c.windows->begin(c.windows->user, c.window, 0, &visible))) return;
        struct EndWindow {
            Context& c;
            ~EndWindow() { static_cast<void>(c.windows->end(c.windows->user, c.window)); }
        } end{c};
        if (!visible) return;
        c.drawn_at.store(NowMs());
        DrawContent(c);
        if (c.enabled_ui != enabled_before) c.desired_enabled.store(c.enabled_ui);
    } catch (...) {}
}

// ---------------------------------------------------------------------------------------------
// Lifecycle

CabbirdStatusV1 CABBIRD_CALL Load(const CabbirdHostApiV1* host, void** output) noexcept {
    if (!host || !output) return Status(CABBIRD_STATUS_V1_INVALID_ARGUMENT);
    *output = nullptr;
    try {
        auto c = std::make_unique<Context>(host);
        c->ui = Query<CabbirdUiServiceV1>(host, CABBIRD_UI_SERVICE_V1_ID);
        c->core = Query<CabbirdCoreServiceV1>(host, CABBIRD_CORE_SERVICE_V1_ID);
        c->il2cpp = Host(host).Query<CabbirdIl2CppServiceV2>(CABBIRD_IL2CPP_SERVICE_V2_ID, 2).get();
        c->toasts.Bind(Query<CabbirdUnityMethodHookServiceV1>(host, CABBIRD_UNITY_METHOD_HOOK_SERVICE_V1_ID));
        c->rewards.Bind(Query<CabbirdUnityMethodHookServiceV1>(host, CABBIRD_UNITY_METHOD_HOOK_SERVICE_V1_ID));
        c->windows = Query<CabbirdWindowServiceV1>(host, CABBIRD_WINDOW_SERVICE_V1_ID);
        c->lifecycle = Query<CabbirdGameLifecycleServiceV1>(host, CABBIRD_GAME_LIFECYCLE_SERVICE_V1_ID);
        c->scheduler = Query<CabbirdSchedulerServiceV1>(host, CABBIRD_SCHEDULER_SERVICE_V1_ID);
        c->input = Query<CabbirdInputServiceV1>(host, CABBIRD_INPUT_SERVICE_V1_ID);
        const auto* storage = Query<CabbirdStorageServiceV1>(host, CABBIRD_STORAGE_SERVICE_V1_ID);
        const auto* state = Query<CabbirdPluginStateServiceV1>(host, CABBIRD_PLUGIN_STATE_SERVICE_V1_ID);
        const auto* textures = Query<CabbirdTextureServiceV1>(host, CABBIRD_TEXTURE_SERVICE_V1_ID);
        if (textures && textures->request && textures->release && textures->state && textures->draw)
            c->textures = textures;
        c->hold.player = Query<CabbirdUnityPlayerServiceV1>(host, CABBIRD_UNITY_PLAYER_SERVICE_V1_ID);
        c->hold.motion = Query<CabbirdUnityPlayerMotionServiceV1>(host, CABBIRD_UNITY_PLAYER_MOTION_SERVICE_V1_ID);
        const auto* ui = c->ui;
        if (!ui || !ui->text || !ui->text_wrapped || !ui->button || !ui->button_enabled || !ui->checkbox ||
            !ui->slider_float || !ui->input_text || !ui->input_uint32 || !ui->separator || !ui->same_line ||
            !ui->begin_child || !ui->end_child || !ui->begin_table || !ui->table_next_row || !ui->table_next_column ||
            !ui->end_table || !ui->begin_tab_bar || !ui->begin_tab_item || !ui->end_tab_item || !ui->end_tab_bar ||
            !ui->set_next_item_width || !c->il2cpp || !c->il2cpp->with_runtime_v2 || !c->windows ||
            !c->windows->register_window || !c->windows->release_window || !c->windows->state || !c->windows->begin ||
            !c->windows->end || !c->lifecycle || !c->lifecycle->register_stop_cleanup ||
            !c->lifecycle->unregister_stop_cleanup || !c->hold.player || !c->hold.player->snapshot || !c->hold.motion ||
            !c->hold.motion->acquire || !c->hold.motion->update || !c->hold.motion->release ||
            !c->scheduler || !c->scheduler->schedule || !c->scheduler->cancel || !c->core ||
            !state || !state->directory || !storage || !storage->read ||
            !storage->write_atomic || !c->input || !c->input->snapshot || !c->input->register_hotkey ||
            !c->input->release_hotkey || !c->windows->set_open)
            return Status(CABBIRD_STATUS_V1_UNAVAILABLE);

        std::array<char, 32768> path{};
        std::size_t path_size = path.size();
        if (!Succeeded(state->directory(state->user, path.data(), &path_size)) ||
            path_size == 0 || path_size > path.size() || path[path_size - 1] != '\0')
            return Status(CABBIRD_STATUS_V1_UNAVAILABLE);
        c->exchange_path = path.data();
        c->automation.Bind(c->scheduler, std::filesystem::path(std::u8string(reinterpret_cast<const char8_t*>(path.data()))));
        c->route_files.Bind(storage, c->scheduler);

        if (auto profile = LoadProfile(Host(host), "compatibility.profile.json",
                                       {"ap", "GameAssembly.dll", "il2cpp", kContract})) {
            try {
                const auto collision_mask = static_cast<std::int32_t>(profile.value().Value("collisionMask", 0x7fffffff));
                c->engine.Configure({profile.value().Value("elementId", 0x7fffffff), profile.value().Value("formulaId", 0x7fffffff),
                    profile.value().Value("blockedPetId", 0x7fffffff), profile.value().Value("blockedConfigId", 0x7fffffff)},
                    profile.value().Value("rarePetRarity", 0x7fffffff));
                c->collision_mask = collision_mask;
            } catch (const std::exception& error) {
                Log(*c, CABBIRD_CORE_LOG_LEVEL_V1_WARNING, std::string("sakuya.capture profile: ") + error.what());
            }
        } else {
            Log(*c, CABBIRD_CORE_LOG_LEVEL_V1_WARNING, "sakuya.capture profile unavailable: " + profile.error());
        }
        if (c->collision_mask <= 0) return Status(CABBIRD_STATUS_V1_UNAVAILABLE);

        const auto status = c->config.Bind(host, kConfigId, Schema());
        if (!Succeeded(status)) return status;
        try {
            if (const auto json = c->config.Read()) {
                auto loaded = json->get<Settings>();
                if (loaded.mode == 6) { loaded.mode = 5; loaded.purpose = 1; }
                if (!json->contains("spotKillHits") && loaded.purpose == 1 && loaded.killTargets.empty())
                    loaded.killTargets.swap(loaded.targets);
                if (Valid(loaded)) c->settings = std::move(loaded);
            }
        } catch (...) {}
        if constexpr (route_capture::kWorkKibo) {
            c->settings.mode = kSpotMode;
            c->settings.purpose = c->settings.killOnFull = 0;
            // Not in its window: a settings file made by hand must not turn them on.
            c->settings.releaseCaught = c->settings.autoRelease = c->settings.idleMine = c->settings.autoEnter = 0;
        }
        if constexpr (route_capture::kBossKibo) {
            c->settings.mode = kSpotMode;
            c->settings.purpose = c->settings.killOnFull = c->settings.skipBoss = c->settings.skipSpecial = 0;
            c->settings.skipSpecialTypes = 1;  // the special types not ticked are only recorded
            // Not in its window: a settings file made by hand or copied from RouteCapture must not turn them on.
            c->settings.releaseCaught = c->settings.autoRelease = c->settings.idleMine = c->settings.autoEnter = 0;
            c->settings.captureLimit = 0;
        }
        c->published = c->settings;
        const auto hotkeys = BindFeatureHotkeys(*c, host);
        if (!Succeeded(hotkeys)) return hotkeys;
        std::snprintf(c->filter.data(), c->filter.size(), "%s", c->settings.targetFilter.c_str());
        std::snprintf(c->route_filter.data(), c->route_filter.size(), "%s", c->settings.routeFilter.c_str());
        c->add_kill = c->settings.addToKill != 0;
        c->registry_ball.store(ReadRegistryBall());
        if (!c->catalog.Load()) Log(*c, CABBIRD_CORE_LOG_LEVEL_V1_WARNING, "sakuya.capture kibo point table is empty");
        c->engine.Catalog(c->catalog);
        for (const auto& p : c->catalog.Points())
            if (!p.name_ja.empty()) c->zh_of_ja.emplace(p.name_ja, p.name_zh);
#if defined(AZUR_WORK_KIBO)
        c->work = route_capture::LoadWorkKibo(c->catalog);
#endif
        c->title = c->w.Text("window.title", kName);
        const auto cleanup = c->lifecycle->register_stop_cleanup(c->lifecycle->user, Cleanup, c.get(), &c->cleanup);
        if (!Succeeded(cleanup)) return cleanup;
        *output = c.release();
        return Ok();
    } catch (...) { return Status(CABBIRD_STATUS_V1_FAILED); }
}

CabbirdStatusV1 CABBIRD_CALL Start(void* raw) noexcept {
    try {
        auto& c = *static_cast<Context*>(raw);
        const auto refresh = c.scheduler->schedule(c.scheduler->user, 30000, RefreshRegistryBall, &c, &c.registry_task);
        if (!Succeeded(refresh)) return refresh;
        CabbirdWindowSpecV1 spec{};
        spec.struct_size = sizeof(spec);
        spec.id = StringView(kWindowId);
        spec.title = StringView(c.title);
        spec.initial_width = 540;
        spec.initial_height = 660;
        spec.minimum_width = 380;
        spec.minimum_height = 320;
        spec.maximum_width = 8192;
        spec.maximum_height = 8192;
        spec.default_open = 1;
        const auto status = c.windows->register_window(c.windows->user, &spec, &c.window);
        if (!Succeeded(status)) {
            static_cast<void>(c.scheduler->cancel(c.scheduler->user, c.registry_task));
            c.registry_task = {};
            return status;
        }
        constexpr std::array<std::uint32_t, 2> keys{VK_F7, VK_F6};
        constexpr std::array<std::string_view, 2> ids{"record-point", "record-standby"};
        // The work kibo plugin records no points.
        for (std::size_t i = kFixedRoute ? keys.size() : 0; i < keys.size(); ++i) {
            CabbirdHotkeySpecV1 hotkey{sizeof(hotkey)};
            hotkey.virtual_key = keys[i];
            hotkey.id = StringView(ids[i]);
            const auto registered = c.input->register_hotkey(c.input->user, &hotkey, Hotkey, &c, &c.hotkeys[i]);
            if (!Succeeded(registered)) {
                if (registered.code != CABBIRD_STATUS_V1_CONFLICT) return registered;
                // Shortcuts are optional; an occupied key must not block the plugin and is no error.
                Log(c, CABBIRD_CORE_LOG_LEVEL_V1_WARNING, std::string(kName) + ": hotkey '" +
                    std::string(ids[i]) + "' conflicts with another binding; shortcut disabled", false);
            }
        }
        if (c.textures) {
            for (std::size_t i = 0; i < kCardIds.size(); ++i) {
                const auto file = "assets/cards/" + std::to_string(kCardIds[i]) + ".png";
                CabbirdTextureRequestV1 texture{sizeof(texture)};
                texture.relative_path = StringView(file);
                texture.format = CABBIRD_TEXTURE_FORMAT_V1_AUTO;
                if (!Succeeded(c.textures->request(c.textures->user, &texture, &c.cards[i]))) c.cards[i] = {};
            }
        }
        return Ok();
    } catch (...) { return Status(CABBIRD_STATUS_V1_FAILED); }
}

CabbirdStatusV1 CABBIRD_CALL Stop(void* raw, std::uint32_t) noexcept {
    try {
        auto& c = *static_cast<Context*>(raw);
        c.automation.Stop();
        if (c.settings_dirty) {
            std::scoped_lock guard(c.lock);
            ApplyDesiredEditsLocked(c);
            c.published = c.settings;
            PersistDesired(c);
            c.settings_dirty = false;
        }
        const bool hotkeys_saved = c.feature_hotkeys.Stop();
        auto result = c.config.Stop() && hotkeys_saved ? Ok() : Status(CABBIRD_STATUS_V1_FAILED);
        for (auto& hotkey : c.hotkeys) {
            if (!hotkey.id) continue;
            const auto status = c.input->release_hotkey(c.input->user, hotkey);
            if (Succeeded(status) || status.code == CABBIRD_STATUS_V1_NOT_FOUND) hotkey = {};
            else if (Succeeded(result)) result = status;
        }
        if (c.stop_key.id) {
            const auto status = c.input->release_hotkey(c.input->user, c.stop_key);
            if (Succeeded(status) || status.code == CABBIRD_STATUS_V1_NOT_FOUND) c.stop_key = {};
            else if (Succeeded(result)) result = status;
        }
        for (auto& card : c.cards) {
            if (!card.id || !c.textures) continue;
            const auto status = c.textures->release(c.textures->user, card);
            if (Succeeded(status) || status.code == CABBIRD_STATUS_V1_NOT_FOUND) card = {};
            else if (Succeeded(result)) result = status;
        }
        if (c.registry_task.id) {
            const auto status = c.scheduler->cancel(c.scheduler->user, c.registry_task);
            if (!Succeeded(status) && status.code != CABBIRD_STATUS_V1_NOT_FOUND && Succeeded(result)) result = status;
            c.registry_task = {};
        }
        if (c.window.id) {
            const auto status = c.windows->release_window(c.windows->user, c.window);
            if (Succeeded(status) || status.code == CABBIRD_STATUS_V1_NOT_FOUND) c.window = {};
            else if (Succeeded(result)) result = status;
        }
        if (c.cleanup.id) {
            const auto status = c.lifecycle->unregister_stop_cleanup(c.lifecycle->user, c.cleanup);
            if (Succeeded(status) || status.code == CABBIRD_STATUS_V1_NOT_FOUND) c.cleanup = {};
            else if (Succeeded(result)) result = status;
        }
        return result;
    } catch (...) { return Status(CABBIRD_STATUS_V1_FAILED); }
}

void CABBIRD_CALL Unload(void* raw) noexcept {
    try { delete static_cast<Context*>(raw); } catch (...) {}
}
}  // namespace

CABBIRD_SDK_EXPORT CabbirdStatusV1 CABBIRD_CALL CabbirdPluginEntryV1(CabbirdPluginDescriptorV1* d) {
    if (!d || d->struct_size < sizeof(*d) || d->api_major != CABBIRD_PLUGIN_API_V1_MAJOR)
        return {CABBIRD_STATUS_V1_INVALID_ARGUMENT, 0, {}};
    *d = {sizeof(*d), CABBIRD_PLUGIN_API_V1_MAJOR, CABBIRD_PLUGIN_API_V1_MINOR,
          StringView(kId), StringView(kName), StringView(kAuthor), StringView(kVersion),
          Load, Start, Stop, Unload, Update, Draw};
    return Ok();
}
