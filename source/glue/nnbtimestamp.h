#pragma once

#include <stdint.h>

// For millisecond timers where zero means inactive. A timestamp must
// never be in the future, even if an event is drawn in the same ms.
// At wrap, use the preceding millisecond so unsigned age stays small.
static inline uint32_t NNB_ActiveTimestamp(uint32_t now)
{
    return now ? now : UINT32_MAX;
}
