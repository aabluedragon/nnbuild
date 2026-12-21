// Demos from web servers: glue/nnbdemofeed.h

#include "compat.h"
#include "baselayer.h"
#include "timer.h"
#include "nnbhttp.h"
#include "../../glue/nnbdemofeed.h"

#include <map>
#include <set>
#include <sys/stat.h>
#include <time.h>

static nnb_demofeed_t *s_feed;
static std::string s_asked;            // the address it was asked for with

static bool feed_ok(int status) { return status >= 200 && status < 300; }

static std::string feed_why(nnb_http_t *h)
{
    std::string const e = NNB_HttpError(h);
    int const status = NNB_HttpStatus(h);
    return !e.empty() ? e : status == 404 ? std::string("there is nothing at this address") : "the web server answered " + std::to_string(status);
}

// How many seconds ago the file was last written, as its web server says, or 0.
static double feed_age(nnb_http_t *h)
{
    std::string const text = NNB_HttpHeader(h, "last-modified");       // "Sun, 20 Dec 2026 17:07:12 GMT"
    static const char months[] = "JanFebMarAprMayJunJulAugSepOctNovDec";
    char name[4] = "";
    int day, year, hour, minute, second;
    size_t const comma = text.find(',');
    if (comma == std::string::npos || sscanf(text.c_str() + comma + 1, " %d %3s %d %d:%d:%d", &day, name, &year, &hour, &minute, &second) != 6)
        return 0;
    const char *const at = strstr(months, name);
    if (!at || year < 1971)
        return 0;
    // (Days since 1970, with the year beginning in March.)
    int const month = (int)(at - months) / 3 + 1, y = month > 2 ? year : year - 1, m = month > 2 ? month - 3 : month + 9;
    int64_t const days = 365 * (int64_t)y + y / 4 - y / 100 + y / 400 + (153 * m + 2) / 5 + day - 1 - 719468;
    return (double)(int64_t)time(nullptr) - (double)(days * 86400 + hour * 3600 + minute * 60 + second);
}

struct filefeed_t final : nnb_demofeed_t
{
    enum
    {
        TAIL = 64 << 10,
        ALL_OF_IT = 512 << 10,         // less than this is missing to the end: no need to leave it out
        WAIT_FOR = 256 << 10,          // less than this is missing to a moment: it comes by itself
        EVERY = 1000,                  // ms between two looks at what was added
        GIVE_UP = 30000,               // nothing came for so long: the line is broken
        GONE = 600000,                 // nothing was added for so long: whoever recorded it is gone (not only all players)
        OLD = 180,                     // seconds since it was written: the same
        AT_ONCE = 6,
        TRIES = 5,
        IDLE = 400,                    // ms without anything new: that is all there is so far
        NEXT_FROM = 20,                // seconds before the end from which on the next one is looked for
        NEXT_WAIT = 60000,             // ms it may take to begin
        MOST_PARTS = 999,              // of one match, whose lengths are asked for
    };

    // What is read on and on: from the beginning, or of a live demo from near its
    // end. It is always the last piece of <in>.
    nnb_http_t *run = nullptr;
    uint32_t runFrom = 0, runSize = 0;
    bool running = true;               // it is to be read on
    int64_t skip = -1;                 // of this answer, bytes that are here already
    double askAt = 0, grewAt = 0, badSince = 0;
    bool first = true;                 // the first answer has not all come yet
    int64_t total = -1;                // bytes it had when it was first asked for
    bool old = false;                  // it was not written for a while then
    bool streamed = false;             // one answer without an end
    nnb_bytes got;

    // Its end.
    nnb_http_t *tail = nullptr;
    uint32_t tailFrom = 0;
    bool noRanges = false;             // the server gives no part of a file
    bool known = false;                // whether it is finished is known
    uint32_t doneAt = 0;               // finished: where the last state's ticks end
    int32_t ends = 0;
    int goesOn = 0;
    bool joins = false, joined = false;        // live: to be read from near its end
    uint32_t keyAt = 0, wholeAt = 0, wholeSize = 0;

    std::vector<nnb_demoplace_t> places;
    std::vector<nnb_demospan_t> late;

    struct get_t { uint32_t to = 0; nnb_http_t *http = nullptr; int tries = 0; double askAt = 0; };
    std::map<uint32_t, get_t> gets;    // pieces that are asked for, by their place
    int getting = 0;

    // The demo it goes on in.
    filefeed_t *after = nullptr;
    std::string match;                 // what this one has to be a part of, as an <after>
    int part = 0;
    bool follow = false;               // go along to where the match is now
    bool jumps = false;                // <after> is one that was chosen: goTo
    bool wasLive = false, nextGone = false;
    double nextAt = 0, nextSince = 0;
    int32_t wanted = 0;

    // The lengths of the match's other parts (outline): a finished part ends
    // with its DONE, which says how many ticks it has and which part it goes on
    // in. Those last bytes are asked for alone ("Range: bytes=-24").
    std::map<int, int32_t> lengths;    // of parts (from 1), as far as known
    std::map<int, int> nexts;          // the part each of those goes on in (0: none)
    std::map<int, nnb_http_t *> probes;
    std::set<int> noLength;            // not to be known: not there, or not finished
    std::map<int, std::pair<int32_t, double>> growing;     // parts being recorded: ticks when last watched, and when (ms)

    ~filefeed_t() override
    {
        for (nnb_http_t *h : { run, tail })
            if (h)
                NNB_HttpFree(h);
        for (auto &g : gets)
            if (g.second.http)
                NNB_HttpFree(g.second.http);
        for (auto &g : probes)
            NNB_HttpFree(g.second);
        delete after;
    }

    std::string plain(void) const { return url.compare(0, 7, "file://") ? url : url.substr(7); }

    nnb_http_t *ask(int64_t from, int64_t to)
    {
        nnb_httprequest_t r;
        r.url = url;
        r.from = from;
        r.to = to;
        return NNB_HttpStart(r);
    }

    bool begun(void) const override
    {
        if (!known || in.states.empty() || in.ticks <= 0 || follow)
            return false;
        for (auto const &e : late)
            if (!covered(e.at, e.at + e.size) && !(running && !runFrom))
                return false;
        return true;
    }

    // Whether these bytes are here, one after the other.
    bool covered(uint32_t from, uint32_t to) const
    {
        for (auto const &p : in.mem)
            if (p.from <= from && p.from + p.data.size() > from)
                from = (uint32_t)(p.from + p.data.size());
        return from >= to;
    }

    uint32_t placeEnd(int state) const
    {
        for (size_t i = (size_t)state + 1; i < places.size(); i++)
            if (places[i].at)
                return places[i].at;
        return doneAt;                 // (or 0: it goes on)
    }

    bool have(int state) const
    {
        uint32_t const at = places[(size_t)state].at, to = placeEnd(state);
        return covered(at, to ? to : at + 1);
    }

    void learn(void)
    {
        if (places.size() < in.places.size())
            places.resize(in.places.size(), nnb_demoplace_t { 0, 0, 0 });
        for (size_t i = 0; i < in.places.size(); i++)
            if (!places[i].at)
                places[i] = in.places[i];
        if (late.size() < in.late.size())
            late = in.late;
    }

    void fail(const std::string &why)
    {
        if (error.empty())
            error = why;
    }

    void update(void) override
    {
        double const now = timerGetFractionalTicks();
        if (!run && running && error.empty() && now >= askAt)
        {
            run = ask(runFrom + runSize ? (int64_t)runFrom + runSize : -1, -1);
            skip = -1;
        }
        if (run)
            takeRun(now);
        if (streamed)
            takeStream(now);
        lookAtEnd();
        takePieces(now);
        learn();
        if (in.wrong)
            fail(in.wrong);
        ticks = max(in.ticks, ends);
        lookForNext(now);
        lookAtParts();
    }

    // ---- what is read on and on ----
    void takeRun(double now)
    {
        bool const done = NNB_HttpDone(run);
        int const status = NNB_HttpStatus(run);
        if (feed_ok(status))
        {
            if (first && total < 0)
            {
                total = NNB_HttpSize(run);
                old = feed_age(run) > OLD;
            }
            if (skip < 0)
                skip = status == 206 ? 0 : (int64_t)runFrom + runSize;        // (a server that gives all of it whatever is asked for)
            got.clear();
            NNB_HttpTake(run, got);
            int64_t const over = min<int64_t>(skip, (int64_t)got.size());
            skip -= over;
            if ((int64_t)got.size() > over && !in.ended)
            {
                if (in.mem.empty() || in.mem.back().from != runFrom)
                {
                    in.path = plain();
                    nnb_bytes none;
                    NNB_DemoAddPiece(&in, runFrom, none);
                }
                auto &data = in.mem.back().data;
                data.insert(data.end(), got.begin() + (ptrdiff_t)over, got.end());
                runSize = (uint32_t)data.size();
                grewAt = now;
                NNB_DemoWalk(&in);
                if (known && !first && !in.ended && !ends)
                    live = wasLive = true;
            }
        }
        if (joined && runFrom + (int64_t)runSize >= total)
            known = live = wasLive = true;
        if (!done || (streamed && runSize))
            return;
        bool const good = NNB_HttpError(run).empty() && (feed_ok(status) || status == 416);
        std::string const why = good ? std::string() : feed_why(run);
        if (first && !runSize)
            fail(feed_why(run));
        if (good)
        {
            if (first && !in.ended && !ends)
            {
                // All of it, and it does not end as a finished one does.
                live = !old;
                wasLive |= live;
            }
            first = false;
        }
        NNB_HttpFree(run);
        run = nullptr;
        badSince = good ? 0 : badSince > 0 ? badSince : now;
        askAt = now + (!good ? 500 : now - grewAt > GIVE_UP ? 3 * EVERY : EVERY);
        if (in.ended || (!first && (old || now - grewAt > GONE)))
        {
            running = live = false;
            if (in.ended)
            {
                goesOn = in.goesOn;
                ends = in.ticks;
            }
            if (in.states.empty() || !in.ticks)
                fail("it was cut off before its first moment");
        }
        else if (!good && now - badSince > GIVE_UP)
            fail(why);
        known |= !first;
    }

    // One answer that has no end: what it is, and what comes behind this demo.
    void takeStream(double now)
    {
        bool const isLive = NNB_DemoHeadGet(in.head, "live") == "1", over = !run || NNB_HttpDone(run);
        if (!in.head.empty() && !known && (!isLive || in.ended || over || now - grewAt > IDLE))
            known = true;              // (else it is still sending what there was before)
        live = known && isLive && !in.ended && !over;
        wasLive |= live;
        if (!in.runs.empty())
            from = in.runs.back().from;
        if (!in.ended && !(over && wasLive))
        {
            if (over && (in.states.empty() || !in.ticks))
                fail("it was cut off before its first moment");
            return;
        }
        if (in.ended)
            ends = in.ticks;
        running = false;
        if (!run || after)
            return;
        // Behind its end stands the next one. If the line broke, it is asked for
        // again, and begins where the match is then.
        after = new filefeed_t;
        after->url = url;
        auto &data = in.mem.back().data;
        size_t const mine = (size_t)in.walkAt;
        if (in.ended && (!over || data.size() > mine))
        {
            after->total = -2;
            after->streamed = true;
            after->run = run;
            after->skip = 0;
            after->grewAt = now;
            nnb_bytes rest(data.begin() + (ptrdiff_t)mine, data.end());
            after->runSize = (uint32_t)rest.size();
            after->in.path = plain();
            if (!rest.empty())
                NNB_DemoAddPiece(&after->in, 0, rest);
            data.resize(mine);
        }
        else
        {
            NNB_HttpFree(run);
            after->follow = false;
            if (in.ended)
                nextGone = true;       // (that was all)
        }
        run = nullptr;
    }

    // From now on only the pieces that are wanted are fetched. What is here of
    // the beginning is cut where a state begins.
    void leaveRun(void)
    {
        if (run)
            NNB_HttpFree(run);
        run = nullptr;
        running = first = false;
        uint32_t cut = 0;
        for (auto const &e : places)
            if (e.at && e.at <= runSize)
                cut = max(cut, e.at);
        if (cut && cut < runSize && !in.mem.empty())
        {
            in.mem[0].data.resize(cut);
            runSize = cut;
            NNB_DemoWalkAgain(&in);
            again = true;
        }
    }

    // ---- its end ----
    void lookAtEnd(void)
    {
        if (!known && !tail && !joins && !streamed && !noRanges && run && first && feed_ok(NNB_HttpStatus(run)))
        {
            if (total < 0)
                streamed = true;       // (it does not say how long it is)
            else if (total > TAIL)
                tail = ask(tailFrom = (uint32_t)(total - TAIL), -1);
        }
        if (tail && (NNB_HttpDone(tail) || (NNB_HttpStatus(tail) && NNB_HttpStatus(tail) != 206)))
        {
            nnb_bytes b;
            bool const ok = NNB_HttpStatus(tail) == 206;
            NNB_HttpTake(tail, b);
            NNB_HttpFree(tail);
            tail = nullptr;
            if (ok)
                readEnd(b);
            else
                noRanges = true;
        }
        // (It can not be gone to the end of a live one before all of it is here.)
        if (noRanges && !in.head.empty() && NNB_DemoHeadGet(in.head, "live") != "1")
            known = true;
        // Where the beginning ends has to be known before the rest is left out.
        learn();
        if (joins && !joined && !places.empty() && places[0].at && runSize >= places[0].at)
        {
            joined = true;
            leaveRun();
            runFrom = keyAt;
            runSize = 0;
            running = true;
            askAt = 0;
            if (wholeAt != keyAt)
                gets[wholeAt].to = wholeAt + wholeSize;
        }
    }

    void readEnd(const nnb_bytes &b)
    {
        // The first chunk in it: one that is whole.
        static const char *const types[] = { "TICK", "STAT", "INDX", "DONE", "MAPS", "PLAY", "FILE", "FDAT" };
        size_t at = 0;
        for (bool found = false; !found && at + NNB_DEMO_CHUNK <= b.size(); at += !found)
            for (auto const t : types)
                if (!memcmp(&b[at], t, 4))
                {
                    uint32_t const size = NNB_StateGet32(&b[at + 4]);
                    found |= size <= b.size() - at - NNB_DEMO_CHUNK && Bcrc32(&b[at] + NNB_DEMO_CHUNK, (int)size, 0) == NNB_StateGet32(&b[at + 12]);
                }
        bool done = false, tick = false, index = false;
        int32_t last = 0;
        while (at + NNB_DEMO_CHUNK <= b.size())
        {
            uint32_t const type = NNB_StateGet32(&b[at]), size = NNB_StateGet32(&b[at + 4]), place = tailFrom + (uint32_t)at;
            const uint8_t *const data = &b[at] + NNB_DEMO_CHUNK;
            size_t const here = b.size() - at - NNB_DEMO_CHUNK;
            if (NNB_DemoIs(type, "TICK") && here >= NNB_DEMOTICK_HEAD)
            {
                keyAt = place - NNB_StateGet32(data + 6);
                wholeAt = place - NNB_StateGet32(data + 10);
                wholeSize = NNB_StateGet32(data + 14);
                last = (int32_t)NNB_StateGet32(&b[at + 8]) + (int32_t)NNB_StateGet16(data);
                tick = true;
            }
            else if (NNB_DemoIs(type, "INDX") && here >= size)
                index = NNB_DemoGetIndex(data, size, places, late) >= 0;
            else if (NNB_DemoIs(type, "DONE") && here >= size && size >= NNB_DEMODONE_SIZE)
            {
                done = true;
                ends = (int32_t)NNB_StateGet32(&b[at + 8]);
                doneAt = place - NNB_StateGet32(data);
                goesOn = (int)NNB_StateGet32(data + 4);
            }
            if (here < size)
                break;
            at += NNB_DEMO_CHUNK + size;
        }
        if (done && (index || tailFrom <= doneAt))
        {
            known = true;
            // (Files that were read later on are needed at once, and lie behind.)
            if (!late.empty() && !runFrom)
                wantLate = true;
        }
        else if (done)
            tail = ask(tailFrom = doneAt, -1);
        else if (old && tick)
        {
            // (The recording was cut short: what is here of it is all there is.)
            ends = last;
            known = true;
        }
        else if (total - runSize < ALL_OF_IT)
            return;                    // (as soon as all of it is here: takeRun)
        else if (tick)
            joins = true;
        else if (tailFrom)
            tail = ask(tailFrom = (uint32_t)max<int64_t>(total - (int64_t)(total - tailFrom) * 4, 0), -1);
        else
            known = true;
    }

    bool wantLate = false;

    // ---- pieces ----
    bool fetch(uint32_t from, uint32_t to)
    {
        if (covered(from, to))
            return true;
        if (!gets.count(from))
            gets[from].to = to;
        return false;
    }

    void takePieces(double now)
    {
        if (wantLate && !places.empty() && places[0].at && runSize >= places[0].at)
        {
            leaveRun();
            wantLate = false;
        }
        if (!running || runFrom)
            for (auto const &e : late)
                fetch(e.at, e.at + e.size);
        if (known && !running && (in.states.empty() || !in.ticks) && !places.empty() && placeEnd(0))
            fetch(places[0].at, placeEnd(0));
        for (auto i = gets.begin(); i != gets.end();)
        {
            get_t &g = i->second;
            if (!g.http && getting < AT_ONCE && now >= g.askAt && error.empty())
            {
                g.http = ask(i->first, g.to);
                getting++;
            }
            if (!g.http || !NNB_HttpDone(g.http))
            {
                ++i;
                continue;
            }
            nnb_bytes b;
            NNB_HttpTake(g.http, b);
            bool const ok = NNB_HttpStatus(g.http) == 206 && b.size() == g.to - i->first;
            std::string const why = ok ? std::string() : feed_why(g.http);
            NNB_HttpFree(g.http);
            g.http = nullptr;
            getting--;
            if (ok)
            {
                again |= NNB_DemoAddPiece(&in, i->first, b);
                i = gets.erase(i);
                continue;
            }
            if (++g.tries >= TRIES)
                fail("a part of it could not be downloaded: " + why);
            g.askAt = now + 500 * g.tries;
            ++i;
        }
    }

    // The last state at or before a moment, of all there are, or -1.
    int stateAt(int32_t tick) const
    {
        int at = (int)places.size();
        while (--at >= 0 && (!places[(size_t)at].at || places[(size_t)at].tick > tick)) { }
        return at;
    }

    bool want(int32_t tick, int32_t ahead) override
    {
        tick = clamp(tick, 0, max(ticks, 0));
        wanted = tick;
        bool const here = NNB_DemoHas(&in, tick);
        if (streamed)
            return here;
        int const state = stateAt(tick);
        if (state < 0)
            return here;
        if (running && !runFrom)
        {
            // It is being read from its beginning on: is this far off?
            uint32_t const to = placeEnd(state);
            if (here || !to || to <= runSize + (uint32_t)WAIT_FOR || !known)
                return here;
            leaveRun();
        }
        // The state and those it is read on top of, then what follows.
        bool all = true;
        for (int s = state;; s = places[(size_t)s].base)
        {
            if (!have(s))
                all = fetch(places[(size_t)s].at, placeEnd(s)) && all;
            if (places[(size_t)s].base >= s)
                break;
        }
        for (int s = state + 1; s < (int)places.size() && places[(size_t)s].at && places[(size_t)s].tick <= tick + ahead; s++)
            if (!have(s) && placeEnd(s))
                fetch(places[(size_t)s].at, placeEnd(s));
        return all && here;
    }

    // ---- the demo it goes on in ----
    int partNumber(void) const override { return max(1, atoi(NNB_DemoHeadGet(in.head, "part").c_str())); }
    int parts(void) const override
    {
        int n = max(partNumber(), goesOn);
        for (auto const &l : lengths)
            n = max(n, l.first);
        return streamed ? partNumber() : n;
    }

    int goingTo(void) const override { return jumps && after ? after->part : 0; }

    void stay(void) override
    {
        if (!jumps)
            return;
        delete after;
        after = nullptr;
        jumps = later = false;
        next = NONE;
    }

    // ---- the other parts' lengths ----
    void probe(int other)
    {
        if (other < 1 || other > MOST_PARTS || other == partNumber() || lengths.count(other) || probes.count(other) || noLength.count(other))
            return;
        nnb_httprequest_t r;
        r.url = NNB_DemoPartAddress(url, partNumber(), other);
        if (r.url.empty())
        {
            noLength.insert(other);
            return;
        }
        r.headers.push_back("Range: bytes=-" + std::to_string(NNB_DEMO_CHUNK + NNB_DEMODONE_SIZE));
        probes[other] = NNB_HttpStart(r);
    }

    void lookAtParts(void)
    {
        // (Only of the one that is watched, once its own end is known.)
        if (s_feed != this || streamed || !known || in.head.empty() || !error.empty())
            return;
        int const mine = partNumber();
        for (int k = 1; k < mine; k++)
            probe(k);
        for (int k = live ? 0 : goesOn; k > 0 && k <= MOST_PARTS; k = nexts.count(k) ? nexts[k] : 0)
        {
            probe(k);
            if (nexts.count(k) && nexts[k] <= k)
                break;
        }
        for (auto at = probes.begin(); at != probes.end();)
        {
            nnb_http_t *const h = at->second;
            int const status = NNB_HttpStatus(h);
            if (!NNB_HttpDone(h) && (!status || feed_ok(status)))
            {
                ++at;
                continue;
            }
            nnb_bytes b;
            if (feed_ok(status))
                NNB_HttpTake(h, b);
            NNB_HttpFree(h);
            // (A server that gives no part of a file sends all of it.)
            size_t const n = NNB_DEMO_CHUNK + NNB_DEMODONE_SIZE;
            const uint8_t *const c = b.size() >= n ? &b[b.size() - n] : nullptr;
            if (c && !memcmp(c, "DONE", 4) && NNB_StateGet32(c + 4) == NNB_DEMODONE_SIZE
                && Bcrc32(c + NNB_DEMO_CHUNK, NNB_DEMODONE_SIZE, 0) == NNB_StateGet32(c + 12))
            {
                lengths[at->first] = (int32_t)NNB_StateGet32(c + 8);
                nexts[at->first] = (int)NNB_StateGet32(c + NNB_DEMO_CHUNK + 4);
            }
            else
                noLength.insert(at->first);
            at = probes.erase(at);
        }
    }

    bool outline(std::vector<int32_t> &out) const override
    {
        out.clear();
        if (streamed || !known)
            return false;
        int const mine = partNumber();
        for (int k = 1; k <= MOST_PARTS; k++)
        {
            auto const l = lengths.find(k);
            auto const g = growing.find(k);
            if (k != mine && l == lengths.end() && g != growing.end())
            {
                // (Still being recorded when it was left: it has grown since, as time went by.)
                int const rate = max(1, atoi(NNB_DemoHeadGet(in.head, "rate").c_str()));
                out.push_back(g->second.first + (int32_t)((timerGetFractionalTicks() - g->second.second) * rate / 1000));
                return k > 1;
            }
            if (k != mine && l == lengths.end())
                return false;          // (not known yet, or not to be known)
            out.push_back(k == mine ? ticks : l->second);
            int const n = k == mine ? live ? 0 : goesOn : nexts.at(k);
            if (n != k + 1)
                return k >= mine && k > 1;     // (a match of one part needs no more)
        }
        return false;
    }

    bool goTo(int other) override
    {
        if (streamed || other < 1 || other > parts() || other == partNumber())
            return false;
        delete after;
        after = new filefeed_t;
        after->url = NNB_DemoPartAddress(url, partNumber(), other);
        after->match = NNB_DemoHeadGet(in.head, "match");
        after->part = other;
        jumps = !after->url.empty() && !after->match.empty();
        if (!jumps)
        {
            delete after;
            after = nullptr;
        }
        return jumps;
    }

    void checkAfter(void)
    {
        if (!after->error.empty() || after->match.empty() || after->in.head.empty())
            return;
        // (Another one that has this name.)
        if (NNB_DemoHeadGet(after->in.head, "match") != after->match || after->partNumber() != after->part)
            after->fail("it is of another match");
        after->match.clear();
    }

    void lookForNext(double now)
    {
        if (jumps)
        {
            after->update();
            checkAfter();
            if (!after->error.empty())
            {
                delete after;
                after = nullptr;
                jumps = false;
            }
            else if (after->begun())
            {
                next = HERE;
                later = true;
            }
            return;
        }
        if (streamed)
        {
            follow = follow && !known;
            next = !after || nextGone ? NONE : COMING;
            if (!after || nextGone)
                return;
            after->follow = false;
            after->update();
            if (!after->error.empty())
            {
                // (The line is still broken, or that was the end of it.)
                if (!nextSince)
                    nextSince = now;
                nextGone = after->streamed || now - nextSince > NEXT_WAIT;
                if (nextGone || now < nextAt)
                    return;
                std::string const to = after->url;
                delete after;
                after = new filefeed_t;
                after->url = to;
                nextAt = now + EVERY;
            }
            else if (after->begun())
                next = HERE;
            return;
        }
        if (!known || live || !goesOn || nextGone || in.head.empty())
        {
            next = known && !live && goesOn && !nextGone ? COMING : NONE;
            follow = follow && !(known && (live || !goesOn || nextGone));
            return;
        }
        int const rate = max(1, atoi(NNB_DemoHeadGet(in.head, "rate").c_str()));
        follow = follow && NNB_DemoHeadGet(in.head, "live") == "1";
        next = COMING;
        if (!after && !follow && (wanted < ticks - NEXT_FROM * rate || now < nextAt))
            return;
        if (!after)
        {
            if (!nextSince)
                nextSince = now;
            after = new filefeed_t;
            after->url = NNB_DemoPartAddress(url, partNumber(), goesOn);
            after->match = NNB_DemoHeadGet(in.head, "match");
            after->part = goesOn;
            after->follow = follow;
            if (after->url.empty())
                after->fail("it is not beside this one");
        }
        after->update();
        if (after->later)
            after = (filefeed_t *)after->goOn();
        checkAfter();
        if (!after->error.empty())
        {
            delete after;
            after = nullptr;
            nextAt = now + EVERY;
            // (The next map of a live stream may take a while to begin.)
            nextGone = !follow && (!wasLive || now - nextSince > NEXT_WAIT);
            if (follow)
                nextSince = 0;
            follow = false;
        }
        else if (after->begun())
        {
            next = HERE;
            later = follow && after->live;
            if (follow && !later)
            {
                // The match is over: it is watched from here on.
                delete after;
                after = nullptr;
                next = COMING;
                nextSince = 0;
            }
            follow = false;
        }
    }

    nnb_demofeed_t *goOn(void) override
    {
        filefeed_t *const to = after;
        to->wasLive |= wasLive;
        // (What is known of the parts' lengths stays known.)
        to->lengths = lengths;
        to->nexts = nexts;
        to->growing = growing;
        if (known && !live)
            to->lengths[partNumber()] = ticks, to->nexts[partNumber()] = goesOn;
        else if (known)
            to->growing[partNumber()] = { ticks, timerGetFractionalTicks() };
        to->growing.erase(to->partNumber());
        to->later = false;
        after = nullptr;
        if (s_feed == this)
            s_feed = to;
        delete this;
        return to;
    }
};

bool NNB_DemoGrows(const char *path)
{
#ifdef __EMSCRIPTEN__
    (void)path;
    return false;
#else
    enum { MOST = 30 };                // seconds since it was written last
    struct stat st;
    FILE *const f = fopen(path, "rb");
    if (!f)
        return false;
    uint8_t b[NNB_DEMO_CHUNK + NNB_DEMODONE_SIZE] = {};
    bool const ends = !fseek(f, -(long)sizeof(b), SEEK_END) && fread(b, 1, sizeof(b), f) == sizeof(b) && !memcmp(b, "DONE", 4);
    fclose(f);
    return !ends && !stat(path, &st) && time(nullptr) - st.st_mtime < MOST;
#endif
}

nnb_demofeed_t *NNB_DemoFeedOpen(const char *url)
{
    if (s_feed && s_asked == url)
        return s_feed;
    NNB_DemoFeedClose();
    initcrc32table();
    auto const feed = new filefeed_t;
    feed->url = (NNB_DemoIsUrl(url) ? "" : "file://") + std::string(url).substr(0, std::string(url).find('#'));
    feed->follow = !strstr(url, "#t=");        // (that is a moment of this very demo)
    s_feed = feed;
    s_asked = url;
    return NNB_DemoFeedUpdate(s_feed);
}

nnb_demofeed_t *NNB_DemoFeedUpdate(nnb_demofeed_t *feed)
{
    feed->update();
    return feed->later ? feed->goOn() : feed;
}

void NNB_DemoFeedClose(void)
{
    delete s_feed;
    s_feed = nullptr;
}
