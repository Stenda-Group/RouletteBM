// RouletteBM's updates, from the releases of its GitHub repository (Stenda-Group/RouletteBM),
// as Roulette 47 does it.
//
//  - When the mod loads, the latest release is read in the background (one request to
//    api.github.com, nothing else is sent); newer than this one, the sheet announces it.
//    "check_updates=0" in settings.ini turns the check off.
//  - "Install" downloads the release's archive, checks its SHA-256 (written in the release's
//    notes by tools/publish.py) and keeps only Requiem/mods/RouletteBM.dll and
//    Requiem/mods/RouletteBM/...:
//      * the DLL, loaded by the game, is RENAMED to "RouletteBM.dll.old" (Windows allows it for a
//        DLL in use) and the new one put in its place;
//      * the rest (ui/) waits in the mod's "update" folder: the sheet open must not change under
//        the DLL serving it.
//    The next time the game starts, the new DLL moves "update" into place and deletes the old
//    one. Nothing changes for the game being played.
#pragma once

#include <functional>
#include <string>

namespace Update
{
    // Once, when the mod loads, before its sheet: puts in place an update installed the previous
    // time. modFolder: Requiem\mods\RouletteBM.
    void ApplyPending(const std::wstring& modFolder);

    // Reads the latest release in the background; changed is called when the state changes.
    void Check(std::function<void()> changed);

    // Downloads and installs the version announced, in the background.
    void Install();

    // Opens the release's page in the browser.
    void OpenPage();

    // For the sheet: {"state": none | available | downloading | installed | error,
    // "version", "current", "error": network | checksum | archive | write}.
    std::string StateJson();

    // "v0.3.1" newer than "0.3.0"?
    bool Newer(const std::string& remote, const std::string& local);
    // The SHA-256 tools/publish.py writes in the notes: "`archive.zip` — SHA-256 `…`".
    std::string ChecksumFromNotes(const std::string& notes, const std::string& archive);
    // A path of the archive ("Requiem/mods/RouletteBM/ui/x.js") accepted, relative to
    // Requiem/mods; "" if it is neither RouletteBM.dll nor under RouletteBM/.
    std::string AcceptedPath(const std::string& name);
}
