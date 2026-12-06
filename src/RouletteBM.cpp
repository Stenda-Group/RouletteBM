// RouletteBM: a contract drawn at random for a mission of Hitman: Blood Money (who must die, how,
// in which disguise, with which complications), followed live while the mission is played. A
// Requiem mod: it talks to the game only through sdk/RequiemMod.h (version 3).
//
// The targets are one to three people of the mission drawn at random: anyone, the mission's own
// targets among the others, with no preference for them. Each one has a name (Requiem's
// ActorIdentity: the game's own for a target the briefing names, else one drawn from the people
// of the place, the same every time), which the contract and the marks on the screen show.
//
// The contract is drawn from its tab of Requiem's F9 menu, before the briefing, so that the
// weapons it asks for can be brought; it is kept (contract.txt) until it is cleared or drawn
// again, and shown at the top right of the screen while its mission is played.
//
// What a mission holds (its people and the clothes they would give 47) is written into the code
// (RouletteMissions.inc) and recorded again each time the mission is played (missions\<mission>.txt
// in the mod's folder, which wins). tools/roulette_missions.py turns the recordings into the code.
//
// Followed live:
//  - a target's death: an accident, else the weapon the level recorded for him or the last
//    one that harmed him (RequiemApi::ActorDeath), and whether 47 dealt it;
//  - the clothes 47 wears at that moment (RequiemApi::HitmanSuit: every variant of a uniform
//    counts);
//  - the complications: the mission's counts (RequiemApi::Rating), and for "only the targets"
//    whom 47 killed (the contract's targets and the mission's own are allowed).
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
        std::string path;            // the level's name of the person
        std::string name;            // who he is: "Manuel Delgado", "Pablo Peña"
        Method method = Method::FiberWire;
        std::string disguise;        // suit key ("ChileanGuard"), empty for 47's own suit
        std::string disguiseLabel;   // readable, for the menu: "Chilean guard"
        std::string disguiseTitle;   // the game's own name, for the screen: "Garde" ("" unknown)
        Status status = Status::Pending;
        int usedMethod = -1;         // how he died, a Method, -1 unknown (or not dead yet)
        bool byOther = false;        // killed by someone else than 47
        std::string usedDisguise;    // what 47 wore then, in the game's words if known; empty for his own suit
        std::string usedDisguiseKey; // suit key of what 47 wore then, empty for his own suit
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
        int strayKills = 0;          // people 47 killed who were neither its targets nor the mission's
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
        int marks = 1;          // each target marked over his head
        int complications = 1;
        int disguises = 1;
        int targets = 0;        // 0: one to three at random; else that many
        std::string test;       // "8" or "8 kill": the first target brought before 47 (or killed) 8 s in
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
            else if (key == "marks")
                g_settings.marks = std::atoi(value.c_str()) != 0;
            else if (key == "complications")
                g_settings.complications = std::clamp(std::atoi(value.c_str()), 0, 3);
            else if (key == "disguises")
                g_settings.disguises = std::atoi(value.c_str()) != 0;
            else if (key == "targets")
                g_settings.targets = std::clamp(std::atoi(value.c_str()), 0, 3);
            else if (key == "test")
                g_settings.test = value;
        }
    }

    void SaveSettings()
    {
        std::string text = "hud=" + std::to_string(g_settings.hud) + "\n";
        text += "marks=" + std::to_string(g_settings.marks) + "\n";
        text += "complications=" + std::to_string(g_settings.complications) + "\n";
        text += "disguises=" + std::to_string(g_settings.disguises) + "\n";
        text += "targets=" + std::to_string(g_settings.targets) + "\n";
        if (!g_settings.test.empty())
            text += "test=" + g_settings.test + "\n";
        WriteText(g_folder + L"\\settings.ini", text);
    }

    // ------------------------------------------------------------------ what a mission holds

    struct PersonData
    {
        std::string path;   // the level's name
        std::string name;   // "Manuel Delgado"
        std::string suit;   // the suit key of the clothes he would give 47, "" if none
        int kind = REQUIEM_CIVILIAN;
        bool fromGame = false; // the name is the game's own (a target the briefing names)
        bool female = false;
    };
    struct DisguiseData
    {
        std::string key, label; // "ChileanGuard", "Chilean guard"
        std::string title;      // the game's own name for them, in the game's language ("" unknown)
    };
    struct MissionData
    {
        std::string id, title;
        std::vector<PersonData> people;
        std::vector<DisguiseData> disguises;
    };

    struct Builtin
    {
        const char* id;
        const char* title;
        const char* data; // lines as the recorded files have them
    };
#include "RouletteMissions.inc"

    // "person\t<path>\t<name>\t<kind>\t<suit key>\t<flags: g the game's name, f a woman>"
    // "disguise\t<key>\t<label>\t<title>"
    // Files of the first versions (targets only) hold no "person" line: they are left for the code's.
    void Parse(const std::string& text, MissionData& m)
    {
        std::istringstream in(text);
        std::string line;
        std::vector<DisguiseData> disguises;
        while (std::getline(in, line))
        {
            if (!line.empty() && line.back() == '\r')
                line.pop_back();
            const auto f = Split(line, '\t');
            if (f.size() >= 3 && f[0] == "person")
            {
                PersonData p;
                p.path = f[1];
                p.name = f[2];
                p.kind = f.size() >= 4 ? std::atoi(f[3].c_str()) : REQUIEM_CIVILIAN;
                p.suit = f.size() >= 5 ? f[4] : "";
                const std::string flags = f.size() >= 6 ? f[5] : "";
                p.fromGame = flags.find('g') != std::string::npos;
                p.female = flags.find('f') != std::string::npos;
                m.people.push_back(p);
            }
            else if (f.size() >= 3 && f[0] == "disguise")
                disguises.push_back({f[1], f[2], f.size() >= 4 ? f[3] : ""});
        }
        if (!m.people.empty())
            m.disguises = disguises;
    }

    std::string Serialise(const MissionData& m)
    {
        std::string text;
        for (const PersonData& p : m.people)
            text += "person\t" + p.path + "\t" + p.name + "\t" + std::to_string(p.kind) + "\t" + p.suit + "\t" +
                    (p.fromGame ? "g" : "") + (p.female ? "f" : "") + "\n";
        for (const DisguiseData& d : m.disguises)
            text += "disguise\t" + d.key + "\t" + d.label + "\t" + d.title + "\n";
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
            if (!recorded.people.empty())
            {
                m.people = recorded.people;
                m.disguises = recorded.disguises;
            }
        }
        return !m.people.empty();
    }

    const DisguiseData* FindDisguise(const MissionData& m, const std::string& key)
    {
        for (const DisguiseData& d : m.disguises)
            if (d.key == key)
                return &d;
        return nullptr;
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
    std::vector<RequiemActor> g_actors(512); // this frame's

    // Where the contract's living targets stand, for the marks drawn over their heads (OnHud
    // may only draw: the positions are taken in OnFrame).
    struct Mark
    {
        float pos[3];
        float distance;
        std::string name;
    };
    std::vector<Mark> g_marks;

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

    // Names and clothes from what is known of the mission.
    void Relabel(Contract& c, const MissionData& m)
    {
        for (auto& t : c.targets)
        {
            if (t.name.empty())
                t.name = t.path.substr(t.path.rfind('!') + 1);
            for (const PersonData& p : m.people)
                if (p.path == t.path && !p.name.empty())
                    t.name = p.name;
            if (const DisguiseData* d = t.disguise.empty() ? nullptr : FindDisguise(m, t.disguise))
            {
                t.disguiseLabel = d->label;
                if (!d->title.empty())
                    t.disguiseTitle = d->title;
            }
            else if (t.disguiseLabel.empty())
                t.disguiseLabel = t.disguise;
        }
    }

    void Label(Contract& c)
    {
        MissionData m;
        Load(c.mission, m);
        c.title = m.title;
        Relabel(c, m);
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
            t.usedDisguiseKey.clear();
        }
        for (auto& x : c.complications)
            x.broken = false;
        c.complete = false;
        c.strayKills = 0;
    }

    // A new contract; mission empty: one at random. targets: 0 one to three at random.
    bool Draw(const std::string& wanted, int complications, bool disguises, int targets)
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

        // Anyone of the mission, its own targets with no preference; never two of the same name.
        const int count = targets > 0 ? std::min(targets, 3) : std::uniform_int_distribution<int>(1, 3)(g_random);
        std::vector<size_t> order(m.people.size());
        for (size_t i = 0; i < order.size(); ++i)
            order[i] = i;
        std::shuffle(order.begin(), order.end(), g_random);
        std::set<std::string> names;
        for (size_t i : order)
        {
            if (int(c.targets.size()) >= count)
                break;
            const PersonData& p = m.people[i];
            if (!p.name.empty() && !names.insert(p.name).second)
                continue;
            TargetRule rule;
            rule.path = p.path;
            rule.method = Method(std::uniform_int_distribution<int>(0, int(Method::Count) - 1)(g_random));
            if (disguises)
            {
                // 47's own suit, or clothes someone else than this target would give him.
                std::vector<std::string> choices{""};
                for (const DisguiseData& d : m.disguises)
                    if (std::any_of(m.people.begin(), m.people.end(),
                                    [&](const PersonData& o) { return o.suit == d.key && o.path != p.path; }))
                        choices.push_back(d.key);
                rule.disguise = choices[std::uniform_int_distribution<size_t>(0, choices.size() - 1)(g_random)];
            }
            c.targets.push_back(rule);
        }
        if (c.targets.empty())
            return false;

        // Complications: Silent Assassin covers all the others, so it comes alone.
        std::vector<int> pool;
        for (int i = 0; i < int(Complication::Count); ++i)
            pool.push_back(i);
        std::shuffle(pool.begin(), pool.end(), g_random);
        const int wantedComplications = std::clamp(complications, 0, 3);
        for (int i : pool)
        {
            if (int(c.complications.size()) >= wantedComplications)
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
        if (!g_mission.empty() && g_mission == id)
        {
            Relabel(c, g_live);
            c.active = true;
        }
        g_contract = c;
        SaveContract();
        std::string summary;
        for (const auto& t : c.targets)
            summary += " [" + t.name + " (" + t.path + "): " + MethodName(t.method) + ", " +
                       (t.disguise.empty() ? "own suit" : t.disguise) + "]";
        g_api->Log("contract drawn for %s:%s, %u complications", id.c_str(), summary.c_str(),
                   unsigned(c.complications.size()));
        return true;
    }

    void Clear()
    {
        g_contract = Contract{};
        g_marks.clear();
        SaveContract();
        g_api->Log("contract cleared");
    }

    // ------------------------------------------------------------------ recording a mission

    // "Chilean guard (1)" gives "Chilean guard": the number only tells copies of a model apart.
    std::string Plain(std::string label)
    {
        const size_t open = label.rfind(" (");
        if (open != std::string::npos && label.back() == ')' &&
            std::all_of(label.begin() + open + 2, label.end() - 1, [](char c) { return c >= '0' && c <= '9'; }))
            label.erase(open);
        return label;
    }

    int ActorCount()
    {
        return std::clamp(g_api->Actors(g_actors.data(), int(g_actors.size())), 0, int(g_actors.size()));
    }

    // Everyone the mission shows (animals aside), who he is, and every suit its people would give 47.
    void Record()
    {
        const int count = ActorCount();
        MissionData m = g_live;
        m.id = g_mission;
        for (int i = 0; i < count; ++i)
        {
            const RequiemActor& a = g_actors[i];
            if (a.kind == REQUIEM_ANIMAL || !a.path[0])
                continue;
            auto p = std::find_if(m.people.begin(), m.people.end(), [&](const PersonData& x) { return x.path == a.path; });
            if (p == m.people.end())
            {
                if (a.state == REQUIEM_DEAD) // a body laid out by the level is no one to kill
                    continue;
                m.people.push_back({a.path});
                p = m.people.end() - 1;
            }
            p->kind = a.kind;
            RequiemIdentity who;
            if (g_api->ActorIdentity(a.handle, &who) && who.name[0])
            {
                p->name = who.name;
                p->fromGame = who.fromGame != 0;
                p->female = who.female != 0;
            }
            RequiemSuit suit;
            if (!g_api->ActorSuit(a.handle, &suit))
                continue;
            p->suit = suit.key;
            auto d = std::find_if(m.disguises.begin(), m.disguises.end(), [&](const DisguiseData& x) { return x.key == suit.key; });
            if (d == m.disguises.end())
            {
                m.disguises.push_back({suit.key, Plain(suit.label)});
                d = m.disguises.end() - 1;
            }
            if (suit.title[0])
                d->title = suit.title;
        }
        g_live = m;
        const std::string text = Serialise(m);
        if (text != g_liveSaved)
        {
            g_liveSaved = text;
            WriteText(MissionFile(g_mission), text);
            g_api->Log("%s recorded, %u people, %u disguises", g_mission.c_str(), unsigned(m.people.size()),
                       unsigned(m.disguises.size()));
        }
        if (g_contract.active)
            Relabel(g_contract, g_live);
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
        g_marks.clear();
        std::string text;
        if (!g_mission.empty() && ReadText(MissionFile(g_mission), text))
        {
            Parse(text, g_live);
            if (!g_live.people.empty())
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
        g_marks.clear();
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
        if (!g_contract.active)
            return;

        // Where the targets still to kill stand; the automated test (settings.ini, test=8 or
        // test=8 kill) brings the first one before 47, or kills him.
        const int count = ActorCount();
        g_marks.clear();
        const bool testNow = !g_tested && !g_settings.test.empty() &&
                             now - g_missionStart >= DWORD(std::atof(g_settings.test.c_str()) * 1000.f);
        for (const TargetRule& t : g_contract.targets)
            for (int i = 0; i < count; ++i)
            {
                const RequiemActor& a = g_actors[i];
                if (t.path != a.path)
                    continue;
                if (testNow && !g_tested && t.status == Status::Pending && a.state != REQUIEM_DEAD)
                {
                    g_tested = true;
                    const bool kill = g_settings.test.find("kill") != std::string::npos;
                    g_api->ActorAction(a.handle, kill ? REQUIEM_KILL : REQUIEM_BRING_TO_47);
                    g_api->Log("test: %s %s", t.name.c_str(), kill ? "killed" : "brought to 47");
                }
                if (t.status == Status::Pending && a.state != REQUIEM_DEAD)
                    g_marks.push_back({{a.pos[0], a.pos[1], a.pos[2]}, a.distance, t.name});
                break;
            }

        RequiemRating r;
        if (g_api->Rating(&r))
            for (auto& c : g_contract.complications)
                switch (c.what)
                {
                case Complication::SilentAssassin: c.broken = !r.silentAssassin; break;
                case Complication::OnlyTargets: c.broken = g_contract.strayKills > 0; break;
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
        RequiemDeath death;
        const bool known = g_api->ActorDeath(actor->handle, &death) != 0;
        bool target = false;
        for (TargetRule& t : g_contract.targets)
        {
            if (t.path != actor->path)
                continue;
            target = true;
            if (t.status != Status::Pending)
                continue;
            int method = -1;
            if (known)
                method = death.accident ? int(Method::Accident) : MethodOfWeapon(death.weapon);
            RequiemSuit suit;
            const bool disguised = g_api->HitmanSuit(&suit) != 0;
            const std::string worn = disguised ? suit.key : "";
            t.usedMethod = method;
            t.byOther = known && !death.accident && death.byHitman == 0;
            t.usedDisguiseKey = worn;
            t.usedDisguise.clear();
            if (disguised)
            {
                const DisguiseData* d = FindDisguise(g_live, worn);
                t.usedDisguise = suit.title[0] ? suit.title : d && !d->title.empty() ? d->title : suit.label;
            }
            const bool wrongClothes = worn != t.disguise;
            t.status = !t.byOther && Satisfies(t.method, method) && !wrongClothes ? Status::Done : Status::Failed;
            g_api->Log("%s (%s) died: accident %d, by 47 %d, weapon type %d -> %s, wearing \"%s\": %s", t.name.c_str(),
                       t.path.c_str(), known ? death.accident : -1, known ? death.byHitman : -1,
                       known ? death.weaponType : -1, method >= 0 ? MethodName(Method(method)) : "unknown",
                       worn.empty() ? "his own suit" : worn.c_str(), t.status == Status::Done ? "as asked" : "NOT as asked");
        }
        if (target || !known || death.byHitman != 1)
            return;
        // Someone else 47 killed: allowed if he is one of the mission's own targets.
        RequiemIdentity who;
        const bool missionTarget = actor->kind == REQUIEM_TARGET || actor->kind == REQUIEM_OPTIONAL_TARGET ||
                                   (g_api->ActorIdentity(actor->handle, &who) && who.target > 0);
        if (missionTarget)
            return;
        ++g_contract.strayKills;
        g_api->Log("47 killed %s, who is not a target", actor->path);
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
            g_api->MenuNote("No mission known yet: play one, and RouletteBM records its people and disguises.");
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
            static const char* const counts[] = {"1 to 3, at random", "1", "2", "3"};
            if (g_api->MenuCombo("Targets", &g_settings.targets, counts, int(std::size(counts))))
                SaveSettings();
            if (g_api->MenuSlider("Complications", &g_settings.complications, 0, 3))
                SaveSettings();
            if (g_api->MenuCheckbox("Each target in a set disguise", &g_settings.disguises))
                SaveSettings();
            g_api->MenuSpace();
            if (g_api->MenuButton(g_contract.valid ? "Draw again" : "Draw a contract", 1))
                Draw(missionIndex > 0 ? missions[missionIndex - 1].id : std::string(), g_settings.complications,
                     g_settings.disguises != 0, g_settings.targets);
            if (g_contract.valid)
            {
                g_api->MenuSameLine();
                if (g_api->MenuButton("Clear", 0))
                    Clear();
            }
        }
        if (!g_contract.valid)
        {
            g_api->MenuNote("The targets are people of the mission drawn at random, its own targets among the "
                            "others. Draw it before the briefing, so as to bring the weapons it asks for. It is "
                            "followed live once its mission starts, and kept until it is cleared or drawn again.");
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
            g_api->MenuText(t.name.c_str(), 0, 1);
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
        if (g_api->MenuCheckbox("Mark the targets over their heads", &g_settings.marks))
            SaveSettings();
        g_api->MenuNote("Top right while its mission is played: each target, how and in what he must die, ticked "
                        "off as it happens.");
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

    // Capitals in UTF-8, for the languages of the HUD and of the game's names: ASCII, the
    // accented Latin letters (U+00E0 to U+00FE) and Cyrillic.
    std::string Upper(std::string s)
    {
        for (size_t i = 0; i < s.size(); ++i)
        {
            unsigned char& a = reinterpret_cast<unsigned char&>(s[i]);
            if (a >= 'a' && a <= 'z')
                a = static_cast<unsigned char>(a - 'a' + 'A');
            else if (i + 1 < s.size())
            {
                unsigned char& b = reinterpret_cast<unsigned char&>(s[i + 1]);
                if (a == 0xC3 && b >= 0xA0 && b <= 0xBE && b != 0xB7)
                    b = static_cast<unsigned char>(b - 0x20); // à..þ -> À..Þ
                else if (a == 0xD0 && b >= 0xB0 && b <= 0xBF)
                    b = static_cast<unsigned char>(b - 0x20); // а..п -> А..П
                else if (a == 0xD1 && b >= 0x80 && b <= 0x8F)
                {
                    a = 0xD0;
                    b = static_cast<unsigned char>(b + 0x20); // р..я -> Р..Я
                }
                else if (a == 0xD1 && b == 0x91)
                {
                    a = 0xD0;
                    b = 0x81; // ё -> Ё
                }
                if (a >= 0xC0)
                    ++i;
            }
        }
        return s;
    }

    // Clothes as the game names them ("Garde"), else as RouletteBM reads their key; 47's own
    // suit when there is none.
    std::string SuitText(const std::string& key, const std::string& title, const std::string& label)
    {
        if (key.empty())
            return Word(1);
        return Upper(!title.empty() ? title : !label.empty() ? label : key);
    }

    uint32_t WithAlpha(uint32_t color, float alpha)
    {
        const uint32_t a = uint32_t(float(color >> 24) * std::clamp(alpha, 0.f, 1.f));
        return (color & 0x00FFFFFFu) | (a << 24);
    }

    // A mark over each target still to kill: a red chevron, his name and how far he is.
    void DrawMarks(float alpha)
    {
        const float u = g_api->UiScale();
        float screen[2] = {};
        g_api->ScreenSize(screen);
        const uint32_t red = WithAlpha(REQUIEM_RGBA(235, 41, 36, 255), alpha);
        const uint32_t white = WithAlpha(REQUIEM_RGBA(247, 245, 240, 255), alpha);
        const uint32_t muted = WithAlpha(REQUIEM_RGBA(184, 181, 178, 255), alpha);
        const uint32_t shadow = REQUIEM_RGBA(0, 0, 0, int(160 * alpha));
        for (const Mark& m : g_marks)
        {
            // Just over the head (the feet + 1.9 m).
            const float head[3] = {m.pos[0], m.pos[1] + 190.f, m.pos[2]};
            float at[2];
            if (!g_api->WorldToScreen(head, at) || at[0] < 0.f || at[0] > screen[0] || at[1] > screen[1])
                continue;
            const float w = 7.f * u, h = 6.f * u;
            const std::string name = Upper(m.name);
            char away[32];
            sprintf_s(away, "%.0f m", m.distance);
            const float nameSize = 14.f * u, farSize = 12.f * u;
            const float nameWidth = g_api->TextWidth(name.c_str(), nameSize, 0);
            const float farWidth = g_api->TextWidth(away, farSize, 0);
            // Someone close stands taller than the screen: his mark stays inside it, at the top.
            const float above = h + 4.f * u + farSize * 1.15f + nameSize * 1.15f;
            at[1] = std::max(at[1], above + 6.f * u);
            g_api->DrawLine(at[0] - w, at[1] - h, at[0], at[1], red, 2.5f * u);
            g_api->DrawLine(at[0], at[1], at[0] + w, at[1] - h, red, 2.5f * u);
            float y = at[1] - above;
            g_api->DrawString(at[0] - nameWidth * 0.5f + u, y + u, name.c_str(), nameSize, shadow, 0);
            g_api->DrawString(at[0] - nameWidth * 0.5f, y, name.c_str(), nameSize, white, 0);
            y += nameSize * 1.15f;
            g_api->DrawString(at[0] - farWidth * 0.5f + u, y + u, away, farSize, shadow, 0);
            g_api->DrawString(at[0] - farWidth * 0.5f, y, away, farSize, muted, 0);
        }
    }

    // Top right, under the compass, while the contract's mission is played: each target, how
    // and in what he must die, ticked off as it happens; then the complications.
    void OnHud(float seconds)
    {
        static float shown = 0.f;
        const Contract& c = g_contract;
        const bool on = c.valid && c.active && g_api->HudShown();
        shown = std::clamp(shown + (on ? seconds : -seconds) / 0.3f, 0.f, 1.f);
        if (shown <= 0.f || !c.valid)
            return;
        const float alpha = 1.f - (1.f - shown) * (1.f - shown); // ease out
        if (g_settings.marks)
            DrawMarks(alpha);
        if (!g_settings.hud)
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
            lines.push_back({Upper(t.name), 17.f, white, icon, 7.f});
            const std::string wear = SuitText(t.disguise, t.disguiseTitle, t.disguiseLabel);
            lines.push_back({std::string(MethodText(t.method)) + "  \xC2\xB7  " + wear, 14.f, muted, NONE, 1.f});
            if (t.status == Status::Failed)
            {
                const std::string how = t.usedMethod >= 0 ? MethodText(Method(t.usedMethod)) : Word(4);
                const std::string worn = SuitText(t.usedDisguiseKey, t.usedDisguise, "");
                lines.push_back({"\xE2\x86\x92 " + how + "  \xC2\xB7  " + worn, 14.f, red, NONE, 1.f});
            }
        }
        for (size_t i = 0; i < c.complications.size(); ++i)
            lines.push_back({ComplicationText(c.complications[i].what), 14.f, c.complications[i].broken ? red : white,
                             c.complications[i].broken ? FAILED : DONE, i == 0 ? 9.f : 3.f});

        const float u = g_api->UiScale();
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
    if (api->version < 3) // the drawing, the menu tab, clothes, deaths and identities came with version 3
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
