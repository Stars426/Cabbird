#pragma once
// Release of this run's ordinary captures and quick production of star knot cards, through the
// game's own requests. Release follows HomeInventory's native release (PetManager.ReqRemovePet with
// a managed reply inbox) and only looks at kibo that entered the storage after the run started,
// never more of them than the run caught.
// A kibo is kept when the game protects it (locked, bound, on duty, marked), when it is special
// (shiny, color variant, astral) or a rare species, when a comprehension was fed fruit, or when any
// comprehension reaches S, or the configured release rank floor (S/SS/SSS). With the work rules a capture of a ticked work kibo is judged by its
// work score first: at the mark it is kept, below it the rules above decide. Unless told to release
// those, they are only listed. A score that cannot be read always keeps the kibo. Cards are made with the quick production of L_ProductStore.
#include "cabbird/plugin_support/native_reply.hpp"
#include "cabbird/plugin_support/xlua_values.hpp"
#include "cabbird/sdk/localization.hpp"
#include "settings.hpp"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace route_capture {
class Upkeep final {
    using Runtime = cabbird::plugins::native::Runtime;
    using Object = cabbird::plugins::native::Object;
    using Clock = std::chrono::steady_clock;
    static constexpr auto kWorld = "Lens.Gameplay.Modules.Azur.AzurWorld";
    static constexpr std::size_t kGroup = 10;          // the server takes at most this many per request
    static constexpr auto kSettle = std::chrono::seconds(2);      // aptitude data arrives after the pet
    static constexpr auto kUnread = std::chrono::seconds(30);     // then keep a pet whose aptitude never arrived
    static constexpr auto kReplyTimeout = std::chrono::seconds(10);
    static constexpr auto kMuteAfter = std::chrono::seconds(2);   // the reward window opens after the reply
    static constexpr auto kCraftGap = std::chrono::seconds(5);
    static constexpr int kTries = 3;
    static constexpr std::uint32_t kRankS = 7;  // comprehension level 1..9 = F..SSS
public:
    using Note = std::function<void(std::string)>;
    struct Rules {
        bool all{};      // release every ordinary capture
        bool work{};     // judge the ticked work kibo
        bool release{};  // release the judged ones below the mark
        int minimum{};
        const std::vector<int>* picks{};
        int keepRank{7};         // below-mark work captures: aptitude floor to keep (7 = S, 8 = SS, 9 = SSS)
        bool keepSpecial{true};  // keep special individuals among them
        bool keepRare{true};     // keep rare species among them
        int releaseKeepRank{7};  // aptitude floor to keep when releasing this run's captures (7 = S, 8 = SS, 9 = SSS)
    };
    void Bind(const cabbird::sdk::Localizer& text) noexcept { text_ = &text; }
    // A new run: the kibo already in storage are never released.
    void Restart() noexcept { base_.reset(); seen_.clear(); kept_.clear(); tries_.clear(); judged_.clear(); counted_ = caught_ = 0; group_ = kGroup; }
    // Also busy while a capture has not reached the storage yet (at most kUnread after the last one).
    [[nodiscard]] bool Busy(Clock::time_point now) const noexcept {
        return inbox_.Active() || pending_ || (base_ && seen_.size() < caught_ - counted_ && now - caught_at_ < kUnread);
    }
    [[nodiscard]] bool Muting(Clock::time_point now) const noexcept { return inbox_.Active() || now < mute_until_; }
    [[nodiscard]] std::uint64_t Released() const noexcept { return released_; }
    void ClearWork() { entries_.clear(); passed_ = missed_ = work_released_ = 0; }
    // The judged captures, newest first.
    [[nodiscard]] Json Work() const {
        auto list = Json::array();
        for (const auto& entry : entries_)
            list.push_back({{"name", entry.name}, {"job", entry.job}, {"score", entry.score}, {"state", entry.state}, {"reason", entry.reason}});
        return {{"passed", passed_}, {"missed", missed_}, {"released", work_released_}, {"list", std::move(list)}};
    }
    void Stop(Runtime& r) noexcept { inbox_.Reset(r); flight_.clear(); pending_ = false; }

    // `caught`: captures confirmed in this run. `problem`: a note that goes to the error log too.
    void Release(Runtime& r, Clock::time_point now, std::uint64_t caught, const Rules& rules,
                 const std::function<bool(int)>& rare, const Note& note, const Note& problem) {
        if (caught != caught_) { caught_ = caught; caught_at_ = now; }
        if (inbox_.Active()) {
            if (const auto reply = inbox_.Poll(r)) Settle(r, reply->code, now, note, problem);
            else if (now >= sent_ + kReplyTimeout) {
                problem(T("release.timeout", "The release request got no reply; retrying later"));
                inbox_.Reset(r); flight_.clear();
            }
            return;
        }
        if (now < next_release_) return;
        next_release_ = now + std::chrono::seconds(1);
        auto* manager = r.Invoke(r.Method(kWorld, "get_petMgr", "Azur.Gameplay.PlayerModule.PetManager", {}, true));
        cabbird::plugins::native::Require(manager != nullptr, "The kibo manager is unavailable");
        auto* store = Call(r, manager, "get_m_PetStore", "Lens.Gameplay.UI.PetStore");
        const auto stored = r.Items(Call(r, store, "GetOwnPetDic",
            "System.Collections.Generic.Dictionary<System.UInt64,Lens.Gameplay.UI.PetData>"));
        const auto owner = Owner(r);
        if (!base_ || owner != owner_) {
            // A base taken before the storage synced would count every kibo synced later as caught.
            if (!owner || stored.empty()) return;
            base_.emplace(); owner_ = owner; seen_.clear(); counted_ = caught;
            for (auto* pet : stored) if (pet) base_->insert(Guid(r, pet));
            return;
        }
        // Never more new kibo than this run caught: the rest arrived by a late storage sync (or from
        // outside the run), so every new kibo joins the base and nothing is released this pass.
        for (auto* pet : stored) if (pet) if (const auto guid = Guid(r, pet); !base_->contains(guid)) seen_.try_emplace(guid, now);
        const auto settled = static_cast<std::uint64_t>(std::ranges::count_if(seen_, [&](const auto& item) { return now - item.second >= kSettle; }));
        if (settled > caught - counted_) {
            note(F("release.resync", "{0} kibo were not caught in this run; all new kibo are kept and none were released",
                   {std::to_string(settled - (caught - counted_))}));
            for (auto* pet : stored) if (pet) base_->insert(Guid(r, pet));
            seen_.clear(); counted_ = caught;
            return;
        }
        std::vector<std::uint64_t> group;
        pending_ = false;
        for (auto* pet : stored) {
            if (!pet) continue;
            const auto guid = Guid(r, pet);
            if (base_->contains(guid) || kept_.contains(guid) || tries_[guid] >= kTries) continue;
            const auto first = seen_.at(guid);
            if (now - first < kSettle) { pending_ = true; continue; }
            bool below = judged_.contains(guid);
            if (!below && rules.work && rules.picks) {
                const auto grades = Grades(r, pet, *rules.picks);
                if (grades && grades->empty()) {
                    if (now - first < kUnread) { pending_ = true; continue; }
                    kept_.insert(guid);
                    problem(F("release.kept", "Kept {0}: {1}", {Name(r, pet), T("work.reason.unread", "work score not read")}));
                    continue;
                }
                if (grades) {
                    const auto best = *std::ranges::max_element(*grades, {}, [](const auto& item) { return item.second; });
                    const auto name = Name(r, pet);
                    below = best.second < rules.minimum;
                    entries_.insert(entries_.begin(), {guid, name, best.first, best.second, below ? "missed" : "passed", {}});
                    if (entries_.size() > kEntries) entries_.pop_back();
                    ++(below ? missed_ : passed_);
                    note(below ? F("work.missed", "{0}: work score {1}, below the mark of {2}", {name, std::to_string(best.second), std::to_string(rules.minimum)})
                               : F("work.passed", "{0}: work score {1}, at the mark; kept", {name, std::to_string(best.second)}));
                    if (!below) { kept_.insert(guid); continue; }
                    judged_.insert(guid);
                }
            }
            const bool free = rules.all || (below && rules.work && rules.release);
            if (!free && !below) { kept_.insert(guid); continue; }
            if (free && group.size() >= group_) { pending_ = true; continue; }
            const bool workJudge = below && rules.work && rules.release;
            const auto reason = KeepReason(r, store, pet, rare, rules, workJudge);
            if (!reason && !free) { kept_.insert(guid); continue; }
            if (!reason) { group.push_back(guid); names_[guid] = Name(r, pet); continue; }
            if (reason->empty()) { if (now - first < kUnread) { pending_ = true; continue; }
                kept_.insert(guid); note(F("release.kept", "Kept {0}: {1}", {Name(r, pet), T("release.reason.unread", "aptitude not read")})); continue; }
            kept_.insert(guid);
            Mark(guid, "protected", *reason);
            note(F("release.kept", "Kept {0}: {1}", {Name(r, pet), *reason}));
        }
        if (group.empty()) return;
        for (const auto guid : group) ++tries_[guid];
        cabbird::plugins::xlua::Values values(r);
        auto* table = values.NewTable();
        for (std::size_t index{}; index < group.size(); ++index)
            values.Set(table, values.Box(static_cast<std::int32_t>(index + 1)), values.Box(group[index]));
        inbox_.Create(r);
        flight_ = std::move(group);
        sent_ = now;
        // Install the inbox and flight before invoking: the game may answer synchronously.
        try {
            Call(r, manager, "ReqRemovePet", "System.Void", {"XLua.LuaTable", "Azur.Gameplay.Core.Net.OnNetMsgCallback"},
                 {table, inbox_.Callback(r)});
        } catch (...) { inbox_.Reset(r); flight_.clear(); throw; }
    }

    // Quick production of `card` up to `goal` in the bag (`have` now).
    void Craft(Runtime& r, std::uint32_t card, int have, int goal, Clock::time_point now, const Note& note, const Note& problem) {
        if (now < next_craft_ || !card || card > INT32_MAX || goal <= 0) return;
        next_craft_ = now + kCraftGap;
        if (have >= goal) { warned_ = false; return; }
        cabbird::plugins::xlua::Values v(r);
        auto* manager = v.GetGlobal("L_ProductManager");
        auto* store = v.GetGlobal("L_ProductStore");
        cabbird::plugins::native::Require(manager && store, "The game's quick production is unavailable");
        if (product_card_ != card) { product_card_ = card; product_.reset(); }
        if (!product_) {
            product_ = Product{};
            const auto list = v.CallMethod(manager, "getQuickProductDataList");
            if (!list.empty() && v.IsTable(list.front()))
                for (auto* key : v.Keys(list.front())) {
                    auto* entry = v.Get(list.front(), key);
                    if (!v.IsTable(entry) || v.Integer(v.Get(entry, "itemId")) != card) continue;
                    product_ = Product{static_cast<std::int32_t>(v.Integer(v.Get(entry, "productId"))), v.Boolean(v.Get(entry, "isLock"))};
                    break;
                }
        }
        const auto warn = [&](std::string text) { if (!warned_) problem(std::move(text)); warned_ = true; };
        if (product_->id <= 0) return warn(T("craft.unavailable", "This card cannot be quick-produced; card crafting skipped"));
        if (product_->locked) return warn(T("craft.locked", "The recipe of this card is locked; card crafting skipped"));
        const auto idle = v.CallMethod(manager, "onIsHadIdleQueueWithFastProduct");
        if (idle.empty() || !v.Boolean(idle.front())) return;  // the production queue is full
        const auto number = [&](const char* method) {
            const auto values = v.CallMethod(manager, method, {v.Box(product_->id)});
            return values.empty() ? 0 : static_cast<int>(v.Number(values.front()));
        };
        const auto need = goal - have - number("onGetInFastProductCount");
        if (need <= 0) return;
        const auto most = number("getMaxCanProductNum");
        if (most <= 0) return warn(T("craft.materials", "Not enough materials for cards; card crafting paused"));
        warned_ = false;
        const auto amount = std::min(need, most);
        v.CallMethod(store, "req_CSProtoSimpleProductStart", {v.Box(product_->id), v.Box(static_cast<std::int32_t>(amount)), nullptr, nullptr});
        note(F("craft.started", "{0} cards left, below {1}; making {2}",
               {std::to_string(have), std::to_string(goal), std::to_string(amount)}));
    }

private:
    struct Product { std::int32_t id{}; bool locked{}; };
    std::string T(std::string_view key, std::string_view english) const { return text_->Text(key, english); }
    std::string F(std::string_view key, std::string_view english, std::initializer_list<std::string> arguments) const {
        std::vector<std::string_view> values(arguments.begin(), arguments.end());
        return text_->Format(key, english, values);
    }
    static Object* Call(Runtime& r, Object* object, const char* method, const char* result,
                        std::initializer_list<std::string_view> parameters = {}, std::initializer_list<void*> args = {}) {
        cabbird::plugins::native::Require(object != nullptr, std::string(method) + " receiver is unavailable");
        return r.Invoke(r.Method(r.Api().v1.il2cpp_object_get_class(object), method, result, parameters), object, args);
    }
    struct Entry { std::uint64_t guid{}; std::string name; int job{}, score{}; std::string state, reason; };
    static constexpr std::size_t kEntries = 50;
    void Mark(std::uint64_t guid, const char* state, std::string reason = {}) {
        for (auto& entry : entries_) if (entry.guid == guid) { entry.state = state; entry.reason = std::move(reason); }
    }
    // The scores of the jobs this kibo was ticked for; nullopt: not ticked, empty: not read yet.
    static std::optional<std::vector<std::pair<int, int>>> Grades(Runtime& r, Object* pet, const std::vector<int>& picks) {
        const auto species = r.Read<std::int32_t>(pet, "configId", "System.Int32");
        if (species <= 0) return std::vector<std::pair<int, int>>{};
        std::set<int> jobs;
        for (const auto pick : picks) if (pick % kWorkPickStep == species) jobs.insert(pick / kWorkPickStep);
        if (jobs.empty()) return std::nullopt;
        std::vector<std::pair<int, int>> grades;
        auto* list = Call(r, pet, "GetLaborInfoList", "System.Collections.Generic.List<Protocal.Cs.laborInfo>");
        if (!list) return grades;
        for (auto* item : r.Items(list)) {
            if (!item) continue;
            const auto job = static_cast<int>(r.Value<std::uint32_t>(Call(r, item, "get_laborId", "System.UInt32")));
            const auto grade = static_cast<int>(r.Value<std::uint32_t>(Call(r, item, "get_laborGrade", "System.UInt32")));
            if (grade > 0 && jobs.contains(job)) grades.emplace_back(job, grade);
        }
        return grades;
    }
    static std::uint64_t Guid(Runtime& r, Object* pet) { return r.Read<std::uint64_t>(pet, "guid", "System.UInt64"); }
    static std::uint32_t Owner(Runtime& r) {
        auto* player = r.Invoke(r.Method(kWorld, "get_playerMgr", "Azur.Gameplay.PlayerModule.PlayerManager", {}, true));
        return player ? r.Value<std::uint32_t>(Call(r, player, "get_myPlayerId", "System.UInt32")) : 0;
    }
    static std::string Name(Runtime& r, Object* pet) {
        auto* name = Call(r, pet, "GetPetName", "System.String");
        return name ? r.View().ReadString(name).value_or(std::string{}) : std::string{};
    }
    // nullopt: release; empty: aptitude not read yet; otherwise the reason to keep.
    std::optional<std::string> KeepReason(Runtime& r, Object* store, Object* pet,
                                          const std::function<bool(int)>& rare, const Rules& rules,
                                          bool workJudge) const {
        if (r.Read<bool>(pet, "canNotRelease", "System.Boolean") || r.Read<bool>(pet, "isLock", "System.Boolean") ||
            r.Read<std::uint64_t>(pet, "heroId", "System.UInt64") != 0 ||
            r.Read<std::uint32_t>(pet, "roulettePos", "System.UInt32") != 0 ||
            r.Read<std::uint32_t>(pet, "showBuildGuid", "System.UInt32") != 0 ||
            r.Read<std::uint32_t>(pet, "workBuild", "System.UInt32") != 0 ||
            r.Read<std::int32_t>(pet, "workStatus", "Protocal.Cs.PetStationedWorkStatusType") != 0)
            return T("release.reason.protected", "protected by the game");
        auto guid = Guid(r, pet);
        const auto flag = [&](const char* method) { return r.Value<bool>(Call(r, store, method, "System.Boolean", {"System.UInt64"}, {&guid})); };
        // 工作奇波未达标时按界面上的「资质保底 / 保留特殊 / 保留稀有」开关判断；
        // 其它放生模式仍是旧规则：S 以上、特殊、稀有、喂果都保。
        const bool keepSpecial = !workJudge || rules.keepSpecial;
        const bool keepRare = !workJudge || rules.keepRare;
        const bool keepFruit = !workJudge;  // 本次新抓的工作奇波不会带喂果标记
        const int rankFloor = workJudge ? rules.keepRank : rules.releaseKeepRank;
        if (keepSpecial && (r.Read<std::int32_t>(pet, "special", "Protocal.Cs.PetSpecialType") > 0 ||
                            r.Read<std::uint32_t>(pet, "color", "System.UInt32") > 0 ||
                            flag("GetIsFlash") || flag("GetIsColor") || flag("GetIsSpecial")))
            return T("release.reason.special", "special individual");
        const auto species = r.Read<std::int32_t>(pet, "configId", "System.Int32");
        if (species <= 0) return std::string{};
        if (keepRare && rare(species)) return T("release.reason.rare", "rare species");
        std::size_t count{};
        std::uint32_t best{};
        bool fruit{};
        for (auto* item : r.Items(r.Ref(pet, "comprehension", "System.Collections.Generic.List<Protocal.Cs.Comprehension>"))) {
            if (!item) continue;
            ++count;
            if (r.Value<bool>(Call(r, item, "get_feedFruit", "System.Boolean"))) fruit = true;
            best = std::max({best, r.Value<std::uint32_t>(Call(r, item, "get_level", "System.UInt32")),
                             r.Value<std::uint32_t>(Call(r, item, "get_initLevel", "System.UInt32"))});
        }
        if (!count) return std::string{};
        if (keepFruit && fruit) return T("release.reason.fruit", "fed fruit");
        // Clamp here at the irreversible release decision: an invalid floor must never turn
        // the aptitude guarantee off (all SSS released) or name a grade that is not compared.
        const int floor = (rankFloor >= 1 && rankFloor <= 9) ? rankFloor : static_cast<int>(kRankS);
        if (best >= static_cast<std::uint32_t>(floor)) {
            static const char* const names[] = {"F", "E", "D", "C", "B", "A", "S", "SS", "SSS"};
            const char* nm = names[floor - 1];
            if (floor == static_cast<int>(kRankS)) return T("release.reason.rank", "S aptitude or better");
            return F("release.reason.rank_floor", "{0} aptitude or better", {nm});
        }
        }
        return std::nullopt;
    }
    void Settle(Runtime& r, std::int32_t code, Clock::time_point now, const Note& note, const Note& problem) {
        mute_until_ = now + kMuteAfter;
        if (code == 0) {
            std::string names;
            for (const auto guid : flight_) { if (!names.empty()) names += ", "; names += names_[guid]; names_.erase(guid); }
            released_ += flight_.size();
            for (const auto guid : flight_) if (judged_.contains(guid)) { ++work_released_; Mark(guid, "released"); }
            note(F("release.done", "Released {0}: {1}", {std::to_string(flight_.size()), names}));
        } else if (code == 10557 && group_ > 1) {
            // The server takes fewer at a time; these tries do not count.
            group_ = std::max<std::size_t>(1, group_ / 2);
            for (const auto guid : flight_) --tries_[guid];
            note(F("release.smaller", "The server takes fewer kibo per request; now {0} per group", {std::to_string(group_)}));
        } else {
            problem(F("release.refused", "Release refused (code {0}); {1} kibo will be retried later",
                   {std::to_string(code), std::to_string(flight_.size())}));
        }
        inbox_.Reset(r);
        flight_.clear();
    }

    const cabbird::sdk::Localizer* text_{};
    cabbird::plugins::native::ReplyInbox inbox_;
    std::optional<std::set<std::uint64_t>> base_;
    std::uint32_t owner_{};
    std::map<std::uint64_t, Clock::time_point> seen_;
    std::map<std::uint64_t, int> tries_;
    std::map<std::uint64_t, std::string> names_;
    std::set<std::uint64_t> kept_;
    std::set<std::uint64_t> judged_;  // below the mark
    std::vector<Entry> entries_;
    std::uint64_t passed_{}, missed_{}, work_released_{};
    std::vector<std::uint64_t> flight_;
    std::size_t group_{kGroup};
    std::uint64_t released_{}, counted_{}, caught_{};  // counted_: captures before the base or the last resync
    bool pending_{}, warned_{};
    Clock::time_point sent_{}, next_release_{}, mute_until_{}, next_craft_{}, caught_at_{};
    std::uint32_t product_card_{};
    std::optional<Product> product_;
};
}
