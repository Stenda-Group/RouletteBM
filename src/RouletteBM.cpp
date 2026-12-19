// RouletteBM: a contract drawn at random for a mission of Hitman: Blood Money (who must die, how,
// in which disguise, with which complications), followed live while the mission is played. A
// Requiem mod: it talks to the game only through sdk/RequiemMod.h (version 3, and 5 when
// Requiem offers it).
//
// The targets are one to three people of the mission drawn at random: anyone, the mission's own
// targets among the others, with no preference for them. Each one has a name (Requiem's
// ActorIdentity: the game's own for a target the briefing names, else one drawn from the people
// of the place, the same every time), which the contract shows. Instinct shows them in red, and
// the mission's own targets no more (RequiemApi::InstinctTargets).
//
// The contract is drawn on the roulette's sheet (Window.cpp, ui\), opened by the "Roulette"
// button the mod adds to the game's main menu (RequiemApi::MainMenuButton) or from its tab of
// Requiem's F9 menu: a mode, the draw rolling live, then accept, reroll or refuse. It is drawn
// before the briefing, so that the weapons it asks for can be brought; it is kept (contract.txt)
// until refused, drawn again or the game closed (a new session starts on the home), and shown
// at the top right of the screen while its mission is played. A contract code gives the same contract to someone else.
//
// Threads: the game's (events) and the sheet's (its intents, its state) share everything below
// under g_lock.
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
//    whom 47 killed (the contract's targets and the mission's own are allowed); whom he knocked
//    out, what he wears, in which order the targets die.
//
// With Requiem's version 5 an accepted contract also binds the game: accepting starts its mission
// (Purist on Professional), the briefing puts its weapons and only them in 47's suitcase, Purist
// allows no save, the briefing's and the map's objectives are its own, and a rule broken for good
// fails the mission on the game's screen. How each one ended is kept (history.txt), with the
// Purist streak.
#include "RequiemMod.h"
#include "Update.h"
#include "Window.h"

#include <windows.h>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <map>
#include <mutex>
#include <random>
#include <set>
#include <sstream>
#include <string>
#include <vector>

namespace
{
    const RequiemApi* g_api = nullptr;

    // Requiem's version 5: the campaign (StartMission, SetLoadout, SetObjective, FailMission...).
    bool V5() { return g_api && g_api->version >= 5; }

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
        NoPacifications,   // no one knocked out but the targets
        NoDisguiseChange,  // 47 ends as he began
        KillOrder,         // the targets die in the contract's order
        Count
    };

    enum class Status { Pending, Done, Failed };

    struct TargetRule
    {
        std::string path;            // the level's name of the person
        std::string name;            // who he is: "Manuel Delgado", "Pablo Peña"
        Method method = Method::FiberWire;
        bool anyMethod = false;      // no method asked (Freestyle)
        std::string disguise;        // suit key ("ChileanGuard"), empty for 47's own suit
        bool anyDisguise = false;    // no clothes asked (Freestyle)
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
        std::string mode;            // "assassin", "purist", "freestyle"
        bool accepted = false;       // accepted on the sheet: only then followed
        std::vector<TargetRule> targets;
        std::vector<ComplicationRule> complications;
        bool active = false;         // its mission is being played
        bool complete = false;       // every target dead as asked
        int strayKills = 0;          // people 47 killed who were neither its targets nor the mission's
        int knockouts = 0;           // people knocked out who were not its targets
        bool orderBroken = false;    // a target died while one listed above him lived
        std::string startSuit;       // what 47 wore when the mission began ("" his own suit)
        bool suitSeen = false;       // startSuit read
        DWORD suitOff = 0;           // since when he wears something else (0: he does not)
        bool suitChanged = false;
        bool spotted = false;        // a guard or a policeman, alerted, saw 47 (combat, cover blown)
        DWORD brokenAt = 0;          // when a rule broke for good (the mission fails a moment later)
        bool failSent = false;       // the mission was failed for it
        bool remembered = false;     // its end was written into the history
        bool endAsked = false;       // the player ended the mission with the End key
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
                                            "Never spotted", "No witnesses", "No pacifications",
                                            "No disguise change", "Kill order enforced"};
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

    // The method's key for the sheet, and its family: accidents, poisons, firearms, explosives, melee.
    const char* MethodKey(Method m)
    {
        static const char* const keys[] = {"fiber_wire", "silverballer", "pistol", "smg", "shotgun", "assault_rifle",
                                           "sniper", "melee", "poison", "accident", "explosive"};
        return int(m) >= 0 && int(m) < int(std::size(keys)) ? keys[int(m)] : "";
    }

    constexpr int FAMILY_COUNT = 5;
    const char* const FAMILY_KEYS[FAMILY_COUNT] = {"accidents", "poisons", "firearms", "explosives", "melee"};

    int FamilyOf(Method m)
    {
        switch (m)
        {
        case Method::Accident: return 0;
        case Method::Poison: return 1;
        case Method::Explosive: return 3;
        case Method::FiberWire:
        case Method::Melee: return 4;
        default: return 2;
        }
    }

    // Each mode's methods, as in Roulette 47. Assassin: 47's own tools, the Silverballer and the fiber
    // wire, or a poison or an accident found on the spot. Purist: nothing heard and nothing that
    // shoots, the fiber wire, a poison, an accident. Freestyle: the families ticked in the settings.
    std::vector<Method> ModeMethods(const std::string& mode)
    {
        if (mode == "purist")
            return {Method::FiberWire, Method::Poison, Method::Accident};
        if (mode == "freestyle")
        {
            std::vector<Method> all;
            for (int i = 0; i < int(Method::Count); ++i)
                all.push_back(Method(i));
            return all;
        }
        return {Method::Silverballer, Method::FiberWire, Method::Accident, Method::Poison};
    }

    const char* ComplicationKey(Complication c)
    {
        static const char* const keys[] = {"silent_assassin", "only_targets", "no_bodies", "never_spotted", "no_witnesses",
                                           "no_pacifications", "no_disguise_change", "kill_order"};
        return int(c) >= 0 && int(c) < int(std::size(keys)) ? keys[int(c)] : "";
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

    // The mod's settings (settings.ini): the sheet's choices, the HUD, the automated test.
    struct Settings
    {
        int hud = 1;
        int sounds = 1;
        std::string mode = "assassin";  // "assassin", "purist", "freestyle"
        std::string language = "game";  // "game" or en, fr, es, it, ru: the sheet's and the HUD's
        int targetsMin = 1, targetsMax = 3;
        int complications = 1;          // at most
        int families[FAMILY_COUNT] = {1, 1, 1, 1, 1}; // Freestyle
        int setMethod = 1, setDisguise = 1;           // Freestyle
        int allowSuit = 1;              // Freestyle: 47's own suit may come out of the draw
        int gameTargets = 0;            // only the mission's own targets
        int startMission = 1;           // accepting a contract starts its mission (version 5)
        int imposeLoadout = 1;          // the contract's weapons, and only them, in 47's suitcase
        int failOnBreak = 1;            // a rule broken for good fails the mission at once
        int checkUpdates = 1;           // the latest release read on GitHub when the mod loads
        std::set<std::string> missionsOff; // missions the draw leaves out
        std::string test;       // "8" or "8 kill": the first target brought before 47 (or killed) 8 s in;
                                // "15 start M01": a contract for M01 drawn and accepted 15 s after loading
    };
    Settings g_settings;

    std::recursive_mutex g_lock;  // the game's thread and the sheet's
    std::string g_gameLanguage = "en"; // read on the game's thread
    Window g_window;
    int g_draws = 0;               // contracts drawn: tells the sheet to animate
    std::string g_codeError;       // the last code loaded that was refused
    std::map<std::string, std::string> g_titles; // the missions' titles in the game's words ("UN CRU STUPEFIANT")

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
            const int number = std::atoi(value.c_str());
            Settings& s = g_settings;
            if (key == "hud")
                s.hud = number != 0;
            else if (key == "sounds")
                s.sounds = number != 0;
            else if (key == "mode" && (value == "assassin" || value == "purist" || value == "freestyle"))
                s.mode = value;
            else if (key == "language" &&
                     (value == "game" || value == "en" || value == "fr" || value == "es" || value == "it" || value == "ru"))
                s.language = value;
            else if (key == "targets_min")
                s.targetsMin = std::clamp(number, 1, 3);
            else if (key == "targets_max")
                s.targetsMax = std::clamp(number, 1, 3);
            else if (key == "complications")
                s.complications = std::clamp(number, 0, 3);
            else if (key == "families")
                for (int i = 0; i < FAMILY_COUNT && i < int(value.size()); ++i)
                    s.families[i] = value[i] == '1';
            else if (key == "set_method")
                s.setMethod = number != 0;
            else if (key == "set_disguise")
                s.setDisguise = number != 0;
            else if (key == "allow_suit")
                s.allowSuit = number != 0;
            else if (key == "game_targets")
                s.gameTargets = number != 0;
            else if (key == "start_mission")
                s.startMission = number != 0;
            else if (key == "impose_loadout")
                s.imposeLoadout = number != 0;
            else if (key == "fail_on_break")
                s.failOnBreak = number != 0;
            else if (key == "check_updates")
                s.checkUpdates = number != 0;
            else if (key == "missions_off")
            {
                for (const std::string& id : Split(value, ','))
                    if (!id.empty())
                        s.missionsOff.insert(id);
            }
            else if (key == "test")
                s.test = value;
        }
        g_settings.targetsMax = std::max(g_settings.targetsMax, g_settings.targetsMin);
    }

    void SaveSettings()
    {
        const Settings& s = g_settings;
        std::string families, off;
        for (int f : s.families)
            families += f ? '1' : '0';
        for (const std::string& id : s.missionsOff)
            off += (off.empty() ? "" : ",") + id;
        std::string text = "hud=" + std::to_string(s.hud) + "\n";
        text += "sounds=" + std::to_string(s.sounds) + "\n";
        text += "mode=" + s.mode + "\n";
        text += "language=" + s.language + "\n";
        text += "targets_min=" + std::to_string(s.targetsMin) + "\n";
        text += "targets_max=" + std::to_string(s.targetsMax) + "\n";
        text += "complications=" + std::to_string(s.complications) + "\n";
        text += "families=" + families + "\n";
        text += "set_method=" + std::to_string(s.setMethod) + "\n";
        text += "set_disguise=" + std::to_string(s.setDisguise) + "\n";
        text += "allow_suit=" + std::to_string(s.allowSuit) + "\n";
        text += "game_targets=" + std::to_string(s.gameTargets) + "\n";
        text += "start_mission=" + std::to_string(s.startMission) + "\n";
        text += "impose_loadout=" + std::to_string(s.imposeLoadout) + "\n";
        text += "fail_on_break=" + std::to_string(s.failOnBreak) + "\n";
        text += "check_updates=" + std::to_string(s.checkUpdates) + "\n";
        text += "missions_off=" + off + "\n";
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

    bool g_instinctChosen = false;          // Instinct shows the contract's targets

    // The rules an accepted contract imposes on the game (version 5), further down.
    void Impose();
    void FollowRules();
    void TakeBriefingKey();
    void TakeEndKey();
    void LeaveByExit();
    bool g_endKey = false;                  // Space reserved: it ends the mission (TakeEndKey)
    int g_atExit = 0;                       // the level's exit 47 stands in, contract complete (LeaveByExit)
    bool g_menuAsked = false;               // the main menu after this mission's statistics
    void Remember(const char* result, const std::string& reason);

    // The tutorial (M00, Death of a Showman) and the campaign's ending (M13, Requiem) are no
    // contracts: the roulette ignores them altogether (no draw, no record, no photo, no HUD).
    bool NotAMission(const std::string& id)
    {
        return id == "M00" || id == "M13";
    }

    // "M01\M01_main.gms" gives "M01"; the tutorial's and Requiem's scenes give nothing.
    std::string MissionOfScene(const std::string& scene)
    {
        if (scene.size() >= 3 && (scene[0] == 'M' || scene[0] == 'm') && scene[1] >= '0' && scene[1] <= '9' &&
            scene[2] >= '0' && scene[2] <= '9')
        {
            const std::string id = "M" + scene.substr(1, 2);
            return NotAMission(id) ? std::string() : id;
        }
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

    std::string LanguageCode();

    // The mission's title as the game writes it in its menus, in its language; the code's English
    // title until the game's texts were read once (TitlesFromGame, on the game's thread), and
    // always on a sheet in English: they are the English game's own, and a sheet in English on a
    // French game read "Un château de cartes" among English words. (Requiem's language, which
    // the mod knows, is not the language the game's texts are installed in.)
    std::string TitleOf(const std::string& id, const std::string& fallback)
    {
        const auto it = g_titles.find(id);
        if (LanguageCode() != "en" && it != g_titles.end())
            return it->second;
        for (const Builtin& b : BUILTIN)
            if (id == b.id)
                return b.title;
        return fallback;
    }

    // "/AllLevels/Interface/LevelNames/M08" of the game's texts: the names its menus give the
    // missions. Read from the main menu (the frontend's texts) or a mission (its own).
    void TitlesFromGame()
    {
        if (!g_api->GameText)
            return;
        for (const Builtin& b : BUILTIN)
        {
            char text[160] = {};
            if (g_api->GameText("AllLevels/Interface/LevelNames", b.id, text, sizeof(text)) && text[0] &&
                std::string(text) != b.id)
                g_titles[b.id] = text;
        }
    }

    std::vector<MissionInfo> Missions()
    {
        std::vector<MissionInfo> list;
        for (const Builtin& b : BUILTIN)
        {
            MissionData m;
            if (Load(b.id, m))
                list.push_back({m.id, TitleOf(m.id, m.title)});
        }
        // A mission recorded on this PC that the code does not know.
        if (!g_mission.empty() && std::none_of(list.begin(), list.end(), [](const MissionInfo& i) { return i.id == g_mission; }))
        {
            MissionData m;
            if (Load(g_mission, m))
                list.push_back({m.id, TitleOf(m.id, m.title)});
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
        text += "mode\t" + g_contract.mode + "\n";
        text += "accepted\t" + std::string(g_contract.accepted ? "1" : "0") + "\n";
        for (const auto& c : g_contract.complications)
            text += "complication\t" + std::to_string(int(c.what)) + "\n";
        // Method -1: any; clothes "*": any.
        for (const auto& t : g_contract.targets)
            text += "target\t" + t.path + "\t" + std::to_string(t.anyMethod ? -1 : int(t.method)) + "\t" +
                    (t.anyDisguise ? "*" : t.disguise) + "\n";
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
        c.title = TitleOf(c.mission, m.title);
        Relabel(c, m);
    }

    // A new session starts on the sheet's home (Julien): a contract is played once, from its
    // start, in one go (no restart, no loading), so the one of the last session cannot go on.
    // Its file, kept while the game runs, is let go of here.
    void ForgetLastContract()
    {
        const std::wstring path = g_folder + L"\\contract.txt";
        if (GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES)
            return;
        DeleteFileW(path.c_str());
        g_api->Log("the contract of the last session left aside: the roulette starts on its home");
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
        c.knockouts = 0;
        c.orderBroken = false;
        c.startSuit.clear();
        c.suitSeen = false;
        c.suitOff = 0;
        c.suitChanged = false;
        c.spotted = false;
        c.brokenAt = 0;
        c.failSent = false;
        c.remembered = false;
        c.endAsked = false;
    }

    // Missions the draw may pick: known (recorded or written in the code), not left out.
    std::vector<MissionInfo> DrawableMissions()
    {
        std::vector<MissionInfo> list;
        for (const MissionInfo& m : Missions())
            if (!g_settings.missionsOff.count(m.id))
                list.push_back(m);
        return list;
    }

    bool IsMissionTarget(const PersonData& p)
    {
        return p.kind == REQUIEM_TARGET || p.kind == REQUIEM_OPTIONAL_TARGET || p.fromGame;
    }

    // Clothes for a target (Freestyle): 47's own suit if the settings allow it, or clothes someone
    // else than him would give 47. None to draw: false (the target takes any clothes).
    bool DrawDisguise(const MissionData& m, const PersonData& p, bool allowSuit, std::string& out)
    {
        std::vector<std::string> choices;
        if (allowSuit)
            choices.push_back("");
        for (const DisguiseData& d : m.disguises)
            if (std::any_of(m.people.begin(), m.people.end(),
                            [&](const PersonData& o) { return o.suit == d.key && o.path != p.path; }))
                choices.push_back(d.key);
        if (choices.empty())
            return false;
        out = choices[std::uniform_int_distribution<size_t>(0, choices.size() - 1)(g_random)];
        return true;
    }

    // The mode's methods, narrowed to the families ticked in the settings (they count in every
    // mode); none left: all the mode's methods (Assassin, Purist) or none (Freestyle: any method).
    std::vector<Method> AllowedMethods(const std::string& mode)
    {
        const std::vector<Method> own = ModeMethods(mode);
        std::vector<Method> methods;
        for (Method x : own)
            if (g_settings.families[FamilyOf(x)])
                methods.push_back(x);
        if (methods.empty() && mode != "freestyle")
            return own;
        return methods;
    }

    // A new contract, by the settings' mode: a mission at random, one to three of its people (its
    // own targets among them, with no preference), a method and clothes for each, complications.
    bool Draw()
    {
        const Settings& s = g_settings;
        const auto list = DrawableMissions();
        if (list.empty())
            return false;
        const std::string id = list[std::uniform_int_distribution<size_t>(0, list.size() - 1)(g_random)].id;
        MissionData m;
        if (!Load(id, m))
            return false;
        const bool purist = s.mode == "purist", freestyle = s.mode == "freestyle";
        Contract c;
        c.valid = true;
        c.mission = id;
        c.mode = s.mode;

        const std::vector<Method> methods = AllowedMethods(s.mode);
        const bool setMethod = !methods.empty() && (!freestyle || s.setMethod);
        // Assassin and Purist: always in 47's own suit, as in Roulette 47; Freestyle: clothes drawn
        // among the mission's if the settings ask for them, his suit too if they allow it.
        const bool setDisguise = !freestyle || s.setDisguise;

        // Never two of the same name; only the mission's own targets if asked.
        const int low = std::min(s.targetsMin, s.targetsMax), high = std::max(s.targetsMin, s.targetsMax);
        const int count = std::uniform_int_distribution<int>(low, high)(g_random);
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
            if (s.gameTargets && !IsMissionTarget(p))
                continue;
            if (!p.name.empty() && !names.insert(p.name).second)
                continue;
            TargetRule rule;
            rule.path = p.path;
            rule.anyMethod = !setMethod;
            if (setMethod)
                rule.method = methods[std::uniform_int_distribution<size_t>(0, methods.size() - 1)(g_random)];
            rule.anyDisguise = !setDisguise;
            if (setDisguise && freestyle)
                rule.anyDisguise = !DrawDisguise(m, p, s.allowSuit != 0, rule.disguise);
            c.targets.push_back(rule);
        }
        if (c.targets.empty())
            return false;

        // Complications. Purist: Silent Assassin, always (the rule of the mode, not a draw).
        // Assassin: a hitman's own, never the rating; between one and the setting (0: none), as in
        // Roulette 47. Silent Assassin covers the rating's own counts (a kill, a body, being
        // spotted, a witness): never drawn with them. "No disguise change" only when no target
        // asks for clothes, a kill order only with two targets or more.
        if (purist)
            c.complications.push_back({Complication::SilentAssassin});
        else
        {
            const auto rating = [](int i) {
                return i == int(Complication::OnlyTargets) || i == int(Complication::NoBodiesFound) ||
                       i == int(Complication::NeverSpotted) || i == int(Complication::NoWitnesses);
            };
            const bool clothesAsked = std::any_of(c.targets.begin(), c.targets.end(),
                                                  [](const TargetRule& t) { return !t.anyDisguise && !t.disguise.empty(); });
            std::vector<int> pool;
            for (int i = 0; i < int(Complication::Count); ++i)
            {
                if (s.mode == "assassin" && i == int(Complication::SilentAssassin))
                    continue;
                if ((i == int(Complication::NoDisguiseChange) && clothesAsked) ||
                    (i == int(Complication::KillOrder) && c.targets.size() < 2))
                    continue;
                pool.push_back(i);
            }
            std::shuffle(pool.begin(), pool.end(), g_random);
            const int most = std::clamp(s.complications, 0, 3);
            const int wanted = most == 0 ? 0 : std::uniform_int_distribution<int>(1, most)(g_random);
            bool silent = false, counts = false;
            for (int i : pool)
            {
                if (int(c.complications.size()) >= wanted)
                    break;
                const bool sa = i == int(Complication::SilentAssassin);
                if ((sa && counts) || (rating(i) && silent))
                    continue;
                silent = silent || sa;
                counts = counts || rating(i);
                c.complications.push_back({Complication(i)});
            }
            std::sort(c.complications.begin(), c.complications.end(),
                      [](const ComplicationRule& a, const ComplicationRule& b) { return a.what < b.what; });
        }
        Label(c);
        if (!g_mission.empty() && g_mission == id)
            Relabel(c, g_live);
        g_contract = c;
        ++g_draws;
        g_codeError.clear();
        SaveContract();
        Impose();
        std::string summary;
        for (const auto& t : c.targets)
            summary += " [" + t.name + " (" + t.path + "): " + (t.anyMethod ? "any method" : MethodName(t.method)) +
                       ", " + (t.anyDisguise ? "any clothes" : t.disguise.empty() ? "own suit" : t.disguise) + "]";
        g_api->Log("contract drawn (%s) for %s:%s, %u complications", c.mode.c_str(), id.c_str(), summary.c_str(),
                   unsigned(c.complications.size()));
        return true;
    }

    // Accepted: followed from now on, and at once if its mission is being played.
    void Accept()
    {
        if (!g_contract.valid || g_contract.accepted)
            return;
        g_contract.accepted = true;
        if (!g_mission.empty() && g_contract.mission == g_mission)
        {
            Restart(g_contract);
            Relabel(g_contract, g_live);
            g_contract.active = true;
        }
        SaveContract();
        Impose();
        g_api->Log("contract accepted");
        // Its mission at once, from the game's menus (version 5): the Purist on Professional.
        if (V5() && g_settings.startMission && g_mission.empty() && !g_contract.active)
        {
            const int difficulty = g_contract.mode == "purist" ? 3 : -1;
            if (g_api->StartMission(g_contract.mission.c_str(), difficulty, 0))
            {
                g_api->Log("starting %s%s", g_contract.mission.c_str(), difficulty == 3 ? " on Professional" : "");
                g_window.Open(false);
            }
            else
                g_api->Log("%s could not be started from here", g_contract.mission.c_str());
        }
    }

    void Clear()
    {
        g_contract = Contract{};
        SaveContract();
        Impose();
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

    // ------------------------------------------------------------------ photos
    //
    // The sheet shows each person's face and each suit, photographed in the game by Requiem
    // (RequiemApi::ActorPhoto, version 4): ui\photos\<mission>\people\<person>.jpg,
    // ui\photos\<mission>\suits\<suit key>.jpg, and ui\photos\47.jpg for 47's own suit. The menu's
    // button takes those of the mission being played that are missing; the ones published with
    // the mod come with its ui folder, so nobody else has to take them.

    // Taken larger than the sheet shows them: tools/cutout.py frames them again (head at the
    // top, the person filling the frame) without blowing them up.
    constexpr int FACE_WIDTH = 480, FACE_HEIGHT = 600; // the portrait of a target's card
    constexpr int BODY_WIDTH = 384, BODY_HEIGHT = 576; // a suit, from head to foot
    constexpr int WEAPON_WIDTH = 320, WEAPON_HEIGHT = 240; // a method's weapon
    const char* const OWN_SUIT_PHOTO = "47.jpg";

    // A level's name as a file's: "Hostage!Guard01" gives "Hostage.Guard01".
    std::string PhotoPart(const std::string& s)
    {
        std::string out;
        for (const char ch : s)
            out += ch == '!' ? '.'
                   : std::isalnum(static_cast<unsigned char>(ch)) || ch == '_' || ch == '.' || ch == '-' ? ch
                                                                                                          : '_';
        return out;
    }

    std::string PersonPhoto(const std::string& mission, const std::string& path)
    {
        return mission + "/people/" + PhotoPart(path) + ".jpg";
    }

    std::string SuitPhoto(const std::string& mission, const std::string& key)
    {
        return mission + "/suits/" + PhotoPart(key) + ".jpg";
    }

    // A method's weapon, whatever the mission: ui\photos\weapons\<method key>.jpg.
    std::string WeaponPhoto(Method m)
    {
        return std::string("weapons/") + MethodKey(m) + ".jpg";
    }

    std::wstring PhotoFile(const std::string& photo)
    {
        std::wstring file = g_folder + L"\\ui\\photos\\" + Widen(photo);
        std::replace(file.begin(), file.end(), L'/', L'\\');
        return file;
    }

    // The same photo cut out (tools/collect_photos.py): "x.jpg" gives "x.webp", its background
    // transparent. The photos shipped with the mod are those.
    std::string CutOut(const std::string& photo)
    {
        const size_t dot = photo.rfind('.');
        return dot == std::string::npos ? photo : photo.substr(0, dot) + ".webp";
    }

    bool HasPhoto(const std::string& photo)
    {
        return GetFileAttributesW(PhotoFile(photo).c_str()) != INVALID_FILE_ATTRIBUTES ||
               GetFileAttributesW(PhotoFile(CutOut(photo)).c_str()) != INVALID_FILE_ATTRIBUTES;
    }

    // Where the sheet loads it from, "" if it was never taken; with its time, so that a photo
    // taken again shows at once.
    // The cut-out photo, unless one taken since (Take them all again) is newer.
    std::string PhotoUrl(const std::string& photo)
    {
        if (photo.empty())
            return {};
        WIN32_FILE_ATTRIBUTE_DATA taken, cut;
        const bool hasTaken = GetFileAttributesExW(PhotoFile(photo).c_str(), GetFileExInfoStandard, &taken) != 0;
        const bool hasCut = GetFileAttributesExW(PhotoFile(CutOut(photo)).c_str(), GetFileExInfoStandard, &cut) != 0;
        if (!hasTaken && !hasCut)
            return {};
        const bool useCut = hasCut && (!hasTaken || CompareFileTime(&cut.ftLastWriteTime, &taken.ftLastWriteTime) >= 0);
        const WIN32_FILE_ATTRIBUTE_DATA& a = useCut ? cut : taken;
        return "https://roulette.mod/photos/" + (useCut ? CutOut(photo) : photo) + "?v=" +
               std::to_string(a.ftLastWriteTime.dwLowDateTime);
    }

    struct Shot
    {
        int ticket;
        std::string photo;
    };
    std::vector<Shot> g_shots; // the photos asked for and not taken yet
    int g_shotsAsked = 0, g_shotsTaken = 0, g_shotsFailed = 0;

    bool CanPhotograph()
    {
        return g_api->version >= 4 && g_api->ActorPhoto && g_api->PhotoState && g_api->WeaponPhoto;
    }

    // A view of the mission, taken in the game (TakeScenes) and chosen by eye: ui/photos/<mission>/scene.webp.
    std::string SceneUrl(const std::string& mission)
    {
        return mission.empty() ? std::string() : PhotoUrl(mission + "/scene.jpg");
    }

    std::string PhotoPath(const std::string& photo)
    {
        std::string file = std::string(g_api->ModFolder()) + "\\ui\\photos\\" + photo;
        std::replace(file.begin(), file.end(), '/', '\\');
        return file;
    }

    void Photograph(void* handle, int framing, const std::string& photo)
    {
        const bool face = framing == REQUIEM_PHOTO_FACE;
        const int ticket = g_api->ActorPhoto(handle, framing, face ? FACE_WIDTH : BODY_WIDTH,
                                             face ? FACE_HEIGHT : BODY_HEIGHT, PhotoPath(photo).c_str());
        ++g_shotsAsked;
        if (ticket > 0)
            g_shots.push_back({ticket, photo});
        else
            ++g_shotsFailed;
    }

    // The same photo from other sides, for tools/collect_photos.py to keep the one where nothing
    // stands in front of the person: ui\photos\_takes\<photo>~<n>.jpg.
    constexpr float TAKE_ANGLES[] = {0.45f, -0.45f, 0.9f, -0.9f}; // radians around the person
    // Faces also from below (Requiem 6, ActorPhotoAngle): the game does not say where a face
    // looks, and a head bowed over a table or a counter shows only its top from the front.
    struct Angle
    {
        float yaw, pitch; // radians
    };
    constexpr Angle LOW_ANGLES[] = {{0.f, 0.4f}, {0.f, 0.7f}, {0.45f, 0.5f}, {-0.45f, 0.5f}};

    std::string TakePhoto(const std::string& photo, int n)
    {
        const size_t dot = photo.rfind('.');
        return "_takes/" + photo.substr(0, dot) + "~" + std::to_string(n) + ".jpg";
    }

    void PhotographTakes(void* handle, int framing, const std::string& photo)
    {
        if (!g_api->ActorPhotoFrom)
            return;
        const bool face = framing == REQUIEM_PHOTO_FACE;
        for (int n = 0; n < int(std::size(TAKE_ANGLES)); ++n)
        {
            const std::string take = TakePhoto(photo, n + 1);
            const int ticket = g_api->ActorPhotoFrom(handle, framing, TAKE_ANGLES[n], face ? FACE_WIDTH : BODY_WIDTH,
                                                     face ? FACE_HEIGHT : BODY_HEIGHT, PhotoPath(take).c_str());
            if (ticket > 0)
                ++g_shotsAsked, g_shots.push_back({ticket, take});
        }
        if (!face || g_api->version < 6 || !g_api->ActorPhotoAngle)
            return;
        for (int n = 0; n < int(std::size(LOW_ANGLES)); ++n)
        {
            const std::string take = TakePhoto(photo, int(std::size(TAKE_ANGLES)) + n + 1);
            const int ticket = g_api->ActorPhotoAngle(handle, framing, LOW_ANGLES[n].yaw, LOW_ANGLES[n].pitch,
                                                      FACE_WIDTH, FACE_HEIGHT, PhotoPath(take).c_str());
            if (ticket > 0)
                ++g_shotsAsked, g_shots.push_back({ticket, take});
        }
    }

    // A weapon of the method found in the level; none is no failure (most levels lack most).
    void PhotographWeapon(Method m, int weapon)
    {
        const std::string photo = WeaponPhoto(m);
        const int ticket = g_api->WeaponPhoto(weapon, WEAPON_WIDTH, WEAPON_HEIGHT, PhotoPath(photo).c_str());
        if (ticket <= 0)
            return;
        ++g_shotsAsked;
        g_shots.push_back({ticket, photo});
    }

    // The mission's people standing (a body or a sleeper is no portrait), each suit they wear,
    // and 47's suit if he wears it: those without a photo, or all of them again. "takes": each
    // also from four other sides (PhotographTakes), for the photos published with the mod.
    void TakePhotos(bool again, bool takes = false)
    {
        if (!CanPhotograph() || g_mission.empty() || !g_shots.empty())
            return;
        g_shotsAsked = g_shotsTaken = g_shotsFailed = 0;
        std::set<std::string> asked;
        RequiemSuit worn;
        if (!g_api->HitmanSuit(&worn) && (again || !HasPhoto(OWN_SUIT_PHOTO)))
        {
            Photograph(nullptr, REQUIEM_PHOTO_BODY, OWN_SUIT_PHOTO);
            if (takes)
                PhotographTakes(nullptr, REQUIEM_PHOTO_BODY, OWN_SUIT_PHOTO);
        }
        const int count = ActorCount();
        for (int i = 0; i < count; ++i)
        {
            const RequiemActor& a = g_actors[i];
            if (a.kind == REQUIEM_ANIMAL || !a.path[0] || a.state != REQUIEM_AWAKE)
                continue;
            const std::string face = PersonPhoto(g_mission, a.path);
            if ((again || !HasPhoto(face)) && asked.insert(face).second)
            {
                Photograph(a.handle, REQUIEM_PHOTO_FACE, face);
                if (takes)
                    PhotographTakes(a.handle, REQUIEM_PHOTO_FACE, face);
            }
            RequiemSuit suit;
            if (!g_api->ActorSuit(a.handle, &suit) || !suit.key[0])
                continue;
            const std::string body = SuitPhoto(g_mission, suit.key);
            if ((again || !HasPhoto(body)) && asked.insert(body).second)
            {
                Photograph(a.handle, REQUIEM_PHOTO_BODY, body);
                if (takes)
                    PhotographTakes(a.handle, REQUIEM_PHOTO_BODY, body);
            }
        }
        // The methods' weapons: those of 47's inventory are never in sight, the others when the
        // level has one.
        for (int weapon = REQUIEM_WEAPON_FIBER_WIRE; weapon <= REQUIEM_WEAPON_EXPLOSIVE; ++weapon)
        {
            const int method = MethodOfWeapon(weapon);
            if (method >= 0 && (again || !HasPhoto(WeaponPhoto(Method(method)))))
                PhotographWeapon(Method(method), weapon);
        }
        g_api->Log("photos of %s: %d asked for", g_mission.c_str(), g_shotsAsked);
    }

    // Views of the mission for the sheet (test=N scenes): up to a dozen points of view over the
    // places where people gather, written to ui/photos/_scenes/<mission>/NN.jpg. One is chosen
    // by eye and published as ui/photos/<mission>/scene.webp.
    void TakeScenes()
    {
        if (g_api->version < 5 || !g_api->ScenePhoto || g_mission.empty() || !g_shots.empty())
            return;
        g_shotsAsked = g_shotsTaken = g_shotsFailed = 0;
        struct Point
        {
            float x, y, z;
        };
        std::vector<Point> people;
        const int count = ActorCount();
        for (int i = 0; i < count; ++i)
        {
            const RequiemActor& a = g_actors[i];
            if (a.kind != REQUIEM_ANIMAL && a.state == REQUIEM_AWAKE)
                people.push_back({a.pos[0], a.pos[1], a.pos[2]});
        }
        // From behind someone, over his head, towards the people 3 to 18 m in front of him.
        struct View
        {
            float eye[3], at[3];
            int crowd;
        };
        std::vector<View> views;
        for (const Point& a : people)
        {
            float sx = 0.f, sy = 0.f, sz = 0.f;
            int n = 0;
            for (const Point& b : people)
            {
                const float d = std::hypot(b.x - a.x, b.z - a.z);
                if (d < 300.f || d > 1800.f || std::fabs(b.y - a.y) > 300.f)
                    continue;
                sx += b.x, sy += b.y, sz += b.z, ++n;
            }
            if (n < 2)
                continue;
            View v{};
            v.at[0] = sx / n, v.at[1] = sy / n + 120.f, v.at[2] = sz / n;
            float dx = a.x - v.at[0], dz = a.z - v.at[2];
            const float flat = std::max(1.f, std::hypot(dx, dz));
            dx /= flat, dz /= flat;
            v.eye[0] = a.x + dx * 150.f, v.eye[1] = a.y + 260.f, v.eye[2] = a.z + dz * 150.f;
            v.crowd = n;
            views.push_back(v);
        }
        std::stable_sort(views.begin(), views.end(), [](const View& l, const View& r) { return l.crowd > r.crowd; });
        std::vector<View> chosen;
        for (const View& v : views)
        {
            const bool apart = std::all_of(chosen.begin(), chosen.end(), [&](const View& c)
                                           { return std::hypot(c.eye[0] - v.eye[0], c.eye[2] - v.eye[2]) >= 800.f ||
                                                    std::fabs(c.eye[1] - v.eye[1]) > 400.f; });
            if (apart)
                chosen.push_back(v);
            if (chosen.size() >= 12)
                break;
        }
        for (size_t i = 0; i < chosen.size(); ++i)
        {
            char name[64];
            std::snprintf(name, sizeof(name), "_scenes/%s/%02d.jpg", g_mission.c_str(), int(i + 1));
            const int ticket = g_api->ScenePhoto(chosen[i].eye, chosen[i].at, 1024, 576, PhotoPath(name).c_str());
            ++g_shotsAsked;
            if (ticket > 0)
                g_shots.push_back({ticket, name});
            else
                ++g_shotsFailed;
        }
        g_api->Log("views of %s: %d asked for (%d people)", g_mission.c_str(), g_shotsAsked, int(people.size()));
    }

    // Each frame: the photos taken, then the sheet told once the last one is.
    void FollowPhotos()
    {
        if (g_shots.empty())
            return;
        for (auto it = g_shots.begin(); it != g_shots.end();)
        {
            const int state = g_api->PhotoState(it->ticket);
            if (state == 0)
            {
                ++it;
                continue;
            }
            if (state > 0)
                ++g_shotsTaken;
            else
            {
                ++g_shotsFailed;
                g_api->Log("photo not taken: %s", it->photo.c_str());
            }
            it = g_shots.erase(it);
        }
        if (g_shots.empty())
        {
            g_api->Log("photos: %d taken, %d failed", g_shotsTaken, g_shotsFailed);
            g_window.Push();
        }
    }

    // ------------------------------------------------------------------ events

    void OnMissionStart()
    {
        if (g_menuAsked && g_api->version >= 8 && g_api->MainMenuAfterMission)
            g_api->MainMenuAfterMission(0);
        g_menuAsked = false;
        g_atExit = 0;
        g_mission = CurrentMission();
        g_missionStart = GetTickCount();
        if (!g_mission.empty())
            g_api->Log("mission %s started", g_mission.c_str());
        g_live = MissionData{};
        g_liveSaved.clear();
        g_lastRecord = 0;
        g_tested = false;
        std::string text;
        if (!g_mission.empty() && ReadText(MissionFile(g_mission), text))
        {
            Parse(text, g_live);
            if (!g_live.people.empty())
                g_liveSaved = text;
        }
        g_contract.active = g_contract.valid && g_contract.accepted && !g_mission.empty() && g_contract.mission == g_mission;
        if (g_contract.active)
        {
            Restart(g_contract);
            g_api->Log("playing the contract's mission %s", g_mission.c_str());
            if (V5() && g_contract.mode == "purist" && g_api->Difficulty() >= 0 && g_api->Difficulty() < 3)
                g_api->Log("a Purist contract below Professional (difficulty %d): it does not count for the streak",
                           g_api->Difficulty());
        }
    }

    void OnMissionEnd()
    {
        // Left before its end (back to the menus, the mission restarted): abandoned.
        if (V5() && g_contract.active && !g_contract.remembered)
            Remember("abandoned", "");
        g_instinctChosen = false;
        g_mission.clear();
        g_missionStart = 0;
        g_contract.active = false;
        TakeBriefingKey();
        TakeEndKey();
    }

    void OnFrame(float)
    {
        FollowPhotos();
        // The mission's scene may not be known yet when the game announces the mission.
        if (g_mission.empty() && g_api->InMission() && !CurrentMission().empty())
            OnMissionStart();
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
        // The automated test of the photos (settings.ini, test=8 photos): those missing, 8 s in
        // ("again": all of them; "takes": each also from four other sides, for collect_photos.py).
        if (!g_tested && g_settings.test.find("photos") != std::string::npos &&
            now - g_missionStart >= DWORD(std::atof(g_settings.test.c_str()) * 1000.f))
        {
            g_tested = true;
            TakePhotos(g_settings.test.find("again") != std::string::npos,
                       g_settings.test.find("takes") != std::string::npos);
        }
        if (!g_tested && g_settings.test.find("scenes") != std::string::npos &&
            now - g_missionStart >= DWORD(std::atof(g_settings.test.c_str()) * 1000.f))
        {
            g_tested = true;
            TakeScenes();
        }
        if (!g_contract.active)
        {
            if (g_instinctChosen) // the contract cleared or drawn for another mission
            {
                g_api->InstinctTargets(nullptr, -1);
                g_instinctChosen = false;
            }
            return;
        }

        // The targets still to kill, red in Instinct (and the mission's own targets no more); the
        // automated test (settings.ini, test=8 or test=8 kill) brings the first one before 47, or kills him.
        const int count = ActorCount();
        std::vector<void*> living;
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
                    living.push_back(a.handle);
                break;
            }
        g_api->InstinctTargets(living.data(), int(living.size()));
        g_instinctChosen = true;

        // What 47 wears, against what he wore when the mission began (read two seconds in, once
        // the level dressed him); a change counts after a second, a glance at nothing being none.
        RequiemSuit suit;
        const std::string wearing = g_api->HitmanSuit(&suit) ? suit.key : "";
        if (!g_contract.suitSeen)
        {
            if (now - g_missionStart > 2000)
            {
                g_contract.startSuit = wearing;
                g_contract.suitSeen = true;
            }
        }
        else if (wearing == g_contract.startSuit)
            g_contract.suitOff = 0;
        else if (!g_contract.suitOff)
            g_contract.suitOff = now;
        else if (now - g_contract.suitOff > 1000 && !g_contract.suitChanged)
        {
            g_contract.suitChanged = true;
            g_api->Log("47 changed clothes (\"%s\" to \"%s\")", g_contract.startSuit.c_str(), wearing.c_str());
        }

        // Spotted: the game's own count ("ghost failed") only moves for some things; being found
        // out and fought is not one of them. A guard or a policeman awake, his tension at the top,
        // who sees 47: that is 47 spotted, as the HUD's red meter says it.
        if (!g_contract.spotted)
            for (int i = 0; i < count; ++i)
            {
                const RequiemActor& a = g_actors[i];
                if ((a.kind != REQUIEM_GUARD && a.kind != REQUIEM_POLICE) || a.state != REQUIEM_AWAKE)
                    continue;
                if (g_api->ActorTension(a.handle) >= 0.99f && g_api->ActorSeesHitman(a.handle))
                {
                    g_contract.spotted = true;
                    g_api->Log("47 spotted by %s (alerted, seeing him)", a.label);
                    break;
                }
            }

        RequiemRating r;
        if (g_api->Rating(&r))
            for (auto& c : g_contract.complications)
                switch (c.what)
                {
                case Complication::SilentAssassin: c.broken = !r.silentAssassin; break;
                case Complication::OnlyTargets: c.broken = g_contract.strayKills > 0; break;
                case Complication::NoBodiesFound: c.broken = r.counts[REQUIEM_BODIES_FOUND] > 0; break;
                case Complication::NeverSpotted:
                    c.broken = g_contract.spotted || r.counts[REQUIEM_SPOTTED] > 0 || r.counts[REQUIEM_COVER_BLOWN] > 0;
                    break;
                case Complication::NoWitnesses: c.broken = r.counts[REQUIEM_WITNESSES] > 0; break;
                case Complication::NoPacifications: c.broken = g_contract.knockouts > 0; break;
                case Complication::NoDisguiseChange: c.broken = g_contract.suitChanged; break;
                case Complication::KillOrder: c.broken = g_contract.orderBroken; break;
                default: break;
                }
        g_contract.complete = std::all_of(g_contract.targets.begin(), g_contract.targets.end(),
                                          [](const TargetRule& t) { return t.status == Status::Done; });
        FollowRules();
        TakeBriefingKey();
        TakeEndKey();
        LeaveByExit();
    }

    void OnActorDied(const RequiemActor* actor)
    {
        if (!g_contract.active || !actor)
            return;
        RequiemDeath death;
        const bool known = g_api->ActorDeath(actor->handle, &death) != 0;
        bool target = false;
        for (size_t n = 0; n < g_contract.targets.size(); ++n)
        {
            TargetRule& t = g_contract.targets[n];
            if (t.path != actor->path)
                continue;
            target = true;
            if (t.status != Status::Pending)
                continue;
            // The kill order: someone listed above him still alive.
            for (size_t above = 0; above < n; ++above)
                if (g_contract.targets[above].status == Status::Pending && !g_contract.orderBroken)
                {
                    g_contract.orderBroken = true;
                    g_api->Log("%s died before %s: out of order", t.name.c_str(), g_contract.targets[above].name.c_str());
                }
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
            const bool wrongClothes = !t.anyDisguise && worn != t.disguise;
            const bool rightWay = t.anyMethod || Satisfies(t.method, method);
            t.status = !t.byOther && rightWay && !wrongClothes ? Status::Done : Status::Failed;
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

    // "No pacifications": anyone knocked out who is not one of the contract's targets.
    void OnActorKnockedOut(const RequiemActor* actor)
    {
        if (!g_contract.active || !actor)
            return;
        for (const TargetRule& t : g_contract.targets)
            if (t.path == actor->path)
                return;
        ++g_contract.knockouts;
        g_api->Log("%s knocked out, who is not a target", actor->path);
    }

    // ------------------------------------------------------------------ the menu tab

    constexpr uint32_t GOOD = REQUIEM_RGBA(117, 204, 128, 255);
    constexpr uint32_t WARNING = REQUIEM_RGBA(255, 158, 56, 255);
    constexpr uint32_t BAD = REQUIEM_RGBA(237, 84, 84, 255);

    void OnMenu()
    {
        g_api->MenuSection("Roulette");
        if (g_api->MenuButton("Open the roulette", 1))
            g_window.Open(true);
        g_api->MenuNote("Contracts are drawn, accepted or refused on the roulette's sheet, also opened by the "
                        "\"Roulette\" button of the game's main menu.");
        if (g_contract.valid)
        {
            g_api->MenuRow("Contract", (TitleOf(g_contract.mission, g_contract.title) + (g_contract.accepted ? "" : " (proposed)")).c_str());
            if (g_contract.active)
                g_api->MenuPill(g_contract.complete ? "DONE" : "LIVE", g_contract.complete ? GOOD : WARNING);
        }
        if (g_api->MenuCheckbox("Show the contract on the screen", &g_settings.hud))
            SaveSettings();
        g_api->MenuNote("Top right while its mission is played: each target, how and in what he must die, ticked "
                        "off as it happens. Instinct shows the contract's targets in red, not the mission's.");

        if (!CanPhotograph() || g_mission.empty())
            return;
        g_api->MenuSection("Photos");
        if (!g_shots.empty())
            g_api->MenuRow("Taking", (std::to_string(g_shotsTaken + g_shotsFailed) + " / " + std::to_string(g_shotsAsked)).c_str());
        else
        {
            if (g_api->MenuButton("Photograph the mission", 1))
                TakePhotos(false);
            if (g_api->MenuButton("Take them all again", 0))
                TakePhotos(true);
            if (g_shotsAsked)
                g_api->MenuRow("Last time", (std::to_string(g_shotsTaken) + " taken, " + std::to_string(g_shotsFailed) + " failed").c_str());
        }
        g_api->MenuNote("The faces of the people standing in the mission and the suits they wear, for the sheet. "
                        "The game stands still for a few seconds while they are taken.");
    }

    // ------------------------------------------------------------------ the HUD

    // The settings' language, else the game's (read on the game's thread: g_gameLanguage).
    std::string LanguageCode()
    {
        const std::string& l = g_settings.language != "game" ? g_settings.language : g_gameLanguage;
        return l == "fr" || l == "es" || l == "it" || l == "ru" ? l : "en";
    }

    int LanguageIndex()
    {
        const std::string language = LanguageCode();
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
        static const char* const names[5][8] = {
            {"SILENT ASSASSIN", "ONLY THE TARGETS", "NO BODIES FOUND", "NEVER SPOTTED", "NO WITNESSES",
             "NO PACIFICATIONS", "NO DISGUISE CHANGE", "KILL ORDER ENFORCED"},
            {"ASSASSIN SILENCIEUX", "CIBLES UNIQUEMENT", "AUCUN CORPS DÉCOUVERT", "JAMAIS REPÉRÉ", "AUCUN TÉMOIN",
             "AUCUNE NEUTRALISATION", "AUCUN CHANGEMENT DE TENUE", "ORDRE D'ÉLIMINATION IMPOSÉ"},
            {"ASESINO SILENCIOSO", "SOLO LOS OBJETIVOS", "NINGÚN CUERPO HALLADO", "NUNCA DETECTADO", "SIN TESTIGOS",
             "NINGUNA NEUTRALIZACIÓN", "SIN CAMBIAR DE DISFRAZ", "ORDEN DE ELIMINACIÓN IMPUESTO"},
            {"ASSASSINO SILENZIOSO", "SOLO GLI OBIETTIVI", "NESSUN CORPO SCOPERTO", "MAI SCOPERTO", "NESSUN TESTIMONE",
             "NESSUNA NEUTRALIZZAZIONE", "NESSUN CAMBIO DI TRAVESTIMENTO", "ORDINE DI ELIMINAZIONE IMPOSTO"},
            {"ТИХИЙ УБИЙЦА", "ТОЛЬКО ЦЕЛИ", "ТЕЛА НЕ НАЙДЕНЫ", "НЕ ЗАМЕЧЕН", "БЕЗ СВИДЕТЕЛЕЙ",
             "БЕЗ НЕЙТРАЛИЗАЦИЙ", "БЕЗ СМЕНЫ МАСКИРОВКИ", "СТРОГИЙ ПОРЯДОК УСТРАНЕНИЯ"}};
        const int i = int(c);
        return i >= 0 && i < int(Complication::Count) ? names[LanguageIndex()][i] : "?";
    }

    // 0 the title, 1 47's own suit, 2 contract complete, 3 contract failed, 4 an unknown cause,
    // 5 left to the player's choice.
    const char* Word(int which)
    {
        static const char* const names[5][6] = {
            {"CONTRACT", "47'S SUIT", "CONTRACT COMPLETE", "CONTRACT FAILED", "UNKNOWN", "YOUR CHOICE"},
            {"CONTRAT", "COSTUME DE 47", "CONTRAT REMPLI", "CONTRAT ÉCHOUÉ", "INCONNU", "AU CHOIX"},
            {"CONTRATO", "TRAJE DE 47", "CONTRATO CUMPLIDO", "CONTRATO FALLIDO", "DESCONOCIDO", "A ELEGIR"},
            {"CONTRATTO", "ABITO DI 47", "CONTRATTO COMPLETATO", "CONTRATTO FALLITO", "IGNOTO", "A SCELTA"},
            {"КОНТРАКТ", "КОСТЮМ 47", "КОНТРАКТ ВЫПОЛНЕН", "КОНТРАКТ ПРОВАЛЕН", "НЕИЗВЕСТНО", "НА ВЫБОР"}};
        return names[LanguageIndex()][std::clamp(which, 0, 5)];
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

    // Top right, under the compass, while the contract's mission is played: each target, how
    // and in what he must die, ticked off as it happens; then the complications.
    void TestStart();

    void OnHud(float seconds)
    {
        TestStart();
        static float shown = 0.f;
        const Contract& c = g_contract;
        const bool on = c.valid && c.active && g_api->HudShown();
        shown = std::clamp(shown + (on ? seconds : -seconds) / 0.3f, 0.f, 1.f);
        if (shown <= 0.f || !c.valid)
            return;
        if (!g_settings.hud)
            return;
        const float alpha = 1.f - (1.f - shown) * (1.f - shown); // ease out

        enum Icon { NONE, PENDING, DONE, FAILED };
        struct Line
        {
            std::string text;
            float size;
            uint32_t colour;
            Icon icon;
            float gap;       // space above
            std::string key; // a key drawn framed before the text
        };
        const uint32_t white = REQUIEM_RGBA(247, 245, 240, 255), muted = REQUIEM_RGBA(184, 181, 178, 255);
        const uint32_t green = REQUIEM_RGBA(77, 209, 115, 255), red = REQUIEM_RGBA(235, 41, 36, 255);
        const bool failed = std::any_of(c.targets.begin(), c.targets.end(),
                                        [](const TargetRule& t) { return t.status == Status::Failed; });
        std::vector<Line> lines;
        lines.push_back({failed ? Word(3) : c.complete ? Word(2) : Word(0), 15.f,
                         failed ? red : c.complete ? green : REQUIEM_RGBA(237, 84, 84, 255), NONE, 0.f});
        const bool ordered = std::any_of(c.complications.begin(), c.complications.end(),
                                         [](const ComplicationRule& x) { return x.what == Complication::KillOrder; });
        for (size_t n = 0; n < c.targets.size(); ++n)
        {
            const TargetRule& t = c.targets[n];
            const Icon icon = t.status == Status::Done ? DONE : t.status == Status::Failed ? FAILED : PENDING;
            lines.push_back({(ordered ? std::to_string(n + 1) + ". " : std::string()) + Upper(t.name), 17.f, white, icon, 7.f});
            const std::string wear = t.anyDisguise ? Word(5) : SuitText(t.disguise, t.disguiseTitle, t.disguiseLabel);
            lines.push_back({std::string(t.anyMethod ? Word(5) : MethodText(t.method)) + "  \xC2\xB7  " + wear, 14.f, muted, NONE, 1.f});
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
        if (g_endKey)
        {
            static const char* const keys[5] = {"SPACE", "ESPACE", "ESPACIO", "SPAZIO",
                                                "\xD0\x9F\xD0\xA0\xD0\x9E\xD0\x91\xD0\x95\xD0\x9B"};
            static const char* const ends[5] = {"END THE MISSION", "TERMINER LA MISSION", "TERMINAR LA MISI\xC3\x93N",
                                                "TERMINA LA MISSIONE", "\xD0\x97\xD0\x90\xD0\x92\xD0\x95\xD0\xA0\xD0\xA8\xD0\x98\xD0\xA2\xD0\xAC \xD0\x9C\xD0\x98\xD0\xA1\xD0\xA1\xD0\x98\xD0\xAE"};
            // In one of the level's exits, as the game's own way out: leave by it.
            static const char* const leaves[5] = {"LEAVE THE AREA", "QUITTER LA ZONE", "ABANDONAR LA ZONA",
                                                  "LASCIA LA ZONA", "\xD0\x9F\xD0\x9E\xD0\x9A\xD0\x98\xD0\x9D\xD0\xA3\xD0\xA2\xD0\xAC \xD0\x97\xD0\x9E\xD0\x9D\xD0\xA3"};
            lines.push_back({(g_atExit ? leaves : ends)[LanguageIndex()], 14.f, green, NONE, 11.f, keys[LanguageIndex()]});
        }

        const float u = g_api->UiScale();
        const float icon = 13.f * u, pad = 12.f * u, indent = icon + 8.f * u;
        float width = 0.f, height = pad;
        const float keyPad = 5.f * u, keyGap = 8.f * u;
        auto keyWidth = [&](const Line& l)
        { return l.key.empty() ? 0.f : g_api->TextWidth(l.key.c_str(), l.size * u, 0) + keyPad * 2.f + keyGap; };
        for (const Line& l : lines)
        {
            width = std::max(width, keyWidth(l) + g_api->TextWidth(l.text.c_str(), l.size * u, 0));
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
            float tx = x;
            if (!l.key.empty())
            {
                // The key in a frame, as the game shows its own.
                const float kw = keyWidth(l) - keyGap, ky0 = y - 2.f * u, ky1 = y + h * 1.1f;
                const uint32_t frame = WithAlpha(l.colour, alpha);
                g_api->DrawLine(tx, ky0, tx + kw, ky0, frame, 1.5f * u);
                g_api->DrawLine(tx, ky1, tx + kw, ky1, frame, 1.5f * u);
                g_api->DrawLine(tx, ky0, tx, ky1, frame, 1.5f * u);
                g_api->DrawLine(tx + kw, ky0, tx + kw, ky1, frame, 1.5f * u);
                g_api->DrawString(tx + keyPad, y, l.key.c_str(), h, WithAlpha(white, alpha), 0);
                tx += kw + keyGap;
            }
            g_api->DrawString(tx + u, y + u, l.text.c_str(), h, REQUIEM_RGBA(0, 0, 0, int(150 * alpha)), 0);
            g_api->DrawString(tx, y, l.text.c_str(), h, WithAlpha(l.colour, alpha), 0);
            y += h * 1.15f;
        }
    }

    // ------------------------------------------------------------------ the sheet
    //
    // The page (ui\roulette.js) receives the whole state as JSON (SheetState) and sends back its
    // intents (SheetMessage): draw, accept, refuse, reroll, import, setting, close.

    // What the mod writes on the sheet itself; the page has its own texts (ui\texts.js).
    // 0 to 4 the families, 5 the briefing, 6 and 7 a refused code.
    const char* SheetText(int which)
    {
        static const char* const texts[5][8] = {
            {"Accidents", "Poisons", "Firearms", "Explosives", "Close combat", "At the briefing", "Invalid code.",
             "This code names a mission or someone RouletteBM does not know."},
            {"Accidents", "Poisons", "Armes à feu", "Explosifs", "Corps à corps", "Au briefing", "Code invalide.",
             "Ce code nomme une mission ou une personne que RouletteBM ne connaît pas."},
            {"Accidentes", "Venenos", "Armas de fuego", "Explosivos", "Cuerpo a cuerpo", "En el briefing",
             "Código no válido.", "Este código nombra una misión o a alguien que RouletteBM no conoce."},
            {"Incidenti", "Veleni", "Armi da fuoco", "Esplosivi", "Corpo a corpo", "Al briefing", "Codice non valido.",
             "Questo codice indica una missione o qualcuno che RouletteBM non conosce."},
            {"Несчастные случаи", "Яды", "Огнестрельное оружие", "Взрывчатка", "Ближний бой", "На брифинге",
             "Неверный код.", "Этот код указывает на миссию или человека, которых RouletteBM не знает."}};
        return texts[LanguageIndex()][std::clamp(which, 0, 7)];
    }

    const char* ComplicationDetail(Complication c)
    {
        static const char* const texts[5][8] = {
            {"End the mission with the Silent Assassin rating.", "Kill no one but the targets.",
             "No body may be found.", "Never be spotted.", "Leave no witness.",
             "Don't subdue anyone but the targets.", "Keep your starting outfit.",
             "Eliminate the targets in the order shown on the sheet."},
            {"Terminer la mission avec le classement Assassin silencieux.", "Ne tuer personne d'autre que les cibles.",
             "Aucun corps ne doit être découvert.", "Ne jamais être repéré.", "Ne laisser aucun témoin.",
             "Ne neutralisez personne d'autre que les cibles.", "Vous gardez votre tenue de départ.",
             "Éliminez les cibles dans l'ordre de la fiche."},
            {"Terminar la misión con la clasificación Asesino silencioso.", "No matar a nadie más que a los objetivos.",
             "No debe hallarse ningún cuerpo.", "No ser detectado nunca.", "No dejar testigos.",
             "No neutralices a nadie salvo a los objetivos.", "Mantén tu ropa inicial.",
             "Elimina a los objetivos en el orden de la ficha."},
            {"Finire la missione con la valutazione Assassino silenzioso.", "Non uccidere nessuno oltre ai bersagli.",
             "Nessun corpo deve essere scoperto.", "Non essere mai scoperto.", "Non lasciare testimoni.",
             "Non neutralizzare nessuno oltre ai bersagli.", "Tieni il travestimento iniziale.",
             "Elimina i bersagli nell'ordine della scheda."},
            {"Завершить миссию с рейтингом «Тихий убийца».", "Не убивать никого, кроме целей.",
             "Ни одно тело не должно быть найдено.", "Никогда не попадаться на глаза.", "Не оставлять свидетелей.",
             "Не обезвреживайте никого, кроме целей.", "Оставайтесь в начальной одежде.",
             "Устраните цели в порядке, указанном в карточке."}};
        const int i = int(c);
        return i >= 0 && i < int(Complication::Count) ? texts[LanguageIndex()][i] : "";
    }

    // "FUSIL D'ASSAUT" gives "Fusil d'assaut": the HUD's capitals, back to a sentence's case.
    std::string Sentence(std::string s)
    {
        bool first = true;
        for (size_t i = 0; i < s.size(); ++i)
        {
            unsigned char& a = reinterpret_cast<unsigned char&>(s[i]);
            const bool keep = first;
            first = false;
            if (a >= 'A' && a <= 'Z')
            {
                if (!keep)
                    a = static_cast<unsigned char>(a - 'A' + 'a');
            }
            else if (a >= 0xC0 && i + 1 < s.size())
            {
                unsigned char& b = reinterpret_cast<unsigned char&>(s[i + 1]);
                if (!keep)
                {
                    if (a == 0xC3 && b >= 0x80 && b <= 0x9E && b != 0x97)
                        b = static_cast<unsigned char>(b + 0x20); // À..Þ -> à..þ
                    else if (a == 0xD0 && b >= 0x90 && b <= 0x9F)
                        b = static_cast<unsigned char>(b + 0x20); // А..П -> а..п
                    else if (a == 0xD0 && b >= 0xA0 && b <= 0xAF)
                    {
                        a = 0xD1;
                        b = static_cast<unsigned char>(b - 0x20); // Р..Я -> р..я
                    }
                    else if (a == 0xD0 && b == 0x81)
                    {
                        a = 0xD1;
                        b = 0x91; // Ё -> ё
                    }
                }
                ++i;
            }
        }
        return s;
    }

    std::string Json(const std::string& s)
    {
        std::string out = "\"";
        for (const char ch : s)
        {
            const unsigned char u = static_cast<unsigned char>(ch);
            if (ch == '"' || ch == '\\')
                out += '\\', out += ch;
            else if (ch == '\n')
                out += "\\n";
            else if (u < 0x20)
            {
                char hex[8];
                sprintf_s(hex, "\\u%04x", u);
                out += hex;
            }
            else
                out += ch;
        }
        return out + "\"";
    }

    const char* Bool(bool b) { return b ? "true" : "false"; }

    int MissionNumber(const std::string& id)
    {
        return id.size() >= 2 ? std::atoi(id.c_str() + 1) : 0;
    }

    bool Failed(const Contract& c)
    {
        return std::any_of(c.targets.begin(), c.targets.end(), [](const TargetRule& t) { return t.status == Status::Failed; });
    }

    const char* SheetStatus()
    {
        const Contract& c = g_contract;
        if (!c.valid)
            return "none";
        if (!c.accepted)
            return "proposed";
        if (!c.active)
            return "accepted";
        if (Failed(c))
            return "failed";
        return c.complete ? "done" : "live";
    }

    std::string MethodJson(Method m)
    {
        const int family = FamilyOf(m);
        return "{\"key\":" + Json(MethodKey(m)) + ",\"label\":" + Json(Sentence(MethodText(m))) +
               ",\"family\":" + Json(SheetText(family)) + ",\"familyKey\":" + Json(FAMILY_KEYS[family]) +
               ",\"photo\":" + Json(PhotoUrl(WeaponPhoto(m))) + "}";
    }

    std::string OwnSuitJson()
    {
        return "{\"name\":" + Json(Sentence(Word(1))) + ",\"suit\":true,\"photo\":" + Json(PhotoUrl(OWN_SUIT_PHOTO)) + "}";
    }

    std::string DisguiseName(const DisguiseData& d)
    {
        return !d.title.empty() ? d.title : !d.label.empty() ? d.label : d.key;
    }

    // ------------------------------------------------------------------ the rules imposed on the game
    //
    // Requiem's version 5: an accepted contract binds the game too. Its mission starts when it is
    // accepted (Accept), 47's suitcase holds its weapons and only them, Purist allows no save, the
    // briefing's and the map's objectives are its targets and its complications, and a rule broken
    // for good fails the mission on the game's own screen. A contract proposed, refused or gone
    // gives all of it back to the game.

    // 47's own items that bring a method (the game's item types), put in his suitcase.
    std::vector<int> ItemTypes(Method m)
    {
        switch (m)
        {
        case Method::FiberWire: return {38};
        case Method::Silverballer:
        case Method::Pistol: return {2};
        case Method::Smg: return {5};
        case Method::Shotgun: return {7};
        case Method::AssaultRifle: return {6};
        case Method::Sniper: return {4};
        case Method::Poison: return {52, 54};  // the syringes
        case Method::Explosive: return {8, 9}; // the remote bomb and its detonator
        default: return {};                    // an accident, a melee weapon: found on the spot
        }
    }

    // A target as an objective of the map: "Manuel Delgado - Fiber wire, 47's suit".
    std::string ObjectiveText(const TargetRule& t)
    {
        const std::string how = t.anyMethod ? Word(5) : MethodText(t.method);
        const std::string wear = t.anyDisguise ? Word(5) : SuitText(t.disguise, t.disguiseTitle, t.disguiseLabel);
        return t.name + " - " + Sentence(how) + ", " + Sentence(wear);
    }

    std::string g_objectivesSent; // what the game was last given

    // The objectives: the targets, then the complications, the rest of the rows hidden; given
    // again only when they change (force: every time).
    void Objectives(bool force)
    {
        if (!V5())
            return;
        const Contract& c = g_contract;
        if (!c.valid || !c.accepted)
        {
            if (force || !g_objectivesSent.empty())
                g_api->SetObjective(nullptr, 0, nullptr, REQUIEM_OBJECTIVE_GAME);
            g_objectivesSent.clear();
            return;
        }
        std::vector<std::pair<std::string, int>> rows;
        for (const TargetRule& t : c.targets)
            rows.push_back({ObjectiveText(t), t.status == Status::Done ? REQUIEM_OBJECTIVE_DONE : REQUIEM_OBJECTIVE_OPEN});
        for (const ComplicationRule& x : c.complications)
            rows.push_back({Sentence(ComplicationText(x.what)),
                            c.complete && !x.broken ? REQUIEM_OBJECTIVE_DONE : REQUIEM_OBJECTIVE_OPEN});
        std::string sent = c.mission;
        for (const auto& row : rows)
            sent += "|" + row.first + char('1' + row.second);
        if (!force && sent == g_objectivesSent)
            return;
        g_objectivesSent = sent;
        for (int n = 1; n <= 6; ++n)
        {
            const bool row = n <= int(rows.size());
            g_api->SetObjective(c.mission.c_str(), n, row ? rows[n - 1].first.c_str() : "",
                                row ? rows[n - 1].second : REQUIEM_OBJECTIVE_HIDDEN);
        }
    }

    void Impose()
    {
        if (!V5())
            return;
        const Contract& c = g_contract;
        const bool on = c.valid && c.accepted;
        // A method left to the player leaves him his weapons too.
        bool loadout = on && g_settings.imposeLoadout;
        std::vector<int> types;
        for (const TargetRule& t : c.targets)
        {
            loadout = loadout && !t.anyMethod;
            for (const int type : ItemTypes(t.method))
                if (std::find(types.begin(), types.end(), type) == types.end())
                    types.push_back(type);
        }
        g_api->SetLoadout(types.data(), loadout ? int(types.size()) : -1);
        // The Silverballer comes with its best silencer and nothing else.
        constexpr int SILVERBALLER = 2;
        const bool silverballer = loadout && std::find(types.begin(), types.end(), SILVERBALLER) != types.end();
        g_api->SetUpgrades(SILVERBALLER, silverballer ? 1ull << REQUIEM_UPGRADE_SILENCER2 : REQUIEM_UPGRADES_PLAYER);
        const bool purist = on && c.mode == "purist";
        g_api->SetSaveLimit(purist ? 0 : REQUIEM_SAVES_GAME);
        // A contract is played once, from its start: no restart, no loading, no saving from the
        // pause menu (Requiem 7, from the mission it starts).
        if (g_api->version >= 7 && g_api->SetPauseMenu)
            g_api->SetPauseMenu(on ? REQUIEM_PAUSE_RESTART | REQUIEM_PAUSE_LOAD | REQUIEM_PAUSE_SAVE : 0);
        Objectives(true);
        std::string items;
        for (const int type : types)
            items += " " + std::to_string(type);
        g_api->Log("rules: suitcase %s, saves %s", loadout ? ("imposed:" + items).c_str() : "free", purist ? "none" : "the game's");
    }

    // What broke the contract: its targets not killed as asked, its complications not held. For
    // good: those nothing can mend (Silent Assassin and "no witnesses" can: a witness dealt with,
    // a tape taken).
    std::string BreakReason(const Contract& c, bool forGood)
    {
        std::string reason;
        for (const TargetRule& t : c.targets)
            if (t.status == Status::Failed)
            {
                // What went wrong, asked -> done: "Manuel Delgado (Poison -> Unknown)". Plain signs: the
                // game's font, which shows this reason, has neither an arrow nor a middle dot.
                std::string what;
                if (t.byOther || !(t.anyMethod || Satisfies(t.method, t.usedMethod)))
                    what = Sentence(t.anyMethod ? Word(5) : MethodText(t.method)) + " -> " +
                           Sentence(t.usedMethod >= 0 && !t.byOther ? MethodText(Method(t.usedMethod)) : Word(4));
                if (!t.anyDisguise && t.usedDisguiseKey != t.disguise)
                    what += (what.empty() ? "" : " / ") +
                            Sentence(SuitText(t.disguise, t.disguiseTitle, t.disguiseLabel)) + " -> " +
                            Sentence(SuitText(t.usedDisguiseKey, t.usedDisguise, ""));
                reason += (reason.empty() ? "" : ", ") + t.name + (what.empty() ? "" : " (" + what + ")");
            }
        for (const auto& x : c.complications)
            if (x.broken && !(forGood && (x.what == Complication::SilentAssassin || x.what == Complication::NoWitnesses)))
                reason += (reason.empty() ? "" : ", ") + Sentence(ComplicationText(x.what));
        return reason;
    }

    // Every frame of the contract's mission: the objectives ticked off, and the mission failed a
    // moment after a rule broke for good ("Contract failed: Manuel Delgado" under the game's
    // "Mission failed").
    void FollowRules()
    {
        if (!V5())
            return;
        Objectives(false);
        Contract& c = g_contract;
        const std::string reason = BreakReason(c, true);
        if (!g_settings.failOnBreak || c.failSent || reason.empty())
            return;
        const DWORD now = GetTickCount();
        if (!c.brokenAt)
            c.brokenAt = now;
        if (now - c.brokenAt < 1500)
            return;
        const std::string text = Sentence(Word(3)) + (LanguageIndex() == 1 ? " : " : ": ") + reason;
        if (g_api->FailMission(text.c_str()))
        {
            c.failSent = true;
            g_api->Log("mission failed: %s", reason.c_str());
        }
    }

    // B, the game's briefing page in a mission: the roulette's sheet instead while the contract's
    // mission is played, since the game's page knows nothing of the contract; the sheet shows where
    // it stands. Given back to the game as soon as that mission ends.
    constexpr int BRIEFING_KEY = 'B';
    bool g_briefingKey = false;

    void TakeBriefingKey()
    {
        if (!V5())
            return;
        const bool want = g_contract.active;
        if (want == g_briefingKey)
            return;
        if (g_api->ReserveKey(BRIEFING_KEY, want ? 1 : 0) || !want)
        {
            g_briefingKey = want;
            g_window.SetCloseKey(want ? BRIEFING_KEY : 0);
            g_api->Log("B %s", want ? "opens the roulette's sheet" : "given back to the game");
        }
    }

    // Space, once the contract is complete: the mission ends as won (version 8). The level's exit
    // only opens once the mission's own targets are dead, and the contract's are often others:
    // without it the player had to finish through Requiem's menu. Space (Julien's choice, it
    // was End) is the game's own key too: it is taken only from then on.
    constexpr int END_KEY = VK_SPACE;

    bool EndOffered()
    {
        const Contract& c = g_contract;
        return g_api->version >= 8 && g_api->CompleteMission && c.active && c.complete && !c.failSent && !c.endAsked &&
               !c.remembered && g_api->InMission();
    }

    void TakeEndKey()
    {
        const bool want = EndOffered();
        if (want == g_endKey)
            return;
        if (g_api->ReserveKey(END_KEY, want ? 1 : 0) || !want)
        {
            g_endKey = want;
            g_api->Log("Space %s", want ? "ends the mission (contract complete)" : "given back to the game");
        }
    }

    // The level's own exit, once the contract is complete: it stays shut while the level's own
    // targets live (Julien could not leave "A New Life" by its gate). Standing in one of its
    // exits (the level's own trigger box, as Requiem reads it), the HUD says Space leaves by it,
    // as the game's way out would. Also: a contract complete is ended in the main menu once its
    // statistics are read, never through the newspaper and the saving of the profile (Julien).
    void LeaveByExit()
    {
        const bool v8 = g_api->version >= 8;
        const int at = EndOffered() && v8 && g_api->HitmanAtExit ? g_api->HitmanAtExit() : 0;
        if (at != g_atExit)
        {
            g_atExit = at;
            g_api->Log(at ? "47 in the level's exit %d: Space leaves by it" : "47 out of the level's exits", at);
        }
        const Contract& c = g_contract;
        if (!g_menuAsked && v8 && g_api->MainMenuAfterMission && c.active && c.complete && !c.failSent &&
            g_api->InMission() && g_api->MainMenuAfterMission(1))
            g_menuAsked = true;
    }

    void OnKeyPressed(int vk)
    {
        if (vk == END_KEY && g_endKey && EndOffered() && g_api->CompleteMission())
        {
            g_contract.endAsked = true;
            g_api->Log("Space pressed%s: the mission completed for the contract", g_atExit ? " in the level's exit" : "");
            TakeEndKey();
            return;
        }
        // B only opens: the sheet closes itself on B (SetCloseKey), and gives the game the front
        // back with B still down, which the game reads as a new press: not within half a second.
        if (vk == BRIEFING_KEY && g_briefingKey && !g_window.IsOpen() && g_window.SinceClosed() > 500)
            g_window.Open(true);
    }

    // The automated test of a contract's start (settings.ini, test=15 start M01): in the game's
    // menus, 15 s after the mod loaded (the profile is loaded by then), a contract drawn for that
    // mission and accepted, which starts it.
    DWORD g_loadedAt = 0;
    bool g_startTested = false;

    void TestStart()
    {
        const size_t at = g_settings.test.find("start");
        if (g_startTested || at == std::string::npos || !g_mission.empty() || g_api->InMission() ||
            GetTickCount() - g_loadedAt < DWORD(std::atof(g_settings.test.c_str()) * 1000.f))
            return;
        g_startTested = true;
        std::istringstream words(g_settings.test.substr(at + 5));
        std::string id;
        words >> id;
        // "start M11 silverballer": a contract where the Silverballer is asked for.
        const bool silverballer = g_settings.test.find("silverballer") != std::string::npos;
        for (int i = 0; i < 3000; ++i)
        {
            g_contract = Contract{};
            if (Draw() && (id.empty() || g_contract.mission == id) &&
                (!silverballer || std::any_of(g_contract.targets.begin(), g_contract.targets.end(), [](const TargetRule& t)
                                              { return !t.anyMethod && t.method == Method::Silverballer; })))
                break;
        }
        g_api->Log("test: contract drawn for %s, accepted", g_contract.mission.c_str());
        Accept();
    }

    // ------------------------------------------------------------------ the history
    //
    // Each contract played to its end (history.txt): when, which mission, the mode, the
    // difficulty, success, failed or abandoned, and why. The Purist streak counts its contracts
    // fulfilled in a row on Professional.

    struct Played
    {
        std::string date;      // "2026-12-07 21:40", local time
        std::string mission, mode, result, reason;
        int difficulty = -1;
    };
    std::vector<Played> g_history;
    int g_streak = 0, g_bestStreak = 0;

    void Streaks()
    {
        g_streak = g_bestStreak = 0;
        for (const Played& p : g_history)
        {
            if (p.mode != "purist")
                continue;
            g_streak = p.result == "success" && p.difficulty == 3 ? g_streak + 1 : 0;
            g_bestStreak = std::max(g_bestStreak, g_streak);
        }
    }

    void LoadHistory()
    {
        std::string text;
        if (!ReadText(g_folder + L"\\history.txt", text))
            return;
        std::istringstream in(text);
        std::string line;
        while (std::getline(in, line))
        {
            if (!line.empty() && line.back() == '\r')
                line.pop_back();
            const auto f = Split(line, '\t');
            if (f.size() < 5)
                continue;
            Played p;
            p.date = f[0];
            p.mission = f[1];
            p.mode = f[2];
            p.difficulty = std::atoi(f[3].c_str());
            p.result = f[4];
            p.reason = f.size() > 5 ? f[5] : "";
            g_history.push_back(p);
        }
        Streaks();
    }

    void Remember(const char* result, const std::string& reason)
    {
        Contract& c = g_contract;
        if (c.remembered)
            return;
        c.remembered = true;
        SYSTEMTIME now{};
        GetLocalTime(&now);
        char date[32];
        sprintf_s(date, "%04u-%02u-%02u %02u:%02u", now.wYear, now.wMonth, now.wDay, now.wHour, now.wMinute);
        Played p;
        p.date = date;
        p.mission = c.mission;
        p.mode = c.mode;
        p.difficulty = g_api->Difficulty();
        p.result = result;
        p.reason = reason;
        std::replace(p.reason.begin(), p.reason.end(), '\t', ' ');
        std::replace(p.reason.begin(), p.reason.end(), '\n', ' ');
        g_history.push_back(p);
        std::ofstream out(g_folder + L"\\history.txt", std::ios::binary | std::ios::app);
        out << p.date << '\t' << p.mission << '\t' << p.mode << '\t' << p.difficulty << '\t' << p.result << '\t' << p.reason << '\n';
        Streaks();
        g_api->Log("contract %s: %s%s%s (Purist streak %d)", c.mission.c_str(), result, reason.empty() ? "" : ", ",
                   reason.c_str(), g_streak);
    }

    // The mission ended (version 5): the exit reached, or failed.
    void OnMissionOutcome(int completed, const char* reason)
    {
        Contract& c = g_contract;
        if (!c.active)
            return;
        if (!completed)
        {
            Remember("failed", c.failSent ? BreakReason(c, false) : reason ? reason : "");
            return;
        }
        // Silent Assassin, judged now that the mission is over.
        RequiemRating r;
        if (g_api->Rating(&r))
            for (auto& x : c.complications)
                if (x.what == Complication::SilentAssassin)
                    x.broken = !r.silentAssassin;
        std::string why = BreakReason(c, false);
        for (const TargetRule& t : c.targets)
            if (t.status == Status::Pending)
                why += (why.empty() ? "" : " \xC2\xB7 ") + t.name;
        Remember(why.empty() ? "success" : "failed", why);
    }

    // ------------------------------------------------------------------ the contract code
    //
    // "RBM1-M01-a-03-<target>.<target>": the mission, the mode (a, p, f), the complications (x for
    // none), then each target as a hash of the level's name of the person, its method (a to k,
    // z any) and its clothes (0 47's suit, 9 any, else a hash of their key). Hashes, so that two
    // PCs which recorded the mission in a different order still agree.

    std::string Hash(const std::string& s)
    {
        uint32_t h = 2166136261u;
        for (const char ch : s)
            h = (h ^ static_cast<unsigned char>(ch)) * 16777619u;
        std::string out(7, '0');
        for (int i = 6; i >= 0; --i, h /= 36)
            out[i] = "0123456789abcdefghijklmnopqrstuvwxyz"[h % 36];
        return out;
    }

    std::string EncodeCode(const Contract& c)
    {
        if (!c.valid)
            return {};
        std::string code = "RBM1-" + c.mission + "-" + (c.mode == "purist" ? "p" : c.mode == "freestyle" ? "f" : "a") + "-";
        if (c.complications.empty())
            code += "x";
        for (const auto& x : c.complications)
            code += char('0' + int(x.what));
        code += "-";
        for (size_t i = 0; i < c.targets.size(); ++i)
        {
            const TargetRule& t = c.targets[i];
            code += (i ? "." : "") + Hash(t.path);
            code += t.anyMethod ? 'z' : char('a' + int(t.method));
            code += t.anyDisguise ? "9" : t.disguise.empty() ? "0" : Hash(t.disguise);
        }
        return code;
    }

    void Import(std::string code)
    {
        code.erase(std::remove_if(code.begin(), code.end(), [](char ch) { return ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n'; }),
                   code.end());
        std::transform(code.begin(), code.end(), code.begin(), [](char ch) { return char(std::tolower(static_cast<unsigned char>(ch))); });
        const auto parts = Split(code, '-');
        g_codeError = SheetText(6);
        if (parts.size() != 5 || parts[0] != "rbm1" || parts[1].size() != 3 || parts[2].size() != 1)
            return;
        std::string mission = parts[1];
        mission[0] = 'M';
        MissionData m;
        if (!Load(mission, m))
        {
            g_codeError = SheetText(7);
            return;
        }
        Contract c;
        c.valid = true;
        c.mission = mission;
        c.mode = parts[2] == "p" ? "purist" : parts[2] == "f" ? "freestyle" : "assassin";
        if (parts[3] != "x")
            for (const char ch : parts[3])
            {
                if (ch < '0' || ch >= char('0' + int(Complication::Count)))
                    return;
                c.complications.push_back({Complication(ch - '0')});
            }
        for (const std::string& t : Split(parts[4], '.'))
        {
            if (t.size() != 9 && t.size() != 15)
                return;
            TargetRule rule;
            const auto person = std::find_if(m.people.begin(), m.people.end(), [&](const PersonData& p) { return Hash(p.path) == t.substr(0, 7); });
            if (person == m.people.end())
            {
                g_codeError = SheetText(7);
                return;
            }
            rule.path = person->path;
            const char method = t[7];
            rule.anyMethod = method == 'z';
            if (!rule.anyMethod)
            {
                if (method < 'a' || method >= char('a' + int(Method::Count)))
                    return;
                rule.method = Method(method - 'a');
            }
            const std::string clothes = t.substr(8);
            rule.anyDisguise = clothes == "9";
            if (clothes.size() == 7)
            {
                const auto d = std::find_if(m.disguises.begin(), m.disguises.end(), [&](const DisguiseData& x) { return Hash(x.key) == clothes; });
                if (d == m.disguises.end())
                {
                    g_codeError = SheetText(7);
                    return;
                }
                rule.disguise = d->key;
            }
            else if (clothes != "0" && clothes != "9")
                return;
            c.targets.push_back(rule);
        }
        if (c.targets.empty())
            return;
        Label(c);
        if (!g_mission.empty() && g_mission == mission)
            Relabel(c, g_live);
        g_contract = c;
        ++g_draws;
        g_codeError.clear();
        SaveContract();
        Impose();
        g_api->Log("contract loaded from a code for %s (%u targets)", mission.c_str(), unsigned(c.targets.size()));
    }

    // ------------------------------------------------------------------ difficulty

    struct Weight
    {
        float value;
        std::string text, target;
    };

    // An estimate: each target, its method and its clothes, then the complications.
    std::string DifficultyJson(const Contract& c)
    {
        static const float methodWeights[] = {1.5f, 0.5f, 0.5f, 0.8f, 0.8f, 0.8f, 1.0f, 1.5f, 1.5f, 2.0f, 1.5f};
        static const float complicationWeights[] = {3.f, 1.f, 1.f, 2.f, 1.5f, 1.5f, 2.f, 1.5f};
        float total = 0.f;
        std::vector<Weight> weights;
        for (const TargetRule& t : c.targets)
        {
            total += 1.f;
            if (!t.anyMethod)
                weights.push_back({methodWeights[int(t.method)], Sentence(MethodText(t.method)), t.name});
            if (!t.anyDisguise)
                weights.push_back({t.disguise.empty() ? 1.5f : 1.f,
                                   t.disguise.empty() ? Sentence(Word(1)) : !t.disguiseTitle.empty() ? t.disguiseTitle : t.disguiseLabel,
                                   t.name});
        }
        for (const auto& x : c.complications)
            weights.push_back({complicationWeights[int(x.what)], Sentence(ComplicationText(x.what)), ""});
        for (const Weight& w : weights)
            total += w.value;
        const int score = std::clamp(int(std::lround(total * 0.75f)), 1, 10);
        std::stable_sort(weights.begin(), weights.end(), [](const Weight& a, const Weight& b) { return a.value > b.value; });
        std::string factors;
        for (size_t i = 0; i < weights.size() && i < 3; ++i)
            factors += std::string(i ? "," : "") + "{\"text\":" + Json(weights[i].text) + ",\"target\":" + Json(weights[i].target) + "}";
        return "{\"score\":" + std::to_string(score) + ",\"factors\":[" + factors + "]}";
    }

    // ------------------------------------------------------------------ the state

    std::string SheetState(bool open)
    {
        const Contract& c = g_contract;
        const Settings& s = g_settings;
        const std::vector<MissionInfo> missions = Missions();
        std::string j = "{\"open\":" + std::string(Bool(open));
        j += ",\"language\":" + Json(LanguageCode());
        j += ",\"status\":" + Json(SheetStatus());
        j += ",\"inMission\":" + std::string(Bool(!g_mission.empty()));
        j += ",\"drawable\":" + std::string(Bool(!DrawableMissions().empty()));

        j += ",\"missions\":[";
        for (size_t i = 0; i < missions.size(); ++i)
            j += std::string(i ? "," : "") + "{\"id\":" + Json(missions[i].id) + ",\"title\":" + Json(missions[i].title) +
                 ",\"number\":" + std::to_string(MissionNumber(missions[i].id)) +
                 ",\"image\":" + Json(SceneUrl(missions[i].id)) +
                 ",\"active\":" + Bool(!s.missionsOff.count(missions[i].id)) + "}";
        j += "]";

        std::string current;
        for (const MissionInfo& m : missions)
            if (m.id == g_mission)
                current = m.title;
        j += ",\"current\":" + (g_mission.empty() ? std::string("null") : "{\"title\":" + Json(current.empty() ? g_mission : current) + "}");

        j += ",\"mission\":" + (c.valid ? "{\"id\":" + Json(c.mission) + ",\"title\":" + Json(TitleOf(c.mission, c.title)) + ",\"number\":" +
                                              std::to_string(MissionNumber(c.mission)) + ",\"image\":" + Json(SceneUrl(c.mission)) + "}"
                                        : std::string("null"));
        j += ",\"contractMode\":" + (c.valid ? Json(c.mode) : std::string("null"));
        j += ",\"draw\":" + std::to_string(g_draws);

        // What the contract's mission holds: as seen now if it is being played.
        MissionData known;
        if (c.valid)
            Load(c.mission, known);
        if (c.valid && g_live.id == c.mission && !g_live.people.empty())
            known.people = g_live.people;

        // The targets, as asked and as they died.
        j += ",\"targets\":[";
        for (size_t i = 0; i < c.targets.size(); ++i)
        {
            const TargetRule& t = c.targets[i];
            bool fromGame = false;
            for (const PersonData& p : known.people)
                if (p.path == t.path)
                    fromGame = p.fromGame;
            std::string detail;
            if (t.status == Status::Failed)
                detail = "\xE2\x86\x92 " + Sentence(t.usedMethod >= 0 ? MethodText(Method(t.usedMethod)) : Word(4)) +
                         " \xC2\xB7 " + Sentence(SuitText(t.usedDisguiseKey, t.usedDisguise, ""));
            const std::string status = t.status == Status::Done ? "done" : t.status == Status::Failed ? "failed" : "pending";
            std::string disguise = "null";
            if (!t.anyDisguise)
                disguise = t.disguise.empty() ? OwnSuitJson()
                                              : "{\"name\":" + Json(!t.disguiseTitle.empty() ? t.disguiseTitle : t.disguiseLabel) +
                                                    ",\"suit\":false,\"photo\":" + Json(PhotoUrl(SuitPhoto(c.mission, t.disguise))) + "}";
            const bool ordered = std::any_of(c.complications.begin(), c.complications.end(),
                                             [](const ComplicationRule& x) { return x.what == Complication::KillOrder; });
            j += std::string(i ? "," : "") + "{\"name\":" + Json((ordered ? std::to_string(i + 1) + ". " : std::string()) + t.name) +
                 ",\"fromGame\":" + Bool(fromGame) +
                 ",\"photo\":" + Json(PhotoUrl(PersonPhoto(c.mission, t.path))) +
                 ",\"status\":" + Json(status) + ",\"detail\":" + Json(detail) +
                 ",\"method\":" + (t.anyMethod ? std::string("null") : MethodJson(t.method)) + ",\"disguise\":" + disguise + "}";
        }
        j += "]";

        j += ",\"complications\":[";
        for (size_t i = 0; i < c.complications.size(); ++i)
        {
            const ComplicationRule& x = c.complications[i];
            const std::string status = !c.active ? "live" : x.broken ? "failed" : "done";
            j += std::string(i ? "," : "") + "{\"key\":" + Json(ComplicationKey(x.what)) + ",\"title\":" +
                 Json(Sentence(ComplicationText(x.what))) + ",\"detail\":" + Json(ComplicationDetail(x.what)) +
                 ",\"status\":" + Json(status) + "}";
        }
        j += "]";

        // What rolls on the sheet: the methods of the mode, the mission's clothes.
        j += ",\"catalogue\":{\"methods\":[";
        const std::vector<Method> methods = AllowedMethods(c.valid ? c.mode : s.mode);
        for (size_t i = 0; i < methods.size(); ++i)
            j += std::string(i ? "," : "") + MethodJson(methods[i]);
        // The other modes: always 47's suit, and nothing else rolls.
        const bool freeClothes = (c.valid ? c.mode : s.mode) == "freestyle";
        std::string suits = !freeClothes || s.allowSuit ? OwnSuitJson() : "";
        if (freeClothes)
            for (const DisguiseData& d : known.disguises)
                suits += std::string(suits.empty() ? "" : ",") + "{\"name\":" + Json(DisguiseName(d)) +
                         ",\"suit\":false,\"photo\":" +
                         Json(PhotoUrl(SuitPhoto(c.valid ? c.mission : g_mission, d.key))) + "}";
        j += "],\"disguises\":[" + suits + "]}";

        // What to bring at the briefing.
        j += ",\"preparation\":[";
        std::set<int> brought;
        for (const TargetRule& t : c.targets)
        {
            if (t.anyMethod || !Gear(t.method) || !brought.insert(int(t.method)).second)
                continue;
            const char* icon = t.method == Method::Poison ? "poison" : t.method == Method::Explosive ? "explosive" : "weapon";
            j += std::string(brought.size() > 1 ? "," : "") + "{\"title\":" + Json(SheetText(5)) + ",\"name\":" +
                 Json(Sentence(MethodText(t.method))) + ",\"icon\":" + Json(icon) + "}";
        }
        j += "]";

        j += ",\"difficulty\":" + (c.valid ? DifficultyJson(c) : std::string("null"));
        j += ",\"rerollable\":" + std::string(Bool(c.valid && !c.active));
        j += ",\"code\":" + Json(EncodeCode(c));
        j += ",\"codeError\":" + Json(g_codeError);

        // Broken: a target not killed as asked, or a complication not held.
        const std::string reason = c.active ? BreakReason(c, false) : std::string();
        j += ",\"broken\":" + std::string(Bool(!reason.empty()));
        j += ",\"reason\":" + Json(reason);

        std::string families;
        for (int i = 0; i < FAMILY_COUNT; ++i)
            families += std::string(i ? "," : "") + Bool(s.families[i] != 0);
        j += ",\"settings\":{\"mode\":" + Json(s.mode) + ",\"sounds\":" + Bool(s.sounds != 0) + ",\"language\":" +
             Json(s.language) + ",\"targetsMin\":" + std::to_string(s.targetsMin) + ",\"targetsMax\":" +
             std::to_string(s.targetsMax) + ",\"complications\":" + std::to_string(s.complications) +
             ",\"families\":[" + families + "],\"setMethod\":" + Bool(s.setMethod != 0) + ",\"setDisguise\":" +
             Bool(s.setDisguise != 0) + ",\"allowSuit\":" + Bool(s.allowSuit != 0) + ",\"gameTargets\":" + Bool(s.gameTargets != 0) + ",\"hud\":" + Bool(s.hud != 0) +
             ",\"startMission\":" + Bool(s.startMission != 0) + ",\"imposeLoadout\":" + Bool(s.imposeLoadout != 0) +
             ",\"failOnBreak\":" + Bool(s.failOnBreak != 0) + "}";
        j += ",\"update\":" + Update::StateJson();
        // Requiem's version 5: the contract binds the game (the settings above that say so).
        j += ",\"campaign\":" + std::string(Bool(V5()));

        // The last contracts played, the latest first, and the Purist streak.
        j += ",\"history\":{\"streak\":" + std::to_string(g_streak) + ",\"best\":" + std::to_string(g_bestStreak) + ",\"entries\":[";
        for (size_t i = 0; i < g_history.size() && i < 8; ++i)
        {
            const Played& p = g_history[g_history.size() - 1 - i];
            j += std::string(i ? "," : "") + "{\"date\":" + Json(p.date) + ",\"mission\":" + Json(TitleOf(p.mission, p.mission)) +
                 ",\"number\":" + std::to_string(MissionNumber(p.mission)) + ",\"mode\":" + Json(p.mode) +
                 ",\"result\":" + Json(p.result) + ",\"reason\":" + Json(p.reason) + "}";
        }
        j += "]}";
        j += ",\"families\":[";
        for (int i = 0; i < FAMILY_COUNT; ++i)
            j += std::string(i ? "," : "") + Json(SheetText(i));
        j += "],\"familyKeys\":[";
        for (int i = 0; i < FAMILY_COUNT; ++i)
            j += std::string(i ? "," : "") + Json(FAMILY_KEYS[i]);
        j += "]}";
        return j;
    }

    // ------------------------------------------------------------------ the page's intents

    // A field of the page's flat JSON (JSON.stringify writes no spaces): a string unescaped, else
    // the bare value ("3", "true").
    std::string Field(const std::string& json, const char* name)
    {
        const std::string key = std::string("\"") + name + "\":";
        size_t i = json.find(key);
        if (i == std::string::npos)
            return {};
        i += key.size();
        if (i < json.size() && json[i] == '"')
        {
            std::string out;
            for (++i; i < json.size() && json[i] != '"'; ++i)
            {
                if (json[i] == '\\' && i + 1 < json.size())
                {
                    ++i;
                    if (json[i] == 'u' && i + 4 < json.size())
                    {
                        const unsigned cp = unsigned(std::strtoul(json.substr(i + 1, 4).c_str(), nullptr, 16));
                        i += 4;
                        if (cp < 0x80)
                            out += char(cp);
                        else if (cp < 0x800)
                            out += char(0xC0 | (cp >> 6)), out += char(0x80 | (cp & 0x3F));
                        else
                            out += char(0xE0 | (cp >> 12)), out += char(0x80 | ((cp >> 6) & 0x3F)), out += char(0x80 | (cp & 0x3F));
                        continue;
                    }
                    out += json[i] == 'n' ? '\n' : json[i];
                }
                else
                    out += json[i];
            }
            return out;
        }
        const size_t end = json.find_first_of(",}", i);
        return json.substr(i, end == std::string::npos ? std::string::npos : end - i);
    }

    void ApplySetting(const std::string& json)
    {
        Settings& s = g_settings;
        const std::string key = Field(json, "key"), value = Field(json, "value");
        const bool on = value == "true";
        const int number = std::atoi(value.c_str());
        if (key == "mode" && (value == "assassin" || value == "purist" || value == "freestyle"))
            s.mode = value;
        else if (key == "language" &&
                 (value == "game" || value == "en" || value == "fr" || value == "es" || value == "it" || value == "ru"))
            s.language = value;
        else if (key == "targetsMin")
            s.targetsMax = std::max(s.targetsMax, s.targetsMin = std::clamp(number, 1, 3));
        else if (key == "targetsMax")
            s.targetsMin = std::min(s.targetsMin, s.targetsMax = std::clamp(number, 1, 3));
        else if (key == "complications")
            s.complications = std::clamp(number, 0, 3);
        else if (key == "family")
        {
            const int i = std::atoi(Field(json, "index").c_str());
            if (i >= 0 && i < FAMILY_COUNT)
                s.families[i] = on;
        }
        else if (key == "mission")
        {
            const std::string id = Field(json, "id");
            if (on)
                s.missionsOff.erase(id);
            else if (!id.empty())
                s.missionsOff.insert(id);
        }
        else if (key == "setMethod")
            s.setMethod = on;
        else if (key == "setDisguise")
            s.setDisguise = on;
        else if (key == "allowSuit")
            s.allowSuit = on;
        else if (key == "gameTargets")
            s.gameTargets = on;
        else if (key == "hud")
            s.hud = on;
        else if (key == "sounds")
            s.sounds = on;
        else if (key == "startMission")
            s.startMission = on;
        else if (key == "imposeLoadout")
            s.imposeLoadout = on;
        else if (key == "failOnBreak")
            s.failOnBreak = on;
        else
            return;
        SaveSettings();
        Impose();
    }

    // The sheet's thread.
    void SheetMessage(const std::string& json)
    {
        std::lock_guard lock(g_lock);
        const std::string action = Field(json, "action");
        if (action == "draw" || action == "reroll")
        {
            if (!g_contract.active)
                Draw();
        }
        else if (action == "accept")
            Accept();
        else if (action == "refuse")
        {
            if (!g_contract.active)
                Clear();
            g_codeError.clear();
        }
        else if (action == "import")
        {
            if (!g_contract.active)
                Import(Field(json, "code"));
        }
        else if (action == "setting")
            ApplySetting(json);
        else if (action == "update_install")
            Update::Install();
        else if (action == "update_page")
            Update::OpenPage();
        else
            return;
        g_window.Push();
    }

    // The game's thread: tells the sheet when the contract moved (a death, a complication, a
    // mission started or ended).
    void PushIfChanged()
    {
        static std::string last;
        std::string now = std::string(SheetStatus()) + g_mission;
        for (const TargetRule& t : g_contract.targets)
            now += char('0' + int(t.status));
        for (const auto& x : g_contract.complications)
            now += x.broken ? 'b' : 'h';
        if (now != last)
        {
            last = now;
            g_window.Push();
        }
    }

    int g_button = -1; // the main menu's button

    void OnMainMenuButton(int button)
    {
        std::lock_guard lock(g_lock);
        if (button != g_button)
            return;
        g_gameLanguage = g_api->Language();
        TitlesFromGame();
        g_window.Open(true);
    }
}

// Window.cpp writes into Requiem's log through this.
void RouletteLog(const char* format, ...)
{
    if (!g_api)
        return;
    char text[512];
    va_list args;
    va_start(args, format);
    vsnprintf(text, sizeof(text), format, args);
    va_end(args);
    g_api->Log("%s", text);
}

REQUIEM_EXPORT int RequiemModLoad(const RequiemApi* api, RequiemModInfo* info, RequiemEvents* events)
{
    // Version 3 brought the drawing, the menu tab, clothes, deaths, identities, the main menu's
    // buttons and the game's window.
    if (api->version < 3 || !api->MainMenuButton || !api->GameWindow)
        return 0;
    g_api = api;
    strcpy_s(info->name, sizeof(info->name), "Roulette");
    strcpy_s(info->author, sizeof(info->author), "Stenda Group");
    strcpy_s(info->version, sizeof(info->version), ROULETTE_VERSION);
    g_folder = Widen(api->ModFolder());
    Update::ApplyPending(g_folder); // before the sheet serves its page
    g_gameLanguage = api->Language();
    LoadSettings();
    ForgetLastContract();
    LoadHistory();

    g_loadedAt = GetTickCount();

    // Every event under the lock the sheet's thread shares, and the sheet told when the contract moved.
    events->OnMissionStart = [] { std::lock_guard lock(g_lock); g_gameLanguage = g_api->Language(); TitlesFromGame(); OnMissionStart(); PushIfChanged(); };
    events->OnMissionEnd = [] { std::lock_guard lock(g_lock); OnMissionEnd(); PushIfChanged(); };
    events->OnFrame = [](float seconds) { std::lock_guard lock(g_lock); OnFrame(seconds); PushIfChanged(); };
    events->OnActorDied = [](const RequiemActor* actor) { std::lock_guard lock(g_lock); OnActorDied(actor); PushIfChanged(); };
    events->OnActorKnockedOut = [](const RequiemActor* actor) { std::lock_guard lock(g_lock); OnActorKnockedOut(actor); };
    events->OnHud = [](float seconds) { std::lock_guard lock(g_lock); OnHud(seconds); };
    events->OnMenu = [] { std::lock_guard lock(g_lock); g_gameLanguage = g_api->Language(); OnMenu(); };
    events->OnMainMenuButton = OnMainMenuButton;
    // Version 5's events exist in Requiem's own copy of RequiemEvents only from that version on.
    if (api->version >= 5)
    {
        events->OnMissionOutcome = [](int completed, const char* reason)
        {
            std::lock_guard lock(g_lock);
            OnMissionOutcome(completed, reason);
            g_window.Push();
        };
        events->OnKeyPressed = [](int vk) { std::lock_guard lock(g_lock); OnKeyPressed(vk); };
    }

    g_button = api->MainMenuButton("Roulette");
    if (g_button < 0)
        api->Log("no button in the main menu: the roulette opens from the F9 menu");

    Window::Params params;
    params.gameWindow = [] { return static_cast<HWND>(g_api->GameWindow()); };
    params.state = [](bool open) { std::lock_guard lock(g_lock); return SheetState(open); };
    params.message = SheetMessage;
    params.uiFolder = g_folder + L"\\ui";
    params.dataFolder = g_folder + L"\\webview";
#ifdef ROULETTE_NEXUS
    params.installQuestion = L"RouletteBM's sheet needs the Microsoft Edge WebView2 Runtime, which is missing.\n\n"
                             L"Open Microsoft's download page?";
    params.installFailed = L"Install the WebView2 Runtime from that page, then restart the game.";
#else
    params.installQuestion = L"RouletteBM's sheet needs the Microsoft Edge WebView2 Runtime, which is missing.\n\nInstall it now?";
    params.installFailed = L"The WebView2 Runtime could not be installed: the roulette's sheet will not show.";
#endif
    g_window.Start(std::move(params));
    if (g_settings.checkUpdates)
        Update::Check([] { g_window.Push(); });
    return 1;
}
