// Check the common bot arguments before any game or assets are loaded.
#include "nnbbots.h"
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
        auto a = parse(g, {"--bots", "2"});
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
    puts("Bot argument checks passed.");
}
