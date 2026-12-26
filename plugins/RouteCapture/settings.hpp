#pragma once
#include "azur/kibo_points.hpp"
#include <nlohmann/json.hpp>
#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace route_capture {
using Json = nlohmann::json;
// The WorkKibo plugin is built from these sources too.
#if defined(AZUR_WORK_KIBO)
inline constexpr bool kWorkKibo = true;
#else
inline constexpr bool kWorkKibo = false;
#endif
// The BossKibo plugin is built from these sources too: it visits the boss spawn points of the catalog.
#if defined(AZUR_BOSS_KIBO)
inline constexpr bool kBossKibo = true;
#else
inline constexpr bool kBossKibo = false;
#endif
struct Spot {
    std::int32_t scene{};
    double x{}, y{}, z{};
    bool operator==(const Spot&) const = default;
};
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(Spot, scene, x, y, z)

// Deposits a pickaxe breaks, by the world item of their spawner. The last bit is every other deposit.
struct Ore { const char* key; const char* english; std::array<std::int32_t, 4> items; };
inline constexpr std::array<Ore, 10> kOres{{
    {"ore.windcopper", "Windcopper", {650290, 650291, 650292}},
    {"ore.flashtin", "Flashtin", {650340, 650341}},
    {"ore.dust", "Dust stone", {650560}},
    {"ore.bluefire", "Bluefire yellow ore", {650998, 650999}},
    {"ore.skyiron", "Skyiron", {650281, 650282}},
    {"ore.nitre", "Flashnitre", {651000, 651001}},
    {"ore.mirroriron", "Mirror iron", {650280, 651002}},
    {"ore.hardrock", "Hard rock / white quartz", {651003, 650996, 650997}},
    {"ore.flamestone", "Flamelight stone", {650930, 650931, 650932}},
    {"ore.starglow", "Starglow ore", {650310, 650311, 650320, 650321}},
}};
inline constexpr std::size_t kOtherOre = kOres.size();
inline constexpr std::uint32_t kAllOres = (1u << (kOtherOre + 1)) - 1;

struct Settings {
    int mode{0};
    int purpose{0};  // 0 capture only, 1 kill (specials are still captured unless recorded only)
    float radius{35.f};
    int waitSeconds{12};
    float mapRadius{35.f}, dexRadius{35.f}, spotKillRadius{25.f};
    int mapWait{12}, dexWait{12}, spotKillHits{kBossKibo ? 10 : 3};
    std::string ballList;
    std::uint32_t catalogPetId{};
    int weakenBoss{1};
    float hpPercent{15.f};
    int allowUnknown{1};
    std::uint32_t ball{0};          // 0 = automatic
    std::uint32_t allowedBalls{0};  // bit i = kCardIds[i]; 0 = every card
    int shinyPrismatic{0};          // plain shiny kibo: prismatic card first while in stock
    float tpDelay{1.5f};
    float tpLoadSeconds{8.f};  // teleport: longest hold above the target while its colliders load
    int tpRetries{3};          // route stop: teleports until the player is there
    float tpRetryGap{1.f};     // route stop: pause before teleporting again (s)
    int smallWindow{0};        // windowed 800 x 600 while capturing, the previous mode back afterwards
    float capDelay{3.f};
    int skipAir{0};
    int skipBoss{kBossKibo ? 0 : 1};
    int pointOnce{1};
    int livePoints{1};
    int killNonSpecial{0};
    int killDexFull{0};
    int mapUnfilled{0};
    int requireCatchable{0};
    int muteToasts{1};
    int killOthers{0};
    int killSkipUnfilled{1};
    int skipSpecial{0};
    int skipSpecialTypes{kBossKibo ? 1 : 0};
    std::uint32_t specialMask{kBossKibo ? 0u : 31u};
    int killHits{3};
    float killRadius{20.f};
    int killOnFull{0};
    int respawnSeconds{600};
    int spotSettleSeconds{10};
    int spotRadius{kBossKibo ? 40 : 30};
    int resumeTimer{1};
    int autoEnter{}, autoRelease{}, autoCraft{}, idleMine{}, idleMineReturn{10};
    int releaseThreshold{550}, craftThreshold{200};
    std::string releaseCommand, craftCommand, releaseTalents{"t1,t2"};
    int dexLimit{5}, verifyCapture{1}, spotAttempts{10}, spotBatch{1}, groupKill{};
    float spotStagger{0.5f};
    int hideDamageText{1};      // hide damage numbers while capturing
    int skipMonthCard{1};       // close the month card's daily reward page while capturing
    float spotLandSeconds{2.f}; // stops: kill and capture only kibo seen by a scan begun this long after landing
    float scanGapSeconds{2.f};  // pause between two full scans
    int scanBatch{4};           // creatures read per frame while scanning
    int captureLimit{0};        // stop after this many captures in one run, 0 = no limit
    int releaseCaught{0};       // release this run's ordinary captures with the game's own request
    int releaseKeepRank{7};     // releasing: lowest aptitude to keep (7 = S, 8 = SS, 9 = SSS)
    int craftQuick{1};          // card crafting uses the game's quick production
    std::uint32_t craftItem{0}; // card to craft, 0 = the card in use
    int dualMap{kBossKibo ? 1 : 0};  // stops: rounds alternate between the two large maps
    int mineMap{0};             // mining while waiting: 0 = the current map, else the map to go to
    std::uint32_t mineOres{kAllOres};  // bit i = kOres[i]
    int minePause{2};           // after a deposit breaks, stay this long (s): the drops fly to the player
    int mapTrip{25};            // seconds set aside for one change of map when planning the mining time
    // Going to the mining map and back has its own three; the map* ones are for the two-map rotation.
    int mineSettle{3}, mineTimeout{90}, mineArrive{1};
    int mapSettle{3};           // the new map must be ready this long before anything is done on it
    int mapArrive{1};           // after a change of map the first stop is not given up before mapTimeout
    // The WorkKibo plugin only: it captures the ticked work kibo instead of the lists.
    int workWorld{0};           // the highest unlocked world level: 0 read from the game, 1, 2, 3, 4 = 4 to 7
    std::vector<int> workPicks; // ticked work kibo, WorkPick(job, species)
    int workMinScore{65};       // a capture below this work score misses the mark
    int workRelease{0};         // release the captures that miss it (off: they are only listed)
    int workKeepRank{7};        // below-mark work captures: aptitude floor to keep (7 = S, 8 = SS, 9 = SSS)
    int workKeepSpecial{1};     // keep special individuals among them
    int workKeepRare{1};        // keep rare species among them
    int mapTimeout{90};         // a change of map not finished after this many seconds stops capturing
    // The BossKibo plugin only.
    int bossRounds{5};          // passes over every planned boss before stopping
    int bossKill{1};            // kill the bosses that are not special
    int bossStall{20};          // seconds a boss's HP may stay unchanged before its kill or weakening is given up
    int bossLinger{8};          // seconds to stay at a stop after a boss kill, for the next HP bar of a multi-bar boss
    int bossSearch{80};         // metres from a stop within which a boss that wandered off is followed
    int bossDaily{1};           // also visit the bosses of the day (AffixBoss, once-a-day spawns) the game lists
    int bossGod{1};             // the hero takes no damage while patrolling
    std::vector<int> bossSkip;  // boss species left out of the plan
    // The species of the planned boss points, set at every start. Many of them spawn as ordinary
    // monsters (EEntityType KiBoMonster), so the species is what marks them as the boss of a stop.
    std::vector<int> bossSpecies;
    std::vector<std::string> targets;      // capture list
    std::vector<std::string> killTargets;  // kill list (specials are never killed)
    std::vector<Spot> spots;
    std::vector<Spot> waitPoints;
    std::string targetFilter, routeFilter;
    int addToKill{};
    // Route planner (sakuya.route-capture).
    int routeMode{0};  // 0 by family, 1 by element, 2 every point on the map
    int routeFamily{-1};                // legacy single choice, moved into routeFamilies
    std::vector<int> routeFamilies;     // by family: every ticked family / evolution line
    int routeElement{1};
    int routeKinds{azur::kKiboWild | azur::kKiboFixed | azur::kKiboRandom};
    int routeLine{1};
    int routeTargets{1};  // planning also sets the name list to the planned kibo
    int routeAction{0};   // 0: planned kibo go to the capture list, 1: to the kill list
    bool operator==(const Settings&) const = default;
};
inline constexpr int kWorkPickStep = 1000000;  // species have six digits
inline constexpr int WorkPick(int job, int species) { return job * kWorkPickStep + species; }
inline bool WorkPicked(const Settings& s, int species) {
    for (const auto pick : s.workPicks) if (pick % kWorkPickStep == species) return true;
    return false;
}
// Cards are made by quick production when chosen, and always when no external command is set.
inline bool QuickCraft(const Settings& s) {
    return s.craftQuick || s.craftCommand.find_first_not_of(" \t\r\n") == std::string::npos;
}
template <class Self, class Visitor>
void VisitSettings(Self& settings, Visitor&& field) {
    field("mode", settings.mode);
    field("purpose", settings.purpose);
    field("radius", settings.radius);
    field("waitSeconds", settings.waitSeconds);
    field("weakenBoss", settings.weakenBoss);
    field("hpPercent", settings.hpPercent);
    field("allowUnknown", settings.allowUnknown);
    field("ball", settings.ball);
    field("allowedBalls", settings.allowedBalls);
    field("shinyPrismatic", settings.shinyPrismatic);
    field("tpDelay", settings.tpDelay);
    field("tpLoadSeconds", settings.tpLoadSeconds);
    field("tpRetries", settings.tpRetries);
    field("tpRetryGap", settings.tpRetryGap);
    field("smallWindow", settings.smallWindow);
    field("capDelay", settings.capDelay);
    field("skipAir", settings.skipAir);
    field("skipBoss", settings.skipBoss);
    field("pointOnce", settings.pointOnce);
    field("livePoints", settings.livePoints);
    field("killNonSpecial", settings.killNonSpecial);
    field("killDexFull", settings.killDexFull);
    field("mapUnfilled", settings.mapUnfilled);
    field("requireCatchable", settings.requireCatchable);
    field("muteToasts", settings.muteToasts);
    field("killOthers", settings.killOthers);
    field("killSkipUnfilled", settings.killSkipUnfilled);
    field("skipSpecial", settings.skipSpecial);
    field("killHits", settings.killHits);
    field("killRadius", settings.killRadius);
    field("killOnFull", settings.killOnFull);
    field("respawnSeconds", settings.respawnSeconds);
    field("spotSettleSeconds", settings.spotSettleSeconds);
    field("spotRadius", settings.spotRadius);
    field("resumeTimer", settings.resumeTimer);
    field("targets", settings.targets);
    field("killTargets", settings.killTargets);
    field("spots", settings.spots);
    field("routeMode", settings.routeMode);
    field("routeFamily", settings.routeFamily);
    field("routeFamilies", settings.routeFamilies);
    field("routeElement", settings.routeElement);
    field("routeKinds", settings.routeKinds);
    field("routeLine", settings.routeLine);
    field("routeTargets", settings.routeTargets);
    field("routeAction", settings.routeAction);
    field("autoEnter", settings.autoEnter);
    field("autoRelease", settings.autoRelease);
    field("autoCraft", settings.autoCraft);
    field("idleMine", settings.idleMine);
    field("idleMineReturn", settings.idleMineReturn);
    field("releaseThreshold", settings.releaseThreshold);
    field("craftThreshold", settings.craftThreshold);
    field("releaseCommand", settings.releaseCommand);
    field("craftCommand", settings.craftCommand);
    field("releaseTalents", settings.releaseTalents);
    field("dexLimit", settings.dexLimit);
    field("verifyCapture", settings.verifyCapture);
    field("spotAttempts", settings.spotAttempts);
    field("spotBatch", settings.spotBatch);
    field("groupKill", settings.groupKill);
    field("spotStagger", settings.spotStagger);
    field("waitPoints", settings.waitPoints);
    field("targetFilter", settings.targetFilter);
    field("routeFilter", settings.routeFilter);
    field("addToKill", settings.addToKill);
    field("skipSpecialTypes", settings.skipSpecialTypes);
    field("specialMask", settings.specialMask);
    field("mapRadius", settings.mapRadius);
    field("dexRadius", settings.dexRadius);
    field("mapWait", settings.mapWait);
    field("dexWait", settings.dexWait);
    field("spotKillRadius", settings.spotKillRadius);
    field("spotKillHits", settings.spotKillHits);
    field("ballList", settings.ballList);
    field("catalogPetId", settings.catalogPetId);
    field("hideDamageText", settings.hideDamageText);
    field("skipMonthCard", settings.skipMonthCard);
    field("spotLandSeconds", settings.spotLandSeconds);
    field("scanGapSeconds", settings.scanGapSeconds);
    field("scanBatch", settings.scanBatch);
    field("captureLimit", settings.captureLimit);
    field("releaseCaught", settings.releaseCaught);
    field("releaseKeepRank", settings.releaseKeepRank);
    field("craftQuick", settings.craftQuick);
    field("craftItem", settings.craftItem);
    field("dualMap", settings.dualMap);
    field("mineMap", settings.mineMap);
    field("mineOres", settings.mineOres);
    field("minePause", settings.minePause);
    field("mapTrip", settings.mapTrip);
    field("mineSettle", settings.mineSettle);
    field("mineTimeout", settings.mineTimeout);
    field("mineArrive", settings.mineArrive);
    field("mapSettle", settings.mapSettle);
    field("mapTimeout", settings.mapTimeout);
    field("mapArrive", settings.mapArrive);
    if constexpr (kWorkKibo) {
        field("workPicks", settings.workPicks);
        field("workWorld", settings.workWorld);
        field("workMinScore", settings.workMinScore);
        field("workRelease", settings.workRelease);
        field("workKeepRank", settings.workKeepRank);
        field("workKeepSpecial", settings.workKeepSpecial);
        field("workKeepRare", settings.workKeepRare);
    }
    if constexpr (kBossKibo) {
        field("bossRounds", settings.bossRounds);
        field("bossKill", settings.bossKill);
        field("bossLinger", settings.bossLinger);
        field("bossStall", settings.bossStall);
        field("bossSearch", settings.bossSearch);
        field("bossDaily", settings.bossDaily);
        field("bossGod", settings.bossGod);
        field("bossSkip", settings.bossSkip);
        field("bossSpecies", settings.bossSpecies);
    }
}

void to_json(Json& document, const Settings& settings) {
    document = Json::object();
    VisitSettings(settings, [&](std::string_view key, const auto& value) { document[key] = value; });
}

void from_json(const Json& document, Settings& settings) {
    settings = Settings{};
    VisitSettings(settings, [&](std::string_view key, auto& value) {
        if (const auto found = document.find(key); found != document.end()) found->get_to(value);
    });
}

}
