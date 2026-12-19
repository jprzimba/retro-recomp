#include "megadrive/runtime/framebuffer.h"
#include "common/paths.h"
#include <fstream>
#include <fstream>
#include <cstring>
#include <algorithm>

namespace RetroRecomp {

bool FrameBuffer::savePpm(const std::string& path) const {
    std::ofstream f(toWide(path), std::ios::binary);
    if (!f) return false;
    f << "P6\n"
      << Width << " " << Height << "\n255\n";
    for (u32 c : pixels) {
        u8 rgb[3] = {
            static_cast<u8>((c >> 16) & 0xFF),
            static_cast<u8>((c >> 8) & 0xFF),
            static_cast<u8>(c & 0xFF)
        };
        f.write(reinterpret_cast<const char*>(rgb), 3);
    }
    return static_cast<bool>(f);
}

// A tiny uncompressed PNG writer is intentionally not implemented here; the
// diagnostic screenshot format is PPM/BMP, which is lossless and dependency-free.
bool FrameBuffer::savePng(const std::string&) const { return false; }

bool FrameBuffer::saveBmp(const std::string& path) const {
    std::ofstream f(toWide(path), std::ios::binary);
    if (!f) return false;
    const u32 rowBytes = (Width * 3 + 3) & ~3u;
    const u32 imageBytes = rowBytes * Height;
    u8 header[54]{};
    header[0] = 'B';
    header[1] = 'M';
    const u32 fileSize = 54 + imageBytes;
    std::memcpy(header + 2, &fileSize, 4);
    const u32 pixelOffset = 54;
    std::memcpy(header + 10, &pixelOffset, 4);
    const u32 dibSize = 40;
    std::memcpy(header + 14, &dibSize, 4);
    const s32 w = Width, h = Height;
    std::memcpy(header + 18, &w, 4);
    std::memcpy(header + 22, &h, 4);
    const u16 planes = 1, bpp = 24;
    std::memcpy(header + 26, &planes, 2);
    std::memcpy(header + 28, &bpp, 2);
    std::memcpy(header + 34, &imageBytes, 4);
    f.write(reinterpret_cast<const char*>(header), 54);
    std::vector<u8> row(rowBytes, 0);
    for (int y = Height - 1; y >= 0; --y) {
        for (int x = 0; x < Width; ++x) {
            u32 c = pixels[static_cast<size_t>(y) * Width + x];
            row[x * 3 + 0] = static_cast<u8>(c & 0xFF);
            row[x * 3 + 1] = static_cast<u8>((c >> 8) & 0xFF);
            row[x * 3 + 2] = static_cast<u8>((c >> 16) & 0xFF);
        }
        f.write(reinterpret_cast<const char*>(row.data()), rowBytes);
    }
    return static_cast<bool>(f);
}

} // namespace RetroRecomp
