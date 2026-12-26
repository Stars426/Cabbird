#include "cabbird/sdk/il2cpp.hpp"
#include "cabbird/sdk/localization.hpp"
#include "cabbird/sdk/services/game_lifecycle.h"
#include "cabbird/sdk/services/unity_metadata.h"
#include "cabbird/sdk/services/ui_resources.h"
#include "cabbird/sdk/services/unity.h"
#include "cabbird/sdk/services/player_motion.h"
#include "cabbird/plugin_support/spatial.hpp"
#include "azur/teleport.hpp"
#include "map_scan.hpp"
#include "map_overlay.hpp"

#include <array>
#include <atomic>
#include <chrono>
#include <limits>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <utility>

namespace {
using namespace cabbird::sdk;
using special_kibo::ScanPhase;
using special_kibo::ScanSnapshot;
using Runtime = il2cpp::Context;
using Object = CabbirdIl2CppObjectV1;
using Method = CabbirdMethodInfoV1;
constexpr auto kManager = "Lens.Gameplay.Modules.Azur.WorldHud.SpecialMonsterHudManager";
constexpr auto kWorld = "Lens.Gameplay.Modules.Azur.AzurWorld";
// Metadata identities: no game addresses or field offsets are embedded here.
constexpr std::array kFields{"m_MainScreenOuterDistanceSqr", "m_MainScreenHudDistanceSqr"};
// Native ScreenUI is selected between the inner and outer squared thresholds.
// A negative inner threshold keeps even nearby targets in the screen-guide list.
constexpr std::array kDistances{std::numeric_limits<float>::max(), -1.0f};
// Kibo map.collisionMask (profiles/jp/unity-build-profiles.json: map.collisionMask = 2101249).
// RouteCapture / ExplorationTools / PlayerTeleport compatibility profiles carry the same value.
constexpr std::int32_t kMapCollisionMask = 0x201001;

CabbirdStatusV1 Status(std::uint32_t code) noexcept { return {code, 0, {}}; }
template<class T> const T* Query(const CabbirdHostApiV1* host, std::string_view id) {
    const auto result = Host(host).Query<T>(id);
    return result && result->struct_size >= sizeof(T) ? result.get() : nullptr;
}
// Window, hotkey and Game callbacks share only commands and value snapshots.
class ScanPanel {
    mutable std::mutex mutex_;
    ScanSnapshot state_{};
    bool stop_{};
public:
    void RequestScan() {
        std::scoped_lock lock(mutex_);
        if (!state_.Busy()) state_ = {ScanPhase::Queued};
    }
    void Stop() {
        std::scoped_lock lock(mutex_);
        if (state_.Busy()) stop_ = true;
    }
    ScanSnapshot Read() const {
        std::scoped_lock lock(mutex_);
        return state_;
    }
    bool TakeStop() {
        std::scoped_lock lock(mutex_);
        return std::exchange(stop_, false);
    }
    void Publish(ScanSnapshot next) {
        std::scoped_lock lock(mutex_);
        state_ = next;
        if (!state_.Busy()) stop_ = false;
    }
};

// Cabbird player-motion hold (same as RouteCapture): keeps the player at the
// landing point while the map teleport's terrain streaming completes.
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
    bool Active() const noexcept { return handle_.id != 0; }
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
            azur::Fail("No live player for the position hold");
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

struct Context {
    explicit Context(const CabbirdHostApiV1* host) : text(host) {}
    Localizer text;
    cabbird::plugins::ConfigStore config;
    std::atomic_bool automatic{true};
    std::atomic_bool mapTeleport{false};
    std::atomic_bool teleportClick{false};
    std::atomic_bool teleportBusy{false};
    bool teleportLeftDown{}; // Render input edge latch.
    ScanPanel panel;
    bool saveFailed{}; // Render only
    bool mapTeleportSaveFailed{}; // Render only
    std::unique_ptr<special_kibo::MapScan> scan;
    const CabbirdCoreServiceV1* core{};
    const CabbirdIl2CppServiceV2* il2cpp{};
    const CabbirdUnityMetadataServiceV1* metadata{};
    const CabbirdGameLifecycleServiceV1* lifecycle{};
    const CabbirdUiServiceV1* ui{};
    const CabbirdWindowServiceV1* windows{};
    const CabbirdInputServiceV1* input{};
    const CabbirdUnityPlayerServiceV1* player{};
    const CabbirdUnityPlayerMotionServiceV1* motion{};
    CabbirdGenerationHandleV1 cleanup{}, window{}, hotkey{};
    std::atomic_bool running{}, hotkeyBound{};
    std::uint32_t reported{}; // Game only, including the stop cleanup.
    const Method *getManager{}, *refresh{}, *tipsCount{};
    CabbirdFieldInfoV1* tipsTargets{};
    std::atomic<std::int32_t> targets{-1};
    CabbirdIl2CppClassV1* managerClass{};
    std::array<std::uint32_t, kFields.size()> offsets{};
    bool bound{};
    std::string bindingError, reportedBindingError, reportedCleanupError;
    special_kibo_map::OverlayState mapOverlay;
    azur::Mover mapMover;
    azur::GroundTeleporter mapGround;
    azur::MapCursor mapCursor;
    MotionHold mapHold;
    CabbirdIl2CppGCHandleV1 owner{};
    bool applied{};
    std::array<float, kFields.size()> original{};
    std::chrono::steady_clock::time_point nextUpdate{}, nextCount{}, nextBindAttempt{};
};

void LogBinding(Context& c) {
    if (c.bindingError == c.reportedBindingError && c.panel.Read().phase != ScanPhase::Queued) return;
    c.reportedBindingError = c.bindingError;
    const std::array<std::string_view, 1> args{c.bindingError};
    c.core->log(c.core->user, CABBIRD_CORE_LOG_LEVEL_V1_WARNING, StringView(c.text.Format(
        "log.binding", "Special Kibo marker metadata unavailable: {0}", args)));
}
std::string BindingFailure(std::string_view identity, CabbirdStatusV1 status) {
    auto detail = std::string(identity) + " code=" + std::to_string(status.code);
    if (status.message.data && status.message.size) detail += " " + std::string(status.message.data, status.message.size);
    return detail;
}
void LogApply(Context& c) {
    if (c.reported & 2U) return;
    c.reported |= 2U;
    c.core->log(c.core->user, CABBIRD_CORE_LOG_LEVEL_V1_WARNING, StringView(c.text.Text(
        "log.apply", "Special Kibo Markers: the native marker range could not be updated.")));
}
const Method* ResolveMethod(Context& c, const Runtime& runtime, const char* type,
                            const char* ns, const char* cls, const char* name,
                            const char* result, bool isStatic) {
    CabbirdUnityMethodRequestV1 request{sizeof(request)};
    request.method_kind = isStatic ? CABBIRD_UNITY_METHOD_V1_STATIC : CABBIRD_UNITY_METHOD_V1_INSTANCE;
    request.module_name = StringView("GameAssembly.dll");
    request.type_name = StringView(type);
    request.method_name = StringView(name);
    request.return_type = StringView(result);
    CabbirdUnityMethodResultV1 resolved{sizeof(resolved)};
    const auto status = c.metadata->resolve_method(c.metadata->user, &request, &resolved);
    const auto identity = std::string(type) + "." + name;
    if (!Succeeded(status)) { c.bindingError = BindingFailure(identity, status); return nullptr; }
    // The service admits a unique complete shape before the opaque runtime lookup.
    const auto* method = runtime.FindMethodBySignature(runtime.FindClassAnyImage(ns, cls), name, {});
    if (!method) c.bindingError = identity + ": runtime method lookup failed";
    return method;
}
bool Bind(Context& c, const Runtime& runtime) {
    if (c.bound) return true;
    for (std::size_t i{}; i < kFields.size(); ++i) {
        const CabbirdUnityFieldRequestV1 request{sizeof(request), sizeof(float),
            StringView(kManager), StringView(kFields[i]), StringView("System.Single")};
        CabbirdUnityFieldResultV1 result{sizeof(result)};
        const auto status = c.metadata->resolve_instance_field(c.metadata->user, &request, &result);
        if (!Succeeded(status)) { c.bindingError = BindingFailure(std::string(kManager) + "." + kFields[i], status); return false; }
        c.offsets[i] = result.offset;
    }
    c.getManager = ResolveMethod(c, runtime, kWorld, "Lens.Gameplay.Modules.Azur", "AzurWorld",
        "get_SpecialMonsterHudManager", kManager, true);
    if (!c.getManager) return false;
    c.refresh = ResolveMethod(c, runtime, kManager, "Lens.Gameplay.Modules.Azur.WorldHud", "SpecialMonsterHudManager",
        "UpdateMainScreenTips", "System.Void", false);
    if (!c.refresh) return false;
    c.managerClass = runtime.FindClassAnyImage("Lens.Gameplay.Modules.Azur.WorldHud", "SpecialMonsterHudManager");
    c.bound = c.getManager && c.refresh && c.managerClass;
    if (!c.managerClass) c.bindingError = std::string(kManager) + ": runtime class lookup failed";
    if (c.bound) { c.bindingError.clear(); c.reportedBindingError.clear(); }
    return c.bound;
}
// HUD count and window adapted from wuyaomin248-stack/SpecialKiboMarkers (c8906b3, AGPL-3.0-only).
std::int32_t TargetCount(Context& c, const Runtime& runtime, Object* manager) noexcept {
    try {
        if (!manager) return -1;
        const auto& api = runtime.Functions();
        if (!c.tipsTargets) {
            auto* field = runtime.FindField(c.managerClass, "m_MainScreenTipsTargets");
            if (!field || (api.il2cpp_field_get_flags(field) & 0x10U) ||
                runtime.TypeName(api.il2cpp_field_get_type(field)) !=
                    "System.Collections.Generic.Dictionary<System.Int32,Lens.Gameplay.Modules.Azur.WorldHud.SpecialMonsterHudManager.MainScreenTipsTarget>") return -1;
            c.tipsTargets = field;
        }
        Object* dictionary{};
        api.il2cpp_field_get_value(manager, c.tipsTargets, &dictionary);
        if (!dictionary) return -1;
        if (!c.tipsCount) {
            const auto* method = runtime.FindMethodBySignature(api.il2cpp_object_get_class(dictionary), "get_Count", {});
            std::uint32_t flags{};
            if (!method || runtime.TypeName(api.il2cpp_method_get_return_type(method)) != "System.Int32" ||
                (api.il2cpp_method_get_flags(method, &flags) & 0x10U)) return -1;
            c.tipsCount = method;
        }
        Object* result{};
        if (!runtime.Invoke(c.tipsCount, dictionary, nullptr, &result) || !result) return -1;
        const auto* value = static_cast<const std::int32_t*>(api.il2cpp_object_unbox(result));
        return value && *value >= 0 && *value <= 30000 ? *value : -1;
    } catch (...) { return -1; }
}
bool Read(Context& c, Object* object, std::uint32_t offset, float& value) {
    return Succeeded(c.core->read_memory(c.core->user, reinterpret_cast<std::uintptr_t>(object) + offset,
        {reinterpret_cast<std::uint8_t*>(&value), sizeof(value)}));
}
bool Write(Context& c, Object* object, std::uint32_t offset, const float& value) {
    return Succeeded(c.core->write_memory(c.core->user, reinterpret_cast<std::uintptr_t>(object) + offset,
        {reinterpret_cast<const std::uint8_t*>(&value), sizeof(value)}));
}
bool Refresh(Context& c, const Runtime& runtime, Object* manager) {
    Object* ignored{};
    // The native update walks every target, dispatching per-world-map enter/exit
    // events. ModuleScreenGuide owns one native icon per ID, not one selected icon.
    return runtime.Invoke(c.refresh, manager, nullptr, &ignored);
}
bool Restore(Context& c, const Runtime& runtime, Object* current) {
    if (!c.owner) return true;
    c.applied = false;
    const auto& api = runtime.Functions();
    auto* owner = api.il2cpp_gchandle_get_target(c.owner);
    if (owner) {
        bool restored = true;
        for (std::size_t i{}; i < kFields.size(); ++i)
            restored = Write(c, owner, c.offsets[i], c.original[i]) && restored;
        if (!restored) return false;
        // A replaced/disposed world's manager must not dispatch into its old UI.
        if (owner == current && !Refresh(c, runtime, owner)) return false;
    }
    api.il2cpp_gchandle_free(c.owner);
    c.owner = {};
    return true;
}
bool Apply(Context& c, const Runtime& runtime, Object* manager) {
    const auto& api = runtime.Functions();
    if (c.applied && c.owner && api.il2cpp_gchandle_get_target(c.owner) == manager) return true;
    if (!Restore(c, runtime, manager)) return false;
    if (!manager) return true; // The world is entering or leaving.
    if (!api.il2cpp_class_is_assignable_from(c.managerClass, api.il2cpp_object_get_class(manager))) return false;
    for (std::size_t i{}; i < kFields.size(); ++i)
        if (!Read(c, manager, c.offsets[i], c.original[i])) return false;
    c.owner = api.il2cpp_gchandle_new(manager, false);
    if (!c.owner) return false;
    // Capture ownership before the first write so a partial failure is restorable.
    for (std::size_t i{}; i < kFields.size(); ++i) {
        if (!Write(c, manager, c.offsets[i], kDistances[i])) {
            static_cast<void>(Restore(c, runtime, manager));
            return false;
        }
    }
    if (Refresh(c, runtime, manager)) { c.applied = true; return true; }
    static_cast<void>(Restore(c, runtime, manager));
    return false;
}
void UpdateScan(Context& c, const Runtime& runtime, Object* manager) {
    if (!manager) c.targets.store(-1);
    const bool automatic = c.automatic.load();
    const auto before = c.scan->Snapshot();
    const bool cancel = c.panel.TakeStop();
    if (cancel) {
        if (before.Busy()) {
            c.scan->Cancel(runtime);
            c.panel.Publish(c.scan->Snapshot());
        } else {
            c.panel.Publish({ScanPhase::Cancelled});
        }
        return;
    }
    if (before.phase == ScanPhase::CleanupPending) return;

    const bool manual = c.panel.Read().phase == ScanPhase::Queued;
    const auto now = std::chrono::steady_clock::now();
    if (manager && now >= c.nextCount) {
        c.targets.store(TargetCount(c, runtime, manager));
        c.nextCount = now + std::chrono::milliseconds(250);
    }
    c.scan->Tick(runtime, automatic, manual, manager != nullptr);
    if (manual && !manager) {
        c.panel.Publish({ScanPhase::RequestFailed});
        return;
    }
    const auto after = c.scan->Snapshot();
    if (manual || before.Busy() || after.Busy() || after.phase != before.phase || after.map != before.map)
        c.panel.Publish(after);
}
bool SnapshotKey(const CabbirdInputSnapshotV1& snapshot, unsigned key) noexcept {
    return key < 256 && (snapshot.keys[key / 8] & (1u << (key % 8))) != 0;
}
void PollMapTeleportInput(Context& c) noexcept {
    if (!c.mapTeleport.load()) { c.teleportLeftDown = false; return; }
    CabbirdInputSnapshotV1 snapshot{sizeof(snapshot)};
    if (!Succeeded(c.input->snapshot(c.input->user, &snapshot))) return;
    if ((snapshot.capture_flags & (CABBIRD_INPUT_CAPTURE_V1_MOUSE | CABBIRD_INPUT_CAPTURE_V1_KEYBOARD)) != 0) {
        c.teleportLeftDown = (snapshot.mouse_buttons & 1u) != 0;
        return;
    }
    const bool left = (snapshot.mouse_buttons & 1u) != 0;
    const bool clicked = left && !c.teleportLeftDown;
    c.teleportLeftDown = left;
    const bool alt = SnapshotKey(snapshot, VK_MENU) || SnapshotKey(snapshot, VK_LMENU) || SnapshotKey(snapshot, VK_RMENU);
    if (clicked && alt) c.teleportClick.store(true);
}
void LogMapTeleport(Context& c, std::string_view key, std::string_view fallback,
                    std::initializer_list<std::string_view> args = {}) noexcept {
    try {
        if (!c.core || !c.core->log) return;
        const std::string text = args.size()
            ? c.text.Format(key, fallback, std::span<const std::string_view>(args.begin(), args.size()))
            : c.text.Text(key, fallback);
        c.core->log(c.core->user, CABBIRD_CORE_LOG_LEVEL_V1_INFO, StringView(text));
    } catch (...) {}
}
void StopMapTeleport(Context& c, const Runtime& runtime) noexcept {
    try {
        if (c.mapGround.Active() || c.mapHold.Active() || c.teleportBusy.load()) {
            azur::Managed m(runtime);
            c.mapGround.Cancel(m, c.mapHold);
            c.mapHold.Release();
        }
    } catch (...) {}
    c.teleportBusy.store(false);
    c.teleportClick.store(false);
}
void TickMapTeleport(Context& c, const Runtime& runtime) noexcept {
    const bool enabled = c.running.load() && c.mapTeleport.load();
    const bool requested = c.teleportClick.exchange(false);
    if (!enabled && !c.teleportBusy.load() && !c.mapGround.Active()) return;
    try {
        azur::Managed m(runtime);
        if (!enabled) {
            if (c.mapGround.Active() || c.mapHold.Active() || c.teleportBusy.load()) {
                c.mapGround.Cancel(m, c.mapHold);
                c.mapHold.Release();
            }
            c.teleportBusy.store(false);
            return;
        }
        if (c.mapGround.Active()) {
            c.mapGround.Tick(m, c.mapMover, c.mapHold);
            c.mapHold.KeepSampled();
            if (!c.mapHold.Maintain()) {
                c.mapGround.Cancel(m, c.mapHold);
                c.teleportBusy.store(false);
                LogMapTeleport(c, "log.map-teleport-failed", "Big map teleport failed: {0}", {"Position hold lost"});
                return;
            }
            if (!c.mapGround.Active()) {
                c.teleportBusy.store(false);
                if (c.mapGround.Landed()) LogMapTeleport(c, "log.map-teleport-complete", "Big map teleport complete");
                else LogMapTeleport(c, "log.map-teleport-failed", "Big map teleport failed: {0}", {"No landing point found"});
            }
            return;
        }
        if (c.teleportBusy.load()) c.teleportBusy.store(false);
        if (!requested) return;
        if (!c.mapMover.Bound()) c.mapMover.Bind(m);
        if (!special_kibo_map::FindOpenBigMap(runtime)) return;
        if (!c.mapCursor.Bound()) c.mapCursor.Bind(m);
        azur::Vec3 destination{};
        float search{};
        c.mapCursor.Resolve(m, c.mapMover, true, destination, search);
        if (!c.mapGround.Bound()) c.mapGround.Bind(m, kMapCollisionMask);
        c.mapGround.Start(m, c.mapMover, c.mapHold, destination, false, search, 10.f);
        c.teleportBusy.store(true);
        const auto x = std::to_string(destination.x), y = std::to_string(destination.y), z = std::to_string(destination.z);
        const std::array<std::string_view, 3> args{x, y, z};
        const auto text = c.text.Format("log.map-teleport-start", "Big map teleport: heading to ({0}, {1}, {2})", args);
        c.core->log(c.core->user, CABBIRD_CORE_LOG_LEVEL_V1_INFO, StringView(text));
    } catch (const std::exception& error) {
        c.teleportBusy.store(false);
        LogMapTeleport(c, "log.map-teleport-failed", "Big map teleport failed: {0}", {error.what()});
    } catch (...) {
        c.teleportBusy.store(false);
        LogMapTeleport(c, "log.map-teleport-failed", "Big map teleport failed: {0}", {"unknown exception"});
    }
}
CabbirdStatusV1 CABBIRD_CALL GameWork(void* user, const CabbirdIl2CppApiV2* apiV2) noexcept {
    auto& c = *static_cast<Context*>(user);
    try {
        if (!apiV2 || apiV2->struct_size < sizeof(*apiV2) || apiV2->v1.api_version != 1)
            return Status(CABBIRD_STATUS_V1_UNAVAILABLE);
        const auto* api = &apiV2->v1;
        const Runtime runtime(*api);
        const bool running = c.running.load();
        if (!running) {
            StopMapTeleport(c, runtime);
            const auto scanStatus = c.scan->Cleanup(runtime);
            if (special_kibo_map::HasOverlay(c.mapOverlay))
                special_kibo_map::DestroyRoot(runtime, c.mapOverlay);
            Object* current{};
            // The captured owner can be restored even when the world getter is unavailable.
            if (c.owner && c.getManager && !runtime.Invoke(c.getManager, nullptr, nullptr, &current)) current = nullptr;
            const bool restored = Restore(c, runtime, current);
            if (!restored) return {CABBIRD_STATUS_V1_FAILED, 0, StringView("native marker range restore failed")};
            return scanStatus;
        }
        const auto now = std::chrono::steady_clock::now();
        if (!c.bound && (c.panel.Read().phase == ScanPhase::Queued || now >= c.nextBindAttempt)) {
            c.nextBindAttempt = now + std::chrono::seconds(2);
            if (!Bind(c, runtime)) LogBinding(c);
        }
        Object* manager{};
        const bool resolved = c.bound && runtime.Invoke(c.getManager, nullptr, nullptr, &manager);
        const bool ok = resolved && Apply(c, runtime, manager);
        if (c.bound && !ok) LogApply(c);
        UpdateScan(c, runtime, ok ? manager : nullptr);
        special_kibo_map::Update(runtime, apiV2, c.mapOverlay, c.core, &c.text);
        TickMapTeleport(c, runtime);
        return ok ? Ok() : Status(CABBIRD_STATUS_V1_FAILED);
    } catch (...) { return Status(CABBIRD_STATUS_V1_FAILED); }
}
CabbirdStatusV1 CABBIRD_CALL Cleanup(void* user) noexcept {
    try {
        auto& c = *static_cast<Context*>(user);
        c.running.store(false);
        if (!c.owner && (!c.scan || c.scan->Stopped()) && !c.teleportBusy.load() &&
            !special_kibo_map::HasOverlay(c.mapOverlay))
            return Ok();
        if (!c.il2cpp || !c.il2cpp->with_runtime_v2) return Status(CABBIRD_STATUS_V1_UNAVAILABLE);
        const auto status = c.il2cpp->with_runtime_v2(c.il2cpp->user, GameWork, &c);
        if (!Succeeded(status)) {
            const auto detail = BindingFailure("cleanup", status);
            if (detail != c.reportedCleanupError) {
                c.reportedCleanupError = detail;
                const std::array<std::string_view, 1> args{detail};
                c.core->log(c.core->user, CABBIRD_CORE_LOG_LEVEL_V1_WARNING, StringView(c.text.Format(
                    "log.restore", "Special Kibo cleanup failed: {0}", args)));
            }
        } else c.reportedCleanupError.clear();
        return status;
    } catch (...) { return Status(CABBIRD_STATUS_V1_FAILED); }
}
void CABBIRD_CALL Update(void* user, double) noexcept {
    try {
        auto& c = *static_cast<Context*>(user);
        const auto now = std::chrono::steady_clock::now();
        if (!c.running.load() || now < c.nextUpdate) return;
        c.nextUpdate = now + std::chrono::milliseconds(c.scan && c.scan->InProgress() ? 0 : (c.mapTeleport.load() ? 16 : 100));
        PollMapTeleportInput(c);
        if (!c.il2cpp || !c.il2cpp->with_runtime_v2 ||
            !Succeeded(c.il2cpp->with_runtime_v2(c.il2cpp->user, GameWork, &c))) {
            c.targets.store(-1);
            if (c.panel.Read().phase == ScanPhase::Queued) c.panel.Publish({ScanPhase::RequestFailed});
        }
    } catch (...) {}
}
void CABBIRD_CALL OnScan(void* user, CabbirdGenerationHandleV1, const CabbirdInputSnapshotV1*) noexcept {
    try {
        auto& c = *static_cast<Context*>(user);
        if (c.running.load()) c.panel.RequestScan();
    } catch (...) {}
}
void CABBIRD_CALL Draw(void* user, const CabbirdUiServiceV1*) noexcept {
    try {
        auto& c = *static_cast<Context*>(user);
        CabbirdWindowStateV1 state{sizeof(state)};
        if (!c.running.load() || !c.window.id ||
            !Succeeded(c.windows->state(c.windows->user, c.window, &state)) || !state.open) return;
        std::int32_t visible{};
        if (!Succeeded(c.windows->begin(c.windows->user, c.window, 0, &visible))) return;
        struct End { Context& c; ~End() { static_cast<void>(c.windows->end(c.windows->user, c.window)); } } end{c};
        if (!visible) return;
        const auto* ui = c.ui;
        int automatic = c.automatic.load() ? 1 : 0;
        if (ui->checkbox(ui->user, StringView(c.text.Text("option.auto", "Scan automatically on map entry")), &automatic)) {
            c.saveFailed = !c.config.Queue({{"autoScan", automatic != 0}, {"mapTeleport", c.mapTeleport.load()}});
            if (!c.saveFailed) c.automatic.store(automatic != 0);
        }
        int mapTeleport = c.mapTeleport.load() ? 1 : 0;
        if (ui->checkbox(ui->user, StringView(c.text.Text("option.map-teleport", "Big map click teleport (Alt + Left click)")), &mapTeleport)) {
            c.mapTeleportSaveFailed = !c.config.Queue({{"autoScan", automatic != 0}, {"mapTeleport", mapTeleport != 0}});
            if (!c.mapTeleportSaveFailed) {
                c.mapTeleport.store(mapTeleport != 0);
                if (!mapTeleport) c.teleportClick.store(false);
            }
        }
        if (c.saveFailed) ui->text_wrapped(ui->user, StringView(c.text.Text(
            "error.save", "Could not save the scan setting, try again")));
        if (c.mapTeleportSaveFailed) ui->text_wrapped(ui->user, StringView(c.text.Text(
            "error.save-map-teleport", "Could not save the big map teleport setting, try again")));
        const auto snapshot = c.panel.Read();
        const bool busy = snapshot.Busy();
        if (ui->button_enabled(ui->user, StringView(c.text.Text("action.scan", "Scan once (F9)")), 0, 0, !busy))
            c.panel.RequestScan();
        ui->same_line(ui->user, 0, -1);
        const auto stop = snapshot.phase == ScanPhase::CleanupPending
            ? c.text.Text("action.retry-cleanup", "Retry cleanup") : c.text.Text("action.stop", "Stop");
        if (ui->button_enabled(ui->user, StringView(stop), 0, 0, busy))
            c.panel.Stop();
        if (!c.hotkeyBound.load()) ui->text(ui->user, StringView(c.text.Text(
            "error.hotkey", "F9 unavailable, use Scan once")));
        const auto map = std::to_string(snapshot.map);
        const auto completed = std::to_string(snapshot.completed);
        const auto total = std::to_string(snapshot.total);
        const std::array<std::string_view, 3> args{map, completed, total};
        std::string message;
        switch (snapshot.phase) {
        case ScanPhase::Idle: break;
        case ScanPhase::Queued: message = c.text.Text("scan.queued", "Scan queued"); break;
        case ScanPhase::RequestFailed: message = c.text.Text("error.markers", "Wait for the map to load and scan again"); break;
        case ScanPhase::Preparing: message = c.text.Text("scan.preparing", "Preparing map areas"); break;
        case ScanPhase::Scanning: message = c.text.Format("scan.progress", "Map {0}: {1}/{2} areas", args); break;
        case ScanPhase::Suspended: message = c.text.Text("scan.suspended", "Character loading; scan paused"); break;
        case ScanPhase::Complete:
            message = c.text.Format("scan.complete", "Map {0}: {1}/{2} areas scanned", args);
            break;
        case ScanPhase::Partial: {
            const auto unresolved = std::to_string(snapshot.unresolved);
            const std::array<std::string_view, 4> partial{map, completed, total, unresolved};
            message = c.text.Format("scan.partial", "Map {0}: {1}/{2} areas scanned; {3} points have no coordinates", partial);
            break;
        }
        case ScanPhase::Cancelled:
            message = c.text.Text("scan.cancelled", "Scan stopped");
            if (snapshot.total) message += "  " + c.text.Format("scan.progress", "Map {0}: {1}/{2} areas", args);
            break;
        case ScanPhase::MapChanged: message = c.text.Text("scan.map-changed", "Map changed"); break;
        case ScanPhase::NoPoints:
            message = c.text.Text("error.no-points", "Map coordinates are unavailable"); break;
        case ScanPhase::ControlTimeout:
            message = c.text.Text("error.control", "Character control unavailable for 8s"); break;
        case ScanPhase::Failed:
            message = c.text.Text("scan.failed", "Map scan failed, check the log"); break;
        case ScanPhase::CleanupPending:
            message = c.text.Text("error.cleanup", "Cleanup incomplete, retry cleanup before scanning"); break;
        }
        if (!message.empty()) ui->text_wrapped(ui->user, StringView(message));
        const auto targets = c.targets.load();
        if (targets >= 0) {
            const auto count = std::to_string(targets);
            const std::array<std::string_view, 1> result{count};
            ui->text(ui->user, StringView(c.text.Format("scan.result", "Current native special targets: {0}", result)));
        }
        ui->text_wrapped(ui->user, StringView(c.text.Text("hint.map-sync",
            "After scanning in the world, the big map also shows these special Kibo markers")));
    } catch (...) {}
}
CabbirdStatusV1 LoadSettings(Context& c, const CabbirdHostApiV1* host) {
    const auto settings = c.config.Bind(host, "special-kibo-markers-settings", {
        {"type", "object"}, {"properties", {{"autoScan", {{"type", "boolean"}}}, {"mapTeleport", {{"type", "boolean"}}}}},
        {"required", {"autoScan"}}, {"additionalProperties", false}});
    if (!Succeeded(settings)) return settings;
    c.automatic.store(true);
    c.mapTeleport.store(false);
    try {
        if (const auto saved = c.config.Read()) {
            if (!saved->is_object()) throw std::runtime_error("settings root must be an object");
            if (const auto current = saved->find("autoScan"); current != saved->end()) {
                if (!current->is_boolean()) throw std::runtime_error("autoScan must be boolean");
                c.automatic.store(current->get<bool>());
            } else if (const auto legacy = saved->find("scanOnEnter"); legacy != saved->end()) {
                // Earlier releases used the same schema ID/version with an integer scanOnEnter.
                if (!legacy->is_number_integer()) throw std::runtime_error("scanOnEnter must be an integer");
                c.automatic.store(*legacy != 0);
            }
            if (const auto current = saved->find("mapTeleport"); current != saved->end()) {
                if (!current->is_boolean()) throw std::runtime_error("mapTeleport must be boolean");
                c.mapTeleport.store(current->get<bool>());
            }
            // Drop the temporary A/B selector while keeping the user's settings.
            if (saved->contains("riderSubject") &&
                !c.config.Queue({{"autoScan", c.automatic.load()}, {"mapTeleport", c.mapTeleport.load()}}))
                return Status(CABBIRD_STATUS_V1_FAILED);
        }
    } catch (...) {
        c.automatic.store(true);
        c.mapTeleport.store(false);
        if (c.core && c.core->log) c.core->log(c.core->user, CABBIRD_CORE_LOG_LEVEL_V1_WARNING, StringView(c.text.Text(
            "log.settings-invalid", "Invalid scan settings; automatic scanning defaults to enabled")));
    }
    return Ok();
}
void LogLoadFailure(Context& c, std::string_view stage, std::string_view detail) noexcept {
    try {
        if (!c.core || !c.core->log) return;
        const std::array args{stage, detail};
        c.core->log(c.core->user, CABBIRD_CORE_LOG_LEVEL_V1_ERROR, StringView(c.text.Format(
            "log.load-failed", "Special Kibo Markers load failed at {0}: {1}", args)));
    } catch (...) {}
}
CabbirdStatusV1 LoadFailure(Context& c, std::string_view stage, CabbirdStatusV1 status) {
    auto detail = "code=" + std::to_string(status.code);
    if (status.message.data && status.message.size) {
        detail += " ";
        detail.append(status.message.data, status.message.size);
    }
    LogLoadFailure(c, stage, detail);
    return status;
}
CabbirdStatusV1 CABBIRD_CALL Load(const CabbirdHostApiV1* host, void** output) noexcept {
    if (!host || !output) return Status(CABBIRD_STATUS_V1_INVALID_ARGUMENT);
    *output = nullptr;
    std::unique_ptr<Context> c;
    std::string_view stage = "context";
    try {
        c = std::make_unique<Context>(host);
        stage = "services";
        c->core = Query<CabbirdCoreServiceV1>(host, CABBIRD_CORE_SERVICE_V1_ID);
        const auto il2cpp = Host(host).Query<CabbirdIl2CppServiceV2>(
            CABBIRD_IL2CPP_SERVICE_V2_ID, CABBIRD_IL2CPP_SERVICE_V2_VERSION);
        c->il2cpp = il2cpp && il2cpp->struct_size >= sizeof(CabbirdIl2CppServiceV2) && il2cpp->with_runtime_v2
            ? il2cpp.get() : nullptr;
        c->metadata = Query<CabbirdUnityMetadataServiceV1>(host, CABBIRD_UNITY_METADATA_SERVICE_V1_ID);
        c->lifecycle = Query<CabbirdGameLifecycleServiceV1>(host, CABBIRD_GAME_LIFECYCLE_SERVICE_V1_ID);
        const auto ui = Host(host).Query<CabbirdUiServiceV1>(CABBIRD_UI_SERVICE_V1_ID);
        constexpr auto required_ui = offsetof(CabbirdUiServiceV1, text_wrapped)
            + sizeof(decltype(CabbirdUiServiceV1::text_wrapped));
        c->ui = ui && ui->struct_size >= required_ui ? ui.get() : nullptr;
        c->windows = Query<CabbirdWindowServiceV1>(host, CABBIRD_WINDOW_SERVICE_V1_ID);
        c->input = Query<CabbirdInputServiceV1>(host, CABBIRD_INPUT_SERVICE_V1_ID);
        c->player = Query<CabbirdUnityPlayerServiceV1>(host, CABBIRD_UNITY_PLAYER_SERVICE_V1_ID);
        c->motion = Query<CabbirdUnityPlayerMotionServiceV1>(host, CABBIRD_UNITY_PLAYER_MOTION_SERVICE_V1_ID);
        if (!c->core || !c->core->log || !c->core->read_memory || !c->core->write_memory ||
            !c->il2cpp || !c->il2cpp->with_runtime_v2 ||
            !c->metadata || !c->metadata->resolve_method || !c->metadata->resolve_instance_field ||
            !c->lifecycle || !c->lifecycle->register_stop_cleanup || !c->lifecycle->unregister_stop_cleanup ||
            !c->ui || !c->ui->text || !c->ui->text_wrapped || !c->ui->checkbox || !c->ui->button_enabled || !c->ui->same_line ||
            !c->windows || !c->windows->register_window || !c->windows->release_window ||
            !c->windows->state || !c->windows->begin || !c->windows->end ||
            !c->input || !c->input->snapshot || !c->input->register_hotkey || !c->input->release_hotkey ||
            !c->player || !c->player->snapshot || !c->motion || !c->motion->acquire || !c->motion->update ||
            !c->motion->release)
            return LoadFailure(*c, stage, Status(CABBIRD_STATUS_V1_UNAVAILABLE));
        c->mapHold.player = c->player;
        c->mapHold.motion = c->motion;
        stage = "configuration";
        const auto settings = LoadSettings(*c, host);
        if (!Succeeded(settings)) return LoadFailure(*c, stage, settings);
        stage = "map scanner";
        c->scan = std::make_unique<special_kibo::MapScan>(Host(host), c->text);
        stage = "stop cleanup registration";
        const auto status = c->lifecycle->register_stop_cleanup(c->lifecycle->user, Cleanup, c.get(), &c->cleanup);
        if (!Succeeded(status)) return LoadFailure(*c, stage, status);
        *output = c.release();
        return Ok();
    } catch (const std::exception& error) {
        if (c) LogLoadFailure(*c, stage, error.what());
        return Status(CABBIRD_STATUS_V1_FAILED);
    } catch (...) {
        if (c) LogLoadFailure(*c, stage, "unknown exception");
        return Status(CABBIRD_STATUS_V1_FAILED);
    }
}
CabbirdStatusV1 CABBIRD_CALL Start(void* user) noexcept {
    try {
        auto& c = *static_cast<Context*>(user);
        const auto title = c.text.Text("window.title", "Special Kibo Markers");
        CabbirdWindowSpecV1 window{sizeof(window)};
        window.id = StringView("special-kibo-markers.scan"); window.title = StringView(title);
        window.initial_width = 420; window.initial_height = 235;
        window.minimum_width = 240; window.minimum_height = 110;
        window.maximum_width = 8192; window.maximum_height = 8192; window.default_open = 1;
        const auto status = c.windows->register_window(c.windows->user, &window, &c.window);
        if (!Succeeded(status)) return status;
        CabbirdHotkeySpecV1 hotkey{sizeof(hotkey)};
        hotkey.id = StringView("special-kibo-markers.scan"); hotkey.virtual_key = VK_F9;
        c.hotkeyBound.store(Succeeded(c.input->register_hotkey(c.input->user, &hotkey, OnScan, &c, &c.hotkey)));
        if (!c.hotkeyBound.load()) c.core->log(c.core->user, CABBIRD_CORE_LOG_LEVEL_V1_WARNING, StringView(c.text.Text(
            "error.hotkey", "F9 unavailable, use Scan once")));
        c.running.store(true);
        return Ok();
    } catch (...) { return Status(CABBIRD_STATUS_V1_FAILED); }
}
CabbirdStatusV1 CABBIRD_CALL Stop(void* user, std::uint32_t) noexcept {
    try {
        auto& c = *static_cast<Context*>(user);
        c.running.store(false);
        const bool saved = c.config.Stop();
        // The host invokes Cleanup in Game before this Lifecycle callback.
        if (c.owner || (c.scan && !c.scan->Stopped()) || special_kibo_map::HasOverlay(c.mapOverlay))
            return Status(CABBIRD_STATUS_V1_FAILED);
        const auto status = c.lifecycle->unregister_stop_cleanup(c.lifecycle->user, c.cleanup);
        if (!Succeeded(status) && status.code != CABBIRD_STATUS_V1_NOT_FOUND) return status;
        c.cleanup = {};
        if (c.hotkey.id) {
            const auto released = c.input->release_hotkey(c.input->user, c.hotkey);
            if (!Succeeded(released) && released.code != CABBIRD_STATUS_V1_NOT_FOUND) return released;
            c.hotkey = {}; c.hotkeyBound.store(false);
        }
        if (c.window.id) {
            const auto released = c.windows->release_window(c.windows->user, c.window);
            if (!Succeeded(released) && released.code != CABBIRD_STATUS_V1_NOT_FOUND) return released;
            c.window = {};
        }
        return saved ? Ok() : Status(CABBIRD_STATUS_V1_FAILED);
    } catch (...) { return Status(CABBIRD_STATUS_V1_FAILED); }
}
void CABBIRD_CALL Unload(void* user) noexcept { try { delete static_cast<Context*>(user); } catch (...) {} }
} // namespace

CABBIRD_SDK_EXPORT CabbirdStatusV1 CABBIRD_CALL CabbirdPluginEntryV1(CabbirdPluginDescriptorV1* descriptor) {
    if (!descriptor || descriptor->struct_size < sizeof(*descriptor) || descriptor->api_major != CABBIRD_PLUGIN_API_V1_MAJOR)
        return Status(CABBIRD_STATUS_V1_INVALID_ARGUMENT);
    descriptor->id = StringView("cabbird.special-kibo-markers");
    descriptor->name = StringView("Special Kibo Markers");
    descriptor->author = StringView("Cabbird"); descriptor->version = StringView("1.1.10");
    descriptor->on_load = Load; descriptor->on_start = Start; descriptor->on_stop = Stop;
    descriptor->on_unload = Unload; descriptor->on_update = Update; descriptor->on_draw = Draw;
    return Ok();
}
