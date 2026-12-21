#include "test_framework.h"
#include "core/psx/hardware/gpu/gpu.h"

using namespace RetroRecomp;
using namespace RetroRecomp::psx;

namespace {

// GP0 helper for 32-bit command words.
void gp0(gpu::Gpu &gpu, u32 cmd) {
    gpu.gp0(cmd);
}

void resetForDrawing(gpu::Gpu &gpu) {
    gpu.reset();
    gp0(gpu, 0xE3000000u); // drawing area top-left (0,0)
    gp0(gpu, 0xE4000000u | (511u << 10) | 1023u); // bottom-right
    gp0(gpu, 0xE5000000u); // drawing offset (0,0)
    gp0(gpu, 0xE6000000u); // mask bit off
}

// Upload an 8x8 15-bit texture page at VRAM (0,0), all texels 0x7FFF (white).
void uploadWhiteTexture(gpu::Gpu &gpu) {
    gp0(gpu, 0xA0000000u);
    gp0(gpu, 0u); // x=0, y=0
    gp0(gpu, 8u | (8u << 16)); // 8x8
    for (int i = 0; i < 32; ++i) {
        gp0(gpu, 0x7FFF7FFFu);
    }
}

gpu::RGB16 pixel(gpu::Gpu &gpu, int x, int y) {
    return gpu::RGB16::from_word(gpu.get_vram_pos(static_cast<u16>(x), static_cast<u16>(y)));
}

// 0x0100 in the texpage word selects 15-bit direct colour (bits 7-8 = 2),
// texture page base (0,0).
constexpr u32 kTexPage15Bit = 0x0100u;

} // namespace

TEST(psx_gpu_textured_gouraud_quad_uses_second_triangle_colours) {
    gpu::Gpu gpu;
    resetForDrawing(gpu);
    uploadWhiteTexture(gpu);
    gp0(gpu, 0xE1000000u | (2u << 7)); // draw mode: 15-bit texture page colours

    // Keep the quad away from VRAM (0,0), where the texture page lives.
    constexpr int kBase = 32;
    // 0x3C = Gouraud, textured, quad, blended texture.
    gp0(gpu, 0x3C0000FFu); // colour0 (red) + command
    gp0(gpu, kBase | (kBase << 16)); // v0 (32,32)
    gp0(gpu, 0u); // uv0 (0,0), clut (unused)
    gp0(gpu, 0xFF00u); // colour1 (green)
    gp0(gpu, (kBase + 8) | (kBase << 16)); // v1 (40,32)
    gp0(gpu, 0u | (kTexPage15Bit << 16)); // uv1
    gp0(gpu, 0xFF0000u); // colour2 (blue)
    gp0(gpu, kBase | ((kBase + 8) << 16)); // v2 (32,40)
    gp0(gpu, 0u); // uv2
    gp0(gpu, 0xFFFFFFu); // colour3 (white)
    gp0(gpu, (kBase + 8) | ((kBase + 8) << 16)); // v3 (40,40)
    gp0(gpu, 0u); // uv3

    // (38,38) lies in the second triangle (v1,v2,v3) near v3. With barycentric
    // weights (0.25, 0.25, 0.5) the correct colour is white; using the first
    // triangle's colours would produce a dim blue (r~15, g~15, b~30).
    const auto p = pixel(gpu, kBase + 6, kBase + 6);
    EXPECT_TRUE(p.r >= 25);
    EXPECT_TRUE(p.g >= 25);
    EXPECT_TRUE(p.b >= 25);
    // (33,33) in the first triangle near v0 should stay saturated red/orange.
    const auto p0 = pixel(gpu, kBase + 1, kBase + 1);
    EXPECT_TRUE(p0.r >= 25);
}

TEST(psx_gpu_mask_bit_set_and_preserve) {
    gpu::Gpu gpu;
    resetForDrawing(gpu);

    auto drawQuad = [&](u32 colorWord, int x, int y) {
        gp0(gpu, 0x28000000u | colorWord); // flat untextured quad
        gp0(gpu, static_cast<u32>(x) | (static_cast<u32>(y) << 16));
        gp0(gpu, static_cast<u32>(x + 8) | (static_cast<u32>(y) << 16));
        gp0(gpu, static_cast<u32>(x) | (static_cast<u32>(y + 8) << 16));
        gp0(gpu, static_cast<u32>(x + 8) | (static_cast<u32>(y + 8) << 16));
    };
    const auto raw = [&](int x, int y) {
        return gpu.get_vram_pos(static_cast<u16>(x), static_cast<u16>(y));
    };

    // E6 bit 0 clear: untextured pixels are written with mask bit 0.
    gp0(gpu, 0xE6000000u);
    drawQuad(0x0000FFu, 40, 40); // red
    EXPECT_EQ(static_cast<u32>(raw(42, 42) & 0x8000u), 0u);
    EXPECT_EQ(static_cast<u32>(raw(42, 42) & 0x1Fu), 31u);

    // E6 bit 0 set: force the mask bit on drawn pixels (green).
    gp0(gpu, 0xE6000001u);
    drawQuad(0x00FF00u, 40, 40);
    EXPECT_TRUE((raw(42, 42) & 0x8000u) != 0);
    EXPECT_EQ(static_cast<u32>((raw(42, 42) >> 5) & 0x1Fu), 31u);

    // E6 bit 1 only (bit 0 clear): preserve masked pixels; a blue quad must
    // not overwrite the masked green pixel.
    gp0(gpu, 0xE6000002u);
    drawQuad(0xFF0000u, 40, 40);
    EXPECT_TRUE((raw(42, 42) & 0x8000u) != 0);
    EXPECT_EQ(static_cast<u32>((raw(42, 42) >> 5) & 0x1Fu), 31u);
    EXPECT_EQ(static_cast<u32>(raw(42, 42) & 0x1Fu), 0u);

    // Preserve off: the blue quad overwrites and clears the mask bit.
    gp0(gpu, 0xE6000000u);
    drawQuad(0xFF0000u, 40, 40);
    EXPECT_EQ(static_cast<u32>(raw(42, 42) & 0x8000u), 0u);
    EXPECT_EQ(static_cast<u32>((raw(42, 42) >> 10) & 0x1Fu), 31u);
}

TEST(psx_gpu_textured_polygon_uses_tpage_transparency_mode) {
    gpu::Gpu gpu;
    resetForDrawing(gpu);
    // Opaque white texel with the semi-transparency mask bit set.
    for (int y = 0; y < 8; ++y) {
        for (int x = 0; x < 8; ++x) {
            gpu.set_vram_pos<true>(static_cast<u16>(x), static_cast<u16>(y), 0xFFFFu);
        }
    }

    auto drawBlendQuad = [&](u32 tpage, u16 dest) {
        gpu.set_vram_pos<true>(42, 42, dest);
        // 0x2F: raw + semi-transparent + textured + flat quad.
        gp0(gpu, 0x2F000000u);
        gp0(gpu, 40u | (40u << 16));
        gp0(gpu, 0u); // uv0 / clut
        gp0(gpu, 48u | (40u << 16));
        gp0(gpu, tpage << 16);
        gp0(gpu, 40u | (48u << 16));
        gp0(gpu, 0u);
        gp0(gpu, 48u | (48u << 16));
        gp0(gpu, 0u);
        return pixel(gpu, 42, 42);
    };

    // Global E1 ABR = half (0), polygon TPage ABR = additive (1):
    // the per-polygon textured TPage field must win.
    gp0(gpu, 0xE1000000u | (2u << 7));
    const auto additive = drawBlendQuad(0x100u | (1u << 5), 0x7C00u); // blue dest
    EXPECT_EQ(static_cast<u32>(additive.r), 31u);
    EXPECT_EQ(static_cast<u32>(additive.g), 31u);
    EXPECT_EQ(static_cast<u32>(additive.b), 31u);

    // Global E1 ABR = additive (1), polygon TPage ABR = half (0).
    gp0(gpu, 0xE1000000u | (2u << 7) | (1u << 5));
    const auto half = drawBlendQuad(0x100u, 0x7C00u);
    EXPECT_EQ(static_cast<u32>(half.r), 15u);
    EXPECT_EQ(static_cast<u32>(half.g), 15u);
    EXPECT_EQ(static_cast<u32>(half.b), 31u);
}

TEST(psx_gpu_monochrome_line_and_polyline) {
    gpu::Gpu gpu;
    resetForDrawing(gpu);

    // 0x40: opaque monochrome single line, colour word 0x0000FF = red.
    gp0(gpu, 0x400000FFu);
    gp0(gpu, 10u | (20u << 16));
    gp0(gpu, 20u | (20u << 16));
    for (int x = 10; x <= 20; ++x) {
        const auto p = pixel(gpu, x, 20);
        EXPECT_EQ(static_cast<u32>(p.r), 31u);
        EXPECT_EQ(static_cast<u32>(p.g), 0u);
        EXPECT_EQ(static_cast<u32>(p.b), 0u);
    }
    EXPECT_EQ(static_cast<u32>(pixel(gpu, 9, 20).r), 0u);
    EXPECT_EQ(static_cast<u32>(pixel(gpu, 21, 20).r), 0u);

    // 0x48: opaque monochrome polyline, colour word 0x00FF00 = green.
    gp0(gpu, 0x4800FF00u);
    gp0(gpu, 30u | (30u << 16));
    gp0(gpu, 30u | (40u << 16));
    gp0(gpu, 40u | (40u << 16));
    gp0(gpu, 0x55555555u); // termination code
    for (int y = 30; y <= 40; ++y) {
        const auto p = pixel(gpu, 30, y);
        EXPECT_EQ(static_cast<u32>(p.r), 0u);
        EXPECT_EQ(static_cast<u32>(p.g), 31u);
    }
    for (int x = 30; x <= 40; ++x) {
        const auto p = pixel(gpu, x, 40);
        EXPECT_EQ(static_cast<u32>(p.r), 0u);
        EXPECT_EQ(static_cast<u32>(p.g), 31u);
    }
    EXPECT_EQ(static_cast<u32>(pixel(gpu, 35, 35).g), 0u); // not filled
}

TEST(psx_gpu_shaded_and_semitransparent_lines) {
    gpu::Gpu gpu;
    resetForDrawing(gpu);

    // 0x50: shaded single line from red (0,0) to blue (10,0).
    gp0(gpu, 0x500000FFu);
    gp0(gpu, 0u);
    gp0(gpu, 0xFF0000u);
    gp0(gpu, 10u);
    const auto start = pixel(gpu, 0, 0);
    const auto middle = pixel(gpu, 5, 0);
    const auto end = pixel(gpu, 10, 0);
    EXPECT_TRUE(start.r >= 25);
    EXPECT_EQ(static_cast<u32>(start.b), 0u);
    EXPECT_TRUE(end.b >= 25);
    EXPECT_EQ(static_cast<u32>(end.r), 0u);
    EXPECT_TRUE(middle.r >= 10);
    EXPECT_TRUE(middle.b >= 10);

    // 0x42: semi-transparent monochrome line (ABR mode 0 = half).
    gpu.set_vram_pos<true>(42, 10, 0x7C00u); // blue destination
    gp0(gpu, 0x42FFFFFFu); // white
    gp0(gpu, 40u | (10u << 16));
    gp0(gpu, 44u | (10u << 16));
    const auto blended = pixel(gpu, 42, 10);
    EXPECT_EQ(static_cast<u32>(blended.r), 15u);
    EXPECT_EQ(static_cast<u32>(blended.g), 15u);
    EXPECT_EQ(static_cast<u32>(blended.b), 31u);
}

TEST(psx_gpu_untextured_raw_bit_keeps_vertex_colours) {
    gpu::Gpu gpu;
    resetForDrawing(gpu);

    // 0x39 = Gouraud untextured quad with the raw-texture bit set. The raw bit
    // has no meaning without texturing, but the vertex colours are still used.
    gp0(gpu, 0x390000FFu); // colour0 red + command
    gp0(gpu, 0u); // v0
    gp0(gpu, 0xFF00u); // colour1 green
    gp0(gpu, 8u); // v1 (8,0)
    gp0(gpu, 0xFF0000u); // colour2 blue
    gp0(gpu, 8u << 16); // v2 (0,8)
    gp0(gpu, 0xFFFFFFu); // colour3 white
    gp0(gpu, 8u | (8u << 16)); // v3 (8,8)

    // (1,1) is near the red vertex v0 in the first triangle.
    const auto p = pixel(gpu, 1, 1);
    EXPECT_TRUE(p.r > 15);
    EXPECT_TRUE(p.r > p.g + 5);
    EXPECT_TRUE(p.r > p.b + 5);
}
