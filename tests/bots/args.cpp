// Check the common bot arguments before any game or assets are loaded.
#include "nnbbots.h"
#include "nnbround.h"
#include <algorithm>
#include <cassert>
#include <cstdio>
#include <initializer_list>
#include <string>
#include <vector>

using namespace nnbots;
using Args = std::vector<std::string>;

static Args parse(Game game, std::initializer_list<char const *> words, bool ok = true)
{
    std::vector<char const *> input = {"nnbuild"};
    input.insert(input.end(), words);
    int argc = int(input.size());
    input.push_back(nullptr);
    char const *const *argv = input.data();
    bool const accepted = prepare(game, argc, argv);
    assert(accepted == ok && argv[argc] == nullptr);
    return Args(argv+1, argv+argc);
}

static bool has(Args const &a, const char *word)
{
    return std::find(a.begin(), a.end(), word) != a.end();
}

int main()
{
    for (auto g : {Duke, Wang, Caleb, Redneck, Exhumed})
    {
        auto const limits = parse(g, {"--timelimit", "10", "--fraglimit=25", "-net", "/p1234", "/n0:8"});
        assert((limits == Args{"-net", "/p1234", "/n0:8"}));
        assert(nnbround::options.seconds == 600 && nnbround::options.frags == 25);
        assert(parse(g, {"--net", "/p1234", "/n0:8", "--timelimit", "10m"}) ==
               (Args{"--net", "/p1234", "/n0:8"}));
        assert(nnbround::options.seconds == 600);
        parse(g, {"--time-limit=10M"});
        assert(nnbround::options.seconds == 600);
        parse(g, {"--timelimit=1440", "--fraglimit", "255"});
        assert(nnbround::options.seconds == 86400 && nnbround::options.frags == 255);
        parse(g, {"--time-limit=45s", "--frag-limit", "0"});
        assert(nnbround::options.seconds == 45 && nnbround::options.frags == 0);
        parse(g, {"--timelimit", "0", "--fraglimit", "0"});
        assert(!nnbround::options.withDefaults(60, 10).enabled());
        auto a = parse(g, {"--bots", "2"});
        assert(nnbround::options.seconds == -1 && nnbround::options.frags == -1);
        assert(local && count == 2 && mask() == 6 && mode == Deathmatch);
        assert(!controls(0) && controls(1) && controls(2) && !controls(3));
        assert(!has(a, "--bots") && !has(a, "-a") && !has(a, "--ai"));
        assert(has(a, (g == Redneck || g == Caleb) ? "-server" : "/n0:3"));

        a = parse(g, {"--match=tdm", "--bots=1"});
        assert(local && count == 1 && mode == TeamDeathmatch);
        a = parse(g, {"--bots", "2", "--match", "coop"});
        assert(mode == Cooperative && !has(a, "-m") && !has(a, "-t23"));
        limit(2);
        assert(count == 1 && mask() == 2);
        leave();
        assert(!local && !count && !mask() && mode == Deathmatch);
        assert(parse(g, {"--bots", "0", "-usecwd"}) == Args{"-usecwd"});
        assert(!local && !count);
    }

    for (auto g : {Duke, Redneck})
    {
        // Old shortcuts included the person. The old checkbox is redundant.
        auto const q = parse(g, {"-q4"});
        assert(count == 3 && local);
        assert(q == parse(g, {"-q4", "-a"}));
        assert(q == parse(g, {"--ai", "--players", "4"}));
        assert(parse(g, {"--ai", "-a", "--bots", "0"}).empty());
        assert(!count && !local);
        assert(q == parse(g, {"--players=4"}));
        assert(q == parse(g, {"--bots", "3"}));
    }
    auto const net = parse(Duke, {"--bots", "2", "-c2", "-net", "/p1234", "/n0:5"});
    assert(!local && count == 2 && mode == Cooperative);
    assert((net == Args{"-c2", "-net", "/p1234", "/n0:5"}));
    auto const sw = parse(Wang, {"-autonet", "0,0,0,1,1,0,0,0,0,1", "--bots", "2"});
    assert(std::count(sw.begin(), sw.end(), "-autonet") == 1 && has(sw, "0,0,0,1,1,0,0,0,0,1"));

    parse(Redneck, {"--headless", "-server", "--bots", "16"});
    assert(!local && count == 16 && mask() == 0x1fffeu);
    parse(Caleb, {"--bots", "8", "--headless", "-server", "9"});
    assert(!local && count == 8);
    parse(Duke, {"--bots", "16"}, false);
    parse(Exhumed, {"--bots", "-1"}, false);
    parse(Duke, {"--bots", "2x"}, false);
    parse(Caleb, {"--bots"}, false);
    parse(Wang, {"--match", "bad"}, false);
    parse(Redneck, {"--connect", "localhost", "--bots", "1"}, false);
    parse(Duke, {"--bots", "1", "--spectator"}, false);
    parse(Duke, {"--timelimit", "-1"}, false);
    parse(Caleb, {"--time-limit="}, false);
    parse(Exhumed, {"--fraglimit", "--match", "coop"}, false);
    parse(Wang, {"--timelimit", "1441"}, false);
    parse(Wang, {"--timelimit", "1441m"}, false);
    parse(Wang, {"--timelimit", "100ms"}, false);
    parse(Redneck, {"--frag-limit", "256"}, false);
    parse(Redneck, {"--frag-limit", "0s"}, false);
    parse(Redneck, {"--timelimit", "98765432101s"}, false);
    puts("Bot and match argument checks passed.");
}
