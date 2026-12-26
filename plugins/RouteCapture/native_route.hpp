#pragma once
#include "settings.hpp"
#include "upkeep.hpp"
#include "cabbird/plugin_support/native_capture.hpp"
#include "cabbird/plugin_support/native_aura.hpp"
#include "cabbird/plugin_support/xlua_values.hpp"
#include "cabbird/sdk/localization.hpp"
#include "azur/kibo_points.hpp"
#include <nlohmann/json.hpp>
#include <charconv>
#include <deque>
#include <set>
#include <unordered_map>
#include <Windows.h>

// Capture selection, route traversal, batch submission and verification live in
// C++. Typed XLua access below only reads existing game stores or invokes their
// existing UI/login functions. It never loads or generates a script.
namespace route_capture {
#if defined(AZUR_BOSS_KIBO)
#include "../BossKibo/boss_live.hpp"
#endif
class Engine final {
    using Runtime = cabbird::plugins::native::Runtime;
    using Object = cabbird::plugins::native::Object;
    using Creature = cabbird::plugins::native::CaptureCreature;
    using Transaction = cabbird::plugins::native::NativeCapture;
    using Vec3 = cabbird::plugins::native::CapturePosition;
    using Values = cabbird::plugins::xlua::Values;
    using Json = nlohmann::json;
    using Clock = std::chrono::steady_clock;
    static constexpr auto kEntities = cabbird::plugins::native::kCaptureEntities;
    static constexpr auto kHandle = cabbird::plugins::native::kCaptureHandle;
    static constexpr auto kWorld = cabbird::plugins::native::kCaptureWorld;
    static constexpr auto kManager = cabbird::plugins::native::kCaptureManager;
    // Same arrival rule as the teleport itself: it lands on the ground under the stop, so
    // only the horizontal distance must match; enemy stops sit on ledges and in caves.
    static constexpr double kArrive = 6, kArriveHeight = 80;
    // Kibo this close to the player are already loaded, so a stop within it can be
    // checked for live targets before teleporting there.
    static constexpr double kLoadedReach = 45;
    static constexpr std::size_t kRowLimit = 80;
    // How old a finished scan may be for the route precheck to trust it instead of teleporting.
    static constexpr int kFreshSettle = 20;  // seconds a new map's first stop waits for kibo to load
    static constexpr auto kRowsFresh = std::chrono::seconds(5);
    struct Row : Creature { int dex{-1}; double distance{}; bool rare{}; std::optional<float> hpPercent; };
    struct Point { Vec3 position{}; std::string name; int pet{}, id{}; bool live{}; };
    struct Flight {
        std::uint64_t token{}; Row row; std::uint32_t ball{};
        int world{};
        bool verifying{}; Clock::time_point verify_until{};
    };
    struct Kill {
        Row row; int world{}, hits{}; bool weaken{};
        float left{-1}; Clock::time_point progress{};
        bool attacked{}; // hits also counts ticks spent travelling to the target.
    };
    struct Round {
        std::vector<Vec3> stops; std::size_t index{};
        std::vector<bool> daily;   // BossKibo: the stop is a boss of the day, where every monster is a target
        std::vector<Spot> source;  // the recorded stops this round was built from
        enum Phase { Travel, Settle, Capture, Finish } phase{Travel};
        Clock::time_point settle_until{}, next_submit{}, finish_at{}, landed{}, retry_at{};
        bool release_done{}, craft_done{}, activity{}, reached{};
        int tries{}, kills{};                  // teleports to the current stop; kills this round
        int settle{};                          // seconds the current stop is given to load
        std::map<std::string, int> killed;     // kills this round by kibo name
    };
public:
    void Bind(const cabbird::sdk::Localizer& text) noexcept { text_ = &text; upkeep_.Bind(text); }
    void Configure(cabbird::plugins::native_aura::Compatibility value, std::uint32_t rareRarity) {
        aura_.Configure(value); compatibility_ = value; rare_rarity_ = rareRarity;
    }
    void Catalog(const azur::KiboCatalog& catalog) {
        aliases_.clear(); localized_species_.clear(); localized_index_ = 0;
        for (const auto& point : catalog.Points()) {
            auto& names = aliases_[point.species];
            for (const auto* name : {&point.name_zh, &point.name_ja})
                if (!name->empty() && std::find(names.begin(), names.end(), *name) == names.end()) names.push_back(*name);
        }
        for (const auto& [pet, names] : aliases_) { static_cast<void>(names); if (pet > 0) localized_species_.push_back(pet); }
        if constexpr (route_capture::kBossKibo) {
            boss_points_.clear();
            for (const auto& point : catalog.Points())
                if (point.kind == azur::kKiboBoss) boss_points_[point.scene].push_back({point.position.x, point.position.y, point.position.z});
        }
        aliases_ready_ = true;
    }
    [[nodiscard]] bool Owned() const noexcept { return transactions_.Owned() || scan_ || aura_.Owned(); }
    void Pump(Runtime& r, const Settings& settings, int world, Vec3 origin, int mode, int registry,
              const azur::KiboCatalog& catalog) {
        if (world_ != world) {
            // An AOI/world transition can happen without a WorldReady=false frame.
            // Cancel before reading a new entity with a potentially reused id.
            const bool drained = transactions_.Stop(r);
            if (drained) flights_.clear();
            else std::erase_if(flights_,[&](const Flight& flight){return flight.verifying||!transactions_.Has(flight.token);});
            ResetScan(r); rows_.clear(); rows_started_ = {}; live_points_.clear(); points_.clear(); target_.reset(); point_target_.reset(); kill_.reset(); kill_queue_.clear();
            visited_.clear(); visited_points_.clear(); attempts_.clear();chases_.clear(); dex_.clear(); round_.reset(); round_started_ = {};
            teleport_log_ = Json::array(); wait_pending_ = wait_reached_ = false; world_ = world; next_scan_ = {};
            linger_until_ = {}; daily_stop_ = false;
        }
        origin_ = origin; mode_ = mode; registry_ = registry;
        transactions_.Tick(r);
        ResolveFlights(r, settings);
        Scan(r, settings);
        BuildPoints(settings, catalog);
        LocalizedNames(r);
    }
    bool Stop(Runtime& r, const Settings& settings) {
        std::exception_ptr first;
        bool drained{};
        const auto attempt = [&](auto&& operation) { try { operation(); } catch (...) { if (!first) first = std::current_exception(); } };
        attempt([&] { drained = transactions_.Stop(r); });
        attempt([&] { aura_.Stop(r.Api()); });
        upkeep_.Stop(r);
        ResetScan(r); target_.reset(); point_target_.reset(); kill_.reset(); kill_queue_.clear();
        linger_until_ = {}; daily_stop_ = false;
        if (drained) flights_.clear();
        if (!settings.resumeTimer) Resume();
        if (first) std::rethrow_exception(first);
        return drained && !aura_.Owned();
    }
    void Resume() {
        visited_.clear(); visited_points_.clear(); attempts_.clear();chases_.clear(); round_.reset(); round_started_ = {};
        wait_pending_ = wait_reached_ = false; target_.reset(); point_target_.reset(); kill_.reset(); kill_queue_.clear();
        next_capture_ = next_teleport_ = {}; next_scan_ = {}; linger_until_ = {}; daily_stop_ = false;
    }
    bool Reset(Runtime& r, const Settings& settings) {
        if (!Stop(r, settings)) return false;
        Resume(); history_ = Json::array(); logs_ = Json::array(); mine_logs_ = Json::array(); teleport_log_ = Json::array();
        attempts_total_ = caught_total_ = failed_total_ = kill_total_ = teleport_total_ = 0; upkeep_.ClearWork(); last_error_.clear(); kill_names_.clear();
        dex_.clear(); ForgetEmptyStops(); rows_.clear(); rows_started_ = {}; fresh_ = false; fresh_until_ = {}; return true;
    }
    void ForgetEmptyStops() noexcept { empty_stops_.clear(); }
    [[nodiscard]] bool RewardMuting(Clock::time_point now) const noexcept { return upkeep_.Muting(now); }
    // Log lines added since the last call, for the host log.
    // Mining has a log of its own.
    void AddMineNote(std::string text){NoteTo(mine_logs_,std::move(text));}
    void AddNote(std::string text){Note(std::move(text));}
    std::vector<std::string> TakeNotes() { return std::exchange(notes_, {}); }
    // For the error log: what it means and the message of the code, if any.
    std::vector<std::pair<std::string, std::string>> TakeProblems() { return std::exchange(problems_, {}); }
    void Refresh(Runtime& r) { ResetScan(r); rows_.clear(); rows_started_ = {}; next_scan_ = {}; next_cards_ = {}; dex_.clear(); }
    void Enabled() noexcept { check_storage_ = true; run_caught_ = 0; fresh_ = false; fresh_until_ = {}; upkeep_.Restart(); }
    // On another map now: the first stop there has to be reached, and an empty look at it does not count.
    void MapChanged(int seconds) noexcept { fresh_ = true; fresh_limit_ = seconds; fresh_until_ = {}; }
    void TaskFinished(std::chrono::duration<double> elapsed) {
        const auto duration = std::chrono::duration_cast<Clock::duration>(elapsed);
        if (round_started_ != Clock::time_point{}) round_started_ += duration;
        if (round_) {
            round_->finish_at = Clock::now() + std::chrono::milliseconds(2500);
        }
        next_cards_ = {}; dex_.clear();
    }
    std::string Tick(Runtime& r, const Settings& s, bool arrived) {
        const auto now = Clock::now();
        if (arrived) Arrival(r, s, now);
        if (flights_.empty()) Upkeep(r, s, now);
        if (s.captureLimit > 0 && run_caught_ >= static_cast<std::uint64_t>(s.captureLimit) && flights_.empty() &&
            ((!s.releaseCaught && !route_capture::kWorkKibo) || !upkeep_.Busy(now)))
            return "stop|" + F("status.capture_limit", "Captured {0} this run, the limit is {1}; stopped",
                               {std::to_string(run_caught_), std::to_string(s.captureLimit)});
        if (check_storage_) {
            check_storage_ = false;
            if (mode_ != 6 && (s.killOnFull || s.autoRelease)) {
                const auto stored = PetCount(r);
                if (s.killOnFull && mode_ == 5 && stored >= s.releaseThreshold)
                    return "killmode|0|" + T("lua.message_116", "Storage threshold reached; switching to kill");
                if (!s.killOnFull && s.autoRelease && stored >= s.releaseThreshold) return "release|";
            }
            if (s.autoCraft && !QuickCraft(s) && CardCount(r, PickBall(r, s, nullptr, true)) < s.craftThreshold) return "craft|";
        }
        if (kill_) return KillTick(r, s, now);
        if (!flights_.empty() && mode_ != 5 && mode_ != 6)
            return "busy|" + T("lua.message_097", "Capture submitted; waiting for confirmation");
        if (now < next_capture_) return "busy|" + T("lua.message_149", "Waiting for kibo to load");
        if (mode_ == 5 || mode_ == 6) return SpotTick(r, s, now);
        if (point_target_) {
            if (!arrived && now < after_arrival_) return "busy";
            point_target_.reset();
        }
        if (scan_) return "busy|" + T("lua.message_084", "Scanning nearby kibo");
        if (target_) return Submit(r, s, *target_, now);
        if (mode_ == 1 && s.targets.empty() && s.killTargets.empty())
            return "idle|" + T("lua.message_129", "Add kibo to capture or kill in the Targets tab");
        Row* selected{};
        Row* other_victim{};
        const auto radius = mode_ == 1 ? s.mapRadius : mode_ == 2 ? s.dexRadius : s.radius;
        // Explicit kill list has priority, but specials and capture-listed names
        // are protected. Every hit re-resolves world and UUID again in KillTick.
        if (mode_ != 4) for (auto& row : rows_) {
            if (Blocked(row, s) || !row.hostile || Protected(row) || !KillListed(row, s)) continue;
            if (row.distance <= (mode_ == 1 ? std::max<double>(radius, 120) : radius)) return StartKill(row, s, now);
        }
        for (auto& row : rows_) {
            if (Blocked(row, s)) continue;
            if (Protected(row) && mode_ != 4 && row.distance <= std::max<double>(radius, 150)) {
                if (RecordOnly(row, s)) { Record(row); visited_.insert(row.uuid); continue; }
                if (!selected || !Protected(*selected) || row.distance < selected->distance) selected = &row;
            }
        }
        if (!selected) for (auto& row : rows_) {
            if (Blocked(row, s) || (Protected(row) && mode_ != 4) || (s.skipAir && std::abs(row.position.y-origin_.y)>12)) continue;
            const bool named = CaptureListed(row, s);
            const bool full = row.dex >= s.dexLimit;
            bool capture{};
            if (mode_ == 1) {
                capture = named || (s.mapUnfilled && row.dex >= 0 && !full && row.distance <= std::max<double>(radius, 60));
                if (named && s.killNonSpecial && row.hostile && !row.rare) return StartKill(row, s, now);
                if (!capture && s.killOthers && row.hostile && !row.rare && row.distance <= s.killRadius && (!s.killSkipUnfilled || full) && !other_victim)
                    other_victim = &row;
            } else if (mode_ == 4) capture = named;
            else {
                if (s.killDexFull && full && row.hostile && !row.rare && row.distance <= s.killRadius) return StartKill(row, s, now);
                capture = !full && row.distance <= (mode_ == 2 ? std::min<double>(radius*2,120) : radius);
            }
            if (!capture || !DexEligible(row, s)) continue;
            if (!selected || (selected->dex >= s.dexLimit && !full) || row.distance < selected->distance) selected = &row;
        }
        if (selected) {
            target_ = *selected;
            return Submit(r, s, *target_, now);
        }
        if (other_victim) return StartKill(*other_victim, s, now);
        if (mode_ == 4 && s.targets.empty()) return "idle|" + T("lua.message_135", "Add kibo names to capture from Nearby first");
        // Whole-map capture first visits named species; its fallback is the
        // static catalog, while list mode remains restricted to chosen names.
        const Point* point{}; double best = std::numeric_limits<double>::infinity();
        const auto choose = [&](bool named_only, bool static_only) {
            for (const auto& candidate : points_) {
                if (visited_points_.contains(candidate.id) || (static_only && candidate.live)) continue;
                if (named_only && !Named(s.targets, candidate.name, candidate.pet) && (mode_ != 1 || !Named(s.killTargets,candidate.name,candidate.pet))) continue;
                if ((mode_ == 0 || mode_ == 2) && candidate.pet > 0) {
                    const auto cached = dex_.find(candidate.pet);
                    if (cached != dex_.end() && cached->second >= s.dexLimit) continue;
                }
                const auto squared = Squared(origin_,candidate.position);
                if (squared <= 6*6) { visited_points_.insert(candidate.id); continue; }
                if (squared < best) { best=squared;point=&candidate; }
            }
        };
        choose(mode_ == 1 || mode_ == 4, false);
        if (!point && (mode_ == 1 || mode_ == 4) && localized_index_ < localized_species_.size()) return "busy";
        if (!point && mode_ == 1) choose(false,true);
        if (point) {
            point_target_ = *point;
            return Travel(point->position, now, s.tpDelay);
        }
        if (mode_ == 4) {
            for (const auto& wait : s.waitPoints) if (wait.scene == world_ && !wait_reached_) {
                if (!wait_pending_) { wait_pending_=true; return Travel({float(wait.x),float(wait.y),float(wait.z)},now,s.tpDelay); }
                return "busy|" + T("lua.message_136", "Going to the standby point");
            }
            if (std::none_of(points_.begin(), points_.end(), [&](const Point& p) { return Named(s.targets, p.name, p.pet); })) {
                std::string names;
                for (const auto& name : s.targets) { if (!names.empty()) names += ", "; names += name; }
                Note(F("log.list_no_points", "No spawn point on this map matches the list ({0})", {names}));
                return RoundDone(s, now, 60);
            }
            return RoundDone(s, now, points_.empty() ? 60 : -1);
        }
        return RoundDone(s, now, points_.empty() ? 60 : -1);
    }
    int LookupDex(Runtime& r, std::uint32_t pet, bool refresh = true) {
        if (!pet || pet > INT32_MAX) return -1;
        if (!refresh) { const auto found=dex_.find(pet);if(found!=dex_.end())return found->second; }
        Values v(r);
        auto* store=v.GetGlobal("L_CatalogStore");
        auto* data=v.Get(store,"data");if(!data)data=v.Get(store,"m_data");
        if(!data&&v.IsFunction(v.Get(store,"getData"))){auto values=v.CallMethod(store,"getData");if(!values.empty())data=values.front();}
        for(const auto field:{"petCatalog"}) {
            auto* map=v.Get(data,field);if(!map)continue;
            auto* entry=v.Get(map,v.Box<std::uint32_t>(pet));if(!entry)entry=v.Get(map,std::to_string(pet));
            if(!entry)continue;
            if(v.IsTable(entry)){
                auto* count=v.Get(entry,"obtainCount");if(!count)count=v.Get(entry,"obtain_count");
                if(!count)continue;entry=count;
            }
            const auto count=v.Integer(entry);
            if(count<=INT32_MAX){dex_[pet]=static_cast<int>(count);return static_cast<int>(count);}
        }
        return -1;
    }
    void TryEnter(Runtime& r) {
        Values v(r);
        for(const auto name:{"L_LoginMgr","L_LoginManager","L_LoginStore","L_PlayerManager","L_LoadingMediator"}) {
            auto* manager=v.GetGlobal(name);if(!manager)continue;
            for(const auto method:{"EnterGame","enterGame","StartGame","startGame","EnterWorld","enterWorld","OnClickEnter","Login","login","Enter"})
                if(v.IsFunction(v.Get(manager,method))){v.CallMethod(manager,method);return;}
        }
        throw std::runtime_error("The existing game login entry is unavailable");
    }
    void OpenPetBox(Runtime& r) {
        Values v(r);auto* ui=v.GetGlobal("L_UI");
        cabbird::plugins::native::Require(ui!=nullptr,"Game UI is unavailable");
        const auto method=v.IsFunction(v.Get(ui,"open"))?"open":"createPage";
        v.CallMethod(ui,method,{v.String("pagePetBox")});
    }
    std::string Probe(Runtime& r, bool ui = false, bool release = false) {
        Values v(r);std::string out="RouteCapture native diagnostics\nworld="+std::to_string(world_)+"\n";
        for(const auto name:{"L_CatalogStore","L_PetStore","L_UI","L_LoginMgr"}) {
            auto* value=v.GetGlobal(name);out+=std::string(name)+"="+v.Type(value)+"\n";
            if(value&&(ui||release))for(auto* key:v.Keys(value)){if(v.Type(key)=="System.String")out+="  "+v.Text(key)+"="+v.Type(v.Get(value,key))+"\n";}
        }
        for(const auto& flight:flights_)out+=transactions_.Inspect(flight.token)+"\n";
        return out;
    }
    // The highest world level unlocked, by the list of the game's own level page; 0 while unknown.
    int WorldLevel(Runtime& r) {
        const auto now = Clock::now();
        if (now < next_world_level_) return world_level_;
        next_world_level_ = now + std::chrono::seconds(10);
        int highest{};
        std::string failure;
        for (int map : {100, 101}) {
            try {
                int current = 1;
                auto* tabs = r.Invoke(r.Method("Lens.Gameplay.UI.MapLvTabDataBuilder", "FromWorldDifficultyCityTable",
                    "System.Collections.Generic.List<Lens.Gameplay.UI.MapLvTabData>", {"System.Int32", "System.Int32"}, true),
                    nullptr, {&map, &current});
                if (!tabs) continue;
                for (auto* tab : r.Items(tabs))
                    if (tab && r.Read<bool>(tab, "isUnlocked", "System.Boolean"))
                        highest = std::max(highest, r.Read<std::int32_t>(tab, "difficultLv", "System.Int32"));
            } catch (const std::exception& error) {
                failure = error.what();
            }
        }
        if (highest <= 0 && !failure.empty() && !world_level_noted_) {
            world_level_noted_ = true;
            notes_.push_back("World level is not readable: " + failure);
            problems_.emplace_back(T("problem.world_level", "The world level could not be read; pick it yourself in the Work kibo tab"), failure);
        }
        if (highest > 0) {
            world_level_ = highest;
            next_world_level_ = now + std::chrono::seconds(60);
        }
        return world_level_;
    }
    Json Snapshot(Runtime& r, const Settings& s) {
        RefreshCards(r,s);
        const int world_level = route_capture::kWorkKibo ? WorldLevel(r) : 0;
        Json nearby=Json::array(),points=Json::array(),balls=Json::array();
        for(const auto& row:rows_){if(nearby.size()>=40)break;auto item=RowJson(row);item["visited"]=visited_.contains(row.uuid);nearby.push_back(std::move(item));}
        std::vector<const Point*> nearest;for(const auto& point:points_)nearest.push_back(&point);
        std::stable_sort(nearest.begin(),nearest.end(),[&](const Point* a,const Point* b){return Squared(origin_,a->position)<Squared(origin_,b->position);});
        for(const auto* point:nearest){if(points.size()>=30)break;points.push_back({{"name",point->name},{"dist",std::sqrt(Squared(origin_,point->position))},{"visited",visited_points_.contains(point->id)},{"id",point->id}});}
        for(const auto& [id,count]:cards_)balls.push_back({{"id",id},{"count",count}});
        const auto ball=PickBall(r,s,nullptr,true);
        Json target=nullptr;if(target_)target=RowJson(*target_);else if(point_target_)target={{"name",point_target_->name},{"kind","point"}};
        return {{"ready",true},{"target",std::move(target)},{"near",std::move(nearby)},{"pointList",std::move(points)},
            {"balls",std::move(balls)},{"ball",ball},{"ballCount",CardCount(r,ball)},
            {"history",history_},{"log",logs_},{"mineLog",mine_logs_},{"tpLog",teleport_log_},{"specialRecords",special_records_},{"work",upkeep_.Work()},{"worldLevel",world_level},
            {"killCount",kill_total_},{"killNames",kill_names_},{"tpCount",teleport_total_},{"stats",{{"attempt",attempts_total_},{"ok",caught_total_},{"fail",failed_total_},{"last",last_error_}}}};
    }
    std::string LivePoints() const {
        std::string out;
        for(const auto& point:live_points_)out+=point.name+"|"+std::to_string(point.position.x)+"|"+std::to_string(point.position.y)+"|"+
            std::to_string(point.position.z)+"|"+std::to_string(point.id)+"|live_entity|"+std::to_string(point.pet)+"|\n";
        return out;
    }
    void ClearSpecial() { special_records_=Json::array();recorded_.clear(); }
    std::string ExportSpecial() const {
        std::string out;
        for(const auto& row:special_records_){if(!out.empty())out+='\n';out+=row["name"].template get<std::string>()+"|"+row["kind"].template get<std::string>()+"|"+
            std::to_string(row["x"].template get<float>())+"|"+std::to_string(row["y"].template get<float>())+"|"+std::to_string(row["z"].template get<float>());}
        return out;
    }
private:
    std::string T(std::string_view key,std::string_view english)const{return text_->Text(key,english);}
    std::string F(std::string_view key,std::string_view english,std::initializer_list<std::string> arguments)const{
        std::vector<std::string_view> values;for(const auto& arg:arguments)values.push_back(arg);return text_->Format(key,english,values);
    }
    void Note(std::string text){NoteTo(logs_,std::move(text));}
    void NoteTo(Json& log,std::string text){
        text=TimeText()+" "+text;notes_.push_back(text);
        log.insert(log.begin(),std::move(text));if(log.size()>120)log.erase(log.end()-1);
    }
    static double Squared(Vec3 a,Vec3 b){const double x=a.x-b.x,y=a.y-b.y,z=a.z-b.z;return x*x+y*y+z*z;}
    bool AtStop(Vec3 stop)const{const double x=origin_.x-stop.x,z=origin_.z-stop.z;return x*x+z*z<=kArrive*kArrive&&std::abs(origin_.y-stop.y)<=kArriveHeight;}
    static bool Alive(const Row& row){return row.hp>0||row.totalHp<=0;}
    // What a stop would capture, kill or protect.
    bool SpotTarget(const Row& row,const Settings& s)const{
        if(Blocked(row,s)||!Alive(row))return false;
        if(Spared(row))return !RecordOnly(row,s);
        if(row.hostile&&KillListed(row,s))return true;
        return mode_!=6&&row.petId>0&&CaptureListed(row,s);
    }
    // rows_ is a finished scan from here, at most kRowsFresh old, and reaches past `reach`, so it shows every kibo within it.
    bool RowsCover(double reach,Clock::time_point now)const{
        return !scan_&&rows_started_!=Clock::time_point{}&&now-rows_started_<=kRowsFresh&&
               Squared(rows_origin_,origin_)<=kArrive*kArrive&&(rows_.size()<kRowLimit||rows_.back().distance>=reach);
    }
    std::string NearbyNames(double radius)const{
        std::string out;unsigned count{};
        for(const auto& row:rows_){if(row.distance>radius||!Alive(row)||out.find(row.name)!=out.npos)continue;
            if(++count>6)break;if(!out.empty())out+=", ";out+=row.name;}
        return out;
    }
    std::string NextStop(Round& round){
        if(round.index<round.stops.size()){
            const auto total=std::to_string(round.stops.size()),done=std::to_string(round.index+1);
            const auto kills=std::to_string(round.kills);const auto went=round.tries>0||round.reached;
            Note(round.index+1<round.stops.size()?
                (went?F("log.spot_progress","Teleported to stop {0}/{1}; {2} listed kibo killed this round; next stop {3}/{1}",{done,total,kills,std::to_string(round.index+2)}):
                      F("log.spot_progress_skip","Skipped stop {0}/{1}; {2} listed kibo killed this round; next stop {3}/{1}",{done,total,kills,std::to_string(round.index+2)})):
                (went?F("log.spot_progress_last","Teleported to stop {0}/{1}, the last one; {2} listed kibo killed this round",{done,total,kills}):
                      F("log.spot_progress_last_skip","Skipped stop {0}/{1}, the last one; {2} listed kibo killed this round",{done,total,kills})));
        }
        if(round.reached)fresh_=false;
        ++round.index;round.phase=Round::Travel;round.tries=0;round.retry_at={};round.reached=false;return "busy";
    }
    void CountKill(const std::string& name){
        ++kill_total_;const auto species=++kill_names_[name];
        if(round_){++round_->kills;++round_->killed[name];}
        Note(F("log.killed","Killed {0} ({1} of this kibo, {2} in all)",{name,std::to_string(species),std::to_string(kill_total_)}));
    }
    static std::string KillSummary(const std::map<std::string,int>& killed){
        std::vector<std::pair<int,std::string>> rows;for(const auto& [name,count]:killed)rows.emplace_back(count,name);
        std::stable_sort(rows.begin(),rows.end(),[](const auto& a,const auto& b){return a.first>b.first;});
        std::string out;for(const auto& [count,name]:rows)out+=(out.empty()?"":", ")+name+" x"+std::to_string(count);
        return out;
    }
    static bool NameMatch(const std::vector<std::string>& names,std::string_view name){return std::any_of(names.begin(),names.end(),[&](const auto& item){return !item.empty()&&name.find(item)!=name.npos;});}
    bool Named(const std::vector<std::string>& list,std::string_view name,int pet)const {
        if(NameMatch(list,name))return true;
        const auto aliases=aliases_.find(pet);
        return aliases!=aliases_.end()&&std::any_of(aliases->second.begin(),aliases->second.end(),[&](const std::string& alias){return NameMatch(list,alias);});
    }
    void AddAlias(int pet, const std::string& name) {
        if (pet <= 0 || name.empty()) return;
        auto& names = aliases_[pet];
        if (std::find(names.begin(), names.end(), name) == names.end()) names.push_back(name);
    }
    void LocalizedNames(Runtime& r) {
        // The shipped catalog provides CN/JP aliases. Resolve the client's own
        // species name as well, so a saved English Nearby name can select static
        // points before that species has entered the currently loaded AOI.
        for (unsigned budget{}; localized_index_ < localized_species_.size() && budget < 4; ++localized_index_, ++budget) {
            auto pet = localized_species_[localized_index_]; bool silent = false;
            auto* row = r.Invoke(r.Method("Azur.Gameplay.Table.TDPetTable", "GetData", "Azur.Gameplay.Table.TDPet",
                {"System.Int32", "System.Boolean"}, true), nullptr, {&pet, &silent});
            if (!row || r.Value<int>(r.Invoke(r.Method("Azur.Gameplay.Table.TDPet", "get_id", "System.Int32"), row)) != pet) continue;
            auto* label = r.Invoke(r.Method("Azur.Gameplay.Table.TDPet", "get_name", "Lens.Gameplay.Modules.BigWorld.Config.LangString"), row);
            if (!label) continue;
            auto* value = r.Invoke(r.Method("Lens.Gameplay.Modules.BigWorld.Config.LangString", "get_value", "System.String"), label);
            if (value) AddAlias(pet, r.View().ReadString(value).value_or(std::string{}));
        }
    }
    bool CaptureListed(const Row& row,const Settings& s)const{
        if constexpr(route_capture::kBossKibo)return false;  // only specials, which Protected() covers
        return route_capture::kWorkKibo?route_capture::WorkPicked(s,row.petId):Named(s.targets,row.name,row.petId);
    }
    // Specials and rare species (TDPet.petrare from the profile's rarePetRarity) are never killed.
    static bool Protected(const Row& row){return row.specialType||row.rare;}
    // What a stop never kills: the boss build kills rare bosses (阿玛尔蒂亚, 柯瑞夏) too and spares only specials.
    static bool Spared(const Row& row){return route_capture::kBossKibo?row.specialType!=0:Protected(row);}
    bool Rare(Runtime& r,int pet){
        if(pet<=0||!rare_rarity_||rare_rarity_>INT32_MAX)return false;
        if(const auto found=rare_.find(pet);found!=rare_.end())return found->second;
        bool silent=false;
        auto* row=r.Invoke(r.Method("Azur.Gameplay.Table.TDPetTable","GetData","Azur.Gameplay.Table.TDPet",
            {"System.Int32","System.Boolean"},true),nullptr,{&pet,&silent});
        const bool rare=row&&r.Value<int>(r.Invoke(r.Method("Azur.Gameplay.Table.TDPet","get_id","System.Int32"),row))==pet&&
            r.Value<std::int32_t>(r.Invoke(r.Method("Azur.Gameplay.Table.TDPet","get_petrare","System.Int32"),row))>=static_cast<std::int32_t>(rare_rarity_);
        return rare_[pet]=rare;
    }
    void Upkeep(Runtime& r,const Settings& s,Clock::time_point now){
        const bool work=route_capture::kWorkKibo&&!s.workPicks.empty();
        if(!s.releaseCaught&&!work&&!(s.autoCraft&&QuickCraft(s)))return;
        const auto note=[&](std::string line){Note(std::move(line));};
        const auto problem=[&](std::string line){problems_.emplace_back(line,std::string{});Note(std::move(line));};
        try{
            if(s.releaseCaught||work)upkeep_.Release(r,now,run_caught_,{s.releaseCaught!=0,work,s.workRelease!=0,s.workMinScore,&s.workPicks,s.workKeepRank,s.workKeepSpecial!=0,s.workKeepRare!=0,s.releaseKeepRank},[&](int pet){return Rare(r,pet);},note,problem);
            if(s.autoCraft&&QuickCraft(s)){
                const auto card=s.craftItem?s.craftItem:PickBall(r,s,nullptr,true);
                upkeep_.Craft(r,card,CardCount(r,card),s.craftThreshold,now,note,problem);
            }
            upkeep_error_.clear();
        }catch(const std::exception& error){
            if(upkeep_error_!=error.what()){
                Note(F("log.upkeep_failed","Release or card crafting failed: {0}",{error.what()}));
                problems_.emplace_back(route_capture::kWorkKibo?T("problem.upkeep_work","Judging the work score, releasing or crafting cards failed")
                    :T("problem.upkeep","Releasing or crafting cards failed"),error.what());
            }
            upkeep_error_=error.what();
        }
    }
    // BossKibo: a boss entity, or a monster of a planned boss species (most spawn as ordinary monsters).
    static bool Planned(const Row& row,const Settings& s){
        return row.boss||(row.petId>0&&std::find(s.bossSpecies.begin(),s.bossSpecies.end(),row.petId)!=s.bossSpecies.end());
    }
    // At a boss of the day every monster near the stop is fought: what spawns there is not known beforehand.
    bool BossRow(const Row& row,const Settings& s)const{return Planned(row,s)||daily_stop_;}
    // How far from the stop a row counts: a boss may have wandered off its spawn point.
    double Reach(const Row& row,const Settings& s,double radius)const{
        if constexpr(route_capture::kBossKibo)if(Planned(row,s)||row.specialType)return std::max<double>(radius,std::clamp(s.bossSearch,20,150));
        return radius;
    }
    bool KillListed(const Row& row,const Settings& s)const{
        if constexpr(route_capture::kBossKibo)return BossRow(row,s)&&s.bossKill&&!row.specialType;
        return !route_capture::kWorkKibo&& Named(mode_==6&&s.killTargets.empty()?s.targets:s.killTargets,row.name,row.petId)&&(mode_==6||!CaptureListed(row,s));}
    bool Blocked(const Row& row,const Settings& s)const{return visited_.contains(row.uuid)||(row.boss&&s.skipBoss)||
        (compatibility_.blockedPetId&&row.petId==static_cast<int>(compatibility_.blockedPetId))||
        (compatibility_.blockedConfigId&&row.configId==static_cast<int>(compatibility_.blockedConfigId));}
    static bool DexEligible(const Row& row,const Settings& s){return row.specialType||row.dex>=0||(s.allowUnknown&&row.petId>0&&row.catchable);}
    static bool RecordOnly(const Row& row,const Settings& s){return row.specialType&&(s.skipSpecial||(s.skipSpecialTypes&&row.specialType<=5&&
        // BossKibo's mask holds the types it does not capture: 0 captures them all.
        ((!route_capture::kBossKibo&&!s.specialMask)||(s.specialMask&(1U<<(row.specialType-1))))));}
    std::string Special(int kind)const {
        switch(kind){
        case 1:return T("special.colorful","Color variant");case 2:return T("special.shiny","Shiny");
        case 3:return T("special.shiny_colorful","Shiny color variant");case 4:return T("special.astral","Astral");case 5:return T("special.shiny_astral","Shiny astral");default:return {};}
    }
    void Record(const Row& row){
        if(!recorded_.insert({world_,row.uuid}).second)return;
        special_records_.push_back({{"name",row.name},{"kind",Special(row.specialType)},{"x",row.position.x},{"y",row.position.y},{"z",row.position.z}});
        Note(F("lua.message_069","Recorded special: {0} ({1})",{row.name,Special(row.specialType)}));
    }
    Json RowJson(const Row& row)const{
        Json result={{"name",row.name},{"uuid",std::to_string(row.uuid)},{"entityId",row.entityId},{"petId",row.petId},{"dist",row.distance},
            {"boss",row.boss},{"catchable",row.catchable},{"hp",row.hp},{"totalHp",row.totalHp},{"kind","creature"}};
        if(row.hpPercent)result["hpPercent"]=*row.hpPercent;
        result["dex"]=row.dex>=0?Json(row.dex):Json(nullptr);return result;
    }
    static Object* Bag(Runtime& r){return r.Invoke(r.Method(kWorld,"get_BagMgr","Azur.Gameplay.PlayerModule.BagManager",{},true));}
    static int CardCount(Runtime& r,std::uint32_t card){
        if(!card||card>INT32_MAX)return 0;auto* bag=Bag(r);if(!bag)return 0;auto id=static_cast<int>(card);
        return r.Value<int>(r.Invoke(r.Method(r.Api().v1.il2cpp_object_get_class(bag),"getItemNumByItemId","System.Int32",{"System.Int32"}),bag,{&id}));
    }
    static int PetCount(Runtime& r){
        Values v(r);auto* store=v.GetGlobal("L_PetStore");
        cabbird::plugins::native::Require(store!=nullptr,"Kibo storage is unavailable");
        auto values=v.CallMethod(store,"getPetList");
        cabbird::plugins::native::Require(!values.empty()&&v.IsTable(values.front()),"Kibo storage list is unavailable");
        return static_cast<int>(v.Keys(values.front()).size());
    }
    void RefreshCards(Runtime& r,const Settings& s){
        const auto now=Clock::now();if(now<next_cards_&&card_signature_==s.ballList&&card_override_==s.ball&&allowed_bits_==s.allowedBalls)return;
        next_cards_=now+std::chrono::seconds(5);card_signature_=s.ballList;card_override_=s.ball;allowed_bits_=s.allowedBalls;
        allowed_.clear();
        if(!s.ballList.empty()){
            for(std::size_t p{};p<s.ballList.size();){auto b=s.ballList.find_first_not_of("0123456789",p);if(b==s.ballList.npos)b=s.ballList.size();
                std::uint32_t id{};auto parsed=std::from_chars(s.ballList.data()+p,s.ballList.data()+b,id);if(parsed.ec==std::errc{}&&id&&id<=INT32_MAX)allowed_.insert(id);p=b+1;}
        }else for(unsigned i{};i<card_ids_.size();++i)if(s.allowedBalls&(1U<<i))allowed_.insert(card_ids_[i]);
        std::set<std::uint32_t> ids(card_ids_.begin(),card_ids_.end());ids.insert(allowed_.begin(),allowed_.end());if(s.ball)ids.insert(s.ball);if(registry_>0)ids.insert(registry_);
        cards_.clear();for(const auto id:ids)cards_[id]=CardCount(r,id);
    }
    std::uint32_t PickBall(Runtime& r,const Settings& s,const Row* row,bool display=false){
        RefreshCards(r,s);
        const auto allowed=[&](std::uint32_t id){return id&&(allowed_.empty()||allowed_.contains(id))&&(display||id!=1000091||(row&&(row->specialType==2||row->specialType==3||row->specialType==5)));};
        // Plain shiny only (not shiny color variant or shiny astral): the prismatic card first while in stock.
        if(s.shinyPrismatic&&row&&row->specialType==2&&allowed(1000091)&&CardCount(r,1000091)>0)return 1000091;
        if(allowed(s.ball))return s.ball;
        auto* manager=cabbird::plugins::native::CaptureManager(r);
        const auto current=manager?r.Value<std::uint32_t>(r.Invoke(r.Method(kManager,"GetCurrentCatchBallId","System.UInt32"),manager)):0;
        if(allowed(current)&&CardCount(r,current)>0)return current;
        std::uint32_t best{};int count{};for(const auto& [id,num]:cards_)if(allowed(id)&&num>count){best=id;count=num;}
        if(best)return best;
        return registry_>0&&allowed(registry_)&&CardCount(r,registry_)>0?static_cast<std::uint32_t>(registry_):0;
    }
    void ResetScan(Runtime& r)noexcept{if(scan_)r.Api().v1.il2cpp_gchandle_free(std::exchange(scan_,nullptr));scan_index_=dex_index_=0;scan_rows_.clear();scan_points_.clear();}
    void Scan(Runtime& r,const Settings& s){
        const auto now=Clock::now();if(!scan_&&now<next_scan_)return;
        if(!scan_){
            auto* list=r.Invoke(r.Method(kEntities,"GetAllMonsters","System.Collections.Generic.List<Lens.Gameplay.Modules.BigWorld.EntityHandle>",{},true));
            cabbird::plugins::native::Require(list!=nullptr,"Live capture entities are unavailable");
            scan_=r.Api().v1.il2cpp_gchandle_new(list,false);cabbird::plugins::native::Require(scan_!=nullptr,"Capture scan root is unavailable");scan_index_=dex_index_=0;scan_rows_.clear();scan_origin_=origin_;
            scan_started_=now;
        }
        auto* list=r.Api().v1.il2cpp_gchandle_get_target(scan_);cabbird::plugins::native::Require(list!=nullptr,"Capture scan root was released");
        auto* cls=r.Api().v1.il2cpp_object_get_class(list);
        const auto count=r.Value<int>(r.Invoke(r.Method(cls,"get_Count","System.Int32"),list));
        cabbird::plugins::native::Require(count>=0&&count<=100000,"Live capture entity count is invalid");
        unsigned heavy{};const auto batch=static_cast<unsigned>(std::clamp(s.scanBatch,1,32));
        for(unsigned budget{};scan_index_<static_cast<std::size_t>(count)&&budget<batch*4&&heavy<batch;++budget){
            auto index=static_cast<int>(scan_index_++);auto* handle=r.Invoke(r.Method(cls,"get_Item",kHandle,{"System.Int32"}),list,{&index});
            auto* data=cabbird::plugins::native::CaptureData(r,handle);if(!data)continue;
            const auto p=r.Value<Vec3>(r.Invoke(r.Method(r.Api().v1.il2cpp_object_get_class(data),"GetPosition","UnityEngine.Vector3"),data),"UnityEngine.Vector3");
            const double limit=std::max<double>({150,static_cast<double>(s.spotRadius),s.radius*2,s.killRadius,s.spotKillRadius});
            const bool in_range=Squared(p,scan_origin_)<=limit*limit;
            if(!in_range&&(!s.livePoints||scan_points_.size()>=200))continue;
            ++heavy;
            auto creature=cabbird::plugins::native::ReadCaptureCreature(r,handle);if(!creature)continue;
            if((compatibility_.blockedPetId&&creature->petId==static_cast<int>(compatibility_.blockedPetId))||
               (compatibility_.blockedConfigId&&creature->configId==static_cast<int>(compatibility_.blockedConfigId)))continue;
            AddAlias(creature->petId, creature->name);
            if(scan_points_.size()<200)scan_points_.push_back({creature->position,creature->name,creature->petId,-creature->entityId,true});
            if(!in_range)continue;
            Row row;static_cast<Creature&>(row)=std::move(*creature);row.distance=std::sqrt(Squared(row.position,origin_));row.rare=Rare(r,row.petId);
            row.hpPercent=cabbird::plugins::native_aura::Aura::RemainingPercent(r,data);
            if(RecordOnly(row,s)){Record(row);visited_.insert(row.uuid);}scan_rows_.push_back(std::move(row));
        }
        if(scan_index_<static_cast<std::size_t>(count))return;
        if(!dex_index_){std::stable_sort(scan_rows_.begin(),scan_rows_.end(),[](const Row& a,const Row& b){return a.distance<b.distance;});if(scan_rows_.size()>kRowLimit)scan_rows_.resize(kRowLimit);}
        for(unsigned budget{};dex_index_<scan_rows_.size()&&budget<batch;++budget,++dex_index_){
            auto& row=scan_rows_[dex_index_];row.dex=LookupDex(r,row.petId,false);
        }
        if(dex_index_<scan_rows_.size())return;
        rows_=std::move(scan_rows_);live_points_=std::move(scan_points_);rows_started_=scan_started_;rows_origin_=scan_origin_;ResetScan(r);
        next_scan_=now+std::chrono::duration_cast<Clock::duration>(std::chrono::duration<float>(std::clamp(s.scanGapSeconds,.2f,10.f)));
    }
    void BuildPoints(const Settings& s,const azur::KiboCatalog& catalog){
        if(!aliases_ready_)Catalog(catalog);
        if(points_.empty()||points_skip_boss_!=s.skipBoss){
            points_.clear();int id{};for(const auto& point:catalog.Points()){
                ++id;if(point.scene!=world_||(s.skipBoss&&point.kind==azur::kKiboBoss))continue;
                if(compatibility_.blockedPetId&&point.species==static_cast<int>(compatibility_.blockedPetId))continue;
                points_.push_back({{point.position.x,point.position.y,point.position.z},point.name_ja.empty()?point.name_zh:point.name_ja,point.species,id,false});
            }
            points_skip_boss_=s.skipBoss;
        }
        std::erase_if(points_,[](const Point& p){return p.live;});
        if(s.livePoints)points_.insert(points_.end(),live_points_.begin(),live_points_.end());
    }
    std::string Travel(Vec3 point,Clock::time_point now,float delay){
        after_arrival_=now+std::chrono::seconds(12);next_teleport_=now+std::chrono::duration_cast<Clock::duration>(std::chrono::duration<float>(delay));
        return "goto|"+std::to_string(point.x)+"|"+std::to_string(point.y)+"|"+std::to_string(point.z);
    }
    void Arrival(Runtime& r,const Settings& s,Clock::time_point now){
        ++teleport_total_;if(round_started_==Clock::time_point{})round_started_=now;
        if(wait_pending_){wait_pending_=false;wait_reached_=true;}
        if(point_target_) {
            if(s.pointOnce)visited_points_.insert(point_target_->id);
            teleport_log_.insert(teleport_log_.begin(),point_target_->name+" @ "+std::to_string(point_target_->position.x)+", "+std::to_string(point_target_->position.z));
            if(teleport_log_.size()>200)teleport_log_.erase(teleport_log_.end()-1);
        }
        if(target_)target_->distance=std::sqrt(Squared(target_->position,origin_));
        after_arrival_=now+std::chrono::duration_cast<Clock::duration>(std::chrono::duration<float>(std::max(1.5f,s.tpDelay)));
        next_capture_=after_arrival_;ResetScan(r);next_scan_={};
    }
    std::string Submit(Runtime& r,const Settings& s,Row row,Clock::time_point now){
        if(cabbird::plugins::native::CaptureWorldId(r)!=world_){target_.reset();return "busy";}
        auto current=cabbird::plugins::native::ReadCaptureCreature(r,cabbird::plugins::native::CaptureHandleOf(r,row.entityId));
        if(!current||current->uuid!=row.uuid){target_.reset();return "idle|"+T("lua.message_151","Target entity changed; searching again");}
        static_cast<Creature&>(row)=std::move(*current);row.distance=std::sqrt(Squared(row.position,origin_));
        if(row.distance>6){
            target_=row;if(now<next_teleport_)return "busy";return Travel(row.position,now,s.tpDelay);
        }
        if(RecordOnly(row,s)){Record(row);visited_.insert(row.uuid);target_.reset();return "idle|"+T("lua.message_156","Special individual recorded");}
        if(!row.catchable&&row.boss){
            if(s.weakenBoss){kill_=Kill{row,world_,0,true};target_.reset();return "busy|"+T("lua.message_153","Boss is not catchable; weakening");}
            visited_.insert(row.uuid);target_.reset();return "idle|"+T("lua.message_154","Boss requires weakening; skipped");
        }
        if(s.requireCatchable&&!row.catchable&&!row.specialType){visited_.insert(row.uuid);target_.reset();return "idle";}
        row.dex=LookupDex(r,row.petId,true);
        if(!DexEligible(row,s)||(mode_!=1&&mode_!=4&&mode_!=5&&mode_!=6&&!Protected(row)&&row.dex>=s.dexLimit)){
            visited_.insert(row.uuid);target_.reset();return "idle";
        }
        StartFlight(r,s,row);target_.reset();return "busy|"+T("lua.message_097","Capture submitted; waiting for confirmation");
    }
    void StartFlight(Runtime& r,const Settings& s,const Row& row){
        if(std::any_of(flights_.begin(),flights_.end(),[&](const Flight& f){return f.row.uuid==row.uuid;}))return;
        const auto ball=PickBall(r,s,&row);
        cabbird::plugins::native::Require(ball!=0,"No allowed capture card is available");
        Transaction::Request request{};request.token=++next_token_;request.petId=row.petId;request.specialType=row.specialType;
        request.worldId=world_;request.entityId=row.entityId;request.uuid=row.uuid;request.position={row.position.x,row.position.y,row.position.z};
        request.radius=std::max<double>(25,mode_==5||mode_==6?s.spotRadius:s.radius);request.ball=ball;
        request.waitSeconds=mode_==1?s.mapWait:mode_==2?s.dexWait:s.waitSeconds;request.requireCatchable=s.requireCatchable&&!row.specialType;
        flights_.push_back({request.token,row,ball,world_});
        ++attempts_total_;
        try{transactions_.Begin(r,request);}catch(...){
            // Begin owns any network side effect before it can throw. A failed
            // preparation creates no transaction; remove only that local row.
            if(!transactions_.Has(request.token)){
                flights_.pop_back();++failed_total_;
                if(++attempts_[row.uuid]>=(mode_==5||mode_==6?s.spotAttempts:5))visited_.insert(row.uuid);
            }
            throw;
        }
        next_cards_={};
    }
    void ResolveFlights(Runtime& r,const Settings& s){
        const auto now=Clock::now();
        for(auto it=flights_.begin();it!=flights_.end();){
            bool done{},success{};std::string error;
            if(!it->verifying){
                const auto result=transactions_.Poll(r,it->token);if(!result.Terminal()){++it;continue;}
                if(!transactions_.Forget(r,it->token)){++it;continue;}
                success=result.success&&result.stage==Transaction::Stage::Complete;error=result.error;
                if(result.cancelled||world_!=it->world){it=flights_.erase(it);continue;}
                else if(success&&s.verifyCapture){it->verifying=true;it->verify_until=now+std::chrono::seconds(8);dex_.erase(it->row.petId);}
                else done=true;
            }
            if(it->verifying){
                auto current=cabbird::plugins::native::ReadCaptureCreature(r,cabbird::plugins::native::CaptureHandleOf(r,it->row.entityId));
                const auto count=LookupDex(r,it->row.petId,true);
                success=!current||current->uuid!=it->row.uuid||current->hp<=0||(it->row.dex>=0&&count>it->row.dex);
                if(success)done=true;
                else if(now>=it->verify_until){done=true;error=T("lua.message_058","Capture unconfirmed: dex unchanged and entity still present");}
            }
            if(!done){++it;continue;}
            const auto row=it->row;const auto after=LookupDex(r,row.petId,true);
            if(success){++caught_total_;++run_caught_;visited_.insert(row.uuid);attempts_.erase(row.uuid);}
            else{
                ++failed_total_;last_error_=error;const auto count=++attempts_[row.uuid];
                Note(F("log.capture_failed","Capture failed: {0} ({1})",{row.name,error}));
                if(count>=(mode_==5||mode_==6?s.spotAttempts:5)&&(!(mode_==5||mode_==6)||!row.specialType))visited_.insert(row.uuid);
                else if(mode_!=5&&mode_!=6)target_=row;
            }
            history_.insert(history_.begin(),Json{{"t",TimeText()},{"name",row.name},{"before",std::max(0,row.dex)},
                {"after",success?std::max(after,std::max(0,row.dex)+1):std::max(0,row.dex)},{"ok",success},{"ball",it->ball},{"ballName",CardLabel(it->ball)},{"special",Special(row.specialType)}});
            if(history_.size()>50)history_.erase(history_.end()-1);
            if(mode_!=5&&mode_!=6)next_capture_=now+std::chrono::duration_cast<Clock::duration>(std::chrono::duration<float>(s.capDelay));
            next_scan_={};next_cards_={};
            it=flights_.erase(it);
        }
    }
    // A kill is over. A boss with more than one HP bar looks dead between bars, so the boss build
    // keeps the entity in play and stays at the stop for bossLinger seconds to see it come back.
    void KillDone(const Row& row,const Settings& s,Clock::time_point now){
        // row belongs to kill_, so finish using it before resetting the job.
        bool linger=false;
        if constexpr(route_capture::kBossKibo)linger=BossRow(row,s);
        if(linger)linger_until_=now+std::chrono::seconds(std::clamp(s.bossLinger,0,60));
        else visited_.insert(row.uuid);
        kill_.reset();next_scan_={};
    }
    static bool GoneAfterHit(Runtime& r,Object* handle,const Kill& job){
        if(job.weaken||!job.attacked)return false;
        // ReadCaptureCreature can also be empty for a replacement with the same entity ID.
        auto* data=cabbird::plugins::native::CaptureData(r,handle);
        if(data&&(!r.Is(data,r.Class("Lens.Gameplay.Modules.BigWorld.MonsterData"))||
                  r.Read<std::uint64_t>(data,"UUID","System.UInt64")!=job.row.uuid))return false;
        return cabbird::plugins::native_aura::Aura::IsDead(r,job.row.entityId);
    }
    std::string StartKill(const Row& row,const Settings& s,Clock::time_point now){
        kill_=Kill{row,world_,0,false};
        if(row.distance>20)return Travel(row.position,now,s.tpDelay);
        return "busy|"+F("lua.message_079","Killing {0}",{row.name});
    }
    std::string KillTick(Runtime& r,const Settings& s,Clock::time_point now){
        auto& job=*kill_;
        if(job.world!=world_||cabbird::plugins::native::CaptureWorldId(r)!=job.world){kill_.reset();kill_queue_.clear();return "idle";}
        auto* handle=cabbird::plugins::native::CaptureHandleOf(r,job.row.entityId);
        auto current=cabbird::plugins::native::ReadCaptureCreature(r,handle);
        if(!current||current->uuid!=job.row.uuid){
            if(!current&&GoneAfterHit(r,handle,job))CountKill(job.row.name);
            if(!job.weaken)KillDone(job.row,s,now);else{visited_.insert(job.row.uuid);kill_.reset();next_scan_={};}
            return "idle";
        }
        // The kill was queued from a scan; a special type showing up since then still wins: stop and let the next scan capture it.
        if(!job.weaken&&current->specialType){kill_.reset();next_scan_={};return "idle";}
        if(job.weaken&&current->catchable){
            Row row=job.row;static_cast<Creature&>(row)=*current;kill_.reset();
            if constexpr(route_capture::kBossKibo){StartFlight(r,s,row);return "busy|"+T("lua.message_097","Capture submitted; waiting for confirmation");}
            target_=row;return Submit(r,s,row,now);
        }
        // Under the HP lock the boss build waits for the game to call it catchable, up to the hit limit below.
        if(job.weaken&&!route_capture::kBossKibo){
            const auto percent=cabbird::plugins::native_aura::Aura::RemainingPercent(r,cabbird::plugins::native::CaptureData(r,handle));
            if(!percent||*percent<=s.hpPercent){
                visited_.insert(current->uuid);kill_.reset();
                if(!percent)return "ERR|"+T("status.hp_unavailable","Cannot verify target HP. Skipping weakening.");
                return "ERR|"+T("lua.message_117","Target HP is below the weakening threshold but still not catchable; skipping");
            }
        }
        if constexpr(route_capture::kBossKibo){
            // A boss takes long: give up only once its HP has not fallen for bossStall seconds.
            const float left=current->hp+current->totalHp;
            if(job.left<0||left<job.left){job.left=left;job.progress=now;}
            ++job.hits;
            if(now-job.progress>std::chrono::seconds(std::clamp(s.bossStall,5,300))){
                // A weakened special keeps the game's HP lock until it is let go.
                if(job.weaken)aura_.Stop(r.Api());
                visited_.insert(job.row.uuid);kill_.reset();return "idle";
            }
        }else if(++job.hits>(job.weaken?20:50)){visited_.insert(job.row.uuid);kill_.reset();return "idle";}
        if(Squared(origin_,current->position)>std::pow(mode_==5||mode_==6?s.spotKillRadius:s.killRadius,2))return Travel(current->position,now,s.tpDelay);
        // The boss build weakens under the game's HP lock, so a burst cannot kill the special it wants.
        const bool locked=route_capture::kBossKibo&&job.weaken;
        const auto hits=job.weaken&&!locked?1:std::clamp(mode_==5||mode_==6?s.spotKillHits:s.killHits,1,64);
        // The aura leaves rare species alone unless told; the boss build kills its rare bosses (a special stopped the kill above).
        const bool rare=job.weaken||(route_capture::kBossKibo&&job.row.rare);
        const auto result=aura_.HitTarget(r.Api(),job.row.entityId,job.row.uuid,rare,static_cast<std::uint32_t>(hits),locked);
        cabbird::plugins::native::Require(result.error.empty(),result.error);
        if(result.hits)job.attacked=true;
        if(result.kills){CountKill(job.row.name);KillDone(job.row,s,now);return "idle";}
        return "busy|"+F("lua.message_072","Killing {0} (attempt {1})",{job.row.name,std::to_string(job.hits)});
    }
    std::string SpotTick(Runtime& r,const Settings& s,Clock::time_point now){
        // Recorded stops changed: rebuild the round from the new list.
        if(round_&&round_->phase!=Round::Finish&&round_->source!=s.spots)round_.reset();
        if(!round_){
            Round round;const double merge=std::clamp(s.spotRadius*.5,6.0,15.0);
            for(const auto& point:s.spots)if(point.scene==world_){Vec3 p{float(point.x),float(point.y),float(point.z)};
                if(std::none_of(round.stops.begin(),round.stops.end(),[&](Vec3 prior){return Squared(p,prior)<=merge*merge;}))round.stops.push_back(p);}
            if(round.stops.empty())return "idle|"+(route_capture::kWorkKibo?T("work.no_points","▲ The ticked work kibo do not appear on this map"):
                route_capture::kBossKibo?T("boss.no_points","▲ No ticked boss on this map; tick them in the Bosses tab"):
                T("lua.message_070","No stops recorded; use Record current position in the Stops tab"));
#if defined(AZUR_BOSS_KIBO)
            // The game knows which bosses are up: the beaten ones are left out and the bosses of the day added.
            auto live=boss_live_.Stops(r,world_,round.stops,boss_points_[world_],s.bossDaily!=0,merge);
            round.stops.clear();
            for(const auto& stop:live.stops){round.stops.push_back(stop.position);round.daily.push_back(stop.daily);}
            Note(F("boss.live","Bosses up on this map: {0} of the planned points ({1} still respawning), {2} of the day, {3} not in the catalog",
                {std::to_string(round.stops.size()-live.daily-live.extra),std::to_string(live.absent),std::to_string(live.daily),std::to_string(live.extra)}));
#endif
            if(mode_!=6&&!route_capture::kWorkKibo&&!route_capture::kBossKibo&&s.targets.empty()&&s.killTargets.empty())return "idle|"+T("lua.message_071","Add kibo to capture or kill in the Targets tab");
            round.source=s.spots;
            round_=std::move(round);
        }
        auto& round=*round_;
        if(round.index>=round.stops.size())round.phase=Round::Finish;
        if(round.phase==Round::Finish){
            daily_stop_=false;
            if(!flights_.empty())return "busy|"+T("lua.message_097","Capture submitted; waiting for confirmation");
            if(round.finish_at==Clock::time_point{})round.finish_at=now+std::chrono::seconds(2);
            if(now<round.finish_at)return "busy";
            if(!round.release_done){round.release_done=true;
                if(mode_!=6&&s.killOnFull&&PetCount(r)>=s.releaseThreshold){round_.reset();return "killmode|0|"+T("lua.message_116","Storage threshold reached; switching to kill");}
                if(mode_!=6&&!s.killOnFull&&s.autoRelease&&PetCount(r)>=s.releaseThreshold)return "release|";
            }
            if(!round.craft_done){round.craft_done=true;if(s.autoCraft&&!QuickCraft(s)&&CardCount(r,PickBall(r,s,nullptr,true))<s.craftThreshold)return "craft|";}
            return RoundDone(s,now,-1);
        }
        const auto stop=round.stops[round.index];const auto key=PointKey(stop);const auto number=std::to_string(round.index+1);
        daily_stop_=round.index<round.daily.size()&&round.daily[round.index];
        const double radius=mode_==6?s.spotKillRadius:s.spotRadius;
        if(fresh_&&fresh_until_==Clock::time_point{})fresh_until_=now+std::chrono::seconds(fresh_limit_);
        const bool fresh=fresh_&&now<fresh_until_;
        if(round.phase==Round::Travel){
            if(empty_stops_[key]>=3&&mode_!=6&&!route_capture::kBossKibo){
                if(empty_stops_[key]==3){empty_stops_[key]=4;Note(F("log.spot_dead","Stop {0} had no target for 3 rounds; skipping it from now on",{number}));}
                return NextStop(round);
            }
            if(!AtStop(stop)){
                const auto total=std::to_string(round.stops.size());
                const double dx=origin_.x-stop.x,dz=origin_.z-stop.z;const auto away=std::to_string(std::lround(std::sqrt(dx*dx+dz*dz)));
                if(!fresh&&round.tries>=std::clamp(s.tpRetries,1,100)){
                    fresh_=false;
                    Note(F("log.spot_unreached","Stop {0}/{1} was not reached after {2} teleports ({3} m away); skipped",
                        {number,total,std::to_string(round.tries),away}));
                    return NextStop(round);
                }
                if(round.tries>0){
                    // Not there yet: teleport again after the adjustable pause.
                    if(round.retry_at==Clock::time_point{})
                        round.retry_at=now+std::chrono::duration_cast<Clock::duration>(std::chrono::duration<float>(std::clamp(s.tpRetryGap,0.f,15.f)));
                    if(now<round.retry_at)return "busy";
                    Note(F("log.spot_retry","Stop {0}/{1} is {2} m away; teleporting again ({3})",{number,total,away,std::to_string(round.tries)}));
                }else{
                    const double reach=std::sqrt(Squared(origin_,stop))+radius;
                    if(!fresh&&reach<=kLoadedReach&&RowsCover(reach,now)&&std::none_of(rows_.begin(),rows_.end(),[&](const Row& row){
                            return Squared(row.position,stop)<=std::pow(Reach(row,s,radius),2)&&SpotTarget(row,s);})){
                        Note(F("log.spot_precheck","Stop {0} has no live target; not teleporting",{number}));
                        return NextStop(round);
                    }
                }
                ++round.tries;round.retry_at={};return Travel(stop,now,s.tpDelay);
            }
            round.reached=true;round.tries=0;
            Note(F("log.spot_arrived","Arrived at stop {0}/{1}; waiting for kibo to load",{number,std::to_string(round.stops.size())}));
            if(round_started_==Clock::time_point{})round_started_=now;
            // Kibo load after landing: only a scan begun after the landing time may kill or capture them.
            const auto land=std::chrono::duration<float>(std::clamp(s.spotLandSeconds,0.f,15.f));
            round.phase=Round::Settle;round.landed=now+std::chrono::duration_cast<Clock::duration>(land);
            round.settle=fresh?std::max(s.spotSettleSeconds,kFreshSettle):s.spotSettleSeconds;
            round.settle_until=std::max(now+std::chrono::seconds(round.settle),round.landed+std::chrono::seconds(1));
            round.activity=false;next_scan_={};
        }
        if(scan_)return "busy|"+T("lua.message_084","Scanning nearby kibo");
        const bool landed=rows_started_>=round.landed;
        if(!landed&&now>=round.landed)next_scan_={};
        if(!kill_queue_.empty()){auto row=kill_queue_.front();kill_queue_.pop_front();return StartKill(row,s,now);}
        unsigned queued{};
        for(auto& row:rows_){
            if(row.distance>Reach(row,s,radius)||Blocked(row,s))continue;
            if(!row.specialType&&!landed)continue;
            if(Spared(row)){if(RecordOnly(row,s)){Record(row);visited_.insert(row.uuid);continue;}}
            else if(row.hostile&&KillListed(row,s)){
                if(!std::any_of(kill_queue_.begin(),kill_queue_.end(),[&](const Row& prior){return prior.uuid==row.uuid;})&&queued<8){kill_queue_.push_back(row);++queued;round.activity=true;}
                if(!s.groupKill)break;continue;
            }else if(mode_==6||!CaptureListed(row,s))continue;
            if(row.petId<=0&&!row.specialType)continue;  // beasts: enemies with no kibo species
            if(std::any_of(flights_.begin(),flights_.end(),[&](const Flight& flight){return flight.row.uuid==row.uuid;}))continue;
            if(now<round.next_submit||flights_.size()>=8||(!s.spotBatch&&!flights_.empty()))continue;
            if constexpr(route_capture::kBossKibo){
                if(row.distance>radius){
                    // A boss or special out of reach: followed for as many teleports as a route stop gets.
                    if(++chases_[row.uuid]>std::clamp(s.tpRetries,1,100)){visited_.insert(row.uuid);continue;}
                    round.activity=true;return Travel(row.position,now,s.tpDelay);
                }
                if(BossRow(row,s)&&!row.catchable&&s.weakenBoss){
                    kill_=Kill{row,world_,0,true};round.activity=true;
                    return "busy|"+T("lua.message_153","Boss is not catchable; weakening");
                }
            }
            StartFlight(r,s,row);round.next_submit=now+std::chrono::duration_cast<Clock::duration>(std::chrono::duration<float>(s.spotStagger));
            round.phase=Round::Capture;round.activity=true;
            break;
        }
        if(!kill_queue_.empty()){auto row=kill_queue_.front();kill_queue_.pop_front();return StartKill(row,s,now);}
        if(!flights_.empty())return "busy|"+F("lua.message_094","Stop {0}: waiting for {1} capture results",{std::to_string(round.index+1),std::to_string(flights_.size())});
        if(round.phase==Round::Capture&&now<next_capture_)return "busy";
        if(now<linger_until_){
            return "busy|"+F("boss.linger","Boss down; watching for its next HP bar ({0}s)",
                {std::to_string(std::chrono::duration_cast<std::chrono::seconds>(linger_until_-now).count()+1)});
        }
        // A scan begun after landing shows what this stop holds: leave once its targets are
        // handled, or at once when only unlisted kibo have loaded.
        if(landed&&std::none_of(rows_.begin(),rows_.end(),[&](const Row& row){return row.distance<=Reach(row,s,radius)&&SpotTarget(row,s);})){
            if(round.activity){empty_stops_[key]=0;return NextStop(round);}
            const auto nearby=NearbyNames(radius);
            if(!nearby.empty()){
                ++empty_stops_[key];
                Note(F("log.spot_others","Stop {0} has only unlisted kibo ({1}); going on",{number,nearby}));
                return NextStop(round);
            }
        }
        if(now<round.settle_until||!landed)return "busy|"+F("lua.message_092","Loading stop {0} ({1}s)",{number,std::to_string(std::max<std::int64_t>(0,std::chrono::duration_cast<std::chrono::seconds>(round.settle_until-now).count()))});
        if(!round.activity)Note(F("log.spot_empty","Stop {0} had no listed kibo after {1} s; skipped",{number,std::to_string(round.settle)}));
        if(round.activity)empty_stops_[key]=0;else if(!fresh_)++empty_stops_[key];
        return NextStop(round);
    }
    std::string RoundDone(const Settings& s,Clock::time_point now,int forced){
        const auto start=round_started_==Clock::time_point{}?now:round_started_;
        const auto seconds=forced>=0?forced:std::max<std::int64_t>(0,std::chrono::duration_cast<std::chrono::seconds>(start+std::chrono::seconds(s.respawnSeconds)-now).count());
        if(forced<0&&round_){
            const auto summary=KillSummary(round_->killed);
            Note(summary.empty()?F("log.round_kills_none","{0} listed kibo killed this round",{std::to_string(round_->kills)}):
                F("log.round_kills","{0} listed kibo killed this round: {1}",{std::to_string(round_->kills),summary}));
        }
        round_.reset();round_started_={};visited_.clear();visited_points_.clear();attempts_.clear();chases_.clear();wait_pending_=wait_reached_=false;
        if(forced<0)Note(F("log.round_done","Round finished; next round in {0} s",{std::to_string(seconds)}));
        return "wait|"+std::to_string(seconds)+"|"+(forced>=0?
            T("lua.message_137","No listed stops found; retrying in 60 seconds"):
            T("status.round_finished","Round finished; waiting for respawn"));
    }
    static std::string PointKey(Vec3 p){return std::to_string(std::lround(p.x))+","+std::to_string(std::lround(p.y))+","+std::to_string(std::lround(p.z));}
    static std::string TimeText(){SYSTEMTIME time{};GetLocalTime(&time);char text[16]{};std::snprintf(text,sizeof(text),"%02u:%02u:%02u",time.wHour,time.wMinute,time.wSecond);return text;}
    std::string CardLabel(std::uint32_t id)const{
        switch(id){case 1000001:return T("card.1000001","Ordinary card");case 1000002:return T("card.1000002","Curious card");
        case 1000003:return T("card.1000003","Precious card");case 1000004:return T("card.1000004","Shining card");case 1000005:return T("card.1000005","Gilded card");
        case 1000006:return T("card.1000006","Superb card");case 1000007:return T("card.1000007","Exquisite card");case 1000008:return T("card.1000008","Outstanding card");
        case 1000009:return T("card.1000009","Card 1000009");case 1000091:return T("card.1000091","Prismatic card");default:return std::to_string(id);}
    }
    const cabbird::sdk::Localizer* text_{};
    cabbird::plugins::native_aura::Compatibility compatibility_;
    cabbird::plugins::native_aura::Aura aura_;
    Transaction transactions_;
    route_capture::Upkeep upkeep_;
    std::map<int,bool> rare_;std::uint32_t rare_rarity_{};std::uint64_t run_caught_{};std::string upkeep_error_;
    Clock::time_point scan_started_{},rows_started_{};Vec3 rows_origin_{};std::vector<std::string> notes_;
    int world_{},mode_{},registry_{},points_skip_boss_{-1};Vec3 origin_{},scan_origin_{};
    CabbirdIl2CppGCHandleV1 scan_{};std::size_t scan_index_{},dex_index_{};
    std::vector<Row> scan_rows_,rows_;std::vector<Point> points_,scan_points_,live_points_;
    std::optional<Row> target_;std::optional<Point> point_target_;std::optional<Kill> kill_;std::deque<Row> kill_queue_;
    std::optional<Round> round_;
    std::vector<Flight> flights_;std::uint64_t next_token_{};
    std::set<std::uint64_t> visited_;std::set<int> visited_points_;std::map<std::uint64_t,int> attempts_;
    std::map<std::uint64_t,int> chases_;  // BossKibo: teleports after a boss or special that is out of reach
    std::map<std::string,int> empty_stops_,kill_names_;std::set<std::pair<int,std::uint64_t>> recorded_;std::map<int,int> dex_;
    std::map<int,std::vector<std::string>> aliases_;bool aliases_ready_{};
    std::vector<int> localized_species_;std::size_t localized_index_{};
    std::map<std::uint32_t,int> cards_;std::set<std::uint32_t> allowed_;std::string card_signature_;std::uint32_t card_override_{},allowed_bits_{};
    inline static constexpr std::array<std::uint32_t,10> card_ids_{1000001,1000002,1000003,1000004,1000005,1000006,1000007,1000008,1000009,1000091};
    Clock::time_point next_scan_{},next_cards_{},next_capture_{},next_teleport_{},after_arrival_{},round_started_{};
    Clock::time_point linger_until_{};
    bool daily_stop_{};  // BossKibo: the boss of the current stop has no known species (a boss of the day, a beast)
    std::map<std::int32_t,std::vector<Vec3>> boss_points_;  // BossKibo: the catalog's boss points by map
#if defined(AZUR_BOSS_KIBO)
    BossLive boss_live_;
#endif  // BossKibo: stay at the stop until then after a boss kill
    bool wait_pending_{},wait_reached_{},check_storage_{},fresh_{};int fresh_limit_{};Clock::time_point fresh_until_{};
    int world_level_{};bool world_level_noted_{};Clock::time_point next_world_level_{};
    Json history_{Json::array()};
    Json logs_{Json::array()};
    std::vector<std::pair<std::string, std::string>> problems_;
    Json mine_logs_{Json::array()};
    Json teleport_log_{Json::array()};
    Json special_records_{Json::array()};
    std::uint64_t attempts_total_{},caught_total_{},failed_total_{},kill_total_{},teleport_total_{};
    std::string last_error_;
};
}
