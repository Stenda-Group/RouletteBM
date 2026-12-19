// The Nexus Mods build (ROULETTE_NEXUS): RouletteBM never goes online. Nexus forbids a mod that
// downloads files, an update included; this file takes the place of Update.cpp, so the DLL does
// not even import WinHTTP. New versions are taken from Nexus by hand.
#include "Update.h"

namespace Update
{
    void ApplyPending(const std::wstring&)
    {
    }

    void Check(std::function<void()>)
    {
    }

    void Install()
    {
    }

    void OpenPage()
    {
    }

    std::string StateJson()
    {
        return "{\"state\":\"none\",\"current\":\"" ROULETTE_VERSION "\"}";
    }

    bool Newer(const std::string&, const std::string&)
    {
        return false;
    }

    std::string ChecksumFromNotes(const std::string&, const std::string&)
    {
        return {};
    }

    std::string AcceptedPath(const std::string&)
    {
        return {};
    }
}
