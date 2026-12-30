// Shared by the dedicated servers. Each game supplies its own player list and
// server-message packets, including when there are no scripts running.
#include "baselayer.h"
#include "nnbjs.h"
#include "osd.h"
#include "serverconsole.h"

#include <cstdlib>
#include <cstring>
#include <string>

static int serverConsole(osdcmdptr_t cmd)
{
    bool const list = !Bstrcasecmp(cmd->name, "listplayers");
    bool const broadcast = !Bstrcasecmp(cmd->name, "say");
    bool const direct = !list && !broadcast;
    if ((list && cmd->numparms) || (broadcast && !cmd->numparms) ||
        (direct && (cmd->numparms < 2 || !*cmd->parms[0])))
        return OSDCMD_SHOWHELP;

    auto const *sv = NNBJS_Services();
    if (!g_forceHeadless || !sv || !sv->isServer || !sv->isServer())
    {
        OSD_Printf("No dedicated match is running.\n");
        return OSDCMD_OK;
    }

    std::string text;
    for (int i = direct ? 1 : 0; i < cmd->numparms; ++i)
    {
        if (!text.empty()) text += ' ';
        text += cmd->parms[i];
    }
    if (!list && text.find_first_not_of(" \t") == std::string::npos)
        return OSDCMD_SHOWHELP;
    // Leave room for "Server: " and a terminator in every game's chat buffer.
    if (text.size() > 160)
    {
        OSD_Printf("Message too long (160 bytes maximum).\n");
        return OSDCMD_OK;
    }
    if (broadcast)
    {
        sv->sendChat(text.c_str());
        return OSDCMD_OK;
    }

    // Resolve against the live roster on the game thread. Never use a
    // failed lookup as a destination (-1 means broadcast in some games).
    char const *target = direct ? cmd->parms[0] : nullptr;
    bool const bySlot = direct && std::strspn(target, "0123456789") == std::strlen(target);
    long const slot = bySlot ? std::strtol(target, nullptr, 10) : -1;
    int player = -1;
    uint32_t connection = 0;
    int const count = sv->playerCount(), host = sv->hostPlayer();
    if (list)
        OSD_Printf("Players:\n");
    for (int i = 0; i < count; ++i)
    {
        int const p = sv->playerAt(i);
        if (p < 0 || p == host)
            continue;
        uint32_t const current = sv->playerConnection ? sv->playerConnection(p) : 0;
        if (sv->playerConnection && !current)
            continue;
        char const *const name = sv->playerName(p);
        if (list)
        {
            OSD_Printf("  %d: %s\n", p, name && *name ? name : "(unnamed)");
            continue;
        }
        if (bySlot ? p != slot : !name || Bstrcasecmp(name, target) != 0)
            continue;
        if (player >= 0)
        {
            OSD_Printf("More than one player has that name. Use a slot from listplayers.\n");
            return OSDCMD_OK;
        }
        player = p;
        connection = current;
    }
    if (list)
        return OSDCMD_OK;
    if (player < 0)
        OSD_Printf("Player '%s' is not connected. Try listplayers.\n", target);
    else
    {
        sv->sendPrivate(player, connection, text.c_str());
        OSD_Printf("Sent a private message to slot %d.\n", player);
    }
    return OSDCMD_OK;
}

void NNB_RegisterServerConsole(void)
{
    if (!g_forceHeadless)
        return;
    auto const *sv = NNBJS_Services();
    if (!sv || !sv->playerCount || !sv->playerAt || !sv->playerName || !sv->hostPlayer || !sv->sendChat || !sv->sendPrivate)
        return;

    // Duke's list also provides addresses for kick and ban commands.
    if (Bstrcmp(sv->game, "duke"))
        OSD_RegisterFunction("listplayers", "listplayers: show connected players and their slot numbers", serverConsole);
    OSD_RegisterFunction("say", "say <message>: send a message to everyone", serverConsole);
    OSD_RegisterFunction("tell", "tell <slot or name> <message>: send a message to one player", serverConsole);
    OSD_RegisterFunction("sayto", "sayto <slot or name> <message>: same as tell", serverConsole);
}
