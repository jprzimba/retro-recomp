#include "common/crc32.h"

namespace RetroRecomp {
namespace {
struct Table {
    u32 v[256]{};
    Table() {
        for (u32 i = 0; i < 256; ++i) {
            u32 c = i;
            for (int k = 0; k < 8; ++k) c = (c & 1) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
            v[i] = c;
        }
    }
};
const Table g_table;
} // namespace

u32 crc32(const void* data, size_t size, u32 seed) {
    const auto* p = static_cast<const u8*>(data);
    u32 c = ~seed;
    for (size_t i = 0; i < size; ++i) c = g_table.v[(c ^ p[i]) & 0xFF] ^ (c >> 8);
    return ~c;
}
} // namespace RetroRecomp
