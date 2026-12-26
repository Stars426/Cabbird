#include "cabbird/sdk/plugin.h"
#include "cabbird/sdk/config_save_queue.hpp"
#include "cabbird/sdk/cpp.hpp"
#include "cabbird/sdk/localization.hpp"
#include "cabbird/sdk/services/core.h"
#include "cabbird/sdk/services/game_lifecycle.h"
#include "cabbird/sdk/services/json.h"
#include "cabbird/sdk/services/platform.h"
#include "cabbird/sdk/services/ui.h"
#include "cabbird/sdk/services/ui_resources.h"

#include "embedded_lua.generated.hpp"
#include "lua_bridge.hpp"
#include "cabbird/plugin_support/native_runtime.hpp"
#include "cabbird/plugin_support/native_capture.hpp"
#include "azur/teleport.hpp"
#include "capture_points.generated.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <set>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

namespace {

using namespace cabbird::sdk;
using namespace ksa;
namespace native = cabbird::plugins::native;

constexpr auto kPluginId = "mayuzumi.kibo-skill-auto";
constexpr auto kPluginName = "Kibo Skill Auto";
constexpr auto kPluginAuthor = "mayuzumi";
constexpr auto kPluginVersion = "1.0.6";
constexpr auto kConfigId = "kibo-skill-auto-settings";
constexpr std::uint32_t kConfigVersion = 1;
constexpr auto kOverrideScriptPath = "override.lua";
constexpr auto kDungeonDiagPath = "dungeon_scan.txt";
constexpr std::size_t kMaxOverrideBytes = 512u * 1024u;

constexpr auto kSchema =
    R"({"type":"object","required":["dungeonKeyword","dungeonIdOverride","enterMode","excludeWorking","swapDelay","enterWait","castDelay","exitWait","stallLimit"],"additionalProperties":false,"properties":{"farmMode":{"type":"integer","minimum":0,"maximum":1},"dungeonKeyword":{"type":"string","maxLength":120},"dungeonIdOverride":{"type":"integer","minimum":0,"maximum":2000000000},"enterMode":{"type":"integer","minimum":0,"maximum":3},"excludeWorking":{"type":"integer","minimum":0,"maximum":1},"allowDuplicateSpecies":{"type":"integer","minimum":0,"maximum":1},"swapDelay":{"type":"number","minimum":0.05,"maximum":10.0},"enterWait":{"type":"number","minimum":0.10,"maximum":20.0},"castDelay":{"type":"number","minimum":0.02,"maximum":10.0},"exitWait":{"type":"number","minimum":0.20,"maximum":20.0},"stallLimit":{"type":"integer","minimum":1,"maximum":20},"showDebugTab":{"type":"integer","minimum":0,"maximum":1},"captureBall":{"type":"integer","minimum":0,"maximum":99999999},"allowedBalls":{"type":"integer","minimum":0,"maximum":1023},"ballList":{"type":"string","maxLength":512},"autoEvolve":{"type":"integer","minimum":0,"maximum":1},"autoCapture":{"type":"integer","minimum":0,"maximum":1}}})";

struct Settings {
    int farmMode{0};  // 0=Daily Entrust (Lv1), 1=Abyss (Suliu I fast retry)
    // Default Lv1 daily material entrust keyword (UTF-8 encoded game table name).
    std::string dungeonKeyword{"\xE9\x93\xB6\xE5\x85\x89\xE9\x97\xAA\xE9\x97\xAA"};  // i18n-data
    std::uint32_t dungeonIdOverride{0};
    int enterMode{0};  // 0=auto, 1=MultiCampaign, 2=EnterEntrust, 3=CampaignCreate
    int excludeWorking{1};
    int allowDuplicateSpecies{1};
    float swapDelay{0.35f};
    float enterWait{0.80f};
    float castDelay{0.15f};
    float exitWait{1.00f};
    std::uint32_t stallLimit{3};
    int showDebugTab{0};  // Default hidden; user can enable from Control tab.
    std::uint32_t captureBall{0};  // 0 = automatic, else this star-knot card id
    std::uint32_t allowedBalls{0};  // bit i = kCaptureCardIds[i] may be used by automatic choice; 0 = all allowed
    std::string ballList;           // explicit allowed ids; when not empty it replaces allowedBalls
    int autoEvolve{0};  // default OFF: automatic evolution of missing catalogue entries
    int autoCapture{0}; // default OFF: automatic teleport/capture of missing entries
};

constexpr std::array<std::uint32_t, 10> kCaptureCardIds{
    1000001, 1000002, 1000003, 1000004, 1000005, 1000006, 1000007, 1000008, 1000009, 1000091};
constexpr std::array<const char*, 10> kCaptureCardNamesEn{
    "Ordinary card", "Curious card", "Precious card", "Shining card", "Gilded card",
    "Superb card", "Exquisite card", "Outstanding card", "Card 1000009", "Prismatic card"};

std::string EscapeJsonString(std::string_view sv) {
    std::string out;
    out.reserve(sv.size() + 8);
    for (unsigned char c : sv) {
        switch (c) {
            case '\\': out.append("\\\\"); break;
            case '"': out.append("\\\""); break;
            case '\b': out.append("\\b"); break;
            case '\f': out.append("\\f"); break;
            case '\n': out.append("\\n"); break;
            case '\r': out.append("\\r"); break;
            case '\t': out.append("\\t"); break;
            default:
                if (c < 0x20) {
                    char b[8]{};
                    std::snprintf(b, sizeof(b), "\\u%04x", static_cast<unsigned>(c));
                    out.append(b);
                } else {
                    out.push_back(static_cast<char>(c));
                }
                break;
        }
    }
    return out;
}

std::string EscapeLuaString(std::string_view sv) {
    std::string out;
    out.reserve(sv.size() + 8);
    for (unsigned char c : sv) {
        switch (c) {
            case '\\': out.append("\\\\"); break;
            case '"': out.append("\\\""); break;
            case '\n': out.append("\\n"); break;
            case '\r': out.append("\\r"); break;
            case '\t': out.append("\\t"); break;
            case '\0': break;
            default: out.push_back(static_cast<char>(c)); break;
        }
    }
    return out;
}

template <class Fn>
struct ScopeExit final {
    Fn fn;
    bool active{true};
    explicit ScopeExit(Fn f) noexcept : fn(std::move(f)) {}
    ~ScopeExit() noexcept {
        if (active) fn();
    }
    ScopeExit(const ScopeExit&) = delete;
    ScopeExit& operator=(const ScopeExit&) = delete;
};

template <class Fn>
ScopeExit<Fn> MakeScopeExit(Fn f) noexcept {
    return ScopeExit<Fn>(std::move(f));
}

std::string SerializeSettings(const Settings& s) {
    const std::string kw = EscapeJsonString(s.dungeonKeyword);
    char tail[512]{};
    const int n = std::snprintf(
        tail, sizeof(tail),
        R"(","dungeonIdOverride":%u,"enterMode":%d,"excludeWorking":%d,"allowDuplicateSpecies":%d,"swapDelay":%.2f,"enterWait":%.2f,"castDelay":%.2f,"exitWait":%.2f,"stallLimit":%u,"showDebugTab":%d,"autoEvolve":%d,"autoCapture":%d,"captureBall":%u,"allowedBalls":%u,"ballList":")",
        static_cast<unsigned>(s.dungeonIdOverride),
        std::clamp(s.enterMode, 0, 3),
        s.excludeWorking ? 1 : 0,
        s.allowDuplicateSpecies ? 1 : 0,
        std::clamp(s.swapDelay, 0.05f, 10.0f),
        std::clamp(s.enterWait, 0.10f, 20.0f),
        std::clamp(s.castDelay, 0.02f, 10.0f),
        std::clamp(s.exitWait, 0.20f, 20.0f),
        static_cast<unsigned>(std::clamp(s.stallLimit, 1u, 20u)),
        s.showDebugTab ? 1 : 0,
        s.autoEvolve ? 1 : 0,
        s.autoCapture ? 1 : 0,
        static_cast<unsigned>(std::min<std::uint32_t>(s.captureBall, 99999999u)),
        static_cast<unsigned>(std::min<std::uint32_t>(s.allowedBalls, 1023u)));
    if (n <= 0 || static_cast<std::size_t>(n) >= sizeof(tail)) {
        return "{}";
    }
    std::string out;
    out.reserve(40 + kw.size() + static_cast<std::size_t>(n));
    out.append(s.farmMode ? R"({"farmMode":1,"dungeonKeyword":")" : R"({"farmMode":0,"dungeonKeyword":")");
    out.append(kw);
    out.append(tail, static_cast<std::size_t>(n));
    out.append(EscapeJsonString(s.ballList));
    out.append("\"}");
    return out;
}

class JsonHandle final {
public:
    explicit JsonHandle(const CabbirdJsonServiceV1* svc = nullptr, CabbirdGenerationHandleV1 h = {}) noexcept
        : svc_(svc), handle_(h) {}
    ~JsonHandle() { Reset(); }
    JsonHandle(const JsonHandle&) = delete;
    JsonHandle& operator=(const JsonHandle&) = delete;

    void Reset() noexcept {
        if (svc_ && svc_->release && handle_.id) {
            static_cast<void>(svc_->release(svc_->user, handle_));
            handle_ = {};
        }
    }
    CabbirdGenerationHandleV1 Raw() const noexcept { return handle_; }

private:
    const CabbirdJsonServiceV1* svc_{};
    CabbirdGenerationHandleV1 handle_{};
};

bool ReadJsonNumber(const CabbirdJsonServiceV1* json, CabbirdGenerationHandleV1 root, const char* key,
                    double& out_val) {
    CabbirdGenerationHandleV1 child{};
    if (!Succeeded(json->object_find(json->user, root, StringView(key), &child)) || !child.id) return false;
    JsonHandle guard(json, child);
    std::uint32_t kind{};
    if (!Succeeded(json->kind(json->user, child, &kind))) return false;
    if (kind == CABBIRD_JSON_V1_NUMBER) {
        return Succeeded(json->number_value(json->user, child, &out_val));
    }
    if (kind == CABBIRD_JSON_V1_BOOLEAN && json->boolean_value) {
        int32_t bv = 0;
        if (Succeeded(json->boolean_value(json->user, child, &bv))) {
            out_val = bv ? 1.0 : 0.0;
            return true;
        }
    }
    return false;
}

bool ReadJsonBool(const CabbirdJsonServiceV1* json, CabbirdGenerationHandleV1 root, const char* key,
                  bool& out_val) {
    double d = 0.0;
    if (!ReadJsonNumber(json, root, key, d)) return false;
    out_val = (d != 0.0);
    return true;
}

bool ReadJsonStringAt(const CabbirdJsonServiceV1* json, CabbirdGenerationHandleV1 node, std::string& out_val) {
    if (!json || !json->string_value || !json->kind) return false;
    std::uint32_t kind{};
    if (!Succeeded(json->kind(json->user, node, &kind)) || kind != CABBIRD_JSON_V1_STRING) return false;
    std::size_t size = 0;
    const auto probe = json->string_value(json->user, node, nullptr, &size);
    if ((!Succeeded(probe) && probe.code != CABBIRD_STATUS_V1_BUFFER_TOO_SMALL) || size == 0 || size > 65536) {
        return false;
    }
    std::string buf(size, '\0');
    if (!Succeeded(json->string_value(json->user, node, buf.data(), &size))) return false;
    if (size > 0 && size <= buf.size() && buf[size - 1] == '\0') {
        buf.resize(size - 1);
    } else {
        buf.resize((std::min)(size, buf.size()));
    }
    out_val = std::move(buf);
    return true;
}

bool ReadJsonString(const CabbirdJsonServiceV1* json, CabbirdGenerationHandleV1 root, const char* key,
                    std::string& out_val) {
    if (!json || !json->string_value || !json->object_find || !json->kind) return false;
    CabbirdGenerationHandleV1 child{};
    if (!Succeeded(json->object_find(json->user, root, StringView(key), &child)) || !child.id) return false;
    JsonHandle guard(json, child);
    return ReadJsonStringAt(json, child, out_val);
}

void ParseSettings(const CabbirdJsonServiceV1* json, std::string_view doc, Settings& out) {
    if (!json || !json->parse || !json->release || !json->object_find || !json->kind) return;
    CabbirdGenerationHandleV1 root_h{};
    if (!Succeeded(json->parse(json->user, StringView(doc), &root_h)) || !root_h.id) return;
    JsonHandle root(json, root_h);

    std::string s;
    if (ReadJsonString(json, root.Raw(), "dungeonKeyword", s) && s.size() <= 120) out.dungeonKeyword = std::move(s);
    double d = 0.0;
    if (ReadJsonNumber(json, root.Raw(), "farmMode", d)) out.farmMode = (d != 0.0) ? 1 : 0;
    if (ReadJsonNumber(json, root.Raw(), "dungeonIdOverride", d) && d >= 0.0 && d <= 2000000000.0) {
        out.dungeonIdOverride = static_cast<std::uint32_t>(d);
    }
    if (ReadJsonNumber(json, root.Raw(), "enterMode", d)) out.enterMode = std::clamp(static_cast<int>(d), 0, 3);
    if (ReadJsonNumber(json, root.Raw(), "excludeWorking", d)) out.excludeWorking = (d != 0.0) ? 1 : 0;
    if (ReadJsonNumber(json, root.Raw(), "allowDuplicateSpecies", d)) out.allowDuplicateSpecies = (d != 0.0) ? 1 : 0;
    if (ReadJsonNumber(json, root.Raw(), "swapDelay", d)) out.swapDelay = std::clamp(static_cast<float>(d), 0.05f, 10.0f);
    if (ReadJsonNumber(json, root.Raw(), "enterWait", d)) out.enterWait = std::clamp(static_cast<float>(d), 0.10f, 20.0f);
    if (ReadJsonNumber(json, root.Raw(), "castDelay", d)) out.castDelay = std::clamp(static_cast<float>(d), 0.02f, 10.0f);
    if (ReadJsonNumber(json, root.Raw(), "exitWait", d)) out.exitWait = std::clamp(static_cast<float>(d), 0.20f, 20.0f);
    if (ReadJsonNumber(json, root.Raw(), "stallLimit", d)) {
        out.stallLimit = static_cast<std::uint32_t>(std::clamp(static_cast<int>(d), 1, 20));
    }
    if (ReadJsonNumber(json, root.Raw(), "showDebugTab", d)) out.showDebugTab = (d != 0.0) ? 1 : 0;
    if (ReadJsonNumber(json, root.Raw(), "autoEvolve", d)) out.autoEvolve = (d != 0.0) ? 1 : 0;
    if (ReadJsonNumber(json, root.Raw(), "autoCapture", d)) out.autoCapture = (d != 0.0) ? 1 : 0;
    if (ReadJsonNumber(json, root.Raw(), "captureBall", d) && d >= 0.0 && d <= 99999999.0) {
        out.captureBall = static_cast<std::uint32_t>(d);
    }
    if (ReadJsonNumber(json, root.Raw(), "allowedBalls", d) && d >= 0.0 && d <= 1023.0) {
        out.allowedBalls = static_cast<std::uint32_t>(d);
    }
    if (ReadJsonString(json, root.Raw(), "ballList", s) && s.size() <= 512) out.ballList = std::move(s);
}

struct WorkflowRow {
    std::string batch;
    std::string slot1;
    std::string slot2;
    std::string slot3;
    std::string runs;
};

struct CatalogRow {
    std::string name;
    std::string petId;
    std::string progress;
    std::string remaining;
    std::string idle;
    std::string working;
    std::string acq;
};

// Hints are produced by Lua as structured data (never pre-rendered text) so that
// the UI can localize every part through the plugin catalog.
struct HatchHintEgg {
    std::string name;
    int chance{0};
    bool guaranteed{false};
    bool exchange{false};
};

struct HatchHintRow {
    std::string name;
    bool capturable{false};
    bool viaBase{false};
    int more{0};
    int held{0};
    std::vector<HatchHintEgg> eggs;
};

struct CompletionReport {
    std::string kind{"none"};
    int missing{0};
    std::vector<std::string> giftNames;
    std::vector<HatchHintRow> hatch;
};

struct DisplaySnapshot {
    bool luaStarted{false};
    bool luaInstalled{false};
    bool luaUsingOverride{false};
    bool running{false};
    bool inDungeon{false};
    bool inAbyss{false};
    bool abyssUnlocked{false};
    int farmMode{0};
    bool loadingDone{false};
    bool ctrlValid{false};
    std::string phase{"IDLE"};
    std::string phaseDetail;
    std::string activeBatchDesc;
    std::string lastError;

    int runsCompleted{0};
    int castsConfirmed{0};
    int stallCount{0};

    int resolvedDungeonId{0};
    std::string resolvedDungeonName;
    std::string resolvedDungeonKind;
    int resolvedEnterMode{0};
    std::string dungeonDiag;

    int catalogTotal{0};
    int doneCount{0};
    int todoCount{0};
    int missingCount{0};
    int noHouseCount{0};
    int eggCanFillCount{0};
    int eggReadyCount{0};
    int evoCanFillCount{0};
    int noPathCount{0};
    int eggOnlyCount{0};
    int totalBatches{0};
    int totalRuns{0};
    int totalPets{0};
    int idlePets{0};
    int workingPets{0};
    bool autoCaptureWanted{false};
    int giftOnlyCount{0};
    int specialBossCount{0};
    int periodicBossCount{0};
    CompletionReport completion;

    std::vector<WorkflowRow> workflow;
    std::vector<CatalogRow> catalog;
    std::vector<std::string> logs;
    std::array<int, 10> captureBallCounts{};
};

std::vector<std::string> SplitLines(std::string_view text) {
    std::vector<std::string> lines;
    std::size_t start = 0;
    while (start <= text.size()) {
        const auto pos = text.find('\n', start);
        if (pos == std::string_view::npos) {
            if (start < text.size()) {
                std::string line(text.substr(start));
                if (!line.empty() && line.back() == '\r') line.pop_back();
                lines.push_back(std::move(line));
            }
            break;
        }
        std::string line(text.substr(start, pos - start));
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (!line.empty()) lines.push_back(std::move(line));
        start = pos + 1;
    }
    return lines;
}

std::vector<std::string> SplitTabs(std::string_view line) {
    std::vector<std::string> cols;
    std::size_t start = 0;
    while (start <= line.size()) {
        const auto pos = line.find('\t', start);
        if (pos == std::string_view::npos) {
            cols.emplace_back(line.substr(start));
            break;
        }
        cols.emplace_back(line.substr(start, pos - start));
        start = pos + 1;
    }
    return cols;
}

void ParseWorkflowTsv(std::string_view tsv, std::vector<WorkflowRow>& out) {
    out.clear();
    for (const auto& line : SplitLines(tsv)) {
        auto cols = SplitTabs(line);
        if (cols.size() < 5) continue;
        out.push_back({std::move(cols[0]), std::move(cols[1]), std::move(cols[2]),
                       std::move(cols[3]), std::move(cols[4])});
    }
}

void ParseCatalogTsv(std::string_view tsv, std::vector<CatalogRow>& out) {
    out.clear();
    for (const auto& line : SplitLines(tsv)) {
        auto cols = SplitTabs(line);
        if (cols.size() < 6) continue;
        std::string acq;
        if (cols.size() > 6) acq = std::move(cols[6]);
        out.push_back({std::move(cols[0]), std::move(cols[1]), std::move(cols[2]),
                       std::move(cols[3]), std::move(cols[4]), std::move(cols[5]), std::move(acq)});
    }
}

enum class Action : std::uint32_t {
    None = 0,
    Scan = 1,
    SearchDungeon = 2,
    Start = 3,
    Stop = 4,
    StepSwap = 5,
    StepEnter = 6,
    StepCast = 7,
    StepExit = 8,
    ReloadLua = 9,
    RefreshTables = 10,
    StepActivate = 11,
    StepRetry = 12,
};

struct Context {
    explicit Context(const CabbirdHostApiV1* host) : text(host) {}

    Localizer text;
    const CabbirdCoreServiceV1* core{};
    const CabbirdUiServiceV1* ui{};
    const CabbirdWindowServiceV1* windows{};
    const CabbirdConfigServiceV1* config{};
    const CabbirdJsonServiceV1* json{};
    const CabbirdStorageServiceV1* storage{};
    const CabbirdIl2CppServiceV1* il2cpp{};
    const CabbirdIl2CppServiceV2* il2cppV2{};
    const CabbirdGameLifecycleServiceV1* lifecycle{};
    const CabbirdTextureServiceV1* textures{};
    ConfigSaveQueue saves;

    CabbirdGenerationHandleV1 window{};
    CabbirdGenerationHandleV1 cleanup{};
    std::array<CabbirdGenerationHandleV1, 10> cardTextures{};
    std::atomic_bool running{false};

    std::mutex settings_mutex;
    Settings settings;
    std::atomic_bool config_dirty{true};

    std::mutex view_mutex;
    int viewMode{0};
    std::string filterKw;
    std::atomic_bool table_dirty{true};

    // UI-thread buffers for input_text and collapsible guide
    bool ui_buffers_init{false};
    bool show_guide{false};
    std::array<char, 128> dungeon_kw_buf{};
    std::array<char, 128> filter_kw_buf{};
    std::array<char, 512> ball_list_buf{};
    bool ball_list_init{false};

    // Queued actions from Draw -> GameUpdate
    std::mutex action_mutex;
    std::vector<Action> pending_actions;

    std::mutex display_mutex;
    DisplaySnapshot display;

    // Game-domain state (accessed only inside with_runtime_v2)
    std::unique_ptr<native::NativeCapture> capture;
    std::uint64_t capture_token{};
    std::uint64_t next_capture_token{1};
    bool captureAuto{false};
    bool captureAutoByAutoFill{false};
    int captureAutoMisses{0};
    std::chrono::steady_clock::time_point captureAutoAt{};
    std::set<int> captureTriedPointIndices;
    LuaBridge lua;
    bool lua_installed{false};
    bool lua_using_override{false};
    double refresh_timer{0.0};
    double idle_tick_timer{0.0};
    double lua_check_timer{0.0};
    double install_retry_timer{0.0};
    DisplaySnapshot game_disp;
};

CabbirdStatusV1 Status(std::uint32_t code) noexcept { return {code, 0, {}}; }

void Log(Context& c, std::uint32_t level, std::string_view msg) noexcept {
    try {
        if (c.core && c.core->log) {
            c.core->log(c.core->user, level, StringView(msg));
        }
    } catch (...) {}
}

void EnqueueAction(Context& c, Action act) {
    std::scoped_lock lock(c.action_mutex);
    c.pending_actions.push_back(act);
}

std::string LoadLuaScriptSource(Context& c, bool& using_override_out) {
    if (c.storage && c.storage->read) {
        std::size_t size = 0;
        const auto probe = c.storage->read(c.storage->user, StringView(kOverrideScriptPath), {}, &size);
        if ((Succeeded(probe) || probe.code == CABBIRD_STATUS_V1_BUFFER_TOO_SMALL) &&
            size > 0 && size <= kMaxOverrideBytes) {
            std::string raw(size, '\0');
            if (Succeeded(c.storage->read(c.storage->user, StringView(kOverrideScriptPath),
                                          {reinterpret_cast<std::uint8_t*>(raw.data()), raw.size()}, &size)) &&
                size <= raw.size()) {
                raw.resize(size);
                if (raw.find('\0') == std::string::npos) {
                    using_override_out = true;
                    return raw;
                }
            }
        }
    }
    using_override_out = false;
    return std::string(reinterpret_cast<const char*>(kEmbeddedLua), kEmbeddedLuaSize);
}

void PushConfigToLua(Context& c, const CabbirdIl2CppApiV2& api) {
    Settings s;
    {
        std::scoped_lock lock(c.settings_mutex);
        s = c.settings;
    }
    char buf[1024]{};
    const std::string kw = EscapeLuaString(s.dungeonKeyword);
    std::snprintf(
        buf, sizeof(buf),
        "local m=rawget(_G,'KiboSkillAuto'); if not m then return 'missing' end; "
        "m.set_config({farmMode=%d,dungeonKeyword=\"%s\",dungeonIdOverride=%u,enterMode=%d,"
        "excludeWorking=%s,allowDuplicateSpecies=%s,autoEvolve=%s,autoCapture=%s,"
        "swapDelay=%.3f,enterWait=%.3f,castDelay=%.3f,exitWait=%.3f,stallLimit=%u}); "
        "return 'ok'",
        s.farmMode ? 1 : 0,
        kw.c_str(),
        static_cast<unsigned>(s.dungeonIdOverride),
        std::clamp(s.enterMode, 0, 3),
        s.excludeWorking ? "true" : "false",
        s.allowDuplicateSpecies ? "true" : "false",
        s.autoEvolve ? "true" : "false",
        s.autoCapture ? "true" : "false",
        std::clamp(s.swapDelay, 0.05f, 10.0f),
        std::clamp(s.enterWait, 0.10f, 20.0f),
        std::clamp(s.castDelay, 0.02f, 10.0f),
        std::clamp(s.exitWait, 0.20f, 20.0f),
        static_cast<unsigned>(std::clamp(s.stallLimit, 1u, 20u)));
    static_cast<void>(c.lua.DoString(api, buf, "ksa_cfg"));
}

bool EnsureLuaInstalled(Context& c, const CabbirdIl2CppApiV2& api, bool force_reload, bool verify_alive = true) {
    if (!c.lua.IsLuaStarted(api)) {
        c.game_disp.luaStarted = false;
        c.game_disp.luaInstalled = false;
        c.game_disp.phaseDetail.clear();
        return false;
    }
    c.game_disp.luaStarted = true;

    if (!force_reload && c.lua_installed) {
        if (!verify_alive) {
            return true;
        }
        const auto probe = c.lua.DoString(api, "return rawget(_G,'KiboSkillAuto')~=nil and 'yes' or 'no'", "ksa_chk");
        if (probe.ok && probe.value == "yes") {
            return true;
        }
        c.lua_installed = false;
    }

    bool using_override = false;
    const std::string src = LoadLuaScriptSource(c, using_override);
    const auto res = c.lua.DoString(api, src, "kibo_skill_auto");
    if (!res.ok) {
        c.lua_installed = false;
        c.game_disp.luaInstalled = false;
        c.game_disp.lastError = "Lua install failed: " + res.error;
        Log(c, CABBIRD_CORE_LOG_LEVEL_V1_WARNING, c.game_disp.lastError);
        return false;
    }
    c.lua_installed = true;
    c.lua_using_override = using_override;
    c.game_disp.luaInstalled = true;
    c.game_disp.luaUsingOverride = using_override;
    c.game_disp.lastError.clear();
    c.config_dirty.store(true);
    c.table_dirty.store(true);
    PushConfigToLua(c, api);
    c.config_dirty.store(false);
    Log(c, CABBIRD_CORE_LOG_LEVEL_V1_INFO,
        using_override ? "KiboSkillAuto: Lua module installed (override.lua)"
                       : "KiboSkillAuto: Lua module installed (embedded)");
    return true;
}

void ParseHatchHintRows(const CabbirdJsonServiceV1* json, CabbirdGenerationHandleV1 array,
                        std::vector<HatchHintRow>& out) {
    out.clear();
    if (!json || !json->kind || !json->object_find || !json->array_size || !json->array_item) return;
    std::uint32_t kind{};
    if (!Succeeded(json->kind(json->user, array, &kind)) || kind != CABBIRD_JSON_V1_ARRAY) return;
    std::size_t count = 0;
    if (!Succeeded(json->array_size(json->user, array, &count))) return;
    count = (std::min)(count, static_cast<std::size_t>(200));
    for (std::size_t i = 0; i < count; ++i) {
        CabbirdGenerationHandleV1 item{};
        if (!Succeeded(json->array_item(json->user, array, i, &item)) || !item.id) continue;
        JsonHandle item_guard(json, item);
        HatchHintRow row;
        if (!ReadJsonString(json, item, "name", row.name)) continue;
        bool flag = false;
        if (ReadJsonBool(json, item, "capturable", flag)) row.capturable = flag;
        if (ReadJsonBool(json, item, "viaBase", flag)) row.viaBase = flag;
        double number = 0.0;
        if (ReadJsonNumber(json, item, "more", number)) row.more = static_cast<int>(number);
        if (ReadJsonNumber(json, item, "held", number)) row.held = static_cast<int>(number);
        CabbirdGenerationHandleV1 eggs{};
        if (Succeeded(json->object_find(json->user, item, StringView("eggs"), &eggs)) && eggs.id) {
            JsonHandle eggs_guard(json, eggs);
            std::uint32_t egg_kind{};
            if (Succeeded(json->kind(json->user, eggs, &egg_kind)) && egg_kind == CABBIRD_JSON_V1_ARRAY) {
                std::size_t egg_count = 0;
                if (Succeeded(json->array_size(json->user, eggs, &egg_count))) {
                    egg_count = (std::min)(egg_count, static_cast<std::size_t>(32));
                    for (std::size_t j = 0; j < egg_count; ++j) {
                        CabbirdGenerationHandleV1 node{};
                        if (!Succeeded(json->array_item(json->user, eggs, j, &node)) || !node.id) continue;
                        JsonHandle node_guard(json, node);
                        HatchHintEgg egg;
                        if (!ReadJsonString(json, node, "name", egg.name)) continue;
                        bool egg_flag = false;
                        if (ReadJsonBool(json, node, "guaranteed", egg_flag)) egg.guaranteed = egg_flag;
                        if (ReadJsonBool(json, node, "exchange", egg_flag)) egg.exchange = egg_flag;
                        double chance = 0.0;
                        if (ReadJsonNumber(json, node, "chance", chance)) egg.chance = static_cast<int>(chance);
                        row.eggs.push_back(std::move(egg));
                    }
                }
            }
        }
        out.push_back(std::move(row));
    }
}

void ParseCompletionReport(Context& c, CabbirdGenerationHandleV1 root, DisplaySnapshot& d) {
    if (!c.json || !c.json->kind || !c.json->object_find || !c.json->array_size || !c.json->array_item) return;
    CabbirdGenerationHandleV1 node{};
    if (!Succeeded(c.json->object_find(c.json->user, root, StringView("completionReport"), &node)) || !node.id) return;
    JsonHandle node_guard(c.json, node);
    std::uint32_t kind{};
    if (!Succeeded(c.json->kind(c.json->user, node, &kind)) || kind != CABBIRD_JSON_V1_OBJECT) return;
    CompletionReport report;
    std::string text;
    if (ReadJsonString(c.json, node, "kind", text)) report.kind = std::move(text);
    double number = 0.0;
    if (ReadJsonNumber(c.json, node, "missing", number)) report.missing = static_cast<int>(number);

    CabbirdGenerationHandleV1 names{};
    if (Succeeded(c.json->object_find(c.json->user, node, StringView("giftNames"), &names)) && names.id) {
        JsonHandle names_guard(c.json, names);
        std::uint32_t names_kind{};
        if (Succeeded(c.json->kind(c.json->user, names, &names_kind)) && names_kind == CABBIRD_JSON_V1_ARRAY) {
            std::size_t count = 0;
            if (Succeeded(c.json->array_size(c.json->user, names, &count))) {
                count = (std::min)(count, static_cast<std::size_t>(200));
                for (std::size_t i = 0; i < count; ++i) {
                    CabbirdGenerationHandleV1 item{};
                    if (!Succeeded(c.json->array_item(c.json->user, names, i, &item)) || !item.id) continue;
                    JsonHandle item_guard(c.json, item);
                    std::string name;
                    if (ReadJsonStringAt(c.json, item, name)) report.giftNames.push_back(std::move(name));
                }
            }
        }
    }

    CabbirdGenerationHandleV1 hatch{};
    if (Succeeded(c.json->object_find(c.json->user, node, StringView("hatch"), &hatch)) && hatch.id) {
        JsonHandle hatch_guard(c.json, hatch);
        ParseHatchHintRows(c.json, hatch, report.hatch);
    }
    d.completion = std::move(report);
}

void ParseSnapshotJson(Context& c, std::string_view doc, DisplaySnapshot& d) {
    if (!c.json || !c.json->parse || !c.json->release || !c.json->object_find || !c.json->kind) return;
    CabbirdGenerationHandleV1 root_h{};
    if (!Succeeded(c.json->parse(c.json->user, StringView(doc), &root_h)) || !root_h.id) return;
    JsonHandle root(c.json, root_h);

    bool bv = false;
    double dv = 0.0;
    std::string sv;

    if (ReadJsonBool(c.json, root.Raw(), "running", bv)) d.running = bv;
    if (ReadJsonBool(c.json, root.Raw(), "inDungeon", bv)) d.inDungeon = bv;
    if (ReadJsonBool(c.json, root.Raw(), "inAbyss", bv)) d.inAbyss = bv;
    if (ReadJsonBool(c.json, root.Raw(), "abyssUnlocked", bv)) d.abyssUnlocked = bv;
    if (ReadJsonNumber(c.json, root.Raw(), "farmMode", dv)) d.farmMode = static_cast<int>(dv);
    if (ReadJsonBool(c.json, root.Raw(), "loadingDone", bv)) d.loadingDone = bv;
    if (ReadJsonBool(c.json, root.Raw(), "ctrlValid", bv)) d.ctrlValid = bv;
    if (ReadJsonBool(c.json, root.Raw(), "autoCaptureWanted", bv)) d.autoCaptureWanted = bv;
    if (ReadJsonNumber(c.json, root.Raw(), "giftOnlyCount", dv)) d.giftOnlyCount = static_cast<int>(dv);
    if (ReadJsonNumber(c.json, root.Raw(), "specialBossCount", dv)) d.specialBossCount = static_cast<int>(dv);
    if (ReadJsonNumber(c.json, root.Raw(), "periodicBossCount", dv)) d.periodicBossCount = static_cast<int>(dv);
    ParseCompletionReport(c, root.Raw(), d);

    if (ReadJsonString(c.json, root.Raw(), "phase", sv)) d.phase = std::move(sv);
    if (ReadJsonString(c.json, root.Raw(), "phaseDetail", sv)) d.phaseDetail = std::move(sv);
    if (ReadJsonString(c.json, root.Raw(), "activeBatchDesc", sv)) d.activeBatchDesc = std::move(sv);
    if (ReadJsonString(c.json, root.Raw(), "lastError", sv)) d.lastError = std::move(sv);
    if (ReadJsonString(c.json, root.Raw(), "resolvedDungeonName", sv)) d.resolvedDungeonName = std::move(sv);
    if (ReadJsonString(c.json, root.Raw(), "resolvedDungeonKind", sv)) d.resolvedDungeonKind = std::move(sv);
    if (ReadJsonString(c.json, root.Raw(), "dungeonDiag", sv)) d.dungeonDiag = std::move(sv);

    if (ReadJsonNumber(c.json, root.Raw(), "runsCompleted", dv)) d.runsCompleted = static_cast<int>(dv);
    if (ReadJsonNumber(c.json, root.Raw(), "castsConfirmed", dv)) d.castsConfirmed = static_cast<int>(dv);
    if (ReadJsonNumber(c.json, root.Raw(), "stallCount", dv)) d.stallCount = static_cast<int>(dv);
    if (ReadJsonNumber(c.json, root.Raw(), "resolvedDungeonId", dv)) d.resolvedDungeonId = static_cast<int>(dv);
    if (ReadJsonNumber(c.json, root.Raw(), "resolvedEnterMode", dv)) d.resolvedEnterMode = static_cast<int>(dv);
    if (ReadJsonNumber(c.json, root.Raw(), "catalogTotal", dv)) d.catalogTotal = static_cast<int>(dv);
    if (ReadJsonNumber(c.json, root.Raw(), "doneCount", dv)) d.doneCount = static_cast<int>(dv);
    if (ReadJsonNumber(c.json, root.Raw(), "todoCount", dv)) d.todoCount = static_cast<int>(dv);
    if (ReadJsonNumber(c.json, root.Raw(), "missingCount", dv)) d.missingCount = static_cast<int>(dv);
    if (ReadJsonNumber(c.json, root.Raw(), "noHouseCount", dv)) d.noHouseCount = static_cast<int>(dv);
    if (ReadJsonNumber(c.json, root.Raw(), "eggCanFillCount", dv)) d.eggCanFillCount = static_cast<int>(dv);
    if (ReadJsonNumber(c.json, root.Raw(), "eggReadyCount", dv)) d.eggReadyCount = static_cast<int>(dv);
    if (ReadJsonNumber(c.json, root.Raw(), "evoCanFillCount", dv)) d.evoCanFillCount = static_cast<int>(dv);
    if (ReadJsonNumber(c.json, root.Raw(), "noPathCount", dv)) d.noPathCount = static_cast<int>(dv);
    if (ReadJsonNumber(c.json, root.Raw(), "eggOnlyCount", dv)) d.eggOnlyCount = static_cast<int>(dv);
    if (ReadJsonNumber(c.json, root.Raw(), "totalBatches", dv)) d.totalBatches = static_cast<int>(dv);
    if (ReadJsonNumber(c.json, root.Raw(), "totalRuns", dv)) d.totalRuns = static_cast<int>(dv);
    if (ReadJsonNumber(c.json, root.Raw(), "totalPets", dv)) d.totalPets = static_cast<int>(dv);
    if (ReadJsonNumber(c.json, root.Raw(), "idlePets", dv)) d.idlePets = static_cast<int>(dv);
    if (ReadJsonNumber(c.json, root.Raw(), "workingPets", dv)) d.workingPets = static_cast<int>(dv);
}

void RefreshDisplayFromLua(Context& c, const CabbirdIl2CppApiV2& api, bool refresh_tables) {
    const auto snap = c.lua.DoString(api, "local m=rawget(_G,'KiboSkillAuto'); return m and m.get_snapshot_json() or ''", "ksa_snap");
    if (snap.ok && !snap.value.empty()) {
        ParseSnapshotJson(c, snap.value, c.game_disp);
    }
    const auto logs = c.lua.DoString(api, "local m=rawget(_G,'KiboSkillAuto'); return m and m.get_logs_text() or ''", "ksa_logs");
    if (logs.ok) {
        c.game_disp.logs = SplitLines(logs.value);
    }
    if (refresh_tables) {
        const auto wf = c.lua.DoString(api, "local m=rawget(_G,'KiboSkillAuto'); return m and m.get_workflow_tsv() or ''", "ksa_wf");
        if (wf.ok) ParseWorkflowTsv(wf.value, c.game_disp.workflow);

        int view = 0;
        std::string kw;
        {
            std::scoped_lock lock(c.view_mutex);
            view = c.viewMode;
            kw = c.filterKw;
        }
        const std::string cat_cmd =
            "local m=rawget(_G,'KiboSkillAuto'); return m and m.get_catalog_tsv(" +
            std::to_string(view) + ",\"" + EscapeLuaString(kw) + "\") or ''";
        const auto cat = c.lua.DoString(api, cat_cmd, "ksa_cat");
        if (cat.ok) ParseCatalogTsv(cat.value, c.game_disp.catalog);
    }
}

int TeleportToMissingPoint(Context& c, const CabbirdIl2CppApiV2& api) {
    const auto tsv = c.lua.DoString(api,
        "local m=rawget(_G,'KiboSkillAuto'); return m and m.get_catalog_tsv(4,'') or ''", "ksa_tp_missing_tsv");
    if (!tsv.ok) return -1;
    std::set<std::int32_t> missing;
    for (const auto& line : SplitLines(tsv.value)) {
        const auto cols = SplitTabs(line);
        if (cols.size() < 8 || cols[7] != "1") continue;
        const auto pid = std::atoi(cols[1].c_str());
        if (pid > 0) missing.insert(pid);
    }
    if (missing.empty()) { Log(c, CABBIRD_CORE_LOG_LEVEL_V1_INFO, "ksa-tp: no missing no-path targets"); return 0; }
    try {
        const azur::Runtime rt(api.v1);
        const azur::Managed m(rt);
        azur::Mover mover;
        mover.Bind(m);
        if (!mover.Bound()) { Log(c, CABBIRD_CORE_LOG_LEVEL_V1_WARNING, "ksa-tp: mover not bound"); return -1; }
        if (!mover.WorldReady(m)) { Log(c, CABBIRD_CORE_LOG_LEVEL_V1_INFO, "ksa-tp: world not ready"); return -1; }
        const auto player = mover.Controlled(m);
        if (!player.entity || !player.data || !player.movement) {
            Log(c, CABBIRD_CORE_LOG_LEVEL_V1_WARNING, "ksa-tp: controlled player unavailable");
            return -1;
        }
        const auto pos = mover.Position(m, player);
        const int world = mover.CurrentWorld(m);
        Log(c, CABBIRD_CORE_LOG_LEVEL_V1_INFO, "ksa-tp: world=" + std::to_string(world)
            + " pos=" + std::to_string(pos.x) + "," + std::to_string(pos.y) + "," + std::to_string(pos.z));
        const ksa::CapturePoint* best = nullptr;
        double bestd = 1e30;
        int bestIndex = -1;
        for (int i = 0; i < ksa::kCapturePointCount; ++i) {
            const auto& p = ksa::kCapturePoints[i];
            if (p.scene != world || !missing.contains(p.petId)) continue;
            const bool special_catchable = (p.petId == 500304 || p.petId == 500211);
            if (special_catchable) {
                if (p.kind != 'w' && p.kind != 'f') continue;
            } else if (p.kind != 'f' || p.hasAppear) continue;
            if (c.captureTriedPointIndices.contains(i)) continue;
            const double dx = p.x - pos.x, dz = p.z - pos.z;
            const double d = dx * dx + dz * dz;
            const double score = d + (p.hasAppear ? 1.0e18 : 0.0);
            if (score < bestd) { bestd = score; best = &p; bestIndex = i; }
        }
        if (!best) { Log(c, CABBIRD_CORE_LOG_LEVEL_V1_WARNING, "ksa-tp: no remaining untried missing point on current world"); return 0; }
        c.captureTriedPointIndices.insert(bestIndex);
        azur::Vec3 target{best->x, best->y, best->z};
        mover.Place(m, player, target);
        const auto after = mover.Position(m, player);
        Log(c, CABBIRD_CORE_LOG_LEVEL_V1_INFO, "ksa-tp: placed to pet=" + std::to_string(best->petId)
            + " at " + std::to_string(target.x) + "," + std::to_string(target.y) + "," + std::to_string(target.z)
            + " readback=" + std::to_string(after.x) + "," + std::to_string(after.y) + "," + std::to_string(after.z));
        return 1;
    } catch (const std::exception& e) {
        Log(c, CABBIRD_CORE_LOG_LEVEL_V1_WARNING, std::string("ksa-tp error: ") + e.what());
        return -1;
    }
}

// 星结卡库存（BagManager.getItemNumByItemId），与 RouteCapture 的 CardCount 同一读取方式。
std::int32_t CaptureCardCount(native::Runtime& r, std::uint32_t card) {
    if (!card || card > static_cast<std::uint32_t>(INT32_MAX)) return 0;
    auto* bag = r.Invoke(r.Method(native::kCaptureWorld, "get_BagMgr", "Azur.Gameplay.PlayerModule.BagManager", {}, true));
    if (!bag) return 0;
    auto id = static_cast<std::int32_t>(card);
    return r.Value<std::int32_t>(r.Invoke(r.Method(r.Api().v1.il2cpp_object_get_class(bag),
        "getItemNumByItemId", "System.Int32", {"System.Int32"}), bag, {&id}));
}

std::set<std::uint32_t> AllowedCaptureCards(const Settings& s) {
    std::set<std::uint32_t> allowed;
    if (!s.ballList.empty()) {
        std::uint64_t value = 0;
        bool digits = false;
        for (const char ch : s.ballList) {
            if (ch >= '0' && ch <= '9') {
                value = value * 10 + static_cast<std::uint64_t>(ch - '0');
                if (value > 4294967295ull) value = 4294967295ull;
                digits = true;
            } else if (digits) {
                if (value > 0 && value <= INT32_MAX) allowed.insert(static_cast<std::uint32_t>(value));
                value = 0;
                digits = false;
            }
        }
        if (digits && value > 0 && value <= INT32_MAX) allowed.insert(static_cast<std::uint32_t>(value));
    } else {
        for (std::size_t i = 0; i < kCaptureCardIds.size(); ++i)
            if (s.allowedBalls & (1u << i)) allowed.insert(kCaptureCardIds[i]);
    }
    return allowed;
}

// 自动选卡：游戏当前选中的卡（在允许范围内且有库存）> 允许的卡里库存最多的；手动指定就用指定那张。
std::uint32_t PickCaptureBall(native::Runtime& r, const Settings& s) {
    const auto allowedCards = AllowedCaptureCards(s);
    const auto allowed = [&](std::uint32_t id) { return id && (allowedCards.empty() || allowedCards.contains(id)); };
    if (s.captureBall && allowed(s.captureBall) && CaptureCardCount(r, s.captureBall) > 0) return s.captureBall;
    auto* manager = native::CaptureManager(r);
    if (manager) {
        const auto current = r.Value<std::uint32_t>(r.Invoke(r.Method(native::kCaptureManager,
            "GetCurrentCatchBallId", "System.UInt32"), manager));
        if (allowed(current) && CaptureCardCount(r, current) > 0) return current;
    }
    std::uint32_t best = 0;
    int bestCount = 0;
    const auto consider = [&](std::uint32_t id) {
        if (!allowed(id)) return;
        const int count = CaptureCardCount(r, id);
        if (count > bestCount) { best = id; bestCount = count; }
    };
    for (const auto id : kCaptureCardIds) consider(id);
    for (const auto id : allowedCards) consider(id);
    return best;
}

void RefreshCaptureBallCounts(DisplaySnapshot& d, const CabbirdIl2CppApiV2& api) noexcept {
    d.captureBallCounts.fill(0);
    try {
        native::Runtime r(api);
        for (std::size_t i = 0; i < kCaptureCardIds.size(); ++i)
            d.captureBallCounts[i] = CaptureCardCount(r, kCaptureCardIds[i]);
    } catch (...) {}
}

bool AttemptCaptureNearby(Context& c, const CabbirdIl2CppApiV2& api) {
    if (c.capture && c.capture->Owned()) {
        Log(c, CABBIRD_CORE_LOG_LEVEL_V1_WARNING, "ksa-cap: a capture transaction is already active");
        return false;
    }
    const auto tsv = c.lua.DoString(api,
        "local m=rawget(_G,'KiboSkillAuto'); return m and m.get_catalog_tsv(4,'') or ''", "ksa_cap_missing_tsv");
    if (!tsv.ok) return false;
    std::set<std::int32_t> missing;
    for (const auto& line : SplitLines(tsv.value)) {
        const auto cols = SplitTabs(line);
        if (cols.size() < 8 || cols[7] != "1") continue;
        const auto pid = std::atoi(cols[1].c_str());
        if (pid > 0) missing.insert(pid);
    }
    if (missing.empty()) { Log(c, CABBIRD_CORE_LOG_LEVEL_V1_INFO, "ksa-cap: no capture candidates"); return false; }
    try {
        native::Runtime r(api);
        auto* list = r.Invoke(r.Method(native::kCaptureEntities, "GetAllMonsters",
            "System.Collections.Generic.List<Lens.Gameplay.Modules.BigWorld.EntityHandle>", {}, true), nullptr, {});
        if (!list) return false;
        auto* cls = r.Api().v1.il2cpp_object_get_class(list);
        const int count = r.Value<int>(r.Invoke(r.Method(cls, "get_Count", "System.Int32", {}), list, {}));
        std::optional<native::CaptureCreature> chosen;
        for (int i = 0; i < count && i < 100000; ++i) {
            auto* handle = r.Invoke(r.Method(cls, "get_Item", native::kCaptureHandle, {"System.Int32"}), list, {&i});
            auto creature = native::ReadCaptureCreature(r, handle);
            if (!creature || !creature->catchable || creature->hp <= 0) continue;
            if (!missing.contains(creature->petId)) continue;
            chosen = creature;
            break;
        }
        if (!chosen) { Log(c, CABBIRD_CORE_LOG_LEVEL_V1_INFO, "ksa-cap: no nearby catchable missing target"); return false; }
        auto capture = std::make_unique<native::NativeCapture>();
        const auto token = c.next_capture_token++;
        native::NativeCapture::Request req{};
        req.token = token;
        req.petId = chosen->petId;
        req.specialType = chosen->specialType;
        req.worldId = native::CaptureWorldId(r);
        req.entityId = chosen->entityId;
        req.uuid = chosen->uuid;
        req.position = {chosen->position.x, chosen->position.y, chosen->position.z};
        req.radius = 25;
        std::uint32_t captureBall = 0;
        {
            Settings settings;
            {
                std::scoped_lock lock(c.settings_mutex);
                settings = c.settings;
            }
            captureBall = PickCaptureBall(r, settings);
        }
        if (!captureBall) Log(c, CABBIRD_CORE_LOG_LEVEL_V1_WARNING, "ksa-cap: no allowed star-knot card with stock; using the card selected in game");
        req.ball = captureBall;
        req.waitSeconds = 12;
        req.requireCatchable = true;
        capture->Begin(r, req);
        c.capture = std::move(capture);
        c.capture_token = token;
        Log(c, CABBIRD_CORE_LOG_LEVEL_V1_INFO, "ksa-cap: begin token=" + std::to_string(token)
            + " pet=" + std::to_string(req.petId) + " entity=" + std::to_string(req.entityId)
            + " world=" + std::to_string(req.worldId) + " ball=" + std::to_string(req.ball));
        return true;
    } catch (const std::exception& e) {
        Log(c, CABBIRD_CORE_LOG_LEVEL_V1_WARNING, std::string("ksa-cap start error: ") + e.what());
        return false;
    }
}

void TryCaptureFollowup(Context& c, const CabbirdIl2CppApiV2& api) {
    const auto res = c.lua.DoString(api,
        "local m=rawget(_G,'KiboSkillAuto'); if not m then return 'missing' end; "
        "if not m.capture_followup then return 'no-hook' end; "
        "local ok,ret=pcall(m.capture_followup); return tostring(ok)..' '..tostring(ret)", "ksa_cap_followup");
    if (!res.ok) { Log(c, CABBIRD_CORE_LOG_LEVEL_V1_WARNING, std::string("ksa-cap-followup error: ") + res.error); return; }
    Log(c, CABBIRD_CORE_LOG_LEVEL_V1_INFO, "ksa-cap-followup: " + res.value);
}
void NotifyAutoCaptureDone(Context& c, const CabbirdIl2CppApiV2& api, const char* why) {
    c.captureAutoByAutoFill = false;
    const std::string src =
        std::string("local m=rawget(_G,'KiboSkillAuto'); if m and m.on_auto_capture_done then return tostring(m.on_auto_capture_done('") +
        why + "')) else return 'missing' end";
    const auto r = c.lua.DoString(api, src, "ksa_cap_autofill_done");
    if (!r.ok) Log(c, CABBIRD_CORE_LOG_LEVEL_V1_WARNING, "ksa-cap-autofill callback error: " + r.error);
}

void TickCaptureAuto(Context& c, const CabbirdIl2CppApiV2& api) {
    if (!c.captureAuto || c.capture) return;
    const auto now = std::chrono::steady_clock::now();
    if (now < c.captureAutoAt) return;
    c.captureAutoAt = now + std::chrono::milliseconds(700);
    const auto scan = c.lua.DoString(api, "local m=rawget(_G,'KiboSkillAuto'); if not m then return 'missing' end; local ok,ret=pcall(m.scan,true); return tostring(ok)..' '..tostring(ret)", "ksa_cap_auto_scan");
    if (!scan.ok) { Log(c, CABBIRD_CORE_LOG_LEVEL_V1_WARNING, std::string("ksa-cap-auto scan error: ") + scan.error); c.captureAuto = false; NotifyAutoCaptureDone(c, api, "scan-error"); return; }
    if (AttemptCaptureNearby(c, api)) { c.captureAutoMisses = 0; return; }
    ++c.captureAutoMisses;
    if (c.captureAutoMisses > 20) {
        Log(c, CABBIRD_CORE_LOG_LEVEL_V1_WARNING, "ksa-cap-auto: no target after 20 attempts, stopped");
        c.captureAuto = false;
        NotifyAutoCaptureDone(c, api, "no-target");
        TryCaptureFollowup(c, api);
        return;
    }
    const int tp = TeleportToMissingPoint(c, api);
    if (tp < 0 && c.captureAutoMisses > 3) {
        Log(c, CABBIRD_CORE_LOG_LEVEL_V1_WARNING, "ksa-cap-auto: teleport failed repeatedly, stopped");
        c.captureAuto = false;
        NotifyAutoCaptureDone(c, api, "tp-failed");
        TryCaptureFollowup(c, api);
        return;
    }
    if (tp > 0) { c.captureAutoAt = now + std::chrono::seconds(3); }
    else if (tp == 0) {
        Log(c, CABBIRD_CORE_LOG_LEVEL_V1_INFO, "ksa-cap-auto: no remaining missing spawn point in this world, stopped");
        c.captureAuto = false;
        NotifyAutoCaptureDone(c, api, "no-point");
        TryCaptureFollowup(c, api);
    }
}

struct UpdateArgs {
    Context* ctx;
    double dt;
};

CabbirdStatusV1 CABBIRD_CALL GameUpdateWork(void* raw, const CabbirdIl2CppApiV2* api) noexcept {
    auto& args = *static_cast<UpdateArgs*>(raw);
    auto& c = *args.ctx;
    try {
        if (!api || api->struct_size < sizeof(*api) || api->api_version != 2) {
            return Status(CABBIRD_STATUS_V1_UNAVAILABLE);
        }
        if (!c.running.load()) return Ok();

        if (c.capture) {
            try {
                native::Runtime cr(*api);
                c.capture->Tick(cr);
                const auto result = c.capture->Poll(cr, c.capture_token);
                if (result.Terminal()) {
                    Log(c, result.success ? CABBIRD_CORE_LOG_LEVEL_V1_INFO : CABBIRD_CORE_LOG_LEVEL_V1_WARNING,
                        "ksa-cap: terminal success=" + std::to_string(result.success ? 1 : 0)
                        + " stage=" + std::to_string(static_cast<int>(result.stage))
                        + " pet=" + std::to_string(result.target.petId)
                        + " guid=" + std::to_string(result.guid)
                        + " ball=" + std::to_string(result.ball)
                        + " error=" + result.error);
                    static_cast<void>(c.capture->Forget(cr, c.capture_token));
                    c.capture.reset();
                    c.capture_token = 0;
                    c.captureAutoAt = std::chrono::steady_clock::now() + std::chrono::seconds(1);
                    if (result.success) c.captureAutoMisses = 0;
                }
            } catch (const std::exception& e) {
                Log(c, CABBIRD_CORE_LOG_LEVEL_V1_WARNING, std::string("ksa-cap tick error: ") + e.what());
                c.capture.reset();
                c.capture_token = 0;
            }
        }
        TickCaptureAuto(c, *api);
        const double dt = std::clamp(args.dt, 0.0, 0.5);
        c.install_retry_timer -= dt;
        if (!c.lua_installed && c.install_retry_timer > 0.0) {
            return Ok();
        }
        c.lua_check_timer += dt;
        const bool verify_alive = !c.lua_installed || c.lua_check_timer >= 1.0;
        if (verify_alive) {
            c.lua_check_timer = 0.0;
        }
        if (!EnsureLuaInstalled(c, *api, false, verify_alive)) {
            c.install_retry_timer = 1.0;
            std::scoped_lock lock(c.display_mutex);
            c.display = c.game_disp;
            return Ok();
        }

        if (c.config_dirty.exchange(false)) {
            PushConfigToLua(c, *api);
            c.table_dirty.store(true);
        }

        std::vector<Action> actions;
        {
            std::scoped_lock lock(c.action_mutex);
            actions.swap(c.pending_actions);
        }

        bool force_refresh = false;
        bool force_tables = false;
        for (Action act : actions) {
            switch (act) {
                case Action::ReloadLua:
                    EnsureLuaInstalled(c, *api, true);
                    force_refresh = true;
                    force_tables = true;
                    break;
                case Action::Scan:
                    static_cast<void>(c.lua.DoString(*api,
                        "local m=rawget(_G,'KiboSkillAuto'); if m then m.scan(false) end; return 'ok'", "ksa_scan"));
                    force_refresh = true;
                    force_tables = true;
                    break;
                case Action::SearchDungeon: {
                    std::string kw;
                    {
                        std::scoped_lock lock(c.settings_mutex);
                        kw = c.settings.dungeonKeyword;
                    }
                    const std::string cmd =
                        "local m=rawget(_G,'KiboSkillAuto'); return m and m.search_dungeons(\"" +
                        EscapeLuaString(kw) + "\",true) or ''";
                    const auto res = c.lua.DoString(*api, cmd, "ksa_sd");
                    if (res.ok && !res.value.empty() && c.storage && c.storage->write_atomic) {
                        const auto wr = c.storage->write_atomic(
                            c.storage->user,
                            StringView(kDungeonDiagPath),
                            {reinterpret_cast<const std::uint8_t*>(res.value.data()), res.value.size()});
                        if (Succeeded(wr)) {
                            Log(c, CABBIRD_CORE_LOG_LEVEL_V1_INFO, "KiboSkillAuto: saved dungeon_scan.txt");
                        } else {
                            Log(c, CABBIRD_CORE_LOG_LEVEL_V1_WARNING, "KiboSkillAuto: failed to save dungeon_scan.txt");
                        }
                    }
                    force_refresh = true;
                    break;
                }
                case Action::Start: {
                    PushConfigToLua(c, *api);
                    auto res = c.lua.DoString(*api,
                        "local m=rawget(_G,'KiboSkillAuto'); return m and m.start() or 'missing'", "ksa_start");
                    if (res.ok && res.value == "missing") {
                        EnsureLuaInstalled(c, *api, true);
                        PushConfigToLua(c, *api);
                        res = c.lua.DoString(*api,
                            "local m=rawget(_G,'KiboSkillAuto'); return m and m.start() or 'missing'", "ksa_start_retry");
                    }
                    if (!res.ok) {
                        c.game_disp.lastError = "Start failed: " + res.error;
                        Log(c, CABBIRD_CORE_LOG_LEVEL_V1_WARNING, c.game_disp.lastError);
                    }
                    force_refresh = true;
                    force_tables = true;
                    break;
                }
                case Action::Stop:
                    static_cast<void>(c.lua.DoString(*api,
                        "local m=rawget(_G,'KiboSkillAuto'); return m and m.stop('Stopped by user') or 'missing'", "ksa_stop"));
                    force_refresh = true;
                    break;
                case Action::StepSwap:
                    PushConfigToLua(c, *api);
                    static_cast<void>(c.lua.DoString(*api,
                        "local m=rawget(_G,'KiboSkillAuto'); return m and m.step_swap_first() or 'missing'", "ksa_ss"));
                    force_refresh = true;
                    force_tables = true;
                    break;
                case Action::StepEnter:
                    PushConfigToLua(c, *api);
                    static_cast<void>(c.lua.DoString(*api,
                        "local m=rawget(_G,'KiboSkillAuto'); return m and m.step_enter() or 'missing'", "ksa_se"));
                    force_refresh = true;
                    break;
                case Action::StepCast:
                    PushConfigToLua(c, *api);
                    static_cast<void>(c.lua.DoString(*api,
                        "local m=rawget(_G,'KiboSkillAuto'); return m and m.step_cast() or 'missing'", "ksa_sc"));
                    force_refresh = true;
                    break;
                case Action::StepExit:
                    static_cast<void>(c.lua.DoString(*api,
                        "local m=rawget(_G,'KiboSkillAuto'); return m and m.step_exit() or 'missing'", "ksa_sx"));
                    force_refresh = true;
                    break;
                case Action::StepActivate:
                    PushConfigToLua(c, *api);
                    static_cast<void>(c.lua.DoString(*api,
                        "local m=rawget(_G,'KiboSkillAuto'); return m and m.step_abyss_activate() or 'missing'", "ksa_sa"));
                    force_refresh = true;
                    break;
                case Action::StepRetry:
                    PushConfigToLua(c, *api);
                    static_cast<void>(c.lua.DoString(*api,
                        "local m=rawget(_G,'KiboSkillAuto'); return m and m.step_abyss_retry() or 'missing'", "ksa_sr"));
                    force_refresh = true;
                    break;
                case Action::RefreshTables:
                    force_refresh = true;
                    force_tables = true;
                    break;
                default:
                    break;
            }
        }

        // Tick every frame when active; throttle Lua tick when idle to protect frame budget.
        bool should_tick = c.game_disp.running || force_refresh;
        if (!should_tick) {
            c.idle_tick_timer += dt;
            if (c.idle_tick_timer >= 0.45) {
                c.idle_tick_timer = 0.0;
                should_tick = true;
            }
        }
        if (should_tick) {
            char tbuf[128]{};
            std::snprintf(tbuf, sizeof(tbuf),
                          "local m=rawget(_G,'KiboSkillAuto'); return m and m.tick(%.4f) or 'missing'", dt);
            const auto tres = c.lua.DoString(*api, tbuf, "ksa_tick");
            if (tres.ok && tres.value == "missing") {
                c.lua_installed = false;
            }
        }

        c.refresh_timer += dt;
        const bool dirty_tbl = c.table_dirty.exchange(false);
        if (force_refresh || dirty_tbl || c.refresh_timer >= (c.game_disp.running ? 0.25 : 0.60)) {
            c.refresh_timer = 0.0;
            const bool do_tables = force_tables || dirty_tbl;
            RefreshDisplayFromLua(c, *api, do_tables);
            RefreshCaptureBallCounts(c.game_disp, *api);
            const bool want_auto_capture = c.game_disp.autoCaptureWanted;
            {
                std::scoped_lock lock(c.display_mutex);
                c.display = c.game_disp;
            }
            if (want_auto_capture && !c.captureAuto) {
                c.captureAuto = true;
                c.captureAutoByAutoFill = true;
                c.captureAutoMisses = 0;
                c.captureTriedPointIndices.clear();
                c.captureAutoAt = std::chrono::steady_clock::now();
                Log(c, CABBIRD_CORE_LOG_LEVEL_V1_INFO, "ksa-cap-auto: started by auto-fill");
            } else if (!want_auto_capture && c.captureAuto && c.captureAutoByAutoFill) {
                c.captureAuto = false;
                c.captureAutoByAutoFill = false;
                Log(c, CABBIRD_CORE_LOG_LEVEL_V1_INFO, "ksa-cap-auto: stopped (auto-fill request cleared)");
            }
        }
        return Ok();
    } catch (...) {
        return Status(CABBIRD_STATUS_V1_FAILED);
    }
}

CabbirdStatusV1 CABBIRD_CALL CleanupWork(void* raw, const CabbirdIl2CppApiV2* api) noexcept {
    auto& c = *static_cast<Context*>(raw);
    try {
        if (api && api->struct_size >= sizeof(*api) && api->api_version == 2 && c.lua_installed) {
            static_cast<void>(c.lua.DoString(*api,
                "local m=rawget(_G,'KiboSkillAuto'); if m then m.stop('Stopped on plugin unload') end; return 'ok'", "ksa_clean"));
        }
        if (c.captureAuto || c.capture) {
            try {
                if (c.capture && api && api->struct_size >= sizeof(*api) && api->api_version == 2) {
                    native::Runtime cr(*api);
                    if (c.capture->Owned()) static_cast<void>(c.capture->Stop(cr));
                }
            } catch (...) {}
            c.capture.reset();
            c.capture_token = 0;
            c.captureAuto = false;
        }
        c.lua.Reset();
        c.lua_installed = false;
        return Ok();
    } catch (...) {
        return Status(CABBIRD_STATUS_V1_FAILED);
    }
}

CabbirdStatusV1 CABBIRD_CALL Cleanup(void* raw) noexcept {
    try {
        auto& c = *static_cast<Context*>(raw);
        c.running.store(false);
        if (!c.il2cppV2 || !c.il2cppV2->with_runtime_v2) return Ok();
        return c.il2cppV2->with_runtime_v2(c.il2cppV2->user, CleanupWork, &c);
    } catch (...) {
        return Status(CABBIRD_STATUS_V1_FAILED);
    }
}

void CABBIRD_CALL Update(void* raw, double dt) noexcept {
    auto& c = *static_cast<Context*>(raw);
    if (!c.running.load() || !c.il2cppV2 || !c.il2cppV2->with_runtime_v2) return;
    UpdateArgs args{&c, dt};
    static_cast<void>(c.il2cppV2->with_runtime_v2(c.il2cppV2->user, GameUpdateWork, &args));
}

std::string EnterModeLabel(const Localizer& text, int mode) {
    switch (mode) {
        case 1: return text.Text("mode.multi", "MultiCampaign");
        case 2: return text.Text("mode.entrust", "EnterEntrust");
        case 3: return text.Text("mode.campaign", "CampaignCreate");
        default: return text.Text("mode.auto", "Auto");
    }
}

std::string ViewModeLabel(const Localizer& text, int mode) {
    switch (mode) {
        case 0: return text.Label("view.todo", "Todo", "vm0");
        case 1: return text.Label("view.missing", "Missing Idle", "vm1");
        case 2: return text.Label("view.done", "Done (50)", "vm2");
        case 4: return text.Label("view.no_house", "Not in Kibo House", "vm4");
        default: return text.Label("view.all", "All", "vm3");
    }
}

void CopyToBuf(char* dst, std::size_t cap, std::string_view src) noexcept {
    if (!dst || cap == 0) return;
    const std::size_t n = (std::min)(src.size(), cap - 1);
    std::memcpy(dst, src.data(), n);
    dst[n] = '\0';
}

void DrawControlTab(Context& c, const CabbirdUiServiceV1* ui, const DisplaySnapshot& d) {
    Settings cfg;
    {
        std::scoped_lock lock(c.settings_mutex);
        cfg = c.settings;
    }
    if (!c.ui_buffers_init) {
        CopyToBuf(c.dungeon_kw_buf.data(), c.dungeon_kw_buf.size(), cfg.dungeonKeyword);
        c.ui_buffers_init = true;
    }

    // Collapsible quick-start guide at the top of the first tab.
    {
        const std::string guide_btn = c.text.Label("guide.title", "Quick Start", "ksa_guide");
        bool toggled = false;
        if (ui->button_selected) {
            toggled = ui->button_selected(ui->user, StringView(guide_btn), 0, 0, c.show_guide ? 1 : 0, 1) != 0;
        } else {
            toggled = ui->button_enabled(ui->user, StringView(guide_btn), 0, 0, 1) != 0;
        }
        if (toggled) {
            c.show_guide = !c.show_guide;
        }
        if (c.show_guide) {
            ui->text_wrapped(ui->user, StringView(c.text.Text("guide.step1",
                "1. Click 'Scan Catalog & Kibo' to read unfinished active-skill tasks (< 50 casts) and idle Kibos")));
            ui->text_wrapped(ui->user, StringView(c.text.Text("guide.step2",
                "2. Choose a farming mode below: Daily Entrust Lv1 (earliest unlock, temporarily swaps overworld Kibos) or Abyss Suliu I (story unlock, independent formation, 1-click fast retry)")));
            ui->text_wrapped(ui->user, StringView(c.text.Text("guide.step3",
                "3. Click 'Start Auto': Daily mode loops swap -> enter -> cast 3 -> exit; Abyss mode loops enter -> activate -> cast 3 -> fast retry, quitting only to rotate batches")));
            ui->text_wrapped(ui->user, StringView(c.text.Text("guide.note",
                "Tip: Homestead working Kibos are excluded by default; duplicate species are allowed for faster runs; click 'Stop' anytime")));
        }
    }
    ui->separator(ui->user);

    const std::string lua_vm = d.luaStarted
        ? c.text.Text("status.ready", "Ready")
        : c.text.Text("status.not_started", "Not started");
    const std::string mod_state = d.luaInstalled
        ? c.text.Text("status.installed", "Installed")
        : c.text.Text("status.not_installed", "Not installed");
    const std::string scene_state = d.inAbyss
        ? c.text.Text("status.in_abyss", "Abyss")
        : (d.inDungeon
            ? c.text.Text("status.in_dungeon", "Dungeon")
            : c.text.Text("status.in_world", "Overworld"));
    const std::string detail = d.phaseDetail.empty()
        ? (d.luaStarted ? c.text.Text("status.idle", "Idle")
                        : c.text.Text("status.lua_not_started", "Game Lua VM not started"))
        : d.phaseDetail;
    const std::array<std::string_view, 5> status_args{lua_vm, mod_state, scene_state, d.phase, detail};
    ui->text_wrapped(ui->user, StringView(c.text.Format(
        "status.line1", "Lua VM: {0} | Module: {1} | Scene: {2} | Phase: {3} ({4})", status_args)));

    const std::string runs_s = std::to_string(d.runsCompleted);
    const std::string casts_s = std::to_string(d.castsConfirmed);
    const std::string stall_s = std::to_string(d.stallCount);
    const std::string stall_lim_s = std::to_string(cfg.stallLimit);
    const std::string batch_s = d.activeBatchDesc.empty()
        ? c.text.Text("status.none", "None")
        : d.activeBatchDesc;
    const std::array<std::string_view, 5> metric_args{runs_s, casts_s, stall_s, stall_lim_s, batch_s};
    ui->text_wrapped(ui->user, StringView(c.text.Format(
        "status.line2", "Runs: {0} | Casts: {1} | Stalls: {2}/{3} | Batch: {4}", metric_args)));

    if (!d.lastError.empty()) {
        const std::array<std::string_view, 1> err_args{d.lastError};
        ui->text_wrapped(ui->user, StringView(c.text.Format("status.error", "Error: {0}", err_args)));
    }

    ui->separator(ui->user);

    const int can_act = d.luaInstalled ? 1 : 0;
    if (ui->button_enabled(ui->user, StringView(c.text.Text("action.scan", "Scan Catalog & Kibo")), 0, 0, can_act)) {
        EnqueueAction(c, Action::Scan);
    }
    if (ui->same_line) ui->same_line(ui->user, 0.0f, 8.0f);
    if (!d.running) {
        if (ui->button_enabled(ui->user, StringView(c.text.Text("action.start", "Start Auto")), 0, 0, can_act)) {
            EnqueueAction(c, Action::Start);
        }
    } else {
        if (ui->button_enabled(ui->user, StringView(c.text.Text("action.stop", "Stop")), 0, 0, 1)) {
            EnqueueAction(c, Action::Stop);
        }
    }
    ui->separator(ui->user);

    bool changed = false;
    ui->text(ui->user, StringView(c.text.Text("farm.title", "Farming Mode:")));
    {
        const int mode_enabled = d.running ? 0 : 1;
        const std::string daily_lbl = c.text.Label("farm.daily", "Daily Entrust (Lv1)", "fm0");
        bool clicked0 = false;
        if (ui->button_selected) {
            clicked0 = ui->button_selected(ui->user, StringView(daily_lbl), 0, 0, cfg.farmMode == 0 ? 1 : 0, mode_enabled) != 0;
        } else {
            clicked0 = ui->button_enabled(ui->user, StringView(daily_lbl), 0, 0, mode_enabled) != 0;
        }
        if (clicked0 && cfg.farmMode != 0) {
            cfg.farmMode = 0;
            changed = true;
        }
        if (ui->same_line) ui->same_line(ui->user, 0.0f, 6.0f);
        const std::string abyss_lbl = c.text.Label("farm.abyss", "Abyss: Suliu I (Fast Retry)", "fm1");
        bool clicked1 = false;
        if (ui->button_selected) {
            clicked1 = ui->button_selected(ui->user, StringView(abyss_lbl), 0, 0, cfg.farmMode == 1 ? 1 : 0, mode_enabled) != 0;
        } else {
            clicked1 = ui->button_enabled(ui->user, StringView(abyss_lbl), 0, 0, mode_enabled) != 0;
        }
        if (clicked1 && cfg.farmMode != 1) {
            cfg.farmMode = 1;
            changed = true;
        }
    }

    if (cfg.farmMode == 0) {
        if (ui->input_text) {
            if (ui->input_text(ui->user, StringView(c.text.Text("cfg.dungeon_kw", "Target Dungeon Keyword")),
                               c.dungeon_kw_buf.data(), c.dungeon_kw_buf.size(), 0)) {
                cfg.dungeonKeyword = c.dungeon_kw_buf.data();
                changed = true;
            }
        }
        if (ui->input_uint32) {
            if (ui->input_uint32(ui->user, StringView(c.text.Text("cfg.dungeon_id", "Override dungeonId (0=Auto)")),
                                 &cfg.dungeonIdOverride, 1, 10)) {
                changed = true;
            }
        }

        const std::string did_s = std::to_string(d.resolvedDungeonId);
        const std::string dkind_s = d.resolvedDungeonKind.empty() ? "-" : d.resolvedDungeonKind;
        const std::string dname_s = d.resolvedDungeonName.empty()
            ? c.text.Text("status.not_searched", "(not searched)")
            : d.resolvedDungeonName;
        const std::string mode_s = EnterModeLabel(c.text, cfg.enterMode);
        const std::array<std::string_view, 4> dgn_args{did_s, dkind_s, dname_s, mode_s};
        ui->text_wrapped(ui->user, StringView(c.text.Format(
            "status.dungeon", "Resolved Dungeon: id={0} [{1}] {2} | Enter Mode: {3}", dgn_args)));

        for (int m = 0; m < 4; ++m) {
            if (m > 0 && ui->same_line) ui->same_line(ui->user, 0.0f, 6.0f);
            const std::string lbl = EnterModeLabel(c.text, m) + "##em" + std::to_string(m);
            bool clicked = false;
            if (ui->button_selected) {
                clicked = ui->button_selected(ui->user, StringView(lbl), 0, 0, cfg.enterMode == m ? 1 : 0, 1) != 0;
            } else {
                clicked = ui->button_enabled(ui->user, StringView(lbl), 0, 0, 1) != 0;
            }
            if (clicked && cfg.enterMode != m) {
                cfg.enterMode = m;
                changed = true;
            }
        }
    } else {
        const std::string unlock_s = d.abyssUnlocked
            ? c.text.Text("status.unlocked", "Unlocked")
            : c.text.Text("status.locked", "Locked (requires main story progress)");
        const std::array<std::string_view, 1> abyss_args{unlock_s};
        ui->text_wrapped(ui->user, StringView(c.text.Format(
            "status.abyss_info", "Abyss Stage: Suliu I (levelId=10001, dungeonId=34760) | Status: {0}", abyss_args)));
    }

    ui->separator(ui->user);

    if (ui->checkbox(ui->user, StringView(c.text.Text("cfg.exclude_working", "Exclude working/dispatched Kibos")),
                     &cfg.excludeWorking)) {
        changed = true;
    }
    if (ui->checkbox(ui->user, StringView(c.text.Text("cfg.auto_evolve", "Auto-evolve missing entries (default off)")),
                     &cfg.autoEvolve)) {
        changed = true;
    }
    if (ui->checkbox(ui->user, StringView(c.text.Text("cfg.auto_capture", "Auto-capture/teleport missing entries (default off)")),
                     &cfg.autoCapture)) {
        changed = true;
    }
    if (ui->slider_float) {
        if (cfg.farmMode == 0) {
            if (ui->slider_float(ui->user, StringView(c.text.Text("cfg.swap_delay", "Swap Delay (s)")),
                                 &cfg.swapDelay, 0.05f, 3.0f)) {
                changed = true;
            }
        }
        if (ui->slider_float(ui->user, StringView(c.text.Text("cfg.enter_wait", "Enter Ready Wait (s)")),
                             &cfg.enterWait, 0.10f, 5.0f)) {
            changed = true;
        }
        if (ui->slider_float(ui->user, StringView(c.text.Text("cfg.cast_delay", "Post-Cast Delay (s)")),
                             &cfg.castDelay, 0.02f, 2.0f)) {
            changed = true;
        }
        if (ui->slider_float(ui->user, StringView(c.text.Text("cfg.exit_wait", "Post-Exit Wait (s)")),
                             &cfg.exitWait, 0.20f, 5.0f)) {
            changed = true;
        }
    }
    if (ui->input_uint32) {
        if (ui->input_uint32(ui->user, StringView(c.text.Text("cfg.stall_limit", "Stall Stop Threshold (runs)")),
                             &cfg.stallLimit, 1, 1)) {
            cfg.stallLimit = std::clamp(cfg.stallLimit, 1u, 20u);
            changed = true;
        }
    }
    if (ui->checkbox(ui->user, StringView(c.text.Text("cfg.show_debug_tab", "Show Single-Step Test & Script Tab")),
                     &cfg.showDebugTab)) {
        changed = true;
    }

    if (changed) {
        {
            std::scoped_lock lock(c.settings_mutex);
            c.settings = cfg;
        }
        c.config_dirty.store(true);
        c.saves.Queue(SerializeSettings(cfg));
    }

    ui->separator(ui->user);
    ui->text(ui->user, StringView(c.text.Text("log.title", "Recent Logs:")));
    if (ui->begin_child && ui->end_child) {
        const int child_open = ui->begin_child(ui->user, StringView("##ksa_logs"), 0.0f, 160.0f, 0);
        auto end_child_guard = MakeScopeExit([ui]() noexcept { ui->end_child(ui->user); });
        if (child_open != 0) {
            const std::size_t start = d.logs.size() > 40 ? d.logs.size() - 40 : 0;
            for (std::size_t i = start; i < d.logs.size(); ++i) {
                ui->text_wrapped(ui->user, StringView(d.logs[i]));
            }
        }
    }
}

void DrawWorkflowTab(Context& c, const CabbirdUiServiceV1* ui, const DisplaySnapshot& d) {
    const std::string total_s = std::to_string(d.catalogTotal);
    const std::string done_s = std::to_string(d.doneCount);
    const std::string todo_s = std::to_string(d.todoCount);
    const std::string miss_s = std::to_string(d.missingCount);
    const std::string no_house_s = std::to_string(d.noHouseCount);
    const std::string batch_s = std::to_string(d.totalBatches);
    const std::string runs_s = std::to_string(d.totalRuns);
    const std::array<std::string_view, 7> cat_args{total_s, done_s, todo_s, miss_s, batch_s, runs_s, no_house_s};
    ui->text_wrapped(ui->user, StringView(c.text.Format(
        "wf.summary1", "Catalog: {0} | Done(50): {1} | Todo: {2} | Missing Idle: {3} | No House: {6} | Plan: {4} batches / {5} runs",
        cat_args)));

    const std::string pets_s = std::to_string(d.totalPets);
    const std::string idle_s = std::to_string(d.idlePets);
    const std::string work_s = std::to_string(d.workingPets);
    const std::array<std::string_view, 3> pet_args{pets_s, idle_s, work_s};
    ui->text_wrapped(ui->user, StringView(c.text.Format(
        "wf.summary2", "Cottage Storage: Total {0} | Idle {1} | Working {2}", pet_args)));
    {
        const std::string eggFill = std::to_string(d.eggCanFillCount),
            eggReady = std::to_string(d.eggReadyCount),
            evoFill = std::to_string(d.evoCanFillCount), noPath = std::to_string(d.noPathCount),
            eggOnly = std::to_string(d.eggOnlyCount);
        const std::array<std::string_view, 5> acqArgs{eggFill, evoFill, noPath, eggReady, eggOnly};
        ui->text_wrapped(ui->user, StringView(c.text.Format("wf.acq_summary",
            "Missing species: egg {0} (ready {3}) | evolvable {1} | hatch-only listed {4} | capturable {2}", acqArgs)));
    }
    if (d.giftOnlyCount > 0) {
        const std::string giftCount = std::to_string(d.giftOnlyCount);
        const std::string_view giftArgs[]{giftCount};
        ui->text_wrapped(ui->user, StringView(c.text.Format("wf.gift_only_summary",
            "Affinity/story gift Kibos (codex A/B suffix; missing {0})", giftArgs)));
    }
    if (d.specialBossCount > 0) {
        const std::string bossCount = std::to_string(d.specialBossCount);
        const std::string_view bossArgs[]{bossCount};
        ui->text_wrapped(ui->user, StringView(c.text.Format("wf.special_boss_summary",
            "Special boss Kibos (weekly star-bond once; missing {0})", bossArgs)));
    }
    if (d.periodicBossCount > 0) {
        const std::string periodicCount = std::to_string(d.periodicBossCount);
        const std::string_view periodicArgs[]{periodicCount};
        ui->text_wrapped(ui->user, StringView(c.text.Format("wf.periodic_boss_summary",
            "Periodic boss Kibos (refresh every Monday/Thursday; missing {0})", periodicArgs)));
    }


    if (ui->button_enabled(ui->user, StringView(c.text.Label("wf.refresh", "Refresh Plan & Lists", "wf_ref")),
                           0, 0, d.luaInstalled ? 1 : 0)) {
        EnqueueAction(c, Action::Scan);
    }

    ui->separator(ui->user);
    ui->text(ui->user, StringView(c.text.Text("wf.preview_title", "Workflow Preview (first 60 batches):")));
    if (ui->begin_table && ui->table_next_row && ui->table_next_column && ui->end_table) {
        if (ui->begin_table(ui->user, StringView("##ksa_wf_tbl"), 5, CABBIRD_UI_TABLE_V1_SIZING_STRETCH_PROP, 0.0f, 180.0f)) {
            auto end_table_guard = MakeScopeExit([ui]() noexcept { ui->end_table(ui->user); });
            ui->table_next_row(ui->user);
            if (ui->table_next_column(ui->user)) ui->text(ui->user, StringView(c.text.Text("col.batch", "Batch")));
            if (ui->table_next_column(ui->user)) ui->text(ui->user, StringView(c.text.Text("col.slot1", "Slot 1")));
            if (ui->table_next_column(ui->user)) ui->text(ui->user, StringView(c.text.Text("col.slot2", "Slot 2")));
            if (ui->table_next_column(ui->user)) ui->text(ui->user, StringView(c.text.Text("col.slot3", "Slot 3")));
            if (ui->table_next_column(ui->user)) ui->text(ui->user, StringView(c.text.Text("col.runs", "Runs")));

            for (const auto& r : d.workflow) {
                ui->table_next_row(ui->user);
                if (ui->table_next_column(ui->user)) ui->text(ui->user, StringView(r.batch));
                if (ui->table_next_column(ui->user)) ui->text(ui->user, StringView(r.slot1));
                if (ui->table_next_column(ui->user)) ui->text(ui->user, StringView(r.slot2));
                if (ui->table_next_column(ui->user)) ui->text(ui->user, StringView(r.slot3));
                if (ui->table_next_column(ui->user)) ui->text(ui->user, StringView(r.runs));
            }
        }
    }

    ui->separator(ui->user);

    int view = 0;
    {
        std::scoped_lock lock(c.view_mutex);
        view = c.viewMode;
    }
    bool view_changed = false;
    for (int i = 0; i < 5; ++i) {
        if (i > 0 && ui->same_line) ui->same_line(ui->user, 0.0f, 6.0f);
        const std::string lbl = ViewModeLabel(c.text, i);
        bool clicked = false;
        if (ui->button_selected) {
            clicked = ui->button_selected(ui->user, StringView(lbl), 0, 0, view == i ? 1 : 0, 1) != 0;
        } else {
            clicked = ui->button_enabled(ui->user, StringView(lbl), 0, 0, 1) != 0;
        }
        if (clicked && view != i) {
            view = i;
            view_changed = true;
        }
    }
    if (ui->input_text) {
        if (ui->input_text(ui->user, StringView(c.text.Text("wf.filter", "Filter by Name/ID")),
                           c.filter_kw_buf.data(), c.filter_kw_buf.size(), 0)) {
            view_changed = true;
        }
    }
    if (view_changed) {
        std::scoped_lock lock(c.view_mutex);
        c.viewMode = view;
        c.filterKw = c.filter_kw_buf.data();
        c.table_dirty.store(true);
    }

    if (ui->begin_table && ui->table_next_row && ui->table_next_column && ui->end_table) {
        if (ui->begin_table(ui->user, StringView("##ksa_cat_tbl"), 7, CABBIRD_UI_TABLE_V1_SIZING_STRETCH_PROP, 0.0f, 220.0f)) {
            auto end_table_guard = MakeScopeExit([ui]() noexcept { ui->end_table(ui->user); });
            ui->table_next_row(ui->user);
            if (ui->table_next_column(ui->user)) ui->text(ui->user, StringView(c.text.Text("col.kibo", "Kibo")));
            if (ui->table_next_column(ui->user)) ui->text(ui->user, StringView(c.text.Text("col.id", "ID")));
            if (ui->table_next_column(ui->user)) ui->text(ui->user, StringView(c.text.Text("col.progress", "Progress")));
            if (ui->table_next_column(ui->user)) ui->text(ui->user, StringView(c.text.Text("col.remaining", "Left")));
            if (ui->table_next_column(ui->user)) ui->text(ui->user, StringView(c.text.Text("col.idle", "Idle")));
            if (ui->table_next_column(ui->user)) ui->text(ui->user, StringView(c.text.Text("col.working", "Working")));
            if (ui->table_next_column(ui->user)) ui->text(ui->user, StringView(c.text.Text("col.acq", "Acquisition")));

            for (const auto& r : d.catalog) {
                ui->table_next_row(ui->user);
                if (ui->table_next_column(ui->user)) ui->text(ui->user, StringView(r.name));
                if (ui->table_next_column(ui->user)) ui->text(ui->user, StringView(r.petId));
                if (ui->table_next_column(ui->user)) ui->text(ui->user, StringView(r.progress));
                if (ui->table_next_column(ui->user)) ui->text(ui->user, StringView(r.remaining));
                if (ui->table_next_column(ui->user)) ui->text(ui->user, StringView(r.idle));
                if (ui->table_next_column(ui->user)) ui->text(ui->user, StringView(r.working));
                if (ui->table_next_column(ui->user)) {
                    // Lua returns a stable key; localize here (zh-CN / zh-TW / English fallback).
                    const std::string& k = r.acq;
                    if (k == "gift") ui->text(ui->user, StringView(c.text.Text("acq.gift", "Gift / story")));
                    else if (k == "special_boss") ui->text(ui->user, StringView(c.text.Text("acq.special_boss", "Special boss (weekly star knot x1; also hatchable)")));
                    else if (k == "periodic_boss") ui->text(ui->user, StringView(c.text.Text("acq.periodic_boss", "Periodic boss (refreshes Monday/Thursday; also hatchable)")));
                    else if (k == "evo") ui->text(ui->user, StringView(c.text.Text("acq.evo", "Evolvable")));
                    else if (k == "world_capture_egg") ui->text(ui->user, StringView(c.text.Text("acq.world_capture_egg", "Capturable, also hatchable")));
                    else if (k == "world_capture") ui->text(ui->user, StringView(c.text.Text("acq.world_capture", "Capturable")));
                    else if (k == "hatch_only") ui->text(ui->user, StringView(c.text.Text("acq.hatch_only", "Hatch only (manual hatch)")));
                    else if (k == "egg") ui->text(ui->user, StringView(c.text.Text("acq.egg", "Egg supply")));
                    else if (k == "no_path") ui->text(ui->user, StringView(c.text.Text("acq.no_path", "No known source")));
                    else ui->text(ui->user, StringView(k));
                }
            }
        }
    }
}

std::string BuildHatchHintRow(Context& c, const HatchHintRow& row) {
    std::string line;
    if (row.capturable) line += c.text.Text("hint.hatch_capturable_prefix", "[Capturable or hatchable] ");
    line += row.name;
    line += " \xE2\x86\x90 ";  // left arrow, same separator as before
    const std::string separator = c.text.Text("hint.list_sep", ", ");
    for (std::size_t i = 0; i < row.eggs.size(); ++i) {
        const auto& egg = row.eggs[i];
        if (i > 0) line += separator;
        const std::string suffix = egg.exchange
            ? c.text.Text("hint.egg_exchange", ", via exchange")
            : std::string();
        if (egg.guaranteed) {
            const std::array<std::string_view, 2> args{egg.name, suffix};
            line += c.text.Format("hint.egg_guaranteed", "{0} (guaranteed{1})", args);
        } else {
            const std::string chance = std::to_string(egg.chance);
            const std::array<std::string_view, 3> args{egg.name, chance, suffix};
            line += c.text.Format("hint.egg_chance", "{0} ({1}%{2})", args);
        }
    }
    if (row.more > 0) {
        const std::string more = std::to_string(row.more);
        const std::array<std::string_view, 1> args{more};
        line += c.text.Format("hint.hatch_more", " ({0} candidate eggs in total)", args);
    }
    if (row.held > 0) {
        const std::string held = std::to_string(row.held);
        const std::array<std::string_view, 1> args{held};
        line += c.text.Format("hint.hatch_held", "; {0} candidate eggs in bag", args);
    }
    if (row.viaBase) line += c.text.Text("hint.hatch_via_base", " (hatch the base form, then evolve)");
    return line;
}

std::string BuildCompletionHints(Context& c, const CompletionReport& report) {
    if (report.kind == "all_done") {
        return c.text.Text("hint.all_done",
            "Auto-run complete: all Kibo catalog active-skill tasks are done, nothing left to do");
    }
    if (report.kind != "todo") return {};
    std::string out;
    {
        const std::string missing = std::to_string(report.missing);
        const std::array<std::string_view, 1> args{missing};
        out = c.text.Format("hint.remaining",
            "Auto-run complete: {0} kinds of no-cottage catalogue entries are still unfinished", args);
    }
    if (!report.giftNames.empty()) {
        out += "\n\n";
        out += c.text.Text("hint.gift_title", "Affinity / story tasks");
        out += "\n";
        const std::string separator = c.text.Text("hint.list_sep", ", ");
        for (std::size_t i = 0; i < report.giftNames.size(); ++i) {
            if (i > 0) out += separator;
            out += report.giftNames[i];
        }
    }
    if (!report.hatch.empty()) {
        out += "\n\n";
        out += c.text.Text("hint.hatch_title",
            "Hatchable from eggs (capture or evolve first when possible)");
        for (const auto& row : report.hatch) {
            out += "\n";
            out += BuildHatchHintRow(c, row);
        }
    }
    return out;
}

void DrawLogTab(Context& c, const CabbirdUiServiceV1* ui, const DisplaySnapshot& d) {
    ui->text(ui->user, StringView(c.text.Text("log.completion_title", "Auto-run completion to-do:")));
    const std::string completion_hints = BuildCompletionHints(c, d.completion);
    if (completion_hints.empty()) {
        ui->text_wrapped(ui->user, StringView(c.text.Text("log.completion_empty",
            "Nothing yet. After Start Auto ends, this page lists unfinished Kibos and their affinity/story or egg paths.")));
    } else {
        ui->text_wrapped(ui->user, StringView(completion_hints));
    }

    ui->separator(ui->user);
    ui->text(ui->user, StringView(c.text.Text("log.title", "Recent Logs:")));
    if (ui->begin_child && ui->end_child) {
        const int child_open = ui->begin_child(ui->user, StringView("##ksa_logs_page"), 0.0f, 260.0f, 0);
        auto end_child_guard = MakeScopeExit([ui]() noexcept { ui->end_child(ui->user); });
        if (child_open != 0) {
            const std::size_t start = d.logs.size() > 200 ? d.logs.size() - 200 : 0;
            for (std::size_t i = start; i < d.logs.size(); ++i) {
                ui->text_wrapped(ui->user, StringView(d.logs[i]));
            }
        }
    }
}

void DrawDebugTab(Context& c, const CabbirdUiServiceV1* ui, const DisplaySnapshot& d) {
    const int can_act = d.luaInstalled ? 1 : 0;
    const int can_step = (d.luaInstalled && !d.running) ? 1 : 0;
    int farm_mode = 0;
    {
        std::scoped_lock lock(c.settings_mutex);
        farm_mode = c.settings.farmMode;
    }

    if (farm_mode == 0) {
        if (ui->button_enabled(ui->user, StringView(c.text.Text("action.search_dungeon", "Search & Export Dungeon Report")), 0, 0, can_act)) {
            EnqueueAction(c, Action::SearchDungeon);
        }
        if (ui->same_line) ui->same_line(ui->user, 0.0f, 8.0f);
    }
    if (ui->button_enabled(ui->user, StringView(c.text.Text("action.reload_lua", "Reload Lua Script")), 0, 0, d.luaStarted ? 1 : 0)) {
        EnqueueAction(c, Action::ReloadLua);
    }

    ui->separator(ui->user);

    if (farm_mode == 0) {
        if (ui->button_enabled(ui->user, StringView(c.text.Text("action.step_swap", "Step: Swap First Batch")), 0, 0, can_step)) {
            EnqueueAction(c, Action::StepSwap);
        }
        if (ui->same_line) ui->same_line(ui->user, 0.0f, 8.0f);
        if (ui->button_enabled(ui->user, StringView(c.text.Text("action.step_enter", "Step: Enter Dungeon")), 0, 0, can_step)) {
            EnqueueAction(c, Action::StepEnter);
        }

        if (ui->button_enabled(ui->user, StringView(c.text.Text("action.step_cast", "Step: Cast 3 Kibo Skills")), 0, 0, can_step)) {
            EnqueueAction(c, Action::StepCast);
        }
        if (ui->same_line) ui->same_line(ui->user, 0.0f, 8.0f);
        if (ui->button_enabled(ui->user, StringView(c.text.Text("action.step_exit", "Step: Exit Dungeon")), 0, 0, can_step)) {
            EnqueueAction(c, Action::StepExit);
        }
    } else {
        if (ui->button_enabled(ui->user, StringView(c.text.Text("action.step_abyss_enter", "Step: Enter Abyss")), 0, 0, can_step)) {
            EnqueueAction(c, Action::StepEnter);
        }
        if (ui->same_line) ui->same_line(ui->user, 0.0f, 8.0f);
        if (ui->button_enabled(ui->user, StringView(c.text.Text("action.step_abyss_activate", "Step: Activate Combat")), 0, 0, can_step)) {
            EnqueueAction(c, Action::StepActivate);
        }

        if (ui->button_enabled(ui->user, StringView(c.text.Text("action.step_cast", "Step: Cast 3 Kibo Skills")), 0, 0, can_step)) {
            EnqueueAction(c, Action::StepCast);
        }
        if (ui->same_line) ui->same_line(ui->user, 0.0f, 8.0f);
        if (ui->button_enabled(ui->user, StringView(c.text.Text("action.step_abyss_retry", "Step: Retry Abyss")), 0, 0, can_step)) {
            EnqueueAction(c, Action::StepRetry);
        }

        if (ui->button_enabled(ui->user, StringView(c.text.Text("action.step_abyss_exit", "Step: Exit Abyss")), 0, 0, can_step)) {
            EnqueueAction(c, Action::StepExit);
        }
    }

    ui->separator(ui->user);
    const std::string src_label = d.luaUsingOverride
        ? c.text.Text("script.src_override", "External override (override.lua)")
        : c.text.Text("script.src_builtin", "Embedded script (kibo_skill_auto.lua)");
    const std::array<std::string_view, 1> src_args{src_label};
    ui->text_wrapped(ui->user, StringView(c.text.Format("script.source", "Script Source: {0}", src_args)));
    ui->text_wrapped(ui->user, StringView(c.text.Text(
        "script.override_hint", "Override path (plugin storage): override.lua")));
    const std::string diag_s = d.dungeonDiag.empty()
        ? c.text.Text("status.not_searched", "(not searched)")
        : d.dungeonDiag;
    const std::array<std::string_view, 1> diag_args{diag_s};
    ui->text_wrapped(ui->user, StringView(c.text.Format("script.dungeon_diag", "Dungeon Scan: {0}", diag_args)));
    ui->text_wrapped(ui->user, StringView(c.text.Text(
        "script.export_hint", "Exported report (plugin storage): dungeon_scan.txt")));
}

void DrawCardsTab(Context& c, const CabbirdUiServiceV1* ui, const DisplaySnapshot& d) {
    Settings cfg;
    {
        std::scoped_lock lock(c.settings_mutex);
        cfg = c.settings;
    }
    bool changed = false;
    const auto pick = [&](std::uint32_t id) {
        if (cfg.captureBall != id) { cfg.captureBall = id; changed = true; }
    };
    if (!c.ball_list_init) { CopyToBuf(c.ball_list_buf.data(), c.ball_list_buf.size(), cfg.ballList); c.ball_list_init = true; }
    ui->text_wrapped(ui->user, StringView(c.text.Text("cfg.capture_ball_hint",
        "Automatic picks the card selected in game if it is allowed and in stock, otherwise the allowed card with the most stock. A manual card ID or a clicked card always uses that card.")));
    ui->separator(ui->user);
    ui->text(ui->user, StringView(c.text.Text("set.ball", "Card to use")));
    {
        const std::string label = c.text.Text("set.ball_auto", "Automatic") + "##ksa-cards-auto";
        bool clicked = false;
        if (ui->button_selected) clicked = ui->button_selected(ui->user, StringView(label), 0, 0, cfg.captureBall == 0 ? 1 : 0, 1) != 0;
        else if (ui->button_enabled) clicked = ui->button_enabled(ui->user, StringView(label), 0, 0, 1) != 0;
        if (clicked) pick(0);
    }
    if (ui->input_uint32) {
        const auto before = cfg.captureBall;
        if (ui->input_uint32(ui->user, StringView(c.text.Text("set.ball_id", "Manual star-knot card ID (0 = automatic)")),
                             &cfg.captureBall, 1, 10)) {
            cfg.captureBall = std::min<std::uint32_t>(cfg.captureBall, 99999999u);
            if (cfg.captureBall != before) changed = true;
        }
    }
    if (ui->begin_table && ui->table_next_row && ui->table_next_column && ui->end_table) {
        if (ui->begin_table(ui->user, StringView("##ksa_card_choices"), 3, 0, 0, 0)) {
            for (std::size_t i = 0; i < kCaptureCardIds.size(); ++i) {
                if (i % 3 == 0) ui->table_next_row(ui->user);
                ui->table_next_column(ui->user);
                if (c.textures && c.cardTextures[i].id)
                    static_cast<void>(c.textures->draw(c.textures->user, c.cardTextures[i], 64, 64, 0xffffffffu));
                const std::string key = "card." + std::to_string(kCaptureCardIds[i]);
                const std::string name = c.text.Text(key.c_str(), kCaptureCardNamesEn[i]);
                const std::string label = name + " x" + std::to_string(d.captureBallCounts[i]) + "##ksa-cards-" + std::to_string(kCaptureCardIds[i]);
                bool clicked = false;
                if (ui->button_selected) clicked = ui->button_selected(ui->user, StringView(label), 0, 0, cfg.captureBall == kCaptureCardIds[i] ? 1 : 0, 1) != 0;
                else if (ui->button_enabled) clicked = ui->button_enabled(ui->user, StringView(label), 0, 0, 1) != 0;
                if (clicked) pick(kCaptureCardIds[i]);
            }
            ui->end_table(ui->user);
        }
    }
    ui->separator(ui->user);
    ui->text(ui->user, StringView(c.text.Text("set.allowed", "Allowed for automatic card choice (none ticked = all allowed)")));
    if (ui->input_text) {
        if (ui->input_text(ui->user, StringView(c.text.Text("set.ball_list", "Allowed star-knot card IDs (empty uses the checkboxes)")),
                           c.ball_list_buf.data(), c.ball_list_buf.size(), 0)) {
            cfg.ballList = c.ball_list_buf.data();
            changed = true;
        }
    }
    for (std::size_t i = 0; i < kCaptureCardIds.size(); ++i) {
        if (i % 3 != 0 && ui->same_line) ui->same_line(ui->user, 0.0f, 8.0f);
        int on = (cfg.allowedBalls >> i) & 1u;
        const std::string key = "card." + std::to_string(kCaptureCardIds[i]);
        const std::string label = c.text.Text(key.c_str(), kCaptureCardNamesEn[i]) + "##ksa-allow-" + std::to_string(kCaptureCardIds[i]);
        if (ui->checkbox(ui->user, StringView(label), &on)) {
            cfg.allowedBalls = on ? (cfg.allowedBalls | (1u << i)) : (cfg.allowedBalls & ~(1u << i));
            changed = true;
        }
    }
    if (changed) {
        {
            std::scoped_lock lock(c.settings_mutex);
            c.settings = cfg;
        }
        c.config_dirty.store(true);
        c.saves.Queue(SerializeSettings(cfg));
    }
}

void CABBIRD_CALL Draw(void* raw, const CabbirdUiServiceV1* ui) noexcept {
    auto& c = *static_cast<Context*>(raw);
    try {
        if (!ui || ui->struct_size < sizeof(*ui) || !c.windows || !c.window.id) return;
        CabbirdWindowStateV1 wst{sizeof(wst)};
        if (!Succeeded(c.windows->state(c.windows->user, c.window, &wst)) || wst.open == 0) return;

        int visible = 0;
        if (!Succeeded(c.windows->begin(c.windows->user, c.window, 0, &visible))) return;
        auto end_win_guard = MakeScopeExit([&c]() noexcept { c.windows->end(c.windows->user, c.window); });
        if (visible != 0) {
            DisplaySnapshot d;
            {
                std::scoped_lock lock(c.display_mutex);
                d = c.display;
            }
            int show_debug = 0;
            {
                std::scoped_lock lock(c.settings_mutex);
                show_debug = c.settings.showDebugTab;
            }

            if (ui->begin_tab_bar && ui->begin_tab_item && ui->end_tab_item && ui->end_tab_bar) {
                if (ui->begin_tab_bar(ui->user, StringView("##ksa_tabs"), 0)) {
                    auto end_bar_guard = MakeScopeExit([ui]() noexcept { ui->end_tab_bar(ui->user); });
                    if (ui->begin_tab_item(ui->user, StringView(c.text.Text("tab.control", "Overview & Control")), nullptr, 0, 1)) {
                        auto end_item_guard = MakeScopeExit([ui]() noexcept { ui->end_tab_item(ui->user); });
                        DrawControlTab(c, ui, d);
                    }
                    if (ui->begin_tab_item(ui->user, StringView(c.text.Text("tab.workflow", "Catalog & Workflow")), nullptr, 0, 1)) {
                        auto end_item_guard = MakeScopeExit([ui]() noexcept { ui->end_tab_item(ui->user); });
                        DrawWorkflowTab(c, ui, d);
                    }
                    if (ui->begin_tab_item(ui->user, StringView(c.text.Text("tab.cards", "Star-knot cards")), nullptr, 0, 1)) {
                        auto end_item_guard = MakeScopeExit([ui]() noexcept { ui->end_tab_item(ui->user); });
                        DrawCardsTab(c, ui, d);
                    }
                    if (ui->begin_tab_item(ui->user, StringView(c.text.Text("tab.log", "Logs & To-do")), nullptr, 0, 1)) {
                        auto end_item_guard = MakeScopeExit([ui]() noexcept { ui->end_tab_item(ui->user); });
                        DrawLogTab(c, ui, d);
                    }
                    if (show_debug != 0 &&
                        ui->begin_tab_item(ui->user, StringView(c.text.Text("tab.debug", "Step Test & Script")), nullptr, 0, 1)) {
                        auto end_item_guard = MakeScopeExit([ui]() noexcept { ui->end_tab_item(ui->user); });
                        DrawDebugTab(c, ui, d);
                    }
                }
            } else {
                DrawControlTab(c, ui, d);
            }
        }
    } catch (...) {}
}

CabbirdStatusV1 CABBIRD_CALL Load(const CabbirdHostApiV1* host, void** output) noexcept {
    if (!host || !output) return Status(CABBIRD_STATUS_V1_INVALID_ARGUMENT);
    *output = nullptr;
    try {
        auto c = std::make_unique<Context>(host);
        c->core = Host(host).Query<CabbirdCoreServiceV1>(CABBIRD_CORE_SERVICE_V1_ID).get();
        c->ui = Host(host).Query<CabbirdUiServiceV1>(CABBIRD_UI_SERVICE_V1_ID).get();
        {
            auto* textures = Host(host).Query<CabbirdTextureServiceV1>(CABBIRD_TEXTURE_SERVICE_V1_ID).get();
            if (textures && textures->request && textures->release && textures->state && textures->draw) c->textures = textures;
        }
        c->windows = Host(host).Query<CabbirdWindowServiceV1>(CABBIRD_WINDOW_SERVICE_V1_ID).get();
        c->config = Host(host).Query<CabbirdConfigServiceV1>(CABBIRD_CONFIG_SERVICE_V1_ID).get();
        c->json = Host(host).Query<CabbirdJsonServiceV1>(CABBIRD_JSON_SERVICE_V1_ID).get();
        c->storage = Host(host).Query<CabbirdStorageServiceV1>(CABBIRD_STORAGE_SERVICE_V1_ID).get();
        c->il2cpp = Host(host).Query<CabbirdIl2CppServiceV1>(CABBIRD_IL2CPP_SERVICE_V1_ID).get();
        c->il2cppV2 = Host(host).Query<CabbirdIl2CppServiceV2>(CABBIRD_IL2CPP_SERVICE_V2_ID,
                                                                 CABBIRD_IL2CPP_SERVICE_V2_VERSION).get();
        c->lifecycle = Host(host).Query<CabbirdGameLifecycleServiceV1>(
            CABBIRD_GAME_LIFECYCLE_SERVICE_V1_ID, CABBIRD_GAME_LIFECYCLE_SERVICE_V1_VERSION).get();

        if (!c->ui || !c->ui->checkbox || !c->ui->button_enabled || !c->ui->text || !c->ui->text_wrapped ||
            !c->ui->separator || !c->windows || !c->windows->register_window || !c->windows->release_window ||
            !c->windows->state || !c->windows->begin || !c->windows->end ||
            !c->config || !c->config->register_schema || !c->config->read || !c->config->write_atomic ||
            !c->json || !c->il2cpp || !c->il2cpp->release_handles ||
            !c->il2cppV2 || !c->il2cppV2->with_runtime_v2 ||
            !c->lifecycle || !c->lifecycle->register_stop_cleanup || !c->lifecycle->unregister_stop_cleanup) {
            return Status(CABBIRD_STATUS_V1_UNAVAILABLE);
        }

        CabbirdGenerationHandleV1 schema_handle{};
        const auto reg = c->config->register_schema(
            c->config->user, StringView(kConfigId), kConfigVersion,
            {reinterpret_cast<const std::uint8_t*>(kSchema), std::strlen(kSchema)}, &schema_handle);
        if (!Succeeded(reg)) return reg;

        std::size_t size = 0;
        std::uint32_t ver = 0;
        const auto probe = c->config->read(c->config->user, StringView(kConfigId), &ver, {}, &size);
        if ((Succeeded(probe) || probe.code == CABBIRD_STATUS_V1_BUFFER_TOO_SMALL) &&
            size > 0 && size <= 8192 && ver == kConfigVersion) {
            std::string raw(size, '\0');
            if (Succeeded(c->config->read(c->config->user, StringView(kConfigId), &ver,
                                          {reinterpret_cast<std::uint8_t*>(raw.data()), raw.size()}, &size)) &&
                ver == kConfigVersion && size <= raw.size()) {
                raw.resize(size);
                ParseSettings(c->json, raw, c->settings);
            }
        }
        c->saves.Bind(host, c->config, kConfigId, kConfigVersion);

        *output = c.release();
        return Ok();
    } catch (...) {
        return Status(CABBIRD_STATUS_V1_FAILED);
    }
}

CabbirdStatusV1 CABBIRD_CALL Start(void* raw) noexcept {
    try {
        auto& c = *static_cast<Context*>(raw);
        const auto title = c.text.Text("window.title", "Kibo Skill Auto");
        CabbirdWindowSpecV1 spec{sizeof(spec)};
        spec.id = StringView("kibo-skill-auto");
        spec.title = StringView(title);
        spec.initial_width = 640.0f;
        spec.initial_height = 560.0f;
        spec.minimum_width = 420.0f;
        spec.minimum_height = 360.0f;
        spec.maximum_width = 8192.0f;
        spec.maximum_height = 8192.0f;
        spec.default_open = 1;
        const auto win_res = c.windows->register_window(c.windows->user, &spec, &c.window);
        if (!Succeeded(win_res)) return win_res;

        if (c.textures) {
            for (std::size_t i = 0; i < kCaptureCardIds.size(); ++i) {
                const auto file = "assets/cards/" + std::to_string(kCaptureCardIds[i]) + ".png";
                CabbirdTextureRequestV1 texture{sizeof(texture)};
                texture.relative_path = StringView(file);
                texture.format = CABBIRD_TEXTURE_FORMAT_V1_AUTO;
                if (!Succeeded(c.textures->request(c.textures->user, &texture, &c.cardTextures[i]))) c.cardTextures[i] = {};
            }
        }

        const auto clean_res = c.lifecycle->register_stop_cleanup(c.lifecycle->user, Cleanup, &c, &c.cleanup);
        if (!Succeeded(clean_res)) {
            if (c.window.id && c.windows && c.windows->release_window) {
                static_cast<void>(c.windows->release_window(c.windows->user, c.window));
                c.window = {};
            }
            return clean_res;
        }

        c.running.store(true);
        return Ok();
    } catch (...) {
        return Status(CABBIRD_STATUS_V1_FAILED);
    }
}

CabbirdStatusV1 CABBIRD_CALL Stop(void* raw, std::uint32_t) noexcept {
    try {
        auto& c = *static_cast<Context*>(raw);
        c.running.store(false);
        if (c.cleanup.id && c.lifecycle && c.lifecycle->unregister_stop_cleanup) {
            static_cast<void>(c.lifecycle->unregister_stop_cleanup(c.lifecycle->user, c.cleanup));
            c.cleanup = {};
        }
        static_cast<void>(c.saves.Flush());
        if (c.textures) {
            for (auto& texture : c.cardTextures) {
                if (texture.id) static_cast<void>(c.textures->release(c.textures->user, texture));
                texture = {};
            }
        }
        if (c.window.id && c.windows && c.windows->release_window) {
            static_cast<void>(c.windows->release_window(c.windows->user, c.window));
            c.window = {};
        }
        return Ok();
    } catch (...) {
        return Status(CABBIRD_STATUS_V1_FAILED);
    }
}

void CABBIRD_CALL Unload(void* raw) noexcept {
    try {
        delete static_cast<Context*>(raw);
    } catch (...) {}
}

}  // namespace

CABBIRD_SDK_EXPORT CabbirdStatusV1 CABBIRD_CALL CabbirdPluginEntryV1(CabbirdPluginDescriptorV1* descriptor) {
    if (!descriptor || descriptor->struct_size < sizeof(*descriptor) ||
        descriptor->api_major != CABBIRD_PLUGIN_API_V1_MAJOR) {
        return Status(CABBIRD_STATUS_V1_INVALID_ARGUMENT);
    }
    *descriptor = {
        sizeof(*descriptor),
        CABBIRD_PLUGIN_API_V1_MAJOR,
        CABBIRD_PLUGIN_API_V1_MINOR,
        StringView(kPluginId),
        StringView(kPluginName),
        StringView(kPluginAuthor),
        StringView(kPluginVersion),
        Load,
        Start,
        Stop,
        Unload,
        Update,
        Draw,
    };
    return Ok();
}
