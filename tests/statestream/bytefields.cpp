// Packet prefixes and variable-length archive names can leave the next
// integer anywhere within a machine word. Run with the alignment sanitizer.
#include "compat.h"
#include <cassert>

int main()
{
    alignas(8) uint8_t bytes[32];
    for (int offset = 1; offset <= 8; ++offset)
    {
        memset(bytes, 0x55, sizeof(bytes));
        auto *p = bytes + offset;
        uint16_t const tag = 0xfe01;
        uint32_t const pos = 0x80208042;
        uint32_t const len = 0x76543210;
        uint64_t const mask = UINT64_C(0xff0180ff10203040);
        B_BUF16(p, tag);
        B_BUF32(p+2, pos);
        B_BUF32(p+6, len);
        B_BUF64(p+10, mask);
        assert(p[-1] == 0x55 && p[18] == 0x55);
        assert(memcmp(p, &tag, sizeof(tag)) == 0 && B_UNBUF16(p) == tag);
        assert(memcmp(p+2, &pos, sizeof(pos)) == 0 && B_UNBUF32(p+2) == pos);
        assert(memcmp(p+6, &len, sizeof(len)) == 0 && B_UNBUF32(p+6) == len);
        assert(memcmp(p+10, &mask, sizeof(mask)) == 0 && B_UNBUF64(p+10) == mask);
    }
}
