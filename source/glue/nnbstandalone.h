// What a program that holds one game alone has in place of the launcher
// (source/nnbuild/src/gameselect.cpp) for demos: the options about them, and a
// start straight into one. Included by each game's standalone.cpp; the web
// build's programs are such ones.
#pragma once
#ifndef nnbstandalone_h_
#define nnbstandalone_h_

#include "compat.h"
#include "log.h"
#include "mmulti.h"
#include "nnbdemofeed.h"
#include "nnbdemolive.h"
#include "nnbskin.h"

extern const char *s_buildRev;

static const char *s_aloneGame = "";
static std::vector<std::string> s_aloneArgs;

const char *G_DemoGameId(void) { return s_aloneGame; }

void G_DemoHead(std::string &text)
{
    text += std::string("program=") + AppProperName + " " + s_buildRev + "\n";
    for (size_t i = 1; i + 1 < s_aloneArgs.size(); i++)
    {
        bool isFile = false;
        if (NNB_DemoGameOption(s_aloneArgs[i], &isFile))
        {
            text += "arg=" + s_aloneArgs[i] + "\narg=" + (isFile ? NNB_DemoSafeName(s_aloneArgs[i + 1].c_str()) : s_aloneArgs[i + 1]) + "\n";
            i++;
        }
    }
}

// A demo asked for while the program runs (the console, a menu).
const char *G_DemoAsk(const char *name)
{
    std::string path = name;
    if (!NNB_DemoIsUrl(name) && !NNB_DemoEndsWith(name, ".dmo"))
        path += ".dmo";
    Bstrncpyz(g_nnbDemoPlay, path.c_str(), sizeof(g_nnbDemoPlay));
    return nullptr;
}

static int NNB_StandaloneMain(int argc, char const * const *argv, const char *game, int (*run)(int, char const * const *))
{
    g_nnbDemoAsk = G_DemoAsk;
    s_aloneGame = game;
    std::string play;
    bool net = false;
    for (int i = 0; i < argc; i++)
    {
        net |= !Bstrcasecmp(argv[i], "-net") || !Bstrcasecmp(argv[i], "--net");
        if (i && NNB_SkinOption(argc, argv, &i)) continue;
        if (!i || !NNB_DemoOption(argc, argv, &i, &play, net))
            s_aloneArgs.push_back(argv[i]);
    }
    if (!play.empty())
    {
        nnb_demostart_t start;
        start.path = play;
        if (!NNB_DemoPrepare(&start, { "." }, NNB_DemoPageTell) || start.game != game)
        {
            std::string const why = start.error.empty() ? "it is of another game: " + start.game : start.error;
            LOG_F(ERROR, "The demo %s cannot be played: %s.", play.c_str(), why.c_str());
            NNB_DemoPageState("error", why.c_str());
            return 1;
        }
        Bstrncpyz(g_nnbDemoPlay, play.c_str(), sizeof(g_nnbDemoPlay));
        for (auto const &a : start.args)
            if (a != "--skip-menu")        // (the launcher's word; -nosetup is the game's)
                s_aloneArgs.push_back(a);
        s_aloneArgs.push_back("-nosetup");
    }
    static std::vector<char const *> out;
    for (auto const &a : s_aloneArgs)
        out.push_back(a.c_str());
    out.push_back(nullptr);
    return run((int)out.size() - 1, out.data());
}

#endif
