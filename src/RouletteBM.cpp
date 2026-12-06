// RouletteBM: a contract drawn at random for a mission of Hitman: Blood Money (how each target
// must die, in which disguise, with which complications), followed live while the mission is
// played. A Requiem mod: it talks to the game only through sdk/RequiemMod.h (version 3).
//
// The contract is drawn from its tab of Requiem's F9 menu, before the briefing, so that the
// weapons it asks for can be brought; it is kept (contract.txt) until it is cleared or drawn
// again, and shown at the top right of the screen while its mission is played.
//
// What a mission holds (its targets and the clothes its people would give 47) is written into
// the code (RouletteMissions.inc) and recorded again each time the mission is played
// (missions\<mission>.txt in the mod's folder, which wins). tools/roulette_missions.py turns
// the recordings into the code.
//
// Followed live:
//  - a target's death: an accident, else the weapon the level recorded for him or the last
//    one that harmed him (RequiemApi::ActorDeath), and whether 47 dealt it;
//  - the clothes 47 wears at that moment (RequiemApi::HitmanSuit: every variant of a uniform
//    counts);
//  - the complications from the mission's counts (RequiemApi::Rating).
#include "RequiemMod.h"

#include <windows.h>
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <random>
#include <set>
#include <sstream>
#include <string>
#include <vector>

namespace
{
    const RequiemApi* g_api = nullptr;

    // ------------------------------------------------------------------ the contract

    enum class Method
    {
        FiberWire,
        Silverballer,
        Pistol,
        Smg,
        Shotgun,
        AssaultRifle,
        Sniper,
        Melee,
        Poison,
        Accident,
        Explosive,
        Count
    };

    enum class Complication
    {
        SilentAssassin,
        OnlyTargets,
        NoBodiesFound,
        NeverSpotted,
        NoWitnesses,
        Count
    };

    enum class Status { Pending, Done, Failed };

    struct TargetRule
    {
        std::string path;            // the level's name of the target
        std::string label;           // readable: "Don chilean"
        Method method = Method::FiberWire;
        std::string disguise;        // suit key ("ChileanGuard"), empty for 47's own suit
        std::string disguiseLabel;   // readable: "Chilean guard"
        Status status = Status::Pending;
        int usedMethod = -1;         // how he died, a Method, -1 unknown (or not dead yet)
        bool byOther = false;        // killed by someone else than 47
        std::string usedDisguise;    // readable label of what 47 wore then, empty for his own suit
    };

    struct ComplicationRule
    {
        Complication what = Complication::SilentAssassin;
        bool broken = false;         // now (a witness dealt with lets "no witnesses" hold again)
    };

    struct Contract
    {
        bool valid = false;
        std::string mission;         // "M01"
        std::string title;           // "A Vintage Year"
        std::vector<TargetRule> targets;
        std::vector<ComplicationRule> complications;
        bool active = false;         // its mission is being played
        bool complete = false;       // every target dead as asked
    };

    const char* MethodName(Method method)
    {
        static const char* const names[] = {"Fiber wire", "Silverballer", "Any pistol", "Submachine gun", "Shotgun",
                                            "Assault rifle", "Sniper rifle", "Melee weapon", "Poison", "Accident",
                                            "Explosive"};
        return int(method) >= 0 && int(method) < int(std::size(names)) ? names[int(method)] : "?";
    }

    const char* ComplicationName(Complication complication)
    {
        static const char* const names[] = {"Silent Assassin", "Kill only the targets", "No bodies found",
                                            "Never spotted", "No witnesses"};
        return int(complication) >= 0 && int(complication) < int(std::size(names)) ? names[int(complication)] : "?";
    }

    // What the briefing must give 47 for a method, for the note under the contract.
    const char* Gear(Method m)
    {
        switch (m)
        {
        case Method::Silverballer: return "the Silverballer";
        case Method::Pistol: return "a pistol";
        case Method::Smg: return "a submachine gun";
        case Method::Shotgun: return "a shotgun";
        case Method::AssaultRifle: return "an assault rifle";
        case Method::Sniper: return "a sniper rifle";
        case Method::Poison: return "the poison syringe";
        case Method::Explosive: return "the remote bomb";
        default: return nullptr;
        }
    }

    // RequiemWeapon to Method; an accident comes from the death itself.
    int MethodOfWeapon(int weapon)
    {
        switch (weapon)
        {
        case REQUIEM_WEAPON_FIBER_WIRE: return int(Method::FiberWire);
        case REQUIEM_WEAPON_SILVERBALLER: return int(Method::Silverballer);
        case REQUIEM_WEAPON_PISTOL: return int(Method::Pistol);
        case REQUIEM_WEAPON_SMG: return int(Method::Smg);
        case REQUIEM_WEAPON_SHOTGUN: return int(Method::Shotgun);
        case REQUIEM_WEAPON_ASSAULT_RIFLE: return int(Method::AssaultRifle);
        case REQUIEM_WEAPON_SNIPER: return int(Method::Sniper);
        case REQUIEM_WEAPON_MELEE: return int(Method::Melee);
        case REQUIEM_WEAPON_POISON: return int(Method::Poison);
        case REQUIEM_WEAPON_EXPLOSIVE: return int(Method::Explosive);
        default: return -1;
        }
    }

    // A pistol of any kind satisfies "any pistol", the Silverballer included.
    bool Satisfies(Method asked, int used)
    {
        if (used < 0)
            return false;
        if (asked == Method::Pistol)
            return used == int(Method::Pistol) || used == int(Method::Silverballer);
        return used == int(asked);
    }

    // ------------------------------------------------------------------ files

    std::wstring Widen(const std::string& utf8)
    {
        const int size = MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), -1, nullptr, 0);
        std::wstring out(size > 0 ? size - 1 : 0, L'\0');
        if (size > 1)
            MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), -1, out.data(), size);
        return out;
    }

    std::wstring g_folder;   // the mod's folder (Requiem\mods\RouletteBM)

    std::wstring MissionFile(const std::string& id)
    {
        const std::wstring folder = g_folder + L"\\missions";
        CreateDirectoryW(folder.c_str(), nullptr);
        return folder + L"\\" + Widen(id) + L".txt";
    }

    bool ReadText(const std::wstring& path, std::string& text)
    {
        std::ifstream in(path, std::ios::binary);
        if (!in)
            return false;
        std::ostringstream all;
        all << in.rdbuf();
        text = all.str();
        return true;
    }

    void WriteText(const std::wstring& path, const std::string& text)
    {
        std::ofstream out(path, std::ios::binary | std::ios::trunc);
        out << text;
    }

    std::vector<std::string> Split(const std::string& s, char sep)
    {
        std::vector<std::string> parts;
        std::string part;
        std::istringstream in(s);
        while (std::getline(in, part, sep))
            parts.push_back(part);
        return parts;
    }

    // The mod's settings (settings.ini): the menu's choices, the HUD, the automated test.
    struct Settings
    {
        int hud = 1;
        int complications = 1;
        int disguises = 1;
        std::string test;     // "8" or "8 kill": the first target brought before 47 (or killed) 8 s in
    };
    Settings g_settings;

    void LoadSettings()
    {
        std::string text;
        if (!ReadText(g_folder + L"\\settings.ini", text))
            return;
        std::istringstream in(text);
        std::string line;
        while (std::getline(in, line))
        {
            if (!line.empty() && line.back() == '\r')
                line.pop_back();
            const size_t eq = line.find('=');
            if (eq == std::string::npos)
                continue;
            const std::string key = line.substr(0, eq), value = line.substr(eq + 1);
            if (key == "hud")
                g_settings.hud = std::atoi(value.c_str()) != 0;
            else if (key == "complications")
                g_settings.complications = std::clamp(std::atoi(value.c_str()), 0, 3);
            else if (key == "disguises")
                g_settings.disguises = std::atoi(value.c_str()) != 0;
            else if (key == "test")
                g_settings.test = value;
        }
    }

    void SaveSettings()
    {
        std::string text = "hud=" + std::to_string(g_settings.hud) + "\n";
        text += "complications=" + std::to_string(g_settings.complications) + "\n";
        text += "disguises=" + std::to_string(g_settings.disguises) + "\n";
        if (!g_settings.test.empty())
            text += "test=" + g_settings.test + "\n";
        WriteText(g_folder + L"\\settings.ini", text);
    }

    // ------------------------------------------------------------------ what a mission holds

    struct TargetData
    {
        std::string path, label;
    };
    struct DisguiseData
    {
        std::string key, label;
        std::set<std::string> wornBy; // targets wearing it (a target cannot die in his own clothes)
        bool wornByOthers = true;     // someone else than a target wears it
    };
    struct MissionData
    {
        std::string id, title;
        std::vector<TargetData> targets;
        std::vector<DisguiseData> disguises;
    };

    struct Builtin
    {
        const char* id;
        const char* title;
        const char* data; // lines as the recorded files have them
    };
#include "RouletteMissions.inc"

    // "target\t<path>\t<label>"
    // "disguise\t<key>\t<label>\t<targets wearing it, comma-separated>\t<worn by others, 0/1>"
    void Parse(const std::string& text, MissionData& m)
    {
        std::istringstream in(text);
        std::string line;
        while (std::getline(in, line))
        {
            if (!line.empty() && line.back() == '\r')
                line.pop_back();
            const auto f = Split(line, '\t');
            if (f.size() >= 3 && f[0] == "target")
                m.targets.push_back({f[1], f[2]});
            else if (f.size() >= 3 && f[0] == "disguise")
            {
                DisguiseData d{f[1], f[2]};
                if (f.size() >= 4)
                    for (const std::string& t : Split(f[3], ','))
                        if (!t.empty())
                            d.wornBy.insert(t);
                d.wornByOthers = f.size() < 5 || f[4] != "0";
                m.disguises.push_back(d);
            }
        }
    }

    std::string Serialise(const MissionData& m)
    {
        std::string text;
        for (const TargetData& t : m.targets)
            text += "target\t" + t.path + "\t" + t.label + "\n";
        for (const DisguiseData& d : m.disguises)
        {
            std::string worn;
            for (const std::string& t : d.wornBy)
                worn += (worn.empty() ? "" : ",") + t;
            text += "disguise\t" + d.key + "\t" + d.label + "\t" + worn + "\t" + (d.wornByOthers ? "1" : "0") + "\n";
        }
        return text;
    }

    // The mission as recorded on this PC, else as written in the code.
    bool Load(const std::string& id, MissionData& m)
    {
        m = MissionData{};
        m.id = id;
        m.title = id;
        for (const Builtin& b : BUILTIN)
            if (id == b.id)
            {
                m.title = b.title;
                Parse(b.data, m);
            }
        std::string text;
        if (ReadText(MissionFile(id), text))
        {
            MissionData recorded;
            Parse(text, recorded);
            if (!recorded.targets.empty())
            {
                m.targets = recorded.targets;
                m.disguises = recorded.disguises;
            }
        }
        return !m.targets.empty();
    }

    struct MissionInfo
    {
        std::string id, title;
    };

    // ------------------------------------------------------------------ state (the game's thread)

    Contract g_contract;
    std::mt19937 g_random{std::random_device{}()};

    std::string g_mission;                   // "M01", while one is played
    DWORD g_missionStart = 0;
    MissionData g_live;                      // what this mission holds, as seen
    std::string g_liveSaved;                 // as last written
    DWORD g_lastRecord = 0;
    bool g_tested = false;

    // "M01\M01_main.gms" gives "M01".
    std::string MissionOfScene(const std::string& scene)
    {
        if (scene.size() >= 3 && (scene[0] == 'M' || scene[0] == 'm') && scene[1] >= '0' && scene[1] <= '9' &&
            scene[2] >= '0' && scene[2] <= '9')
            return "M" + scene.substr(1, 2);
        return {};
    }

    std::string CurrentMission()
    {
        char scene[260] = {};
        if (!g_api->InMission())
            return {};
        g_api->SceneName(scene, sizeof(scene));
        return MissionOfScene(scene);
    }

    std::vector<MissionInfo> Missions()
    {
        std::vector<MissionInfo> list;
        for (const Builtin& b : BUILTIN)
        {
            MissionData m;
            if (Load(b.id, m))
                list.push_back({m.id, m.title});
        }
        // A mission recorded on this PC that the code does not know.
        if (!g_mission.empty() && std::none_of(list.begin(), list.end(), [](const MissionInfo& i) { return i.id == g_mission; }))
        {
            MissionData m;
            if (Load(g_mission, m))
                list.push_back({m.id, m.title});
        }
        return list;
    }

    void SaveContract()
    {
        const std::wstring path = g_folder + L"\\contract.txt";
        if (!g_contract.valid)
        {
            DeleteFileW(path.c_str());
            return;
        }
        std::string text = "mission\t" + g_contract.mission + "\n";
        for (const auto& c : g_contract.complications)
            text += "complication\t" + std::to_string(int(c.what)) + "\n";
        for (const auto& t : g_contract.targets)
            text += "target\t" + t.path + "\t" + std::to_string(int(t.method)) + "\t" + t.disguise + "\n";
        WriteText(path, text);
    }

    std::string DisguiseLabel(const MissionData& m, const std::string& key)
    {
        for (const DisguiseData& d : m.disguises)
            if (d.key == key)
                return d.label;
        return key;
    }

    // Labels from what is known of the mission.
    void Label(Contract& c)
    {
        MissionData m;
        Load(c.mission, m);
        c.title = m.title;
        for (auto& t : c.targets)
        {
            t.label = t.path.substr(t.path.rfind('!') + 1);
            for (const TargetData& d : m.targets)
                if (d.path == t.path)
                    t.label = d.label;
            t.disguiseLabel = t.disguise.empty() ? std::string() : DisguiseLabel(m, t.disguise);
        }
    }

    void LoadContract()
    {
        std::string text;
        if (!ReadText(g_folder + L"\\contract.txt", text))
            return;
        Contract c;
        std::istringstream in(text);
        std::string line;
        while (std::getline(in, line))
        {
            if (!line.empty() && line.back() == '\r')
                line.pop_back();
            const auto f = Split(line, '\t');
            if (f.size() >= 2 && f[0] == "mission")
                c.mission = f[1];
            else if (f.size() >= 2 && f[0] == "complication")
            {
                const int what = std::atoi(f[1].c_str());
                if (what >= 0 && what < int(Complication::Count))
                    c.complications.push_back({Complication(what)});
            }
            else if (f.size() >= 3 && f[0] == "target")
            {
                const int method = std::atoi(f[2].c_str());
                if (method < 0 || method >= int(Method::Count))
                    continue;
                TargetRule t;
                t.path = f[1];
                t.method = Method(method);
                t.disguise = f.size() >= 4 ? f[3] : "";
                c.targets.push_back(t);
            }
        }
        if (c.mission.empty() || c.targets.empty())
            return;
        c.valid = true;
        Label(c);
        g_contract = c;
        g_api->Log("contract for %s kept from last time (%u targets, %u complications)", c.mission.c_str(),
                   unsigned(c.targets.size()), unsigned(c.complications.size()));
    }

    void Restart(Contract& c)
    {
        for (auto& t : c.targets)
        {
            t.status = Status::Pending;
            t.usedMethod = -1;
            t.byOther = false;
            t.usedDisguise.clear();
        }
        for (auto& x : c.complications)
            x.broken = false;
        c.complete = false;
    }

    // A new contract; mission empty: one at random.
    bool Draw(const std::string& wanted, int complications, bool disguises)
    {
        std::string id = wanted;
        if (id.empty())
        {
            const auto list = Missions();
            if (list.empty())
                return false;
            id = list[std::uniform_int_distribution<size_t>(0, list.size() - 1)(g_random)].id;
        }
        MissionData m;
        if (!Load(id, m))
            return false;
        Contract c;
        c.valid = true;
        c.mission = id;
        for (const TargetData& t : m.targets)
        {
            TargetRule rule;
            rule.path = t.path;
            rule.method = Method(std::uniform_int_distribution<int>(0, int(Method::Count) - 1)(g_random));
            if (disguises)
            {
                // 47's own suit, or a disguise that does not only come from this target.
                std::vector<std::string> choices{""};
                for (const DisguiseData& d : m.disguises)
                    if (d.wornByOthers || d.wornBy.size() > 1 || !d.wornBy.count(t.path))
                        choices.push_back(d.key);
                rule.disguise = choices[std::uniform_int_distribution<size_t>(0, choices.size() - 1)(g_random)];
            }
            c.targets.push_back(rule);
        }
        // Complications: Silent Assassin covers all the others, so it comes alone.
        std::vector<int> pool;
        for (int i = 0; i < int(Complication::Count); ++i)
            pool.push_back(i);
        std::shuffle(pool.begin(), pool.end(), g_random);
        const int count = std::clamp(complications, 0, 3);
        for (int i : pool)
        {
            if (int(c.complications.size()) >= count)
                break;
            if (i == int(Complication::SilentAssassin) && !c.complications.empty())
                continue;
            c.complications.push_back({Complication(i)});
            if (i == int(Complication::SilentAssassin))
                break;
        }
        std::sort(c.complications.begin(), c.complications.end(),
                  [](const ComplicationRule& a, const ComplicationRule& b) { return a.what < b.what; });
        Label(c);
        c.active = !g_mission.empty() && g_mission == id;
        g_contract = c;
        SaveContract();
        std::string summary;
        for (const auto& t : c.targets)
            summary += " [" + t.label + ": " + MethodName(t.method) + ", " + (t.disguise.empty() ? "own suit" : t.disguise) + "]";
        g_api->Log("contract drawn for %s:%s, %u complications", id.c_str(), summary.c_str(),
                   unsigned(c.complications.size()));
        return true;
    }

    void Clear()
    {
        g_contract = Contract{};
        SaveContract();
        g_api->Log("contract cleared");
    }

    // ------------------------------------------------------------------ recording a mission

    // "Mr swing king (1)" gives "Mr swing king": the number only tells copies of a model apart.
    std::string Plain(std::string label)
    {
        const size_t open = label.rfind(" (");
        if (open != std::string::npos && label.back() == ')' &&
            std::all_of(label.begin() + open + 2, label.end() - 1, [](char c) { return c >= '0' && c <= '9'; }))
            label.erase(open);
        return label;
    }

    // The targets (the level's own list) and every suit its people would give 47.
    void Record()
    {
        void* targets[6] = {};
        const int targetCount = std::min(g_api->LevelTargets(targets, 6), 6);
        if (targetCount <= 0)
            return;
        std::vector<RequiemActor> actors(512);
        const int count = std::min(g_api->Actors(actors.data(), int(actors.size())), int(actors.size()));
        MissionData m = g_live;
        m.id = g_mission;
        for (int i = 0; i < count; ++i)
        {
            const RequiemActor& a = actors[i];
            const bool target = std::find(targets, targets + targetCount, a.handle) != targets + targetCount;
            if (target && std::none_of(m.targets.begin(), m.targets.end(), [&](const TargetData& t) { return t.path == a.path; }))
                m.targets.push_back({a.path, Plain(a.label)});
            RequiemSuit suit;
            if (!g_api->ActorSuit(a.handle, &suit))
                continue;
            auto d = std::find_if(m.disguises.begin(), m.disguises.end(), [&](const DisguiseData& x) { return x.key == suit.key; });
            if (d == m.disguises.end())
            {
                m.disguises.push_back({suit.key, Plain(suit.label)});
                d = m.disguises.end() - 1;
                d->wornByOthers = false;
            }
            if (target)
                d->wornBy.insert(a.path);
            else
                d->wornByOthers = true;
        }
        for (size_t i = 0; i < m.targets.size(); ++i)
        {
            std::vector<size_t> same;
            for (size_t j = 0; j < m.targets.size(); ++j)
                if (Plain(m.targets[j].label) == Plain(m.targets[i].label))
                    same.push_back(j);
            if (same.size() > 1)
                for (size_t k = 0; k < same.size(); ++k)
                    m.targets[same[k]].label = Plain(m.targets[same[k]].label) + " " + std::to_string(k + 1);
        }
        g_live = m;
        const std::string text = Serialise(m);
        if (text != g_liveSaved)
        {
            g_liveSaved = text;
            WriteText(MissionFile(g_mission), text);
            g_api->Log("%s recorded, %u targets, %u disguises", g_mission.c_str(), unsigned(m.targets.size()),
                       unsigned(m.disguises.size()));
        }
    }

    // ------------------------------------------------------------------ events

    void OnMissionStart()
    {
        g_mission = CurrentMission();
        g_missionStart = GetTickCount();
        g_live = MissionData{};
        g_liveSaved.clear();
        g_lastRecord = 0;
        g_tested = false;
        std::string text;
        if (!g_mission.empty() && ReadText(MissionFile(g_mission), text))
        {
            Parse(text, g_live);
            g_liveSaved = text;
        }
        g_contract.active = g_contract.valid && !g_mission.empty() && g_contract.mission == g_mission;
        if (g_contract.active)
        {
            Restart(g_contract);
            g_api->Log("playing the contract's mission %s", g_mission.c_str());
        }
    }

    void OnMissionEnd()
    {
        g_mission.clear();
        g_missionStart = 0;
        g_contract.active = false;
    }

    void OnFrame(float)
    {
        if (g_mission.empty())
            return;
        const DWORD now = GetTickCount();
        // Recorded a few seconds in (the level's scripts set the targets), then now and then:
        // some people only come later.
        if (now - g_missionStart > 5000 && (!g_lastRecord || now - g_lastRecord > 15000))
        {
            g_lastRecord = now;
            Record();
        }

        // Automated tests (settings.ini, test=8 or test=8 kill): the first target brought before 47, or killed.
        if (!g_tested && !g_settings.test.empty() && now - g_missionStart >= DWORD(std::atof(g_settings.test.c_str()) * 1000.f))
        {
            void* targets[6] = {};
            if (g_api->LevelTargets(targets, 6) > 0)
            {
                g_tested = true;
                const bool kill = g_settings.test.find("kill") != std::string::npos;
                g_api->ActorAction(targets[0], kill ? REQUIEM_KILL : REQUIEM_BRING_TO_47);
                g_api->Log("test: first target %s", kill ? "killed" : "brought to 47");
            }
        }

        if (!g_contract.active)
            return;
        RequiemRating r;
        if (g_api->Rating(&r))
            for (auto& c : g_contract.complications)
                switch (c.what)
                {
                case Complication::SilentAssassin: c.broken = !r.silentAssassin; break;
                case Complication::OnlyTargets:
                    c.broken = r.counts[REQUIEM_INNOCENTS_KILLED] + r.counts[REQUIEM_POLICE_KILLED] +
                                   r.counts[REQUIEM_GUARDS_KILLED] > 0;
                    break;
                case Complication::NoBodiesFound: c.broken = r.counts[REQUIEM_BODIES_FOUND] > 0; break;
                case Complication::NeverSpotted: c.broken = r.counts[REQUIEM_SPOTTED] > 0; break;
                case Complication::NoWitnesses: c.broken = r.counts[REQUIEM_WITNESSES] > 0; break;
                default: break;
                }
        g_contract.complete = std::all_of(g_contract.targets.begin(), g_contract.targets.end(),
                                          [](const TargetRule& t) { return t.status == Status::Done; });
    }

    void OnActorDied(const RequiemActor* actor)
    {
        if (!g_contract.active || !actor)
            return;
        for (TargetRule& t : g_contract.targets)
        {
            if (t.path != actor->path || t.status != Status::Pending)
                continue;
            RequiemDeath death;
            const bool known = g_api->ActorDeath(actor->handle, &death) != 0;
            int method = -1;
            if (known)
                method = death.accident ? int(Method::Accident) : MethodOfWeapon(death.weapon);
            RequiemSuit suit;
            const bool disguised = g_api->HitmanSuit(&suit) != 0;
            const std::string worn = disguised ? suit.key : "";
            t.usedMethod = method;
            t.byOther = known && !death.accident && death.byHitman == 0;
            t.usedDisguise = disguised ? DisguiseLabel(g_live, worn) : std::string();
            if (disguised && t.usedDisguise == worn)
                t.usedDisguise = suit.label;
            const bool wrongClothes = worn != t.disguise;
            t.status = !t.byOther && Satisfies(t.method, method) && !wrongClothes ? Status::Done : Status::Failed;
            g_api->Log("%s died: accident %d, by 47 %d, weapon type %d -> %s, wearing \"%s\": %s", t.path.c_str(),
                       known ? death.accident : -1, known ? death.byHitman : -1, known ? death.weaponType : -1,
                       method >= 0 ? MethodName(Method(method)) : "unknown", worn.empty() ? "his own suit" : worn.c_str(),
                       t.status == Status::Done ? "as asked" : "NOT as asked");
        }
    }

    // ------------------------------------------------------------------ the menu tab

    constexpr uint32_t GOOD = REQUIEM_RGBA(117, 204, 128, 255);
    constexpr uint32_t WARNING = REQUIEM_RGBA(255, 158, 56, 255);
    constexpr uint32_t BAD = REQUIEM_RGBA(237, 84, 84, 255);

    void OnMenu()
    {
        static int missionIndex = -1; // -1: not chosen yet (the mission played, else at random); 0: at random
        const std::vector<MissionInfo> missions = Missions();

        g_api->MenuSection("New contract");
        if (missions.empty())
            g_api->MenuNote("No mission known yet: play one, and RouletteBM records its targets and disguises.");
        else
        {
            if (missionIndex < 0)
            {
                missionIndex = 0;
                for (int i = 0; i < int(missions.size()); ++i)
                    if (missions[i].id == g_mission)
                        missionIndex = i + 1;
            }
            missionIndex = std::min(missionIndex, int(missions.size()));
            std::vector<const char*> names{"Any mission, at random"};
            for (const MissionInfo& m : missions)
                names.push_back(m.title.c_str());
            g_api->MenuCombo("Mission", &missionIndex, names.data(), int(names.size()));
            if (g_api->MenuSlider("Complications", &g_settings.complications, 0, 3))
                SaveSettings();
            if (g_api->MenuCheckbox("Each target in a set disguise", &g_settings.disguises))
                SaveSettings();
            g_api->MenuSpace();
            if (g_api->MenuButton(g_contract.valid ? "Draw again" : "Draw a contract", 1))
                Draw(missionIndex > 0 ? missions[missionIndex - 1].id : std::string(), g_settings.complications,
                     g_settings.disguises != 0);
            if (g_contract.valid)
            {
                g_api->MenuSameLine();
                if (g_api->MenuButton("Clear", 0))
                    Clear();
            }
        }
        if (!g_contract.valid)
        {
            g_api->MenuNote("Draw it before the briefing, so as to bring the weapons it asks for. It is followed live "
                            "once its mission starts, and kept until it is cleared or drawn again.");
            return;
        }

        const Contract& c = g_contract;
        g_api->MenuSection(c.title.c_str());
        g_api->MenuRow("Contract", c.active ? (c.complete ? "complete" : "being played") : "waiting for its mission");
        if (c.active)
            g_api->MenuPill(c.complete ? "DONE" : "LIVE", c.complete ? GOOD : WARNING);
        for (const TargetRule& t : c.targets)
        {
            g_api->MenuSpace();
            g_api->MenuText(t.label.c_str(), 0, 1);
            if (t.status == Status::Done)
                g_api->MenuPill("AS ASKED", GOOD);
            else if (t.status == Status::Failed)
                g_api->MenuPill("NOT AS ASKED", BAD);
            g_api->MenuRow("Kill with", MethodName(t.method));
            g_api->MenuRow("Wearing", t.disguise.empty() ? "47's own suit" : t.disguiseLabel.c_str());
            if (t.status == Status::Failed)
            {
                char what[256];
                sprintf_s(what, "Died by %s%s, 47 wearing %s.",
                          t.usedMethod >= 0 ? MethodName(Method(t.usedMethod)) : "an unknown cause",
                          t.byOther ? " (not by 47)" : "", t.usedDisguise.empty() ? "his own suit" : t.usedDisguise.c_str());
                g_api->MenuNote(what);
            }
        }
        if (!c.complications.empty())
        {
            g_api->MenuSection("Complications");
            for (const ComplicationRule& x : c.complications)
            {
                g_api->MenuText(ComplicationName(x.what), 0, 0);
                if (c.active)
                    g_api->MenuPill(x.broken ? "BROKEN" : "HOLDS", x.broken ? BAD : GOOD);
            }
        }
        std::string gear;
        std::vector<const char*> seen;
        for (const TargetRule& t : c.targets)
            if (const char* g = Gear(t.method); g && std::find(seen.begin(), seen.end(), g) == seen.end())
            {
                seen.push_back(g);
                gear += (gear.empty() ? "" : ", ") + std::string(g);
            }
        g_api->MenuSpace();
        if (!gear.empty())
            g_api->MenuNote(("At the briefing, bring " + gear + ".").c_str());
        if (g_api->MenuCheckbox("Show the contract on the screen", &g_settings.hud))
            SaveSettings();
        g_api->MenuNote("Top right while its mission is played, in the language chosen in Requiem's launcher: each "
                        "target, how and in what he must die, ticked off as it happens.");
    }

    // ------------------------------------------------------------------ the HUD

    int LanguageIndex()
    {
        const std::string language = g_api->Language();
        return language == "fr" ? 1 : language == "es" ? 2 : language == "it" ? 3 : language == "ru" ? 4 : 0;
    }

    const char* MethodText(Method m)
    {
        static const char* const names[5][11] = {
            {"FIBER WIRE", "SILVERBALLER", "ANY PISTOL", "SUBMACHINE GUN", "SHOTGUN", "ASSAULT RIFLE", "SNIPER RIFLE",
             "MELEE WEAPON", "POISON", "ACCIDENT", "EXPLOSIVE"},
            {"CORDE DE PIANO", "SILVERBALLER", "PISTOLET", "PISTOLET-MITRAILLEUR", "FUSIL À POMPE", "FUSIL D'ASSAUT",
             "FUSIL DE PRÉCISION", "ARME BLANCHE", "POISON", "ACCIDENT", "EXPLOSIF"},
            {"CABLE DE FIBRA", "SILVERBALLER", "CUALQUIER PISTOLA", "SUBFUSIL", "ESCOPETA", "FUSIL DE ASALTO",
             "FUSIL DE FRANCOTIRADOR", "ARMA BLANCA", "VENENO", "ACCIDENTE", "EXPLOSIVO"},
            {"FILO DI FIBRA", "SILVERBALLER", "QUALSIASI PISTOLA", "MITRA", "FUCILE A POMPA", "FUCILE D'ASSALTO",
             "FUCILE DI PRECISIONE", "ARMA BIANCA", "VELENO", "INCIDENTE", "ESPLOSIVO"},
            {"УДАВКА", "SILVERBALLER", "ЛЮБОЙ ПИСТОЛЕТ", "ПИСТОЛЕТ-ПУЛЕМЁТ", "ДРОБОВИК", "ШТУРМОВАЯ ВИНТОВКА",
             "СНАЙПЕРСКАЯ ВИНТОВКА", "ХОЛОДНОЕ ОРУЖИЕ", "ЯД", "НЕСЧАСТНЫЙ СЛУЧАЙ", "ВЗРЫВЧАТКА"}};
        const int i = int(m);
        return i >= 0 && i < 11 ? names[LanguageIndex()][i] : "?";
    }

    const char* ComplicationText(Complication c)
    {
        static const char* const names[5][5] = {
            {"SILENT ASSASSIN", "ONLY THE TARGETS", "NO BODIES FOUND", "NEVER SPOTTED", "NO WITNESSES"},
            {"ASSASSIN SILENCIEUX", "CIBLES UNIQUEMENT", "AUCUN CORPS DÉCOUVERT", "JAMAIS REPÉRÉ", "AUCUN TÉMOIN"},
            {"ASESINO SILENCIOSO", "SOLO LOS OBJETIVOS", "NINGÚN CUERPO HALLADO", "NUNCA DETECTADO", "SIN TESTIGOS"},
            {"ASSASSINO SILENZIOSO", "SOLO GLI OBIETTIVI", "NESSUN CORPO SCOPERTO", "MAI SCOPERTO", "NESSUN TESTIMONE"},
            {"ТИХИЙ УБИЙЦА", "ТОЛЬКО ЦЕЛИ", "ТЕЛА НЕ НАЙДЕНЫ", "НЕ ЗАМЕЧЕН", "БЕЗ СВИДЕТЕЛЕЙ"}};
        const int i = int(c);
        return i >= 0 && i < 5 ? names[LanguageIndex()][i] : "?";
    }

    // 0 the title, 1 47's own suit, 2 contract complete, 3 contract failed, 4 an unknown cause.
    const char* Word(int which)
    {
        static const char* const names[5][5] = {
            {"CONTRACT", "47'S SUIT", "CONTRACT COMPLETE", "CONTRACT FAILED", "UNKNOWN"},
            {"CONTRAT", "COSTUME DE 47", "CONTRAT REMPLI", "CONTRAT ÉCHOUÉ", "INCONNU"},
            {"CONTRATO", "TRAJE DE 47", "CONTRATO CUMPLIDO", "CONTRATO FALLIDO", "DESCONOCIDO"},
            {"CONTRATTO", "ABITO DI 47", "CONTRATTO COMPLETATO", "CONTRATTO FALLITO", "IGNOTO"},
            {"КОНТРАКТ", "КОСТЮМ 47", "КОНТРАКТ ВЫПОЛНЕН", "КОНТРАКТ ПРОВАЛЕН", "НЕИЗВЕСТНО"}};
        return names[LanguageIndex()][std::clamp(which, 0, 4)];
    }

    std::string UpperAscii(std::string s)
    {
        for (char& ch : s)
            if (ch >= 'a' && ch <= 'z')
                ch = char(ch - 'a' + 'A');
        return s;
    }

    uint32_t WithAlpha(uint32_t color, float alpha)
    {
        const uint32_t a = uint32_t(float(color >> 24) * std::clamp(alpha, 0.f, 1.f));
        return (color & 0x00FFFFFFu) | (a << 24);
    }

    // Top right, under the compass, while the contract's mission is played: each target, how
    // and in what he must die, ticked off as it happens; then the complications.
    void OnHud(float seconds)
    {
        static float shown = 0.f;
        const Contract& c = g_contract;
        const bool on = c.valid && c.active && g_settings.hud && g_api->HudShown();
        shown = std::clamp(shown + (on ? seconds : -seconds) / 0.3f, 0.f, 1.f);
        if (shown <= 0.f || !c.valid)
            return;

        enum Icon { NONE, PENDING, DONE, FAILED };
        struct Line
        {
            std::string text;
            float size;
            uint32_t colour;
            Icon icon;
            float gap; // space above
        };
        const uint32_t white = REQUIEM_RGBA(247, 245, 240, 255), muted = REQUIEM_RGBA(184, 181, 178, 255);
        const uint32_t green = REQUIEM_RGBA(77, 209, 115, 255), red = REQUIEM_RGBA(235, 41, 36, 255);
        const bool failed = std::any_of(c.targets.begin(), c.targets.end(),
                                        [](const TargetRule& t) { return t.status == Status::Failed; });
        std::vector<Line> lines;
        lines.push_back({failed ? Word(3) : c.complete ? Word(2) : Word(0), 15.f,
                         failed ? red : c.complete ? green : REQUIEM_RGBA(237, 84, 84, 255), NONE, 0.f});
        for (const TargetRule& t : c.targets)
        {
            const Icon icon = t.status == Status::Done ? DONE : t.status == Status::Failed ? FAILED : PENDING;
            lines.push_back({UpperAscii(t.label), 17.f, white, icon, 7.f});
            const std::string wear = t.disguise.empty() ? Word(1) : UpperAscii(t.disguiseLabel);
            lines.push_back({std::string(MethodText(t.method)) + "  \xC2\xB7  " + wear, 14.f, muted, NONE, 1.f});
            if (t.status == Status::Failed)
            {
                const std::string how = t.usedMethod >= 0 ? MethodText(Method(t.usedMethod)) : Word(4);
                const std::string worn = t.usedDisguise.empty() ? Word(1) : UpperAscii(t.usedDisguise);
                lines.push_back({"\xE2\x86\x92 " + how + "  \xC2\xB7  " + worn, 14.f, red, NONE, 1.f});
            }
        }
        for (size_t i = 0; i < c.complications.size(); ++i)
            lines.push_back({ComplicationText(c.complications[i].what), 14.f, c.complications[i].broken ? red : white,
                             c.complications[i].broken ? FAILED : DONE, i == 0 ? 9.f : 3.f});

        const float u = g_api->UiScale();
        const float alpha = 1.f - (1.f - shown) * (1.f - shown); // ease out
        const float icon = 13.f * u, pad = 12.f * u, indent = icon + 8.f * u;
        float width = 0.f, height = pad;
        for (const Line& l : lines)
        {
            width = std::max(width, g_api->TextWidth(l.text.c_str(), l.size * u, 0));
            height += l.gap * u + l.size * u * 1.15f;
        }
        width += indent + pad * 2.f;
        height += pad;
        float screen[2] = {};
        g_api->ScreenSize(screen);
        const float right = screen[0] - 48.f * u + (1.f - alpha) * 18.f * u, top = 76.f * u;
        const float x0 = float(int(right - width)), y0 = float(int(top)), x1 = float(int(right)), y1 = float(int(top + height));
        g_api->DrawRect(x0, y0, x1, y1, REQUIEM_RGBA(6, 6, 8, int(190 * alpha)));
        g_api->DrawRect(x1 - 3.f * u, y0, x1, y1,
                        WithAlpha(failed ? red : c.complete ? green : REQUIEM_RGBA(199, 23, 28, 255), alpha));

        float y = y0 + pad;
        for (size_t n = 0; n < lines.size(); ++n)
        {
            const Line& l = lines[n];
            y += l.gap * u;
            const float h = l.size * u;
            const float x = x0 + pad + (n > 0 ? indent : 0.f);
            if (l.icon != NONE)
            {
                const float cx = x0 + pad + icon * 0.5f, cy = y + h * 0.55f, r = icon * 0.45f;
                if (l.icon == PENDING)
                    g_api->DrawCircle(cx, cy, r, WithAlpha(muted, alpha), 1.5f * u);
                else
                {
                    g_api->DrawCircle(cx, cy, r, WithAlpha(l.icon == DONE ? green : red, alpha), 0.f);
                    const uint32_t ink = REQUIEM_RGBA(6, 6, 8, int(230 * alpha));
                    if (l.icon == DONE)
                    {
                        g_api->DrawLine(cx - r * 0.5f, cy, cx - r * 0.1f, cy + r * 0.4f, ink, 1.8f * u);
                        g_api->DrawLine(cx - r * 0.1f, cy + r * 0.4f, cx + r * 0.5f, cy - r * 0.4f, ink, 1.8f * u);
                    }
                    else
                    {
                        g_api->DrawLine(cx - r * 0.4f, cy - r * 0.4f, cx + r * 0.4f, cy + r * 0.4f, ink, 1.8f * u);
                        g_api->DrawLine(cx + r * 0.4f, cy - r * 0.4f, cx - r * 0.4f, cy + r * 0.4f, ink, 1.8f * u);
                    }
                }
            }
            g_api->DrawString(x + u, y + u, l.text.c_str(), h, REQUIEM_RGBA(0, 0, 0, int(150 * alpha)), 0);
            g_api->DrawString(x, y, l.text.c_str(), h, WithAlpha(l.colour, alpha), 0);
            y += h * 1.15f;
        }
    }
}

REQUIEM_EXPORT int RequiemModLoad(const RequiemApi* api, RequiemModInfo* info, RequiemEvents* events)
{
    if (api->version < 3) // the drawing, the menu tab, clothes and deaths came with version 3
        return 0;
    g_api = api;
    strcpy_s(info->name, sizeof(info->name), "Roulette");
    strcpy_s(info->author, sizeof(info->author), "Stenda Group");
    strcpy_s(info->version, sizeof(info->version), ROULETTE_VERSION);
    g_folder = Widen(api->ModFolder());
    LoadSettings();
    LoadContract();
    events->OnMissionStart = OnMissionStart;
    events->OnMissionEnd = OnMissionEnd;
    events->OnFrame = OnFrame;
    events->OnActorDied = OnActorDied;
    events->OnHud = OnHud;
    events->OnMenu = OnMenu;
    return 1;
}
