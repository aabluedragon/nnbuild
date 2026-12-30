// Included from nnbdemo.h. Live viewers share each game's state loader,
// simulation and cameras with demo playback, without a file or a seek bar.
#pragma once
#include "nnbround.h"

static inline void NNB_SpectatorBar(nnb_demopanel_t &p, std::string const &label, bool playing, int hover)
{
    NNB_DemoPanelSetup(&p);
    int const s = p.scale, h = 22 * s, button = (p.small ? 44 : 64) * s;
    auto const key = std::to_string(hover) + (playing ? "+" : "-") + label;
    if (p.shown != key || !waloff[NNB_DEMO_TILE])
    {
        p.shown = key;
        p.height = h;
        p.dots.assign((size_t)p.width * h, 255);
        NNB_DemoFill(&p, 0, 0, p.width, s, p.light);
        for (int i = 0; i < 3; ++i)
        {
            int const x = p.width - (3 - i) * button;
            p.at[i] = { x, 0, button, h };
            if (i != 2 && !playing)
                continue;
            std::string const text = i == 0 ? (p.small ? "<" : "< PREV") : i == 1 ? (p.small ? ">" : "NEXT >") : "LEAVE";
            NNB_DemoFill(&p, x + s, s, button - 2*s, h - 2*s, i == hover ? p.hover : p.track);
            NNB_DemoText(&p, x + (button - NNB_DemoTextWidth(&p, text)) / 2, 7*s, text, p.text);
        }
        int const width = p.at[playing ? 0 : 2].x - 12*s;
        auto const shown = label.substr(0, max(0, width / (8*s)));
        NNB_DemoText(&p, 6*s, 7*s, shown, p.mark);
        if (width - NNB_DemoTextWidth(&p, shown) >= 210*s)
            NNB_DemoText(&p, width - 190*s, 7*s, "TAB: HIDE   ESC: LEAVE", p.dim);
        NNB_DemoPanelUpload(&p);
    }
    NNB_DemoPanelShow(&p);
}

template <typename Game>
static inline const char *NNB_SpectatorPlay(const char *address, Game &g, bool mmulti)
{
    using Frame = nnb_spectator_frame;
    auto const pointerWanted = g_mousePointerWanted;
    bool const locked = g_mouseLockedToWindow;
    g_mousePointerWanted = [](void) -> int32_t { return 1; };
    mouseLockToWindow(0);
    mouseMenuButton(-1);
    KB_FlushKeyboardQueue();
    KB_ClearKeysDown();
    OSD_ShowDisplay(0);
    nnb_demopanel_t panel = {};
    std::string game, map, label = "CONNECTING...";
    bool began = false, playing = false, hidden = false;
    int rate = 30, ticks = 0, states = 0, differences = 0;
    double part = 0, last = timerGetFractionalTicks(), lastDraw = last - 100;
    int const portable = mmulti_portablesnapshot;
    const char *error = NNB_SpectatorConnect(address, mmulti);
    g_nnbDemoMode = NNB_DEMOMODE_PLAY;
    while (!error && !quitevent)
    {
        // The game loop is suspended while watching. Limit drawing here,
        // including on a server that has no players yet.
        double const now = timerGetFractionalTicks();
        if (now - lastDraw < (playing ? 1000. / 120. : 40.))
        {
            NNB_HttpNap();
            continue;
        }
        lastDraw = now;
        handleevents();
        if (quitevent || NNB_DemoKey(sc_Escape))
            break;
        if (playing && NNB_DemoKey(sc_Tab))
            hidden = !hidden;
        int direction = 0;
        if (NNB_DemoKey(sc_Space) || NNB_DemoKey(sc_RightArrow) || NNB_DemoKey(sc_K))
            direction = 1;
        if (NNB_DemoKey(sc_LeftArrow))
            direction = -1;
        int const x = xres > 0 ? scale(g_mouseAbs.x, xdim, xres) : 0;
        int const y = yres > 0 ? scale(g_mouseAbs.y, ydim, yres) : 0;
        bool const pointing = appactive && g_mouseInsideWindow && !hidden;
        auto buttonAt = [&](int px, int py) {
            if (pointing && py >= ydim - panel.height && py < ydim)
                for (int i = playing ? 0 : 2; i < 3; ++i)
                    if (px >= panel.at[i].x && px < panel.at[i].x + panel.at[i].w)
                        return i;
            return -1;
        };
        int const hover = buttonAt(x, y);
        vec2_t press, release;
        if (mouseMenuClickPixels(&press, &release))
        {
            int const hit = buttonAt(press.x, press.y);
            if (hit >= 0 && hit == buttonAt(release.x, release.y))
            {
                if (hit == 2)
                    break;
                direction = hit == 0 ? -1 : 1;
            }
        }
        if ((error = NNB_SpectatorPoll()) != nullptr)
            break;

        // A two-tick buffer absorbs ordinary jitter. Drain a large initial
        // backlog quickly, then ease back towards two ticks at the live edge.
        int const queued = NNB_SpectatorQueued();
        double const speed = queued > 4 ? 1.08 : queued < 2 ? .96 : 1.;
        part += min(now - last, 250.) * rate * speed / 1000.;
        last = now;
        for (int steps = 0; steps < 24 && NNB_SpectatorQueued(); ++steps)
        {
            bool const catchUp = NNB_SpectatorQueued() > 6;
            if (playing && part < 1 && !catchUp)
                break;
            Frame f = NNB_SpectatorNext();
            if (f.type == Frame::Round)
            {
                if (playing) nnbround::read(f.bytes.data(), (int)f.bytes.size(), timerGetTicks());
                continue;
            }
            if (f.type == Frame::Waiting || f.type == Frame::World)
                nnbround::reset();
            if (f.type == Frame::Waiting)
            {
                if (playing)
                    g.hush();
                playing = hidden = false;
                label = "WAITING FOR PLAYERS";
                g.say("Spectator waiting for players.");
#ifdef __EMSCRIPTEN__
                nnb_webJoinPlaying();
#endif
                continue;
            }
            if (f.type == Frame::World)
            {
                if (!began)
                {
                    nnb_demoread_t in;
                    game = f.game;
                    in.head = "game=" + game + "\npov=0\n";
                    if ((error = g.begin(in)) != nullptr)
                        break;
                    began = true;
                    g_nnbDemoMode = NNB_DEMOMODE_PLAY;
                }
                else if (game != f.game)
                {
                    error = "the server changed games";
                    break;
                }
                if (!g.roster(f.roster.data(), (int32_t)f.roster.size()))
                {
                    error = "invalid spectator roster";
                    break;
                }
                error = g.load(f.bytes.data(), (int32_t)f.bytes.size(), !states || map != f.map ? f.map.c_str() : nullptr);
                if (!error && !g.roster(f.roster.data(), (int32_t)f.roster.size()))
                    error = "invalid spectator roster";
                if (error)
                    break;
                ++states;
                map = f.map;
                rate = f.rate;
                playing = true;
                part = -1;
                last = timerGetFractionalTicks();
                panel.colours = false;
                panel.shown.clear();
#ifdef __EMSCRIPTEN__
                // A world received in the same poll supersedes Waiting.
                if (g_webJoining)
                    nnb_webJoinPlaying();
#endif
                g.say(("Spectator synchronized on " + map + " at " + std::to_string(rate) + " ticks/s.").c_str());
                continue;
            }
            if (!playing)
                continue;
            if (f.check && f.check != NNB_DemoCheck(g))
            {
                ++differences;
                NNB_SpectatorResync();
                g.say("Refreshing spectator view.");
                break;
            }
            g.run(f.bytes.data(), (int32_t)f.bytes.size());
            ++ticks;
            if (part >= 1)
                part -= 1;
        }
        if (error)
            break;
        if (!NNB_SpectatorQueued() && part > 1)
            part = 1;

        int const pages = numpages;
        numpages = 1;
        if (playing)
        {
            nnb_demoplayer_t who[16];
            int const n = g.players(who, 16);
            int at = -1;
            for (int i = 0; i < n; ++i)
                if (who[i].id == g.watched())
                    at = i;
            if (n && (direction || at < 0))
            {
                at = at < 0 ? 0 : (at + n + direction) % n;
                g.watch(who[at].id);
            }
            if (at >= 0)
            {
                auto const next = "LIVE  " + who[at].name;
                if (label != next)
                    g.say(("Spectating " + who[at].name).c_str());
                label = next;
            }
            g.draw((int32_t)(clamp(part, 0., 1.) * 65536.));
        }
        else
            videoClearScreen(0);
        if (!hidden)
        {
            NNB_SpectatorBar(panel, label, playing, hover);
            if (pointing && !g_mousePointerTouch)
                NNB_DemoPointer(&panel, x, y);
        }
        videoNextPage();
        numpages = pages;
    }
    NNB_SpectatorClose();
    mmulti_portablesnapshot = portable;
    if (error)
    {
        LOG_F(ERROR, "Cannot spectate %s: %s.", address, error);
#ifndef __EMSCRIPTEN__
        // The browser returns with joinerror. Native viewers also need
        // a reason before returning to the main menu.
        panel.colours = false;
        panel.shown.clear();
        double const until = timerGetFractionalTicks() + 2600.;
        do
        {
            handleevents();
            if (quitevent || NNB_DemoKey(sc_Escape) || NNB_DemoKey(sc_Enter) || (mouseReadHeldButtons() & 1))
                break;
            videoClearScreen(0);
            NNB_SpectatorBar(panel, error, false, -1);
            videoNextPage();
            double const again = timerGetFractionalTicks() + 40.;
            while (timerGetFractionalTicks() < again)
                NNB_HttpNap();
        }
        while (timerGetFractionalTicks() < until);
#endif
    }
    if (began)
    {
        g.hush();
        g.end();
    }
    g_nnbDemoMode = NNB_DEMOMODE_NONE;
    mouseMenuButton(-1);
    g_mousePointerWanted = pointerWanted;
    mouseLockToWindow(locked);
    KB_FlushKeyboardQueue();
    KB_ClearKeysDown();
    g.say(("Spectator left after " + std::to_string(ticks) + " ticks, " + std::to_string(states) +
           " states, " + std::to_string(differences) + " corrections.").c_str());
#ifdef __EMSCRIPTEN__
    mmulti_webrestart("menu", error ? error : "");
#else
    // Esc / Leave closes only the viewer. A regular player still goes
    // back to the menu after watching a server.
    if (g_nnbServerClient == NNB_LocalClient::Spectator)
        exit(error ? EXIT_FAILURE : EXIT_SUCCESS);
#endif
    return nullptr;
}
