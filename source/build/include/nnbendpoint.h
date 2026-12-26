#pragma once
#include "compat.h"

// Read a hostname, IPv4 address, or IPv6 address with an optional port.
static inline bool NNB_ParseEndpoint(const char *text, char *host, size_t capacity, int &port)
{
    const char *first = text;
    const char *last = first + Bstrlen(first);
    const char *portText = nullptr;
    if (*first == '[')
    {
        last = Bstrchr(++first, ']');
        if (!last || (last[1] && last[1] != ':'))
            return false;
        if (last[1] == ':')
            portText = last + 2;
    }
    else if (const char *colon = Bstrchr(first, ':'))
    {
        if (!Bstrchr(colon + 1, ':'))
        {
            last = colon;
            portText = colon + 1;
        }
    }

    const size_t length = last - first;
    if (!length || length >= capacity || *first == '-')
        return false;
    for (const char *p = first; p < last; ++p)
        if (!(*p >= 'a' && *p <= 'z') && !(*p >= 'A' && *p <= 'Z') &&
            !(*p >= '0' && *p <= '9') && !Bstrchr("._-:%", *p))
            return false;
    if (portText)
    {
        const size_t digits = strspn(portText, "0123456789");
        if (!digits || digits > 5 || portText[digits])
            return false;
        const int parsed = Batoi(portText);
        if (parsed < 1 || parsed > 65535)
            return false;
        port = parsed;
    }
    Bmemcpy(host, first, length);
    host[length] = 0;
    return true;
}
