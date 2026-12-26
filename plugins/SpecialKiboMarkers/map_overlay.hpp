#pragma once

#include "cabbird/sdk/il2cpp.hpp"
#include "cabbird/sdk/localization.hpp"
#include "cabbird/sdk/services/core.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace special_kibo_map {
using Runtime = cabbird::sdk::il2cpp::Context;
using Object = CabbirdIl2CppObjectV1;
using Method = CabbirdMethodInfoV1;

struct Vec3 { float x, y, z; };
struct Vec2 { float x, y; };

struct OverlayState {
    // Both objects survive across with_runtime callbacks only through GC handles.
    CabbirdIl2CppGCHandleV1 pageHandle{};
    CabbirdIl2CppGCHandleV1 rootHandle{};
    std::size_t iconCount{};
    std::uint64_t nextRefresh{};
};

inline bool HasOverlay(const OverlayState& state) noexcept {
    return state.pageHandle != nullptr || state.rootHandle != nullptr;
}

// Bounded work for the big-map node and HUD fallback lists.
constexpr int kMaxOverlayTargets = 4096;
// 60 px at imgScale=1; clamped so a tiny or bogus scale cannot create gigantic map icons.
constexpr float kIconBaseSize = 60.0f;
constexpr float kMinIconSize = 4.0f;
constexpr float kMaxIconSize = 256.0f;

inline void LogOverlay(const CabbirdCoreServiceV1* core, const cabbird::sdk::Localizer* text,
                       std::string_view key, std::string_view fallback,
                       std::initializer_list<std::string_view> args = {}) noexcept {
    if (!core || !core->log || !text) return;
    try {
        const std::string message = args.size()
            ? text->Format(key, fallback, std::span<const std::string_view>(args.begin(), args.size()))
            : text->Text(key, fallback);
        core->log(core->user, CABBIRD_CORE_LOG_LEVEL_V1_WARNING,
                  CabbirdStringViewV1{message.data(), message.size()});
    } catch (...) {}
}

inline Object* Call(const Runtime& r, const Method* method, Object* self = nullptr, void** args = nullptr) noexcept {
    if (!method) return nullptr;
    Object* result{};
    return r.Invoke(method, self, args, &result) ? result : nullptr;
}

inline bool CallVoid(const Runtime& r, const Method* method, Object* self = nullptr, void** args = nullptr) noexcept {
    Object* result{};
    return method && r.Invoke(method, self, args, &result);
}

inline Object* FieldObject(const Runtime& r, Object* object, const char* name) noexcept {
    if (!object) return nullptr;
    const auto& api = r.Functions();
    auto* field = r.FindField(api.il2cpp_object_get_class(object), name);
    if (!field) return nullptr;
    Object* value{};
    api.il2cpp_field_get_value(object, field, &value);
    return value;
}

template<class T>
inline bool FieldValue(const Runtime& r, Object* object, const char* name, T& value) noexcept {
    if (!object) return false;
    const auto& api = r.Functions();
    auto* field = r.FindField(api.il2cpp_object_get_class(object), name);
    if (!field) return false;
    api.il2cpp_field_get_value(object, field, &value);
    return true;
}

inline int UnboxInt(const Runtime& r, Object* boxed) noexcept {
    if (!boxed) return 0;
    const auto* value = static_cast<const int*>(r.Functions().il2cpp_object_unbox(boxed));
    return value ? *value : 0;
}
inline float UnboxFloat(const Runtime& r, Object* boxed) noexcept {
    if (!boxed) return 0.0f;
    const auto* value = static_cast<const float*>(r.Functions().il2cpp_object_unbox(boxed));
    return value ? *value : 0.0f;
}

inline Object* FindOpenBigMap(const Runtime& r) noexcept {
    auto* uiManager = r.FindClassAnyImage("Azur.Gameplay.UI", "UIManager");
    auto* bigMapClass = r.FindClassAnyImage("Lens.Gameplay.UI", "PageBigMap");
    if (!uiManager || !bigMapClass) return nullptr;
    const auto* top = r.FindMethodBySignature(uiManager, "GetShowedTopPage", {"Azur.Gameplay.EUIGroup"});
    if (!top) return nullptr;
    for (int group = 0; group < 4; ++group) {
        void* args[]{&group};
        Object* page = Call(r, top, nullptr, args);
        if (page && r.Functions().il2cpp_object_get_class(page) == bigMapClass) return page;
    }
    return nullptr;
}

inline void DestroyObject(const Runtime& r, Object* object) noexcept {
    if (!object) return;
    if (auto* objectClass = r.FindClassAnyImage("UnityEngine", "Object")) {
        if (auto* destroy = r.FindMethodBySignature(objectClass, "Destroy", {"UnityEngine.Object"})) {
            void* args[]{object};
            CallVoid(r, destroy, nullptr, args);
        }
    }
}

struct DestroyGuard {
    const Runtime& runtime;
    Object* object{};
    bool keep{};
    ~DestroyGuard() noexcept { if (!keep) DestroyObject(runtime, object); }
};

inline void DestroyRoot(const Runtime& r, OverlayState& state) noexcept {
    const auto& api = r.Functions();
    if (state.rootHandle) {
        Object* root = api.il2cpp_gchandle_get_target(state.rootHandle);
        if (root) DestroyObject(r, root);
        api.il2cpp_gchandle_free(state.rootHandle);
    }
    if (state.pageHandle) api.il2cpp_gchandle_free(state.pageHandle);
    state.rootHandle = nullptr;
    state.pageHandle = nullptr;
    state.iconCount = 0;
}

inline Object* MakeGameObject(const Runtime& r, const CabbirdIl2CppApiV2* api2, const char* name) noexcept {
    const auto& api = r.Functions();
    auto* goClass = r.FindClassAnyImage("UnityEngine", "GameObject");
    auto* ctor = goClass ? r.FindMethodBySignature(goClass, ".ctor", {"System.String"}) : nullptr;
    if (!ctor) return nullptr;
    auto* object = api2 ? api2->il2cpp_object_new(goClass) : nullptr;
    if (!object) return nullptr;
    auto* text = api.il2cpp_string_new(name);
    void* args[]{text};
    if (!CallVoid(r, ctor, object, args)) return nullptr;
    return object;
}

inline Object* AddImage(const Runtime& r, Object* gameObject) noexcept {
    const auto& api = r.Functions();
    auto* imageClass = r.FindClassAnyImage("Lens.Framework.UI", "LImage");
    auto* add = r.FindMethodBySignature(api.il2cpp_object_get_class(gameObject), "AddComponent", {"System.Type"});
    if (!imageClass || !add) return nullptr;
    auto* typeObject = api.il2cpp_type_get_object(api.il2cpp_class_get_type(imageClass));
    if (!typeObject) return nullptr;
    void* args[]{typeObject};
    return Call(r, add, gameObject, args);
}

inline bool BuildIcons(const Runtime& r, const CabbirdIl2CppApiV2* api2, OverlayState& state, Object* page,
                       const CabbirdCoreServiceV1* core, const cabbird::sdk::Localizer* text) noexcept {
    const auto& api = r.Functions();
    Object* data = FieldObject(r, page, "mapData");
    Object* layer = FieldObject(r, page, "m_entityNode");
    if (!data || !layer) return false;
    int mapId{};
    if (!FieldValue(r, data, "sceneId", mapId)) {
        auto* get = r.FindMethodBySignature(api.il2cpp_object_get_class(data), "get_sceneId", {});
        mapId = UnboxInt(r, Call(r, get, data));
    }
    auto* scaleMethod = r.FindMethodBySignature(api.il2cpp_object_get_class(data), "get_imgScale", {});
    float imgScale = UnboxFloat(r, Call(r, scaleMethod, data));
    if (!(imgScale > 0.0f) || !std::isfinite(imgScale)) return false;

    std::vector<Vec3> positions;
    auto* worldClass = r.FindClassAnyImage("Lens.Gameplay.Modules.Azur", "AzurWorld");
    auto* getMapMgr = worldClass ? r.FindMethodBySignature(worldClass, "get_MapMgr", {}) : nullptr;
    Object* mapManager = Call(r, getMapMgr);
    if (mapManager) {
        auto* getNodes = r.FindMethodBySignature(api.il2cpp_object_get_class(mapManager),
            "GetAllSpecialPetNode", {"System.Int32", "System.Boolean"});
        bool all = true;
        void* nodeArgs[]{&mapId, &all};
        Object* list = getNodes ? Call(r, getNodes, mapManager, nodeArgs) : nullptr;
        if (list) {
            auto* getCount = r.FindMethodBySignature(api.il2cpp_object_get_class(list), "get_Count", {});
            auto* getItem = r.FindMethodBySignature(api.il2cpp_object_get_class(list), "get_Item", {"System.Int32"});
            int count = getCount ? UnboxInt(r, Call(r, getCount, list)) : 0;
            if (count < 0) count = 0;
            if (count > kMaxOverlayTargets) {
                const std::string seen = std::to_string(count);
                const std::string cap = std::to_string(kMaxOverlayTargets);
                LogOverlay(core, text, "log.map-overlay-node-limit",
                    "Special Kibo Markers: big map returned {0} special nodes; capped at {1}", {seen, cap});
                count = kMaxOverlayTargets;
            }
            for (int i = 0; getItem && i < count; ++i) {
                void* indexArgs[]{&i};
                Object* node = Call(r, getItem, list, indexArgs);
                Vec3 world{};
                if (node && FieldValue(r, node, "configPos", world)) positions.push_back(world);
            }
        }
    }
    if (positions.empty()) {
        try {
            auto* getHud = worldClass ? r.FindMethodBySignature(worldClass, "get_SpecialMonsterHudManager", {}) : nullptr;
            Object* hud = Call(r, getHud);
            Object* dict = FieldObject(r, hud, "m_MainScreenTipsTargets");
            if (dict) {
                auto* dcls = api.il2cpp_object_get_class(dict);
                auto* getKeys = r.FindMethodBySignature(dcls, "get_Keys", {});
                Object* keys = Call(r, getKeys, dict);
                if (keys) {
                    auto* kcc = api.il2cpp_object_get_class(keys);
                    auto* getKC = r.FindMethodBySignature(kcc, "get_Count", {});
                    int kc = getKC ? UnboxInt(r, Call(r, getKC, keys)) : 0;
                    if (kc < 0) kc = 0;
                    if (kc > kMaxOverlayTargets) {
                        const std::string seen = std::to_string(kc);
                        const std::string cap = std::to_string(kMaxOverlayTargets);
                        LogOverlay(core, text, "log.map-overlay-hud-limit",
                            "Special Kibo Markers: HUD fallback returned {0} targets; capped at {1}", {seen, cap});
                        kc = kMaxOverlayTargets;
                    }
                    if (kc > 0) {
                        auto* intCls = r.FindClassAnyImage("System", "Int32");
                        auto* arr = (api2 && intCls) ? api2->il2cpp_array_new(intCls, static_cast<size_t>(kc)) : nullptr;
                        auto* copy = r.FindMethodBySignature(kcc, "CopyTo", {"System.Int32[]", "System.Int32"});
                        std::int32_t start{};
                        if (arr && copy) {
                            void* ca[]{arr, &start};
                            if (!CallVoid(r, copy, keys, ca)) {
                                LogOverlay(core, text, "log.map-overlay-copy-failed",
                                    "Special Kibo Markers: HUD fallback copy failed ({0}); skipped", {"CopyTo"});
                            } else {
                                int len = kc;
                                std::vector<int> ids(static_cast<size_t>(kc), 0);
                                auto* marshalCls = r.FindClassAnyImage("System.Runtime.InteropServices", "Marshal");
                                auto* marshalCopy = marshalCls ? r.FindMethodBySignature(marshalCls, "Copy",
                                    {"System.Int32[]", "System.Int32", "System.IntPtr", "System.Int32"}) : nullptr;
                                auto dest = reinterpret_cast<std::uintptr_t>(ids.data());
                                void* ma[]{arr, &start, &dest, &len};
                                if (!marshalCopy || !CallVoid(r, marshalCopy, nullptr, ma)) {
                                    LogOverlay(core, text, "log.map-overlay-copy-failed",
                                        "Special Kibo Markers: HUD fallback copy failed ({0}); skipped", {"Marshal.Copy"});
                                } else {
                                    auto* hudClass = api.il2cpp_object_get_class(hud);
                                    auto* getTarget = r.FindMethodBySignature(hudClass, "TryGetMainScreenTipsTarget",
                                        {"System.Int32", "UnityEngine.Vector3&", "System.Int32&",
                                         "Lens.Gameplay.Modules.Azur.WorldHud.SpecialMonsterHudManager.EMainScreenTipsState&"});
                                    for (int id : ids) {
                                        Vec3 pos{};
                                        std::int32_t typeValue{};
                                        std::int32_t stateValue{};
                                        void* ha[]{&id, &pos, &typeValue, &stateValue};
                                        Object* ok{};
                                        bool got = getTarget && r.Invoke(getTarget, hud, ha, &ok) && ok;
                                        if (got && std::isfinite(pos.x) && std::isfinite(pos.y) && std::isfinite(pos.z)) {
                                            positions.push_back(pos);
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
            }
        } catch (...) {}
    }
    if (positions.empty()) return true;

    auto* root = MakeGameObject(r, api2, "Cabbird.SpecialKiboMapIcons");
    if (!root) return false;
    DestroyGuard root_guard{r, root};
    auto* getTransform = r.FindMethodBySignature(api.il2cpp_object_get_class(root), "get_transform", {});
    Object* rootTransform = Call(r, getTransform, root);
    if (!rootTransform) return false;
    auto* setRootParent = r.FindMethodBySignature(api.il2cpp_object_get_class(rootTransform),
        "SetParent", {"UnityEngine.Transform", "System.Boolean"});
    bool worldPositionStays = false;
    void* parentArgs[]{layer, &worldPositionStays};
    if (!CallVoid(r, setRootParent, rootTransform, parentArgs)) return false;

    auto* worldToLocal = r.FindMethodBySignature(api.il2cpp_object_get_class(data),
        "WorldToLocal", {"UnityEngine.Vector3"});
    if (!worldToLocal) return false;
    auto* setSize = r.FindMethodBySignature(
        r.FindClassAnyImage("UnityEngine", "RectTransform"), "set_sizeDelta", {"UnityEngine.Vector2"});
    auto* setPos = r.FindMethodBySignature(
        r.FindClassAnyImage("UnityEngine", "RectTransform"), "set_anchoredPosition", {"UnityEngine.Vector2"});
    auto* setPreserve = r.FindMethodBySignature(
        r.FindClassAnyImage("Lens.Framework.UI", "LImage"), "set_preserveAspect", {"System.Boolean"});
    auto* loadSprite = r.FindMethodBySignature(
        r.FindClassAnyImage("Lens.Framework.UI", "LImage"), "LoadSprite",
        {"System.String", "System.Boolean", "Azur.Gameplay.UI.ELImageLoadType", "System.Action"});
    if (!setSize || !setPos || !setPreserve || !loadSprite) return false;

    const std::string spritePath = "Assets/Arts/UI/Icon/MapNode/tex_icon_mapnode_specialqibo.png";
    const float size = std::clamp(kIconBaseSize / imgScale, kMinIconSize, kMaxIconSize);
    Vec2 iconSize{size, size};
    bool preserve = true;
    std::int32_t loadMode{};
    int made{};
    for (const Vec3& world : positions) {
        void* worldArgs[]{const_cast<Vec3*>(&world)};
        Object* localBoxed = Call(r, worldToLocal, data, worldArgs);
        if (!localBoxed) continue;
        auto* local = static_cast<const Vec3*>(api.il2cpp_object_unbox(localBoxed));
        if (!local || !std::isfinite(local->x) || !std::isfinite(local->y)) continue;
        auto* icon = MakeGameObject(r, api2, "Cabbird.SpecialKiboMapIcon");
        if (!icon) continue;
        DestroyGuard icon_guard{r, icon};
        auto* image = AddImage(r, icon);
        auto* getRect = image ? r.FindMethodBySignature(api.il2cpp_object_get_class(image),
            "get_rectTransform", {}) : nullptr;
        auto* rect = Call(r, getRect, image);
        if (!rect) continue;
        auto* setParent = r.FindMethodBySignature(api.il2cpp_object_get_class(rect),
            "SetParent", {"UnityEngine.Transform", "System.Boolean"});
        void* pArgs[]{rootTransform, &worldPositionStays};
        if (!CallVoid(r, setParent, rect, pArgs)) continue;
        bool raycast = false;
        if (auto* setRay = r.FindMethodBySignature(api.il2cpp_object_get_class(image),
                "set_raycastTarget", {"System.Boolean"})) {
            void* a[]{&raycast};
            CallVoid(r, setRay, image, a);
        }
        void* sizeArgs[]{&iconSize};
        CallVoid(r, setSize, rect, sizeArgs);
        Vec2 anchored{local->x, local->y};
        void* anchoredArgs[]{&anchored};
        CallVoid(r, setPos, rect, anchoredArgs);
        void* preserveArgs[]{&preserve};
        CallVoid(r, setPreserve, image, preserveArgs);
        auto* spriteString = api.il2cpp_string_new(spritePath.c_str());
        bool atlas{};
        void* loadArgs[]{spriteString, &atlas, &loadMode, nullptr};
        if (!CallVoid(r, loadSprite, image, loadArgs)) continue;
        icon_guard.keep = true;
        ++made;
    }
    if (made <= 0) return false;
    const auto rootHandle = api.il2cpp_gchandle_new(root, false);
    if (!rootHandle) return false;
    state.rootHandle = rootHandle;
    state.iconCount = static_cast<std::size_t>(made);
    root_guard.keep = true;
    return true;
}

inline void Update(const Runtime& r, const CabbirdIl2CppApiV2* api2, OverlayState& state,
                   const CabbirdCoreServiceV1* core, const cabbird::sdk::Localizer* text) noexcept {
    const auto now = GetTickCount64();
    const auto& api = r.Functions();
    Object* page = FindOpenBigMap(r);
    if (!page) {
        if (HasOverlay(state)) DestroyRoot(r, state);
        return;
    }
    if (state.pageHandle) {
        Object* heldPage = api.il2cpp_gchandle_get_target(state.pageHandle);
        if (heldPage == page) {
            if (state.rootHandle && api.il2cpp_gchandle_get_target(state.rootHandle)) return;
            if (now < state.nextRefresh) return;
        }
        DestroyRoot(r, state);
    } else if (state.rootHandle) {
        DestroyRoot(r, state);
    }

    const auto pageHandle = api.il2cpp_gchandle_new(page, false);
    if (!pageHandle) return;
    state.pageHandle = pageHandle;
    bool built = false;
    try { built = BuildIcons(r, api2, state, page, core, text); }
    catch (...) {}
    state.nextRefresh = now + (built ? 5000 : 2000);
}
}  // namespace special_kibo_map
