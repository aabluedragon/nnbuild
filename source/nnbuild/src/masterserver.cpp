// NNBuild masterserver: a public lobby directory and dual-stack (IPv4/IPv6)
// STUN / NAT hole-punch rendezvous. See masterserver.h.

#include <chrono>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "masterserver.h"
#include "../../glue/nnbtimestamp.h"
#include "compat.h"
#include "baselayer.h"
#include "mmulti.h"   // MMULTI_PROBE_QUERY / MMULTI_PROBE_REPLY

#ifdef _WIN32
# define WIN32_LEAN_AND_MEAN
# include <winsock2.h>
# include <ws2tcpip.h>
# define ms_close closesocket
# define MS_SOCKET SOCKET
#else
# include <unistd.h>
# include <errno.h>
# include <netinet/in.h>
# include <arpa/inet.h>
# include <sys/socket.h>
# include <netdb.h>
# include <sys/time.h>
# include <fcntl.h>
# define ms_close close
# define MS_SOCKET int
# define INVALID_SOCKET (-1)
#endif

// Wire protocol. Every packet starts with this 4-byte tag so stray UDP noise is
// ignored, then a 1-byte message type.
static const char MS_MAGIC[4] = { 'N', 'B', 'M', 'S' };
enum
{
    MS_ADVERTISE      = 0xB0,   // server  -> master : register / heartbeat
    MS_ADVERTISE_STOP = 0xB1,   // server  -> master : going away
    MS_LIST_REQ       = 0xB2,   // client  -> master : send me the list
    MS_LIST_RESP      = 0xB3,   // master  -> client : (chunk of) the list
    MS_STUN_REQ       = 0xB4,   // anyone  -> master : what is my public address?
    MS_STUN_RESP      = 0xB5,   // master  -> sender : your public address is ...
    MS_PUNCH_REQ      = 0xB6,   // client  -> master : arrange a hole-punch to <server>
    MS_PUNCH_NOTIFY   = 0xB7,   // master  -> server : client <addr> wants in, punch to it
    // The list with each match's game, narrowed to one game when the request
    // names one. MS_LIST_REQ / _RESP stay as they are for older programs.
    MS_LIST_REQ2      = 0xB8,   // client  -> master : send me the list [of this game]
    MS_LIST_RESP2     = 0xB9,   // master  -> client : the list, each entry with its game
    // The list with what each match says about itself (its "info", see
    // masterserver.h), in pages. One request is answered with at most
    // MS_LIST3_PACKETS packets; a client that was told of more matches than it
    // has received asks again from where it stopped.
    MS_LIST_REQ3      = 0xBA,   // client  -> master : the list [of this game] from entry <first>
    MS_LIST_RESP3     = 0xBB,   // master  -> client : entries <first>.. of <total>, each with its info
    // NukemNet's lobby (the public one) tries whether a host's game port can be
    // reached, and tells the host after each report. Older hosts leave it.
    MS_STATUS         = 0xBC,   // master  -> server : [server id 4][msliststate_t 1]
};

#define MS_ENTRY_TTL_MS   30000   // drop a server not heard from in this long
#define MS_MAX_ENTRIES    256
#define MS_PKT            1400    // stay under the common path MTU
#define MS_INFO_MAX       480     // a match's info: "key=value" lines, this many bytes at most
#define MS_LIST3_PACKETS  4       // packets in one answer to MS_LIST_REQ3 (keeps a forged request cheap)

// A lobby on the open internet gets abused. Two limits keep it harmless:
//  - Each source address may send MS_RATE_MAX packets per MS_RATE_WINDOW_MS; the
//    rest are dropped unanswered. A list answer is far larger than the request,
//    so without this a forged source address would turn the lobby into a tool
//    for flooding that address. Normal use is a few packets per ten seconds.
//  - One address may hold MS_MAX_PER_ADDR entries, so one machine cannot fill
//    the list.
#define MS_RATE_WINDOW_MS 10000
#define MS_RATE_MAX       60
#define MS_RATE_SLOTS     2048
#define MS_MAX_PER_ADDR   8
// One explicitly configured host may operate multiple game editions.
// The ordinary address and packet limits still apply to every other host.
static struct sockaddr_storage g_multiHost;

// ---------------------------------------------------------------------------
// small helpers
// ---------------------------------------------------------------------------

static uint32_t ms_nowms(void)
{
#ifdef _WIN32
    return (uint32_t)GetTickCount();
#else
    struct timeval tv;
    gettimeofday(&tv, NULL);
    return (uint32_t)(tv.tv_sec * 1000u + tv.tv_usec / 1000u);
#endif
}

static void ms_netinit(void)
{
#ifdef _WIN32
    static int done = 0;
    if (!done) { WSADATA w; WSAStartup(0x0202, &w); done = 1; }
#endif
}

// Open a UDP socket of the given family (AF_INET or AF_INET6). IPv6 sockets are
// bound V6ONLY so IPv4 and IPv6 are handled by separate sockets - macOS won't
// send to IPv4-mapped addresses from a dual-stack socket, so we never rely on
// that. Bind to `port` if >= 0, else an ephemeral port.
static MS_SOCKET ms_opensocket(int family, int32_t port)
{
    ms_netinit();
    MS_SOCKET s = socket(family, SOCK_DGRAM, 0);
    if (s == (MS_SOCKET)INVALID_SOCKET)
        return (MS_SOCKET)INVALID_SOCKET;

    int on = 1;
    setsockopt(s, SOL_SOCKET, SO_REUSEADDR, (const char *)&on, sizeof(on));

    int rc;
    if (family == AF_INET6)
    {
        int v6only = 1;
        setsockopt(s, IPPROTO_IPV6, IPV6_V6ONLY, (const char *)&v6only, sizeof(v6only));
        struct sockaddr_in6 sa;
        Bmemset(&sa, 0, sizeof(sa));
        sa.sin6_family = AF_INET6;
        sa.sin6_addr = in6addr_any;
        sa.sin6_port = htons((uint16_t)(port < 0 ? 0 : port));
        rc = bind(s, (struct sockaddr *)&sa, sizeof(sa));
    }
    else
    {
        struct sockaddr_in sa;
        Bmemset(&sa, 0, sizeof(sa));
        sa.sin_family = AF_INET;
        sa.sin_addr.s_addr = INADDR_ANY;
        sa.sin_port = htons((uint16_t)(port < 0 ? 0 : port));
        rc = bind(s, (struct sockaddr *)&sa, sizeof(sa));
    }
    if (rc != 0)
    {
        ms_close(s);
        return (MS_SOCKET)INVALID_SOCKET;
    }
    return s;
}

static void ms_setnonblock(MS_SOCKET s)
{
#ifdef _WIN32
    u_long nb = 1; ioctlsocket(s, FIONBIO, &nb);
#else
    fcntl(s, F_SETFL, fcntl(s, F_GETFL, 0) | O_NONBLOCK);
#endif
}

// Is a sockaddr_in6 actually an IPv4-mapped address (::ffff:a.b.c.d)?
static int ms_is_v4mapped(const struct sockaddr_in6 *a)
{
    return IN6_IS_ADDR_V4MAPPED(&a->sin6_addr);
}

// Format an address as a connect string usable by the game: "a.b.c.d:port" for
// IPv4 (and IPv4-mapped), "[v6]:port" for real IPv6. `overridePort`, if > 0,
// replaces the address's port (used to advertise the game port rather than the
// ephemeral source port).
static void ms_addr_to_str(const struct sockaddr_storage *ss, int32_t overridePort, char *out, int32_t outlen)
{
    char host[128];
    host[0] = 0;
    int port = 0;
    int isV6 = 0;

    if (ss->ss_family == AF_INET6)
    {
        const struct sockaddr_in6 *a = (const struct sockaddr_in6 *)ss;
        port = ntohs(a->sin6_port);
        if (ms_is_v4mapped(a))
        {
            // pull the trailing 4 bytes out as a v4 dotted quad
            const uint8_t *b = a->sin6_addr.s6_addr + 12;
            Bsnprintf(host, sizeof(host), "%u.%u.%u.%u", b[0], b[1], b[2], b[3]);
        }
        else
        {
            isV6 = 1;
            inet_ntop(AF_INET6, (void *)&a->sin6_addr, host, sizeof(host));
        }
    }
    else if (ss->ss_family == AF_INET)
    {
        const struct sockaddr_in *a = (const struct sockaddr_in *)ss;
        port = ntohs(a->sin_port);
        inet_ntop(AF_INET, (void *)&a->sin_addr, host, sizeof(host));
    }

    if (overridePort > 0)
        port = overridePort;

    if (isV6)
        Bsnprintf(out, outlen, "[%s]:%d", host, port);
    else
        Bsnprintf(out, outlen, "%s:%d", host, port);
}

// Resolve "host[:port]" (IPv4, [IPv6], or hostname) to a sockaddr usable from a
// dual-stack IPv6 socket (IPv4 results come back as ::ffff:a.b.c.d). Returns 1
// on success. defPort is used when the string carries no port. aiFlags goes to
// getaddrinfo: AI_NUMERICHOST accepts only a written-out address and so never
// waits for a name server.
static int ms_resolve_ex(const char *addr, int32_t defPort, struct sockaddr_storage *out, int aiFlags)
{
    char host[256];
    Bstrncpyz(host, addr, sizeof(host));
    char portbuf[16];
    Bsnprintf(portbuf, sizeof(portbuf), "%d", defPort);
    const char *port = portbuf;

    // [ipv6]:port  |  ipv6-with-colons  |  host:port  |  host
    if (host[0] == '[')
    {
        char *close = Bstrchr(host, ']');
        if (close)
        {
            *close = 0;
            memmove(host, host + 1, Bstrlen(host + 1) + 1);
            if (close[1] == ':') port = close + 2;
        }
    }
    else
    {
        char *colon = Bstrchr(host, ':');
        // a lone colon means host:port; multiple colons means a bare IPv6 literal
        if (colon && !Bstrchr(colon + 1, ':'))
        {
            *colon = 0;
            port = colon + 1;
        }
    }

    struct addrinfo hints, *res = NULL;
    Bmemset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_UNSPEC;    // native IPv4 or IPv6 (no IPv4-mapped; macOS won't send to those)
    hints.ai_socktype = SOCK_DGRAM;
    hints.ai_flags = aiFlags;
    ms_netinit();
    if (getaddrinfo(host, port, &hints, &res) != 0 || !res)
        return 0;
    Bmemcpy(out, res->ai_addr, res->ai_addrlen);
    freeaddrinfo(res);
    return 1;
}

static int ms_resolve(const char *addr, int32_t defPort, struct sockaddr_storage *out)
{
    return ms_resolve_ex(addr, defPort, out, 0);
}

// Resolve "host[:port]" to its IPv4 and/or IPv6 endpoints (both, when the name
// has them). Fills out4/out6 and sets *have4/*have6. Returns 1 if at least one
// family resolved. Used to advertise a server over both families.
static int ms_resolve_both(const char *addr, int32_t defPort,
                           struct sockaddr_storage *out4, int *have4,
                           struct sockaddr_storage *out6, int *have6)
{
    *have4 = *have6 = 0;

    char host[256];
    Bstrncpyz(host, addr, sizeof(host));
    char portbuf[16];
    Bsnprintf(portbuf, sizeof(portbuf), "%d", defPort);
    const char *port = portbuf;

    if (host[0] == '[')
    {
        char *close = Bstrchr(host, ']');
        if (close)
        {
            *close = 0;
            memmove(host, host + 1, Bstrlen(host + 1) + 1);
            if (close[1] == ':') port = close + 2;
        }
    }
    else
    {
        char *colon = Bstrchr(host, ':');
        if (colon && !Bstrchr(colon + 1, ':'))
        {
            *colon = 0;
            port = colon + 1;
        }
    }

    struct addrinfo hints, *res = NULL;
    Bmemset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_DGRAM;
    ms_netinit();
    if (getaddrinfo(host, port, &hints, &res) != 0 || !res)
        return 0;

    for (struct addrinfo *ai = res; ai; ai = ai->ai_next)
    {
        if (ai->ai_family == AF_INET && !*have4)
        {
            Bmemcpy(out4, ai->ai_addr, ai->ai_addrlen);
            *have4 = 1;
        }
        else if (ai->ai_family == AF_INET6 && !*have6)
        {
            Bmemcpy(out6, ai->ai_addr, ai->ai_addrlen);
            *have6 = 1;
        }
    }
    freeaddrinfo(res);
    return (*have4 || *have6);
}

// ---------------------------------------------------------------------------
// masterserver: the standalone directory / STUN process
// ---------------------------------------------------------------------------

struct ms_entry_t
{
    uint32_t serverId;             // random per-server-instance id (merges v4+v6)
    struct sockaddr_storage src4;  // public IPv4 advertise endpoint (family 0 = none)
    struct sockaddr_storage src6;  // public IPv6 advertise endpoint (family 0 = none)
    uint16_t gameport;             // the port the game actually listens on
    uint8_t players, maxplayers;
    char name[32];
    char map[48];
    char game[24];                 // "" when the server did not say
    char info[MS_INFO_MAX];        // "key=value" lines, "" from a server that sends none
    uint32_t lastseen;
    int used;
};

static ms_entry_t g_ent[MS_MAX_ENTRIES];

// The masterserver's two listening sockets, so a reply can always leave on the
// socket matching the destination family (a v4 socket can't send to a v6 peer,
// and vice-versa) - needed when a punch request arrives on one family but must
// notify a server registered on the other.
static MS_SOCKET g_msSock4 = (MS_SOCKET)INVALID_SOCKET;
static MS_SOCKET g_msSock6 = (MS_SOCKET)INVALID_SOCKET;

// The exact sockaddr length for a family - macOS rejects sends with the padded
// sockaddr_storage length for an IPv4 address.
static socklen_t ms_sslen(const struct sockaddr_storage *ss)
{
    return ss->ss_family == AF_INET6 ? sizeof(struct sockaddr_in6) : sizeof(struct sockaddr_in);
}

// Send to dst on whichever listening socket matches its family.
static void ms_send_family(const struct sockaddr_storage *dst, const void *buf, int len)
{
    MS_SOCKET s = (dst->ss_family == AF_INET6) ? g_msSock6 : g_msSock4;
    if (s != (MS_SOCKET)INVALID_SOCKET)
        sendto(s, (const char *)buf, len, 0, (struct sockaddr *)dst, ms_sslen(dst));
}

static int ms_sameaddr(const struct sockaddr_storage *a, const struct sockaddr_storage *b)
{
    if (a->ss_family != b->ss_family) return 0;
    if (a->ss_family == AF_INET6)
    {
        const struct sockaddr_in6 *x = (const struct sockaddr_in6 *)a, *y = (const struct sockaddr_in6 *)b;
        return x->sin6_port == y->sin6_port && !Bmemcmp(&x->sin6_addr, &y->sin6_addr, sizeof(x->sin6_addr));
    }
    const struct sockaddr_in *x = (const struct sockaddr_in *)a, *y = (const struct sockaddr_in *)b;
    return x->sin_port == y->sin_port && x->sin_addr.s_addr == y->sin_addr.s_addr;
}

static void ms_expire(uint32_t now)
{
    for (int i = 0; i < MS_MAX_ENTRIES; i++)
        if (g_ent[i].used && (now - g_ent[i].lastseen) > MS_ENTRY_TTL_MS)
        {
            // A server that stopped pinging (crashed / lost link) without a clean
            // stop - drop it once it goes stale so the list only shows live hosts.
            const struct sockaddr_storage *ss = g_ent[i].src4.ss_family ? &g_ent[i].src4 : &g_ent[i].src6;
            char a[128]; ms_addr_to_str(ss, g_ent[i].gameport, a, sizeof(a));
            LOG_F(INFO, "masterserver: - %s \"%s\" (timed out)", a, g_ent[i].name);
            g_ent[i].used = 0;
        }
}

// read a length-prefixed (1 byte) string into dst
static int ms_getstr(const uint8_t *buf, int len, int *pos, char *dst, int dstsz)
{
    if (*pos >= len) return 0;
    int n = buf[(*pos)++];
    if (*pos + n > len) return 0;
    int c = n < dstsz - 1 ? n : dstsz - 1;
    Bmemcpy(dst, buf + *pos, c);
    dst[c] = 0;
    *pos += n;
    return 1;
}

static int ms_putstr(uint8_t *buf, int *pos, int cap, const char *s)
{
    int n = (int)Bstrlen(s);
    if (n > 100) n = 100;   // room for long IPv6 [addr]:port strings
    if (*pos + 1 + n > cap) return 0;
    buf[(*pos)++] = (uint8_t)n;
    Bmemcpy(buf + *pos, s, n);
    *pos += n;
    return 1;
}

// The same with a two-byte length, for a match's info.
static int ms_getstr16(const uint8_t *buf, int len, int *pos, char *dst, int dstsz)
{
    if (*pos + 2 > len) return 0;
    int n = buf[*pos] | (buf[*pos + 1] << 8);
    *pos += 2;
    if (*pos + n > len) return 0;
    int c = n < dstsz - 1 ? n : dstsz - 1;
    Bmemcpy(dst, buf + *pos, c);
    dst[c] = 0;
    *pos += n;
    return 1;
}

static int ms_putstr16(uint8_t *buf, int *pos, int cap, const char *s)
{
    int n = (int)Bstrlen(s);
    if (n > MS_INFO_MAX - 1) n = MS_INFO_MAX - 1;
    if (*pos + 2 + n > cap) return 0;
    buf[(*pos)++] = (uint8_t)(n & 0xff);
    buf[(*pos)++] = (uint8_t)(n >> 8);
    Bmemcpy(buf + *pos, s, n);
    *pos += n;
    return 1;
}

// Same machine, whatever the port? IPv6 compares the first 64 bits, the part a
// single site is given.
static int ms_sameip(const struct sockaddr_storage *a, const struct sockaddr_storage *b, bool exact = false)
{
    if (a->ss_family != b->ss_family) return 0;
    if (a->ss_family == AF_INET6)
    {
        const struct sockaddr_in6 *x = (const struct sockaddr_in6 *)a, *y = (const struct sockaddr_in6 *)b;
        return !Bmemcmp(&x->sin6_addr, &y->sin6_addr, exact ? sizeof(x->sin6_addr) : 8);
    }
    const struct sockaddr_in *x = (const struct sockaddr_in *)a, *y = (const struct sockaddr_in *)b;
    return x->sin_addr.s_addr == y->sin_addr.s_addr;
}

// The per-address packet budget (see MS_RATE_MAX). The table is indexed by a hash
// of the address; two addresses landing on one slot simply share a window.
struct ms_rate_t
{
    uint32_t key, windowStart, count;
};
static ms_rate_t g_rate[MS_RATE_SLOTS];

static int ms_rate_ok(const struct sockaddr_storage *from, uint32_t now)
{
    uint32_t key = 2166136261u;
    const uint8_t *bytes;
    int len;
    if (from->ss_family == AF_INET6)
    {
        bytes = ((const struct sockaddr_in6 *)from)->sin6_addr.s6_addr;
        len = ms_is_v4mapped((const struct sockaddr_in6 *)from) ? 16 : 8;
    }
    else
    {
        bytes = (const uint8_t *)&((const struct sockaddr_in *)from)->sin_addr;
        len = 4;
    }
    for (int i = 0; i < len; i++) key = (key ^ bytes[i]) * 16777619u;
    if (!key) key = 1;

    ms_rate_t *r = &g_rate[key % MS_RATE_SLOTS];
    if (r->key != key || (now - r->windowStart) > MS_RATE_WINDOW_MS)
    {
        r->key = key;
        r->windowStart = now;
        r->count = 0;
    }
    return ++r->count <= MS_RATE_MAX;
}

// Names and map names come from strangers and end up in the log and on players'
// screens: keep printable ASCII only.
static void ms_clean(char *s)
{
    for (; *s; s++)
        if ((unsigned char)*s < 32 || (unsigned char)*s > 126) *s = '?';
}

// A match's info is lines of "key=value". The line breaks stay; the rest is
// held to printable ASCII like every other text from strangers.
static void ms_clean_info(char *s)
{
    for (; *s; s++)
        if (*s != '\n' && ((unsigned char)*s < 32 || (unsigned char)*s > 126)) *s = '?';
}

// Handle one validated (magic-checked) packet. Replies go out the socket the
// request arrived on, so v4 stays v4 and v6 stays v6.
static void ms_process(MS_SOCKET s, const uint8_t *buf, int n, const struct sockaddr_storage *from, socklen_t fromlen)
{
    uint32_t now = ms_nowms();
    const uint8_t type = buf[4];
    int pos = 5;

    if (type == MS_ADVERTISE)
    {
        if (pos + 8 > n) return;
        uint16_t gameport = (uint16_t)(buf[pos] | (buf[pos + 1] << 8)); pos += 2;
        uint8_t players = buf[pos++];
        uint8_t maxp = buf[pos++];
        uint32_t serverId = (uint32_t)(buf[pos] | (buf[pos+1] << 8) | (buf[pos+2] << 16) | ((uint32_t)buf[pos+3] << 24));
        pos += 4;
        char name[32] = "", map[48] = "", game[24] = "", info[MS_INFO_MAX] = "";
        ms_getstr(buf, n, &pos, name, sizeof(name));
        ms_getstr(buf, n, &pos, map, sizeof(map));
        ms_getstr(buf, n, &pos, game, sizeof(game));   // absent from older servers
        ms_getstr16(buf, n, &pos, info, sizeof(info)); // absent from servers older still than that
        ms_clean(name);
        ms_clean(map);
        ms_clean(game);
        ms_clean_info(info);

        // One logical server may advertise from both its IPv4 and IPv6 endpoint;
        // merge those by serverId into a single entry that carries both. Match an
        // existing entry by serverId. A process restart changes that ID,
        // but the same address and game port are still one join target.
        // Replacing its row also prevents a restart exhausting the IP limit.
        int slot = -1, freeSlot = -1, fromThisAddr = 0;
        for (int i = 0; i < MS_MAX_ENTRIES; i++)
        {
            if (g_ent[i].used)
            {
                if (g_ent[i].serverId == serverId) { slot = i; break; }
                if (g_ent[i].gameport == gameport
                    && (ms_sameip(&g_ent[i].src4, from, true) || ms_sameip(&g_ent[i].src6, from, true)))
                {
                    slot = i;
                    break;
                }
                if (ms_sameip(&g_ent[i].src4, from) || ms_sameip(&g_ent[i].src6, from)) fromThisAddr++;
            }
            else if (freeSlot < 0) freeSlot = i;
        }
        int const limit = ms_sameip(&g_multiHost, from, true) ? 2 * MS_MAX_PER_ADDR : MS_MAX_PER_ADDR;
        if (slot < 0 && fromThisAddr >= limit)
            return;   // this address already lists as many servers as one address may
        if (slot < 0) slot = freeSlot;
        if (slot >= 0)
        {
            int fresh = !g_ent[slot].used || g_ent[slot].serverId != serverId;
            if (fresh)
            {
                Bmemset(&g_ent[slot], 0, sizeof(g_ent[slot]));
                g_ent[slot].serverId = serverId;
            }
            g_ent[slot].used = 1;
            // Record this advertise's endpoint in the matching family slot.
            int hadFamily;
            if (from->ss_family == AF_INET6)
            {
                hadFamily = (g_ent[slot].src6.ss_family != 0);
                g_ent[slot].src6 = *from;
            }
            else
            {
                hadFamily = (g_ent[slot].src4.ss_family != 0);
                g_ent[slot].src4 = *from;
            }
            g_ent[slot].gameport = gameport;
            g_ent[slot].players = players;
            g_ent[slot].maxplayers = maxp;
            Bstrncpyz(g_ent[slot].name, name, sizeof(g_ent[slot].name));
            Bstrncpyz(g_ent[slot].map, map, sizeof(g_ent[slot].map));
            Bstrncpyz(g_ent[slot].game, game, sizeof(g_ent[slot].game));
            Bstrncpyz(g_ent[slot].info, info, sizeof(g_ent[slot].info));
            g_ent[slot].lastseen = now;
            if (fresh || !hadFamily)
            {
                char a[128]; ms_addr_to_str(from, gameport, a, sizeof(a));
                LOG_F(INFO, "masterserver: + %s \"%s\" (%s) [%s]", a, name, map, game[0] ? game : "?");
            }
        }
    }
    else if (type == MS_ADVERTISE_STOP)
    {
        // Match by serverId when present (clears both families at once); fall
        // back to source-address match for older stop packets.
        uint32_t serverId = 0;
        int haveId = (pos + 4 <= n);
        if (haveId)
            serverId = (uint32_t)(buf[pos] | (buf[pos+1] << 8) | (buf[pos+2] << 16) | ((uint32_t)buf[pos+3] << 24));
        for (int i = 0; i < MS_MAX_ENTRIES; i++)
        {
            if (!g_ent[i].used) continue;
            if (haveId ? (g_ent[i].serverId == serverId)
                       : (ms_sameaddr(&g_ent[i].src4, from) || ms_sameaddr(&g_ent[i].src6, from)))
            {
                const struct sockaddr_storage *ss = g_ent[i].src4.ss_family ? &g_ent[i].src4 : &g_ent[i].src6;
                char a[128]; ms_addr_to_str(ss, g_ent[i].gameport, a, sizeof(a));
                LOG_F(INFO, "masterserver: - %s \"%s\" (going away)", a, g_ent[i].name);
                g_ent[i].used = 0;
            }
        }
    }
    else if (type == MS_LIST_REQ || type == MS_LIST_REQ2)
    {
        // The newer request may name a game; then only its matches are sent.
        // The newer answer also carries each match's game.
        int const withGame = (type == MS_LIST_REQ2);
        char wanted[24] = "";
        if (withGame)
        {
            ms_getstr(buf, n, &pos, wanted, sizeof(wanted));
            ms_clean(wanted);
        }

        uint8_t out[MS_PKT];
        Bmemcpy(out, MS_MAGIC, 4);
        out[4] = withGame ? MS_LIST_RESP2 : MS_LIST_RESP;
        int op = 6;   // out[5] = count (filled below)
        int count = 0;
        for (int i = 0; i < MS_MAX_ENTRIES && op < (int)sizeof(out) - 190; i++)
        {
            if (!g_ent[i].used) continue;
            if (wanted[0] && Bstrcasecmp(wanted, g_ent[i].game)) continue;
            char a4[128] = "", a6[128] = "";
            if (g_ent[i].src4.ss_family) ms_addr_to_str(&g_ent[i].src4, g_ent[i].gameport, a4, sizeof(a4));
            if (g_ent[i].src6.ss_family) ms_addr_to_str(&g_ent[i].src6, g_ent[i].gameport, a6, sizeof(a6));
            int save = op;
            if (!ms_putstr(out, &op, sizeof(out), a4)) { op = save; break; }   // IPv4 (may be "")
            if (!ms_putstr(out, &op, sizeof(out), a6)) { op = save; break; }   // IPv6 (may be "")
            if (op + 2 > (int)sizeof(out)) { op = save; break; }
            out[op++] = g_ent[i].players;
            out[op++] = g_ent[i].maxplayers;
            if (!ms_putstr(out, &op, sizeof(out), g_ent[i].name)) { op = save; break; }
            if (!ms_putstr(out, &op, sizeof(out), g_ent[i].map)) { op = save; break; }
            if (withGame && !ms_putstr(out, &op, sizeof(out), g_ent[i].game)) { op = save; break; }
            count++;
        }
        out[5] = (uint8_t)count;
        sendto(s, (char *)out, op, 0, (struct sockaddr *)from, fromlen);
    }
    else if (type == MS_LIST_REQ3)
    {
        char wanted[24] = "";
        ms_getstr(buf, n, &pos, wanted, sizeof(wanted));
        ms_clean(wanted);
        int first = 0;
        if (pos + 2 <= n) first = buf[pos] | (buf[pos + 1] << 8);

        // The matches asked for, in the order of the table.
        int16_t match[MS_MAX_ENTRIES];
        int total = 0;
        for (int i = 0; i < MS_MAX_ENTRIES; i++)
            if (g_ent[i].used && (!wanted[0] || !Bstrcasecmp(wanted, g_ent[i].game)))
                match[total++] = (int16_t)i;
        if (first > total) first = total;

        // [total 2][first 2][count 1] and the entries. An empty list is one
        // packet with no entries, so that the client knows it was heard.
        int at = first;
        for (int packet = 0; packet < MS_LIST3_PACKETS && (at < total || packet == 0); packet++)
        {
            uint8_t out[MS_PKT];
            Bmemcpy(out, MS_MAGIC, 4);
            out[4] = MS_LIST_RESP3;
            out[5] = (uint8_t)(total & 0xff); out[6] = (uint8_t)(total >> 8);
            out[7] = (uint8_t)(at & 0xff);    out[8] = (uint8_t)(at >> 8);
            int op = 10, count = 0;   // out[9] = count (filled below)
            for (; at < total && count < 255; at++)
            {
                const ms_entry_t *e = &g_ent[match[at]];
                char a4[128] = "", a6[128] = "";
                if (e->src4.ss_family) ms_addr_to_str(&e->src4, e->gameport, a4, sizeof(a4));
                if (e->src6.ss_family) ms_addr_to_str(&e->src6, e->gameport, a6, sizeof(a6));
                int save = op, ok = 1;
                ok = ok && ms_putstr(out, &op, sizeof(out), a4);
                ok = ok && ms_putstr(out, &op, sizeof(out), a6);
                if (ok && op + 2 <= (int)sizeof(out)) { out[op++] = e->players; out[op++] = e->maxplayers; } else ok = 0;
                ok = ok && ms_putstr(out, &op, sizeof(out), e->name);
                ok = ok && ms_putstr(out, &op, sizeof(out), e->map);
                ok = ok && ms_putstr(out, &op, sizeof(out), e->game);
                ok = ok && ms_putstr16(out, &op, sizeof(out), e->info);
                if (!ok) { op = save; break; }   // this one starts the next packet
                count++;
            }
            out[9] = (uint8_t)count;
            sendto(s, (char *)out, op, 0, (struct sockaddr *)from, fromlen);
        }
    }
    else if (type == MS_STUN_REQ)
    {
        uint8_t out[160];
        Bmemcpy(out, MS_MAGIC, 4);
        out[4] = MS_STUN_RESP;
        int op = 5;
        char a[128]; ms_addr_to_str(from, 0, a, sizeof(a));
        ms_putstr(out, &op, sizeof(out), a);
        sendto(s, (char *)out, op, 0, (struct sockaddr *)from, fromlen);
    }
    else if (type == MS_PUNCH_REQ)
    {
        // A client wants to reach a server it saw in the list. Find that server
        // and tell it to punch a hole toward this client; also tell the client
        // the server's address so it keeps handshaking there.
        char target[128] = "";
        ms_getstr(buf, n, &pos, target, sizeof(target));
        for (int i = 0; i < MS_MAX_ENTRIES; i++)
        {
            if (!g_ent[i].used) continue;
            // The client may be trying either the v4 or v6 address; punch out the
            // matching family's endpoint.
            char a4[128] = "", a6[128] = "";
            if (g_ent[i].src4.ss_family) ms_addr_to_str(&g_ent[i].src4, g_ent[i].gameport, a4, sizeof(a4));
            if (g_ent[i].src6.ss_family) ms_addr_to_str(&g_ent[i].src6, g_ent[i].gameport, a6, sizeof(a6));
            const struct sockaddr_storage *srv;
            const char *a;
            if (a4[0] && !Bstrcmp(a4, target)) { srv = &g_ent[i].src4; a = a4; }
            else if (a6[0] && !Bstrcmp(a6, target)) { srv = &g_ent[i].src6; a = a6; }
            else continue;

            char cliAddr[128]; ms_addr_to_str(from, 0, cliAddr, sizeof(cliAddr));
            uint8_t out[192];
            Bmemcpy(out, MS_MAGIC, 4); out[4] = MS_PUNCH_NOTIFY;
            int op = 5; ms_putstr(out, &op, sizeof(out), cliAddr);
            // The server may be registered on the other family than the request
            // arrived on, so send the notify out the matching-family socket.
            ms_send_family(srv, out, op);

            uint8_t r[192];
            Bmemcpy(r, MS_MAGIC, 4); r[4] = MS_STUN_RESP;
            int rp = 5; ms_putstr(r, &rp, sizeof(r), a);
            sendto(s, (char *)r, rp, 0, (struct sockaddr *)from, fromlen);

            LOG_F(INFO, "masterserver: punch %s <-> %s", cliAddr, a);
            break;
        }
    }
}

// ---------------------------------------------------------------------------
// The list for web pages
// ---------------------------------------------------------------------------
// A web page cannot send the UDP packets above. For those the lobby also
// answers plain HTTP on the same port number over TCP:
//
//     GET /list.json            every match
//     GET /list.json?game=duke  the matches of one game
//
// The answer is JSON, and any page may read it (Access-Control-Allow-Origin).
// A page served over https can only ask over https, so a public lobby puts a
// web server with a certificate in front of this (docs: lobby server).
// Nothing here may hold up the UDP side: a connection gets a few seconds to
// send its request, the answer is handed to the system in one piece, and no
// call waits.

#define MS_HTTP_CONNS      32
#define MS_HTTP_REQ_MAX    2048
#define MS_HTTP_BODY_MAX   (160 * 1024)
#define MS_HTTP_WAIT_MS    4000    // for the request to arrive
#define MS_HTTP_LINGER_MS  2000    // for the other side to take the answer and close

struct ms_http_t
{
    MS_SOCKET sock;
    int       used, answered, len;
    uint32_t  deadline;
    char      req[MS_HTTP_REQ_MAX];
};
static ms_http_t g_http[MS_HTTP_CONNS];

static MS_SOCKET ms_opentcp(int family, int32_t port)
{
    ms_netinit();
    MS_SOCKET s = socket(family, SOCK_STREAM, 0);
    if (s == (MS_SOCKET)INVALID_SOCKET)
        return (MS_SOCKET)INVALID_SOCKET;

    int on = 1;
    setsockopt(s, SOL_SOCKET, SO_REUSEADDR, (const char *)&on, sizeof(on));

    int rc;
    if (family == AF_INET6)
    {
        setsockopt(s, IPPROTO_IPV6, IPV6_V6ONLY, (const char *)&on, sizeof(on));
        struct sockaddr_in6 sa;
        Bmemset(&sa, 0, sizeof(sa));
        sa.sin6_family = AF_INET6;
        sa.sin6_addr = in6addr_any;
        sa.sin6_port = htons((uint16_t)port);
        rc = bind(s, (struct sockaddr *)&sa, sizeof(sa));
    }
    else
    {
        struct sockaddr_in sa;
        Bmemset(&sa, 0, sizeof(sa));
        sa.sin_family = AF_INET;
        sa.sin_addr.s_addr = INADDR_ANY;
        sa.sin_port = htons((uint16_t)port);
        rc = bind(s, (struct sockaddr *)&sa, sizeof(sa));
    }
    if (rc != 0 || listen(s, 16) != 0)
    {
        ms_close(s);
        return (MS_SOCKET)INVALID_SOCKET;
    }
    ms_setnonblock(s);
    return s;
}

// Text into a JSON string. What is stored is printable ASCII already.
static void ms_json_str(std::string &out, const char *s, size_t n)
{
    out += '"';
    for (size_t i = 0; i < n; i++)
    {
        unsigned char const c = (unsigned char)s[i];
        if (c == '"' || c == '\\') { out += '\\'; out += (char)c; }
        else if (c < 32 || c > 126) out += '?';
        else out += (char)c;
    }
    out += '"';
}

static void ms_json_str(std::string &out, const char *s) { ms_json_str(out, s, Bstrlen(s)); }

// The list as JSON: {"count":N,"servers":[{...},...]}. Each match's info lines
// become the members of its "info" object.
static void ms_json_list(std::string &out, const char *wanted)
{
    int count = 0, truncated = 0;
    std::string servers;

    for (int i = 0; i < MS_MAX_ENTRIES; i++)
    {
        const ms_entry_t *e = &g_ent[i];
        if (!e->used || (wanted[0] && Bstrcasecmp(wanted, e->game))) continue;
        if (servers.size() > MS_HTTP_BODY_MAX - 2048) { truncated = 1; break; }

        char a4[128] = "", a6[128] = "";
        if (e->src4.ss_family) ms_addr_to_str(&e->src4, e->gameport, a4, sizeof(a4));
        if (e->src6.ss_family) ms_addr_to_str(&e->src6, e->gameport, a6, sizeof(a6));

        if (count++) servers += ',';
        servers += "{\"name\":";      ms_json_str(servers, e->name);
        servers += ",\"game\":";      ms_json_str(servers, e->game);
        servers += ",\"address\":";   ms_json_str(servers, a4);
        servers += ",\"address6\":";  ms_json_str(servers, a6);
        servers += ",\"players\":" + std::to_string((int)e->players);
        servers += ",\"maxplayers\":" + std::to_string((int)e->maxplayers);
        servers += ",\"map\":";       ms_json_str(servers, e->map);
        servers += ",\"info\":{";
        int members = 0;
        for (const char *line = e->info; *line; )
        {
            const char *end = Bstrchr(line, '\n');
            size_t const len = end ? (size_t)(end - line) : Bstrlen(line);
            const char *eq = (const char *)memchr(line, '=', len);
            if (eq && eq != line)
            {
                if (members++) servers += ',';
                ms_json_str(servers, line, (size_t)(eq - line));
                servers += ':';
                ms_json_str(servers, eq + 1, len - (size_t)(eq + 1 - line));
            }
            line += len + (end ? 1 : 0);
        }
        servers += "}}";
    }

    out = "{\"count\":" + std::to_string(count) + (truncated ? ",\"truncated\":true" : "") + ",\"servers\":[" + servers + "]}\n";
}

static void ms_http_close(ms_http_t *c)
{
    ms_close(c->sock);
    c->used = 0;
}

// The whole request has arrived: answer it. The answer is handed to the
// system in one call that does not wait; the send buffer is made large enough
// for it first. Then the connection is only waited on to close.
static void ms_http_answer(ms_http_t *c, uint32_t now)
{
    std::string body, status = "200 OK", type = "application/json";
    char path[256] = "";
    if (Bstrncmp(c->req, "GET ", 4) == 0)
    {
        const char *from = c->req + 4, *to = from;
        while (*to && *to != ' ' && *to != '\r' && *to != '\n') to++;
        size_t const n = min((size_t)(to - from), sizeof(path) - 1);
        Bmemcpy(path, from, n);
        path[n] = 0;
    }

    char *query = Bstrchr(path, '?');
    if (query) *query++ = 0;

    if (!Bstrcmp(path, "/list.json"))
    {
        char wanted[24] = "";
        for (const char *q = query; q && *q; )
        {
            const char *amp = Bstrchr(q, '&');
            size_t const len = amp ? (size_t)(amp - q) : Bstrlen(q);
            if (len > 5 && !Bstrncmp(q, "game=", 5))
            {
                size_t const n = min(len - 5, sizeof(wanted) - 1);
                Bmemcpy(wanted, q + 5, n);
                wanted[n] = 0;
            }
            q += len + (amp ? 1 : 0);
        }
        ms_clean(wanted);
        ms_json_list(body, wanted);
    }
    else if (!Bstrcmp(path, "/"))
    {
        type = "text/plain";
        body = "NNBuild lobby. The list of matches: /list.json (one game: /list.json?game=duke)\n";
    }
    else
    {
        status = "404 Not Found";
        type = "text/plain";
        body = "Not found. The list of matches is at /list.json\n";
    }

    std::string const answer = "HTTP/1.1 " + status + "\r\nContent-Type: " + type +
                               "\r\nContent-Length: " + std::to_string(body.size()) +
                               "\r\nAccess-Control-Allow-Origin: *\r\nCache-Control: no-store\r\nConnection: close\r\n\r\n" + body;

    int const sndbuf = (int)answer.size() + 4096;
    setsockopt(c->sock, SOL_SOCKET, SO_SNDBUF, (const char *)&sndbuf, sizeof(sndbuf));
#ifdef MSG_NOSIGNAL
    send(c->sock, answer.data(), (int)answer.size(), MSG_NOSIGNAL);
#else
    send(c->sock, answer.data(), (int)answer.size(), 0);
#endif
    shutdown(c->sock, 1);   // no more to send (SHUT_WR / SD_SEND)

    c->answered = 1;
    c->deadline = now + MS_HTTP_LINGER_MS;
}

// This machine itself? A web server in front of the lobby (the https side of a
// public lobby) connects from here on behalf of everyone, and limits its
// visitors itself; the lobby's own limit per address would lump them together.
static int ms_is_loopback(const struct sockaddr_storage *ss)
{
    if (ss->ss_family == AF_INET)
        return (ntohl(((const struct sockaddr_in *)ss)->sin_addr.s_addr) >> 24) == 127;
    if (ss->ss_family == AF_INET6)
    {
        const struct sockaddr_in6 *a = (const struct sockaddr_in6 *)ss;
        if (IN6_IS_ADDR_LOOPBACK(&a->sin6_addr)) return 1;
        return ms_is_v4mapped(a) && a->sin6_addr.s6_addr[12] == 127;
    }
    return 0;
}

static void ms_http_accept(MS_SOCKET listener, uint32_t now)
{
    struct sockaddr_storage from;
    socklen_t fromlen = sizeof(from);
    MS_SOCKET const s = accept(listener, (struct sockaddr *)&from, &fromlen);
    if (s == (MS_SOCKET)INVALID_SOCKET)
        return;

    ms_http_t *slot = NULL;
    for (int i = 0; i < MS_HTTP_CONNS && !slot; i++)
        if (!g_http[i].used) slot = &g_http[i];

    // The same limit per address as for packets, and no more at once than there are places.
    if (!slot || (!ms_is_loopback(&from) && !ms_rate_ok(&from, now)))
    {
        ms_close(s);
        return;
    }

    ms_setnonblock(s);
    slot->sock = s;
    slot->used = 1;
    slot->answered = 0;
    slot->len = 0;
    slot->deadline = now + MS_HTTP_WAIT_MS;
}

static void ms_http_read(ms_http_t *c, uint32_t now)
{
    char buf[1024];
    int const n = (int)recv(c->sock, buf, sizeof(buf), 0);
    if (n == 0) { ms_http_close(c); return; }   // closed by the other side
    if (n < 0)
    {
        // Nothing to read yet is not an error; anything else ends the connection.
#ifdef _WIN32
        bool const later = WSAGetLastError() == WSAEWOULDBLOCK;
#else
        int const err = errno;
        bool later = err == EAGAIN || err == EINTR;
# if EWOULDBLOCK != EAGAIN
        later = later || err == EWOULDBLOCK;
# endif
#endif
        if (!later) ms_http_close(c);
        return;
    }
    if (c->answered)
        return;   // whatever follows the request is not looked at

    int const room = MS_HTTP_REQ_MAX - 1 - c->len;
    Bmemcpy(c->req + c->len, buf, min(n, room));
    c->len += min(n, room);
    c->req[c->len] = 0;

    // A request ends with an empty line. One that does not fit is answered anyway.
    if (Bstrstr(c->req, "\r\n\r\n") || Bstrstr(c->req, "\n\n") || c->len >= MS_HTTP_REQ_MAX - 1)
        ms_http_answer(c, now);
}

void Masterserver_Run(int32_t port)
{
    if (port <= 0) port = MASTERSERVER_DEFAULT_PORT;
    g_multiHost = {};
    char const *const multi = getenv("NNB_LOBBY_MULTIHOST");
    if (multi && *multi)
    {
        if (ms_resolve_ex(multi, port, &g_multiHost, AI_NUMERICHOST))
            LOG_F(INFO, "Lobby accepts up to %d matches from %s", 2 * MS_MAX_PER_ADDR, multi);
        else
            LOG_F(WARNING, "Ignoring invalid NNB_LOBBY_MULTIHOST address");
    }

    // Separate IPv4 and IPv6 sockets (a dual-stack socket can't reliably reply to
    // IPv4-mapped peers on macOS).
    MS_SOCKET s4 = ms_opensocket(AF_INET, port);
    MS_SOCKET s6 = ms_opensocket(AF_INET6, port);
    if (s4 == (MS_SOCKET)INVALID_SOCKET && s6 == (MS_SOCKET)INVALID_SOCKET)
    {
        LOG_F(ERROR, "masterserver: could not bind UDP port %d", port);
        return;
    }
    if (s4 != (MS_SOCKET)INVALID_SOCKET) ms_setnonblock(s4);
    if (s6 != (MS_SOCKET)INVALID_SOCKET) ms_setnonblock(s6);
    g_msSock4 = s4;
    g_msSock6 = s6;
    LOG_F(INFO, "NNBuild masterserver listening on UDP %d (IPv4:%s IPv6:%s)", port,
          s4 != (MS_SOCKET)INVALID_SOCKET ? "on" : "off", s6 != (MS_SOCKET)INVALID_SOCKET ? "on" : "off");

    // The list for web pages, over HTTP on the same port number (TCP). The
    // lobby does its work without it, so a port that is taken is only noted.
    MS_SOCKET const h4 = ms_opentcp(AF_INET, port), h6 = ms_opentcp(AF_INET6, port);
    if (h4 != (MS_SOCKET)INVALID_SOCKET || h6 != (MS_SOCKET)INVALID_SOCKET)
        LOG_F(INFO, "The list for web pages: http://<this host>:%d/list.json (IPv4:%s IPv6:%s)", port,
              h4 != (MS_SOCKET)INVALID_SOCKET ? "on" : "off", h6 != (MS_SOCKET)INVALID_SOCKET ? "on" : "off");
    else
        LOG_F(WARNING, "masterserver: could not listen on TCP port %d; web pages cannot ask for the list", port);

    uint32_t lastExpire = ms_nowms();
    MS_SOCKET socks[2] = { s4, s6 };
    MS_SOCKET listeners[2] = { h4, h6 };

    for (;;)
    {
        fd_set rf;
        FD_ZERO(&rf);
        int maxfd = 0;
        for (int k = 0; k < 2; k++)
        {
            if (socks[k] != (MS_SOCKET)INVALID_SOCKET)
            {
                FD_SET(socks[k], &rf);
                if ((int)socks[k] > maxfd) maxfd = (int)socks[k];
            }
            if (listeners[k] != (MS_SOCKET)INVALID_SOCKET)
            {
                FD_SET(listeners[k], &rf);
                if ((int)listeners[k] > maxfd) maxfd = (int)listeners[k];
            }
        }
        for (int i = 0; i < MS_HTTP_CONNS; i++)
            if (g_http[i].used)
            {
                FD_SET(g_http[i].sock, &rf);
                if ((int)g_http[i].sock > maxfd) maxfd = (int)g_http[i].sock;
            }

        struct timeval tv = { 1, 0 };
        select(maxfd + 1, &rf, NULL, NULL, &tv);

        uint32_t now = ms_nowms();
        if (now - lastExpire > 2000) { ms_expire(now); lastExpire = now; }

        for (int i = 0; i < MS_HTTP_CONNS; i++)
        {
            ms_http_t *c = &g_http[i];
            if (!c->used) continue;
            if (FD_ISSET(c->sock, &rf)) ms_http_read(c, now);
            if (c->used && (int32_t)(now - c->deadline) >= 0) ms_http_close(c);
        }
        for (int k = 0; k < 2; k++)
            if (listeners[k] != (MS_SOCKET)INVALID_SOCKET && FD_ISSET(listeners[k], &rf))
                ms_http_accept(listeners[k], now);

        for (int k = 0; k < 2; k++)
        {
            MS_SOCKET s = socks[k];
            if (s == (MS_SOCKET)INVALID_SOCKET || !FD_ISSET(s, &rf)) continue;
            uint8_t buf[MS_PKT];
            struct sockaddr_storage from;
            socklen_t fromlen = sizeof(from);
            int n = (int)recvfrom(s, (char *)buf, sizeof(buf), 0, (struct sockaddr *)&from, &fromlen);
            if (n >= 5 && !Bmemcmp(buf, MS_MAGIC, 4) && ms_rate_ok(&from, now))
                ms_process(s, buf, n, &from, fromlen);
        }
    }
}

// ---------------------------------------------------------------------------
// game-server side: advertise ourselves
// ---------------------------------------------------------------------------

// Advertise over both families when the masterserver has both A and AAAA
// records and this machine has connectivity: g_advSock4 carries the mandatory
// IPv4 registration, g_advSock6 the optional IPv6 one. A random serverId lets
// the masterserver merge the two into one listing.
static MS_SOCKET g_advSock4 = (MS_SOCKET)INVALID_SOCKET;
static MS_SOCKET g_advSock6 = (MS_SOCKET)INVALID_SOCKET;
static struct sockaddr_storage g_advDst4, g_advDst6;
static int g_advHave4 = 0, g_advHave6 = 0;
static int g_advOn = 0;
static uint32_t g_advLast = 0;
static uint32_t g_serverId = 0;
static int32_t g_advState = MSLIST_UNKNOWN;   // what the lobby said last about this match
static int32_t g_advGamePort = 0;

// The game this program runs, as told to and asked of the lobby.
static char g_msGame[24] = "";

// What this match says about itself, as "key=value" lines (masterserver.h).
static struct { char key[16]; char value[288]; } g_infoPair[16];
static char g_advInfo[MS_INFO_MAX] = "";

void Masterserver_SetInfo(const char *key, const char *value)
{
    if (!key || !key[0] || Bstrchr(key, '=') || Bstrchr(key, '\n'))
        return;

    int slot = -1, freeSlot = -1;
    for (int i = 0; i < (int)ARRAY_SIZE(g_infoPair); i++)
    {
        if (!g_infoPair[i].key[0]) { if (freeSlot < 0) freeSlot = i; }
        else if (!Bstrcmp(g_infoPair[i].key, key)) slot = i;
    }

    if (!value || !value[0])
    {
        if (slot < 0) return;
        g_infoPair[slot].key[0] = 0;
    }
    else
    {
        if (slot < 0) slot = freeSlot;
        if (slot < 0) return;
        if (!Bstrcmp(g_infoPair[slot].key, key) && !Bstrcmp(g_infoPair[slot].value, value))
            return;   // nothing new
        Bstrncpyz(g_infoPair[slot].key, key, sizeof(g_infoPair[slot].key));
        Bstrncpyz(g_infoPair[slot].value, value, sizeof(g_infoPair[slot].value));
        for (char *c = g_infoPair[slot].value; *c; c++)
            if ((unsigned char)*c < 32 || (unsigned char)*c > 126) *c = '?';
    }

    // The lines as they are sent. A pair that no longer fits is left out whole.
    g_advInfo[0] = 0;
    size_t used = 0;
    for (int i = 0; i < (int)ARRAY_SIZE(g_infoPair); i++)
    {
        if (!g_infoPair[i].key[0]) continue;
        size_t const need = Bstrlen(g_infoPair[i].key) + 1 + Bstrlen(g_infoPair[i].value) + 1;
        if (used + need >= sizeof(g_advInfo)) continue;
        used += Bsnprintf(g_advInfo + used, sizeof(g_advInfo) - used, "%s%s=%s", used ? "\n" : "",
                          g_infoPair[i].key, g_infoPair[i].value);
    }
}

const char *Masterserver_Info(const struct msserver_t *server, const char *key, char *out, int32_t outsize)
{
    if (outsize > 0) out[0] = 0;
    if (!server || !key || outsize <= 0)
        return out;

    size_t const keylen = Bstrlen(key);
    for (const char *line = server->info; *line; )
    {
        const char *end = Bstrchr(line, '\n');
        size_t const len = end ? (size_t)(end - line) : Bstrlen(line);
        if (len > keylen && line[keylen] == '=' && !Bstrncmp(line, key, keylen))
        {
            size_t const n = min(len - keylen - 1, (size_t)outsize - 1);
            Bmemcpy(out, line + keylen + 1, n);
            out[n] = 0;
            return out;
        }
        line += len + (end ? 1 : 0);
    }
    return out;
}

const char *Masterserver_DescribeMatch(const struct msserver_t *server, int32_t line, char *out, int32_t outsize)
{
    if (outsize > 0) out[0] = 0;
    if (!server || outsize <= 0)
        return out;

    char a[160], b[160];
    if (line == 0)
    {
        Masterserver_Info(server, "edition", a, sizeof(a));
        Masterserver_Info(server, "port", b, sizeof(b));
        char ver[32];
        Masterserver_Info(server, "portver", ver, sizeof(ver));
        const char *game = a[0] ? a : server->game;
        if (b[0]) Bsnprintf(out, outsize, "%s%s%s%s%s", game, game[0] ? " - " : "", b, ver[0] ? " " : "", ver);
        else Bsnprintf(out, outsize, "%s", game);
    }
    else if (line == 1)
    {
        Masterserver_Info(server, "mode", a, sizeof(a));
        char monsters[8];
        Masterserver_Info(server, "monsters", monsters, sizeof(monsters));
        if (monsters[0] == '0') Bstrcpy(b, "no monsters");
        else if (monsters[0])
        {
            char name[64], number[8];
            Masterserver_Info(server, "skillname", name, sizeof(name));
            Masterserver_Info(server, "skill", number, sizeof(number));
            if (name[0]) Bsnprintf(b, sizeof(b), "monsters: %s", name);
            else if (number[0]) Bsnprintf(b, sizeof(b), "monsters: skill %s", number);
            else Bstrcpy(b, "monsters");
        }
        else b[0] = 0;
        Bsnprintf(out, outsize, "%s%s%s", a, a[0] && b[0] ? " - " : "", b);
    }
    else if (line == 2)
    {
        Masterserver_Info(server, "maptype", a, sizeof(a));
        Masterserver_Info(server, "maptitle", b, sizeof(b));
        if (!Bstrcmp(a, "user")) Bsnprintf(out, outsize, "%s (user map)", server->map);
        else Bsnprintf(out, outsize, "%s%s%s", server->map, b[0] ? " " : "", b);
    }
    else if (line == 3)
    {
        Masterserver_Info(server, "mods", a, sizeof(a));
        if (a[0])
        {
            // "a;b" reads better as "a; b".
            size_t used = Bsnprintf(out, outsize, "Mods: ");
            for (const char *c = a; *c && used + 3 < (size_t)outsize; c++)
            {
                out[used++] = *c;
                if (*c == ';') out[used++] = ' ';
            }
            out[used] = 0;
        }
    }
    return out;
}

void Masterserver_SetGame(const char *game)
{
    Bstrncpyz(g_msGame, game ? game : "", sizeof(g_msGame));
}

const char *Masterserver_GetGame(void)
{
    return g_msGame;
}

void Masterserver_SetAdvertise(const char *addr)
{
    g_advOn = 0;
    if (g_advSock4 != (MS_SOCKET)INVALID_SOCKET) { ms_close(g_advSock4); g_advSock4 = (MS_SOCKET)INVALID_SOCKET; }
    if (g_advSock6 != (MS_SOCKET)INVALID_SOCKET) { ms_close(g_advSock6); g_advSock6 = (MS_SOCKET)INVALID_SOCKET; }
    if (!addr || !addr[0]) return;

    if (!ms_resolve_both(addr, MASTERSERVER_DEFAULT_PORT, &g_advDst4, &g_advHave4, &g_advDst6, &g_advHave6))
    {
        LOG_F(WARNING, "advertise: could not resolve masterserver '%s'", addr);
        return;
    }

    if (g_advHave4)
    {
        g_advSock4 = ms_opensocket(AF_INET, -1);
        if (g_advSock4 != (MS_SOCKET)INVALID_SOCKET) ms_setnonblock(g_advSock4);
        else g_advHave4 = 0;
    }
    if (g_advHave6)
    {
        g_advSock6 = ms_opensocket(AF_INET6, -1);
        if (g_advSock6 != (MS_SOCKET)INVALID_SOCKET) ms_setnonblock(g_advSock6);
        else g_advHave6 = 0;
    }
    if (!g_advHave4 && !g_advHave6)
    {
        LOG_F(WARNING, "advertise: could not open a socket");
        return;
    }

    // A per-instance id so the masterserver folds our IPv4 and IPv6 advertises
    // into a single listing.
    g_serverId = ms_nowms() ^ ((uint32_t)(uintptr_t)&g_serverId) ^ (g_serverId * 2654435761u + 1u);
    if (!g_serverId) g_serverId = 1;

    g_advOn = 1;
    g_advLast = 0;
    g_advState = MSLIST_UNKNOWN;
    LOG_F(INFO, "Advertising this server to masterserver '%s' (IPv4:%s IPv6:%s)",
          addr, g_advHave4 ? "on" : "off", g_advHave6 ? "on" : "off");
}

int32_t Masterserver_IsAdvertising(void) { return g_advOn; }
int32_t Masterserver_ListState(void) { return g_advOn ? g_advState : MSLIST_UNKNOWN; }

static int ms_build_advertise(uint8_t *out, int cap, const char *name, int32_t gameport,
                              int32_t players, int32_t maxplayers, const char *map)
{
    Bmemcpy(out, MS_MAGIC, 4);
    out[4] = MS_ADVERTISE;
    int op = 5;
    out[op++] = (uint8_t)(gameport & 0xff);
    out[op++] = (uint8_t)((gameport >> 8) & 0xff);
    out[op++] = (uint8_t)players;
    out[op++] = (uint8_t)maxplayers;
    out[op++] = (uint8_t)(g_serverId & 0xff);
    out[op++] = (uint8_t)((g_serverId >> 8) & 0xff);
    out[op++] = (uint8_t)((g_serverId >> 16) & 0xff);
    out[op++] = (uint8_t)((g_serverId >> 24) & 0xff);
    ms_putstr(out, &op, cap, name ? name : "server");
    ms_putstr(out, &op, cap, map ? map : "");
    ms_putstr(out, &op, cap, g_msGame);   // an older lobby does not read this far
    ms_putstr16(out, &op, cap, g_advInfo);  // nor this far: what the match says about itself
    return op;
}

void Masterserver_AdvertisePulse(const char *name, int32_t gameport, int32_t players, int32_t maxplayers, const char *map)
{
    if (!g_advOn) return;
    g_advGamePort = gameport;
    Masterserver_HostPump();   // for every game: what the lobby has to say
    uint32_t now = ms_nowms();
    if (g_advLast && (now - g_advLast) < 5000) return;   // ~every 5s
    g_advLast = now;

    uint8_t out[MS_PKT];
    int op = ms_build_advertise(out, sizeof(out), name, gameport, players, maxplayers, map);

    if (g_advHave4 && g_advSock4 != (MS_SOCKET)INVALID_SOCKET)
        sendto(g_advSock4, (char *)out, op, 0, (struct sockaddr *)&g_advDst4, ms_sslen(&g_advDst4));
    if (g_advHave6 && g_advSock6 != (MS_SOCKET)INVALID_SOCKET)
        sendto(g_advSock6, (char *)out, op, 0, (struct sockaddr *)&g_advDst6, ms_sslen(&g_advDst6));
}

void Masterserver_AdvertiseStop(void)
{
    if (!g_advOn) return;
    uint8_t out[16];
    Bmemcpy(out, MS_MAGIC, 4);
    out[4] = MS_ADVERTISE_STOP;
    out[5] = (uint8_t)(g_serverId & 0xff);
    out[6] = (uint8_t)((g_serverId >> 8) & 0xff);
    out[7] = (uint8_t)((g_serverId >> 16) & 0xff);
    out[8] = (uint8_t)((g_serverId >> 24) & 0xff);
    if (g_advHave4 && g_advSock4 != (MS_SOCKET)INVALID_SOCKET)
        sendto(g_advSock4, (char *)out, 9, 0, (struct sockaddr *)&g_advDst4, ms_sslen(&g_advDst4));
    if (g_advHave6 && g_advSock6 != (MS_SOCKET)INVALID_SOCKET)
        sendto(g_advSock6, (char *)out, 9, 0, (struct sockaddr *)&g_advDst6, ms_sslen(&g_advDst6));
    g_advOn = 0;
}

// ---------------------------------------------------------------------------
// NAT hole-punch assist
// ---------------------------------------------------------------------------

static void (*g_punchFn)(const char *) = NULL;

void Masterserver_SetPunchFn(void (*fn)(const char *))
{
    g_punchFn = fn;
}

// Host: the lobby tried our game port. Said once per change, where a host who
// wonders why nobody joins will look.
static void ms_liststate(int32_t state)
{
    if (state == g_advState || state < MSLIST_CHECKING || state > MSLIST_REFUSED) return;
    g_advState = state;
    switch (state)
    {
    case MSLIST_CHECKING:
        LOG_F(INFO, "advertise: the lobby is checking whether players can reach UDP port %d", g_advGamePort);
        break;
    case MSLIST_LISTED:
        LOG_F(INFO, "advertise: listed. Players can reach UDP port %d; the match is also among NukemNet's game rooms", g_advGamePort);
        break;
    case MSLIST_UNREACHABLE:
        LOG_F(WARNING, "advertise: UDP port %d does not answer from the internet. Open it in the firewall and forward it"
              " in the router. Until then NukemNet does not list the match, and some players cannot join", g_advGamePort);
        break;
    case MSLIST_REFUSED:
        LOG_F(WARNING, "advertise: NukemNet does not list this match (too many from this address, or an address or game it does not take)");
        break;
    }
}

// Host: drain what the masterserver sent to our advertise socket: punch
// requests, each opening a NAT hole to a waiting client via the registered
// callback, and its word on whether our port can be reached.
static void ms_pump_sock(MS_SOCKET s)
{
    if (s == (MS_SOCKET)INVALID_SOCKET) return;
    for (int guard = 0; guard < 16; guard++)
    {
        uint8_t buf[MS_PKT];
        struct sockaddr_storage from;
        socklen_t fl = sizeof(from);
        int n = (int)recvfrom(s, (char *)buf, sizeof(buf), 0, (struct sockaddr *)&from, &fl);
        if (n < 5 || Bmemcmp(buf, MS_MAGIC, 4))
            break;
        if (buf[4] == MS_STATUS && n >= 10)
        {
            uint32_t const id = (uint32_t)buf[5] | (uint32_t)buf[6] << 8 | (uint32_t)buf[7] << 16 | (uint32_t)buf[8] << 24;
            if (id == g_serverId)
                ms_liststate(buf[9]);
        }
        else if (buf[4] == MS_PUNCH_NOTIFY)
        {
            char cli[128] = "";
            int pos = 5;
            ms_getstr(buf, n, &pos, cli, sizeof(cli));
            // Open a hole toward the waiting client (IPv4 or IPv6) from the game
            // socket. The callback resolves the address string itself.
            if (cli[0] && g_punchFn)
            {
                g_punchFn(cli);
                LOG_F(INFO, "punch: opening hole to %s for an incoming client", cli);
            }
        }
    }
}

// Host: drain punch requests the masterserver forwarded to either advertise
// socket, opening a NAT hole to each waiting client via the registered callback.
void Masterserver_HostPump(void)
{
    if (!g_advOn) return;
    ms_pump_sock(g_advSock4);
    ms_pump_sock(g_advSock6);
}

// Client: resolve the masterserver to an IPv4 endpoint (for sending a punch
// request from the game socket) and build the request packet. Returns the
// packet length, or 0 on failure; fills *ip/*port (network order).
int32_t Masterserver_MakePunchReq(const char *masterAddr, const char *targetAddr,
                                  char *outMasterEp, int32_t outcap, void *buf, int32_t cap)
{
    // Contact the masterserver over the same family as the join target, so the
    // master learns our game endpoint in that family and can rendezvous it with
    // the server's matching (v4 or v6) advertise endpoint.
    struct sockaddr_storage tss;
    if (!ms_resolve(targetAddr, 0, &tss))
        return 0;
    int want6 = (tss.ss_family == AF_INET6 && !ms_is_v4mapped((const struct sockaddr_in6 *)&tss));

    struct sockaddr_storage m4, m6;
    int h4 = 0, h6 = 0;
    if (!ms_resolve_both(masterAddr, MASTERSERVER_DEFAULT_PORT, &m4, &h4, &m6, &h6))
        return 0;

    const struct sockaddr_storage *m;
    if (want6 && h6) m = &m6;
    else if (!want6 && h4) m = &m4;
    else if (h4) m = &m4;         // target v6 but master has no v6: fall back to v4
    else if (h6) m = &m6;
    else return 0;

    ms_addr_to_str(m, 0, outMasterEp, outcap);   // keep the master's own port

    uint8_t *out = (uint8_t *)buf;
    if (cap < 6) return 0;
    Bmemcpy(out, MS_MAGIC, 4);
    out[4] = MS_PUNCH_REQ;
    int op = 5;
    ms_putstr(out, &op, cap, targetAddr);
    return op;
}

// ---------------------------------------------------------------------------
// client side: query the list
// ---------------------------------------------------------------------------

// Ask a lobby for its list. `game` narrows it to one game ("" asks for every
// game). The newer request goes out first. A lobby too old to know it stays
// silent and is then asked the old way, which lists every game without saying
// which one each match is.
static int32_t ms_query_list(const char *masterAddr, const char *game, struct msserver_t *out, int32_t maxout, int32_t timeoutMs)
{
    struct sockaddr_storage dst;
    if (!ms_resolve(masterAddr, MASTERSERVER_DEFAULT_PORT, &dst))
        return -1;

    MS_SOCKET s = ms_opensocket(dst.ss_family, -1);
    if (s == (MS_SOCKET)INVALID_SOCKET)
        return -1;
    ms_setnonblock(s);

    // Three ways of asking, newest first. A lobby answers the ones it knows:
    //   3  the list in pages, each match with its info
    //   2  the list of one game, each match with its game
    //   1  the list of every game, nothing said about which
    // The older ways are asked after a short silence each, and the first kind
    // of answer to arrive is the one that is read.
    auto const ask = [&](int way, int first)
    {
        uint8_t req[48];
        Bmemcpy(req, MS_MAGIC, 4);
        int len = 5;
        if (way == 3)
        {
            req[4] = MS_LIST_REQ3;
            ms_putstr(req, &len, sizeof(req) - 2, game ? game : "");
            req[len++] = (uint8_t)(first & 0xff);
            req[len++] = (uint8_t)(first >> 8);
        }
        else if (way == 2)
        {
            req[4] = MS_LIST_REQ2;
            ms_putstr(req, &len, sizeof(req), game ? game : "");
        }
        else req[4] = MS_LIST_REQ;
        sendto(s, (char *)req, len, 0, (struct sockaddr *)&dst, ms_sslen(&dst));
    };

    int32_t const step = (timeoutMs / 4 < 400) ? timeoutMs / 4 : 400;
    int32_t got = 0, asked = 3, pagesAsked = 0, total = -1, answered = 0;
    uint32_t const start = ms_nowms();
    uint32_t lastHeard = start;

    ask(3, 0);

    while ((int32_t)(ms_nowms() - start) < timeoutMs && got < maxout)
    {
        uint32_t const now = ms_nowms();

        if (total < 0)
        {
            // No answer yet: ask the older ways too.
            if (asked == 3 && (int32_t)(now - start) >= step) { ask(2, 0); asked = 2; }
            else if (asked == 2 && (int32_t)(now - start) >= 2 * step) { ask(1, 0); asked = 1; }
        }
        else if (got >= total)
            break;
        else if ((int32_t)(now - lastHeard) >= 250)
        {
            // Told of more matches than have arrived: the next page, or the same again.
            if (++pagesAsked > 12) break;
            ask(3, got);
            lastHeard = now;
        }

        uint8_t buf[MS_PKT];
        struct sockaddr_storage from;
        socklen_t fl = sizeof(from);
        int n = (int)recvfrom(s, (char *)buf, sizeof(buf), 0, (struct sockaddr *)&from, &fl);
        if (n < 6 || Bmemcmp(buf, MS_MAGIC, 4) ||
            (buf[4] != MS_LIST_RESP && buf[4] != MS_LIST_RESP2 && buf[4] != MS_LIST_RESP3))
        {
#ifdef _WIN32
            Sleep(5);
#else
            struct timeval tv = { 0, 5000 };
            select(0, NULL, NULL, NULL, &tv);
#endif
            continue;
        }

        if (buf[4] == MS_LIST_RESP3)
        {
            if (n < 10) continue;
            int const pktTotal = buf[5] | (buf[6] << 8), first = buf[7] | (buf[8] << 8), count = buf[9];
            total = pktTotal;
            answered = 1;
            lastHeard = ms_nowms();
            if (first != got)
                continue;   // not the next ones in order; they are asked for again
            int pos = 10;
            for (int i = 0; i < count && got < maxout; i++)
            {
                struct msserver_t e;
                Bmemset(&e, 0, sizeof(e));
                if (!ms_getstr(buf, n, &pos, e.addr, sizeof(e.addr))) break;
                if (!ms_getstr(buf, n, &pos, e.addr6, sizeof(e.addr6))) break;
                if (pos + 2 > n) break;
                e.players = buf[pos++];
                e.maxplayers = buf[pos++];
                if (!ms_getstr(buf, n, &pos, e.name, sizeof(e.name))) break;
                if (!ms_getstr(buf, n, &pos, e.map, sizeof(e.map))) break;
                if (!ms_getstr(buf, n, &pos, e.game, sizeof(e.game))) break;
                if (!ms_getstr16(buf, n, &pos, e.info, sizeof(e.info))) break;
                ms_clean(e.name); ms_clean(e.map); ms_clean(e.game); ms_clean_info(e.info);
                out[got++] = e;
            }
            continue;
        }

        if (total >= 0)
            continue;   // the newest way has answered; an older answer that follows is not needed

        int const withGame = (buf[4] == MS_LIST_RESP2);
        int count = buf[5];
        int pos = 6;
        for (int i = 0; i < count && got < maxout; i++)
        {
            char a4[128] = "", a6[128] = "", name[32] = "", map[24] = "", entryGame[24] = "";
            if (!ms_getstr(buf, n, &pos, a4, sizeof(a4))) break;
            if (!ms_getstr(buf, n, &pos, a6, sizeof(a6))) break;
            if (pos + 2 > n) break;
            int players = buf[pos++];
            int maxp = buf[pos++];
            if (!ms_getstr(buf, n, &pos, name, sizeof(name))) break;
            if (!ms_getstr(buf, n, &pos, map, sizeof(map))) break;
            if (withGame && !ms_getstr(buf, n, &pos, entryGame, sizeof(entryGame))) break;
            Bmemset(&out[got], 0, sizeof(out[got]));
            Bstrncpyz(out[got].addr, a4, sizeof(out[got].addr));
            Bstrncpyz(out[got].addr6, a6, sizeof(out[got].addr6));
            Bstrncpyz(out[got].name, name, sizeof(out[got].name));
            Bstrncpyz(out[got].map, map, sizeof(out[got].map));
            Bstrncpyz(out[got].game, entryGame, sizeof(out[got].game));
            out[got].players = players;
            out[got].maxplayers = maxp;
            got++;
        }
        answered = 1;
        break;   // the older answers are a single packet
    }

    ms_close(s);
    return answered ? got : -1;
}

int32_t Masterserver_QueryList(const char *masterAddr, struct msserver_t *out, int32_t maxout, int32_t timeoutMs)
{
    return ms_query_list(masterAddr, g_msGame, out, maxout, timeoutMs);
}

int32_t Masterserver_QueryListAll(const char *masterAddr, struct msserver_t *out, int32_t maxout, int32_t timeoutMs)
{
    return ms_query_list(masterAddr, "", out, maxout, timeoutMs);
}

// ---------------------------------------------------------------------------
// client side: the list, without blocking the caller
// ---------------------------------------------------------------------------

#ifdef __EMSCRIPTEN__
// The web build. A page has no UDP and no threads: the page's own code asks
// the lobby over HTTP (platform/web/webnet-lib.js) and hands the list over as
// text, one match per line.
extern "C" void nnb_lobby_list_begin(const char *lobby, const char *game);
extern "C" int  nnb_lobby_list_poll(char *out, int capacity);
extern "C" int  nnb_lobby_list_asked(void);   // counts the lists asked for
void Masterserver_PingBegin(const struct msserver_t *list, int32_t count);

void Masterserver_QueryListBegin(const char *masterAddr)
{
    nnb_lobby_list_begin(masterAddr ? masterAddr : "", g_msGame);
}

int32_t Masterserver_QueryListPoll(struct msserver_t *out, int32_t maxout, int32_t *count)
{
    static char text[96 * 1024];
    int const state = nnb_lobby_list_poll(text, sizeof(text));
    if (state == 0)
        return 0;
    if (state < 0)
    {
        *count = -1;
        return 1;
    }

    int32_t got = 0;
    for (char *line = text; *line && got < maxout; )
    {
        char *end = Bstrchr(line, '\n');
        if (end) *end = 0;

        // address, IPv6 address, players, places, name, map, game, info
        char *field[8] = {};
        int fields = 0;
        for (char *f = line; fields < 8; )
        {
            field[fields++] = f;
            char *tab = Bstrchr(f, '\t');
            if (!tab) break;
            *tab = 0;
            f = tab + 1;
        }

        if (fields == 8)
        {
            struct msserver_t *e = &out[got++];
            Bmemset(e, 0, sizeof(*e));
            Bstrncpyz(e->addr, field[0], sizeof(e->addr));
            Bstrncpyz(e->addr6, field[1], sizeof(e->addr6));
            e->players = Batoi(field[2]);
            e->maxplayers = Batoi(field[3]);
            Bstrncpyz(e->name, field[4], sizeof(e->name));
            Bstrncpyz(e->map, field[5], sizeof(e->map));
            Bstrncpyz(e->game, field[6], sizeof(e->game));
            Bstrncpyz(e->info, field[7], sizeof(e->info));
            for (char *c = e->info; *c; c++)
                if (*c == '\x1f') *c = '\n';
            ms_clean(e->name); ms_clean(e->map); ms_clean(e->game); ms_clean_info(e->info);
        }

        if (!end) break;
        line = end + 1;
    }

    *count = got;
    // The pings start when a list is first handed over.
    static int32_t pingedAsk = -1;
    int const ask = nnb_lobby_list_asked();
    if (got > 0 && pingedAsk != ask) { pingedAsk = ask; Masterserver_PingBegin(out, got); }
    return 1;
}
#else
static std::mutex s_queryMutex;
static int32_t s_queryGen = 0;    // identifies the newest query
static int32_t s_queryDone = 0;   // the newest query has its answer
static int32_t s_queryCount = 0;
static struct msserver_t s_queryList[64];

void Masterserver_QueryListBegin(const char *masterAddr)
{
    struct { char addr[256]; int32_t gen; } job;
    Bstrncpyz(job.addr, masterAddr ? masterAddr : "", sizeof(job.addr));
    {
        std::lock_guard<std::mutex> lock(s_queryMutex);
        job.gen = ++s_queryGen;
        s_queryDone = 0;
    }

    std::thread([job]
    {
        struct msserver_t list[64];
        int32_t const n = Masterserver_QueryList(job.addr, list, 64, 1500);

        std::lock_guard<std::mutex> lock(s_queryMutex);
        if (job.gen != s_queryGen)
            return;   // a newer query replaced this one
        if (n > 0) Bmemcpy(s_queryList, list, n * sizeof(list[0]));
        s_queryCount = n;
        s_queryDone = 1;
    }).detach();
}

int32_t Masterserver_QueryListPoll(struct msserver_t *out, int32_t maxout, int32_t *count)
{
    std::lock_guard<std::mutex> lock(s_queryMutex);
    if (!s_queryDone)
        return 0;

    int32_t n = s_queryCount;
    if (n > maxout) n = maxout;
    if (n > 0) Bmemcpy(out, s_queryList, n * sizeof(out[0]));
    *count = n;
    // The pings start when a list is first handed over.
    static int32_t pingedGen = 0;
    if (n > 0 && pingedGen != s_queryGen) { pingedGen = s_queryGen; Masterserver_PingBegin(out, n); }
    return 1;
}
#endif

// ---------------------------------------------------------------------------
// client side: the ping of each listed match
// ---------------------------------------------------------------------------
//
// Measured the way a match's own traffic goes: to the host's game port, with
// mmulti's "are you there?" question (MMULTI_PROBE_QUERY), which every release
// answers at once without using a player slot. A native program asks over UDP,
// a page over the WebTransport or WebRTC connection its host takes on that same
// UDP port. The best of a few answers is kept.

#define MS_PING_TRIES     4      // questions to each match
#define MS_PING_EVERY_MS  250    // one every this long
#define MS_PING_WAIT_MS   1500   // the last one gets this long to be answered
#define MS_PING_MAX       64
#define MS_PING_GAME_PORT 23513  // an address written without a port (mmulti's default)

static std::mutex s_pingMutex;
static struct { char key[260]; int32_t ms; } s_ping[MS_PING_MAX];   // ms: -1 asking, -2 no answer
static int32_t s_pingCount = 0, s_pingGen = 0;

#ifdef __EMSCRIPTEN__
static void ms_ping_collect(void);
#endif
static void ms_ping_key(const struct msserver_t *server, char *out, int32_t outsize)
{
    Bsnprintf(out, outsize, "%s|%s", server->addr, server->addr6);
}

int32_t Masterserver_Ping(const struct msserver_t *server)
{
    char key[260];
    ms_ping_key(server, key, sizeof(key));
#ifdef __EMSCRIPTEN__
    ms_ping_collect();
#endif
    std::lock_guard<std::mutex> lock(s_pingMutex);
    for (int32_t i = 0; i < s_pingCount; i++)
        if (!Bstrcmp(s_ping[i].key, key))
            return s_ping[i].ms;
    return -2;
}

static void ms_ping_result(int32_t gen, int32_t index, int32_t ms)
{
    std::lock_guard<std::mutex> lock(s_pingMutex);
    if (gen != s_pingGen || index < 0 || index >= s_pingCount)
        return;
    if (ms >= 0 && (s_ping[index].ms < 0 || ms < s_ping[index].ms)) s_ping[index].ms = ms;
    else if (ms == -2 && s_ping[index].ms == -1) s_ping[index].ms = -2;
}

#ifdef __EMSCRIPTEN__
// The page opens a connection to each host, asks over it and closes it
// (platform/web/webnet-lib.js). It is told the certificates the hosts show, as
// a join is (mmulti.cpp).
extern "C" void nnb_lobby_ping_begin(const char *hosts, const unsigned char *rtcCertHash,
                                     const unsigned char *wtCertHashes, int wtCertHashCount, int gen);
extern "C" int  nnb_lobby_ping_get(int index, int gen);   // ms, -1 asking, -2 no answer

static int32_t s_webPingGen = 0;

void Masterserver_PingBegin(const struct msserver_t *list, int32_t count)
{
    std::string hosts;
    int32_t gen;
    {
        std::lock_guard<std::mutex> lock(s_pingMutex);
        gen = ++s_pingGen;
        s_pingCount = min<int32_t>(count, MS_PING_MAX);
        for (int32_t i = 0; i < s_pingCount; i++)
        {
            ms_ping_key(&list[i], s_ping[i].key, sizeof(s_ping[i].key));
            s_ping[i].ms = -1;
            char web[4];
            // A host that turns web players away does not answer a page either.
            if (Masterserver_Info(&list[i], "web", web, sizeof(web))[0] == '0') s_ping[i].ms = -2;
            hosts += s_ping[i].ms == -2 ? "" : (list[i].addr[0] ? list[i].addr : list[i].addr6);
            hosts += '\n';
        }
    }
    s_webPingGen = gen;

    const unsigned char *rtc, *wt;
    int certs;
    mmulti_webcerts(&rtc, &wt, &certs);
    nnb_lobby_ping_begin(hosts.c_str(), rtc, wt, certs, gen);
}

// The page's answers are read when they are asked for.
static void ms_ping_collect(void)
{
    int32_t n;
    { std::lock_guard<std::mutex> lock(s_pingMutex); n = s_pingCount; }
    for (int32_t i = 0; i < n; i++)
    {
        int const ms = nnb_lobby_ping_get(i, s_webPingGen);
        if (ms != -1) ms_ping_result(s_webPingGen, i, ms);
    }
}
#else
void Masterserver_PingBegin(const struct msserver_t *list, int32_t count)
{
    struct target_t { struct sockaddr_storage dst[2]; int have[2]; uint32_t sentAt[MS_PING_TRIES]; };
    std::vector<std::pair<std::string, std::string>> addrs;
    int32_t gen;
    {
        std::lock_guard<std::mutex> lock(s_pingMutex);
        gen = ++s_pingGen;
        s_pingCount = min<int32_t>(count, MS_PING_MAX);
        for (int32_t i = 0; i < s_pingCount; i++)
        {
            ms_ping_key(&list[i], s_ping[i].key, sizeof(s_ping[i].key));
            s_ping[i].ms = -1;
            addrs.emplace_back(list[i].addr, list[i].addr6);
        }
    }

    std::thread([addrs, gen]
    {
        int32_t const n = (int32_t)addrs.size();
        std::vector<target_t> t(n);
        for (int32_t i = 0; i < n; i++)
        {
            t[i].have[0] = addrs[i].first[0] && ms_resolve(addrs[i].first.c_str(), MS_PING_GAME_PORT, &t[i].dst[0]);
            t[i].have[1] = addrs[i].second[0] && ms_resolve(addrs[i].second.c_str(), MS_PING_GAME_PORT, &t[i].dst[1]);
            if (!t[i].have[0] && !t[i].have[1]) ms_ping_result(gen, i, -2);
        }

        MS_SOCKET sock[2] = { ms_opensocket(AF_INET, -1), ms_opensocket(AF_INET6, -1) };
        for (MS_SOCKET s : sock)
            if (s != (MS_SOCKET)INVALID_SOCKET) ms_setnonblock(s);

        // The question: the tag, then which match and which try (mmulti.h).
        uint32_t const start = ms_nowms();
        uint32_t const end = start + (MS_PING_TRIES - 1) * MS_PING_EVERY_MS + MS_PING_WAIT_MS;
        int32_t sent = 0;
        while ((int32_t)(ms_nowms() - end) < 0)
        {
            uint32_t const now = ms_nowms();
            if (sent < MS_PING_TRIES && (int32_t)(now - (start + sent * MS_PING_EVERY_MS)) >= 0)
            {
                for (int32_t i = 0; i < n; i++)
                {
                    uint8_t q[8];
                    Bmemcpy(q, MMULTI_PROBE_QUERY, 4);
                    q[4] = (uint8_t)i; q[5] = (uint8_t)sent; q[6] = (uint8_t)gen; q[7] = 0x5a;
                    t[i].sentAt[sent] = now;
                    for (int v = 0; v < 2; v++)
                        if (t[i].have[v] && sock[v] != (MS_SOCKET)INVALID_SOCKET)
                            sendto(sock[v], (const char *)q, sizeof(q), 0, (struct sockaddr *)&t[i].dst[v], ms_sslen(&t[i].dst[v]));
                }
                sent++;
            }

            for (MS_SOCKET s : sock)
            {
                if (s == (MS_SOCKET)INVALID_SOCKET) continue;
                uint8_t buf[64];
                int got;
                while ((got = (int)recv(s, (char *)buf, sizeof(buf), 0)) > 0)
                {
                    if (got < 9 || Bmemcmp(buf, MMULTI_PROBE_REPLY, 4) || buf[6] != (uint8_t)gen || buf[7] != 0x5a)
                        continue;
                    int32_t const i = buf[4], k = buf[5];
                    if (i < n && k < sent)
                        ms_ping_result(gen, i, (int32_t)(ms_nowms() - t[i].sentAt[k]));
                }
            }

            {
                std::lock_guard<std::mutex> lock(s_pingMutex);
                if (gen != s_pingGen) break;   // a newer list is being asked about
            }
#ifdef _WIN32
            Sleep(5);
#else
            usleep(5000);
#endif
        }

        for (MS_SOCKET s : sock)
            if (s != (MS_SOCKET)INVALID_SOCKET) ms_close(s);
        for (int32_t i = 0; i < n; i++)
            ms_ping_result(gen, i, -2);   // those that never answered
    }).detach();
}
#endif

// ---------------------------------------------------------------------------
// client side: reach a listed server over IPv4 and IPv6 at once
// ---------------------------------------------------------------------------

#define MSJOIN_GAME_PORT      23513  // a server address written without a port (mmulti's default)
#define MSJOIN_PROBE_EVERY_MS 400    // repeat the question this often
#define MSJOIN_HELP_FIRST_MS  1200   // then ask the lobby to open a path ...
#define MSJOIN_HELP_EVERY_MS  3000   // ... and keep asking

// One kind of address (IPv4 or IPv6) of the server being joined.
struct ms_jointry_t
{
    MS_SOCKET sock;
    int have;                       // there is an address of this kind to try
    int ok;                         // the server answered over it
    int full;                       // ... and said it has no free slot
    uint32_t answeredAt;            // ms after the start
    struct sockaddr_storage dst;    // the server
    char str[128];                  // the same, as the list wrote it
    struct sockaddr_storage lobby;  // the lobby's address of this kind
    int haveLobby;
};

static struct
{
    int32_t state, prefer6, gen;
    uint32_t start, lastProbe, lastHelp, endElapsed;
    int32_t helpCount;
    uint8_t nonce[4];
    ms_jointry_t v4, v6;
    char chosen[128];
} s_join;

// The lobby's addresses, written by the thread that looks its name up.
static std::mutex s_joinMutex;
static int32_t s_joinGen = 0;
static struct sockaddr_storage s_joinLobby4, s_joinLobby6;
static int s_joinLobbyHave4 = 0, s_joinLobbyHave6 = 0, s_joinLobbyReady = 0;

static void ms_join_close(void)
{
    if (s_join.v4.have && s_join.v4.sock != (MS_SOCKET)INVALID_SOCKET) ms_close(s_join.v4.sock);
    if (s_join.v6.have && s_join.v6.sock != (MS_SOCKET)INVALID_SOCKET) ms_close(s_join.v6.sock);
    s_join.v4.sock = s_join.v6.sock = (MS_SOCKET)INVALID_SOCKET;
}

static void ms_join_open(ms_jointry_t *t, const char *addr, int family, int32_t localPort)
{
    t->sock = (MS_SOCKET)INVALID_SOCKET;
    if (!addr[0] || !ms_resolve_ex(addr, MSJOIN_GAME_PORT, &t->dst, AI_NUMERICHOST) || t->dst.ss_family != family)
        return;

    // The match will use localPort. Asking from the same port means a path
    // opened through a router now is still open then.
    t->sock = ms_opensocket(family, localPort);
    if (t->sock == (MS_SOCKET)INVALID_SOCKET)
        t->sock = ms_opensocket(family, -1);
    if (t->sock == (MS_SOCKET)INVALID_SOCKET)
        return;

    ms_setnonblock(t->sock);
    Bstrncpyz(t->str, addr, sizeof(t->str));
    t->have = 1;
}

void Masterserver_JoinCancel(void)
{
    if (s_join.state != MSJOIN_IDLE)
        ms_join_close();
    s_join.state = MSJOIN_IDLE;

    std::lock_guard<std::mutex> lock(s_joinMutex);
    ++s_joinGen;   // an unfinished lobby lookup now belongs to nobody
}

int32_t Masterserver_JoinBegin(const struct msserver_t *server, const char *masterAddr,
                               int32_t localPort, int32_t preferIPv6)
{
    Masterserver_JoinCancel();
    Bmemset(&s_join, 0, sizeof(s_join));
    s_join.prefer6 = preferIPv6;

    ms_join_open(&s_join.v4, server->addr, AF_INET, localPort);
    ms_join_open(&s_join.v6, server->addr6, AF_INET6, localPort);
    if (!s_join.v4.have && !s_join.v6.have)
        return 0;

    // The server repeats these four bytes in its answer, so an answer to an
    // earlier attempt, or one somebody made up, is not taken for this one.
    static uint32_t counter;
    uint32_t const r = (ms_nowms() * 2654435761u) ^ ((uint32_t)(uintptr_t)&s_join >> 4) ^ (++counter * 40503u)
                       ^ (uint32_t)std::chrono::steady_clock::now().time_since_epoch().count();
    s_join.nonce[0] = (uint8_t)r; s_join.nonce[1] = (uint8_t)(r >> 8);
    s_join.nonce[2] = (uint8_t)(r >> 16); s_join.nonce[3] = (uint8_t)(r >> 24);

    s_join.start = ms_nowms();
    s_join.state = MSJOIN_TRYING;

    // Looking the lobby's name up can take a while, so it happens on the side.
    // Until it is done, the direct questions go out without the lobby's help.
    struct { char addr[256]; int32_t gen; } job;
    Bstrncpyz(job.addr, masterAddr ? masterAddr : "", sizeof(job.addr));
    {
        std::lock_guard<std::mutex> lock(s_joinMutex);
        job.gen = s_join.gen = ++s_joinGen;
        s_joinLobbyReady = 0;
    }
    if (job.addr[0])
        std::thread([job]
        {
            struct sockaddr_storage m4, m6;
            int h4 = 0, h6 = 0;
            ms_resolve_both(job.addr, MASTERSERVER_DEFAULT_PORT, &m4, &h4, &m6, &h6);

            std::lock_guard<std::mutex> lock(s_joinMutex);
            if (job.gen != s_joinGen)
                return;
            s_joinLobby4 = m4; s_joinLobbyHave4 = h4;
            s_joinLobby6 = m6; s_joinLobbyHave6 = h6;
            s_joinLobbyReady = 1;
        }).detach();

    return 1;
}

static void ms_join_read(ms_jointry_t *t, uint32_t elapsed)
{
    if (!t->have) return;
    for (int guard = 0; guard < 16; guard++)
    {
        uint8_t buf[64];
        struct sockaddr_storage from;
        socklen_t fl = sizeof(from);
        int const n = (int)recvfrom(t->sock, (char *)buf, sizeof(buf), 0, (struct sockaddr *)&from, &fl);
        if (n <= 0)
            break;
        if (n == 9 && !Bmemcmp(buf, MMULTI_PROBE_REPLY, 4) && !Bmemcmp(buf + 4, s_join.nonce, 4) && !t->ok)
        {
            t->ok = 1;
            t->full = (buf[8] == 0);
            t->answeredAt = elapsed;
        }
    }
}

static void ms_join_ask(ms_jointry_t *t)
{
    if (!t->have || t->ok) return;
    uint8_t q[8];
    Bmemcpy(q, MMULTI_PROBE_QUERY, 4);
    Bmemcpy(q + 4, s_join.nonce, 4);
    sendto(t->sock, (const char *)q, sizeof(q), 0, (struct sockaddr *)&t->dst, ms_sslen(&t->dst));
}

// Ask the lobby to have the server send something our way first, which opens
// the server's router for us. Sent from the socket that asks the server, so the
// lobby sees the address the server has to open for.
static int ms_join_help(ms_jointry_t *t)
{
    if (!t->have || t->ok || !t->haveLobby) return 0;
    uint8_t out[160];
    Bmemcpy(out, MS_MAGIC, 4);
    out[4] = MS_PUNCH_REQ;
    int op = 5;
    ms_putstr(out, &op, sizeof(out), t->str);
    sendto(t->sock, (const char *)out, op, 0, (struct sockaddr *)&t->lobby, ms_sslen(&t->lobby));
    return 1;
}

int32_t Masterserver_JoinPoll(struct msjoin_t *status)
{
    if (s_join.state == MSJOIN_TRYING)
    {
        uint32_t const now = ms_nowms();
        uint32_t const elapsed = now - s_join.start;

        if (!s_join.v4.haveLobby && !s_join.v6.haveLobby)
        {
            std::lock_guard<std::mutex> lock(s_joinMutex);
            if (s_joinLobbyReady && s_join.gen == s_joinGen)
            {
                s_join.v4.lobby = s_joinLobby4; s_join.v4.haveLobby = s_joinLobbyHave4;
                s_join.v6.lobby = s_joinLobby6; s_join.v6.haveLobby = s_joinLobbyHave6;
                s_joinLobbyReady = 0;
            }
        }

        ms_join_read(&s_join.v4, elapsed);
        ms_join_read(&s_join.v6, elapsed);

        if (!s_join.lastProbe || (now - s_join.lastProbe) >= MSJOIN_PROBE_EVERY_MS)
        {
            s_join.lastProbe = NNB_ActiveTimestamp(now);
            ms_join_ask(&s_join.v4);
            ms_join_ask(&s_join.v6);
        }

        if (elapsed >= MSJOIN_HELP_FIRST_MS && (!s_join.lastHelp || (now - s_join.lastHelp) >= MSJOIN_HELP_EVERY_MS))
        {
            int const sent = ms_join_help(&s_join.v4) + ms_join_help(&s_join.v6);
            if (sent)
            {
                s_join.lastHelp = NNB_ActiveTimestamp(now);
                s_join.helpCount++;
            }
        }

        const ms_jointry_t *win = NULL;
        if (s_join.prefer6)
        {
            // IPv6 wins as soon as it answers. IPv4 wins once IPv6 has had its
            // extra time, or at once when there is no IPv6 address to wait for.
            if (s_join.v6.ok) win = &s_join.v6;
            else if (s_join.v4.ok && (!s_join.v6.have || (elapsed - s_join.v4.answeredAt) >= MSJOIN_V6_GRACE_MS))
                win = &s_join.v4;
        }
        else if (s_join.v4.ok) win = &s_join.v4;
        else if (s_join.v6.ok) win = &s_join.v6;

        if (win)
        {
            Bstrncpyz(s_join.chosen, win->str, sizeof(s_join.chosen));
            s_join.state = win->full ? MSJOIN_FULL : MSJOIN_CONNECTED;
        }
        else if (elapsed >= MSJOIN_TIMEOUT_MS)
            s_join.state = MSJOIN_FAILED;

        if (s_join.state != MSJOIN_TRYING)
        {
            s_join.endElapsed = elapsed;
            ms_join_close();   // the match needs this port next
        }
    }

    if (status)
    {
        uint32_t const elapsed = (s_join.state == MSJOIN_TRYING) ? (ms_nowms() - s_join.start) : s_join.endElapsed;
        Bmemset(status, 0, sizeof(*status));
        status->state = s_join.state;
        status->have4 = s_join.v4.have;  status->have6 = s_join.v6.have;
        status->ok4 = s_join.v4.ok;      status->ok6 = s_join.v6.ok;
        status->ms4 = (int32_t)s_join.v4.answeredAt;
        status->ms6 = (int32_t)s_join.v6.answeredAt;
        status->elapsedMs = (int32_t)elapsed;
        status->lobbyRequests = s_join.helpCount;
        if (s_join.state == MSJOIN_TRYING && s_join.prefer6 && s_join.v4.ok && s_join.v6.have && !s_join.v6.ok)
            status->graceLeftMs = MSJOIN_V6_GRACE_MS - (int32_t)(elapsed - s_join.v4.answeredAt);
        Bstrncpyz(status->addr4, s_join.v4.str, sizeof(status->addr4));
        Bstrncpyz(status->addr6, s_join.v6.str, sizeof(status->addr6));
        Bstrncpyz(status->chosen, s_join.chosen, sizeof(status->chosen));
    }
    return s_join.state;
}
