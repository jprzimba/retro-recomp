#include "test_framework.h"
#include "common/presentation.h"
#include <cmath>

using namespace RetroRecomp;

namespace {
float mapTextureX(const PresentViewport& vp, float x) {
    return vp.x + x * vp.width / static_cast<float>(kPresentTextureWidth);
}
float mapTextureY(const PresentViewport& vp, float y) {
    return vp.y + y * vp.height / static_cast<float>(kPresentTextureHeight);
}
bool near(float a, float b, float eps = 0.01f) {
    return std::fabs(a - b) <= eps;
}
} // namespace

TEST(presentation_full_texture_matches_legacy_viewport_math) {
    // Mega Drive H40 and full-screen SNES frames keep the existing integer
    // scaling geometry.
    PresentSourceRect source{};
    PresentViewport vp = computePresentViewport(1280, 720, source, true, false, false);
    EXPECT_TRUE(near(vp.x, 160.0f));
    EXPECT_TRUE(near(vp.y, 24.0f));
    EXPECT_TRUE(near(vp.width, 960.0f));
    EXPECT_TRUE(near(vp.height, 672.0f));

    // Non-integer fit to a 1280x720 window letterboxes the 10:7 picture
    // horizontally centred with full height.
    vp = computePresentViewport(1280, 720, source, false, false, false);
    EXPECT_TRUE(near(vp.x, (1280.0f - 720.0f * 320.0f / 224.0f) * 0.5f));
    EXPECT_TRUE(near(vp.y, 0.0f));
    EXPECT_TRUE(near(vp.width, 720.0f * 320.0f / 224.0f));
    EXPECT_TRUE(near(vp.height, 720.0f));

    // Fill window stretches the full texture to the window.
    vp = computePresentViewport(1280, 720, source, true, false, true);
    EXPECT_TRUE(near(vp.x, 0.0f));
    EXPECT_TRUE(near(vp.y, 0.0f));
    EXPECT_TRUE(near(vp.width, 1280.0f));
    EXPECT_TRUE(near(vp.height, 720.0f));
}

TEST(presentation_h32_side_borders_are_cropped_identically) {
    // H32 sources are 256 pixels wide and centred in the 320-pixel texture;
    // expanding the viewport by 320/256 keeps the old side-border crop while
    // leaving full-texture Mega Drive H40 geometry unchanged.
    PresentSourceRect source{32, 0, 256, 224};
    PresentViewport vp = computePresentViewport(1280, 720, source, true, false, false);
    EXPECT_TRUE(near(vp.x, 160.0f));
    EXPECT_TRUE(near(vp.y, 24.0f));
    EXPECT_TRUE(near(vp.width, 960.0f));
    EXPECT_TRUE(near(vp.height, 672.0f));
    // Active 256x224 content maps to the centred 768x672 box; the 32-pixel
    // texture borders fall outside the window/clip region.
    EXPECT_TRUE(near(mapTextureX(vp, 32.0f), 256.0f));
    EXPECT_TRUE(near(mapTextureX(vp, 288.0f), 1024.0f));

    vp = computePresentViewport(1280, 720, source, true, false, true);
    EXPECT_TRUE(near(mapTextureX(vp, 32.0f), 0.0f));
    EXPECT_TRUE(near(mapTextureX(vp, 288.0f), 1280.0f));
    EXPECT_TRUE(near(mapTextureY(vp, 0.0f), 0.0f));
    EXPECT_TRUE(near(mapTextureY(vp, 224.0f), 720.0f));
}

TEST(presentation_fill_window_maps_active_band_to_window_edges) {
    // SFA2-style letterbox: active display rows 24..214 (191 rows) inside the
    // 256x224 framebuffer. With Fill Window the active picture must reach all
    // four window edges, leaving no top/bottom bars behind (the old code
    // stretched the full 224 rows including the forced-blank bands).
    PresentSourceRect source{32, 24, 256, 191};
    PresentViewport vp = computePresentViewport(1280, 720, source, true, false, true);
    EXPECT_TRUE(near(mapTextureX(vp, 32.0f), 0.0f));
    EXPECT_TRUE(near(mapTextureX(vp, 288.0f), 1280.0f));
    EXPECT_TRUE(near(mapTextureY(vp, 24.0f), 0.0f));
    EXPECT_TRUE(near(mapTextureY(vp, 215.0f), 720.0f));

    // The blank texture rows above/below the active band lie outside the
    // clip region.
    EXPECT_TRUE(mapTextureY(vp, 0.0f) < 0.0f);
    EXPECT_TRUE(mapTextureY(vp, 224.0f) > 720.0f);

    // Wide Screen in a >=16:9 window takes the same full-window path, so it
    // also presents the active band without bars instead of the blank rows.
    PresentViewport wide = computePresentViewport(1600, 900, source, true, true, false);
    EXPECT_TRUE(near(mapTextureX(wide, 32.0f), 0.0f));
    EXPECT_TRUE(near(mapTextureX(wide, 288.0f), 1600.0f));
    EXPECT_TRUE(near(mapTextureY(wide, 24.0f), 0.0f));
    EXPECT_TRUE(near(mapTextureY(wide, 215.0f), 900.0f));
}

TEST(presentation_normal_mode_keeps_square_pixels_for_active_band) {
    // With Fill Window off, cropping the forced-blank rows must not distort
    // the visible picture. The viewport scale must be identical on both axes
    // and the active band's native pixel aspect (256x191) is preserved.
    PresentSourceRect source{32, 24, 256, 191};
    const PresentViewport vp = computePresentViewport(1280, 720, source, true, false, false);
    const float texelScaleX = vp.width / static_cast<float>(kPresentTextureWidth);
    const float texelScaleY = vp.height / static_cast<float>(kPresentTextureHeight);
    EXPECT_TRUE(near(texelScaleX, 3.0f));
    EXPECT_TRUE(near(texelScaleY, 3.0f));
    EXPECT_TRUE(near(texelScaleX, texelScaleY));

    const float left = mapTextureX(vp, 32.0f);
    const float right = mapTextureX(vp, 288.0f);
    const float top = mapTextureY(vp, 24.0f);
    const float bottom = mapTextureY(vp, 215.0f);
    const float activeAspect = (right - left) / (bottom - top);
    EXPECT_TRUE(near(activeAspect, 256.0f / 191.0f, 0.001f));
    // The 256-wide picture is centred horizontally in the 1280-wide window.
    EXPECT_TRUE(near(left, (1280.0f - (right - left)) * 0.5f));

    // Fit-to-window (non-integer) also uses one uniform scale factor and fills
    // the height while keeping the active band within the window.
    const PresentViewport fit = computePresentViewport(1280, 720, source, false, false, false);
    const float fitScaleX = fit.width / static_cast<float>(kPresentTextureWidth);
    const float fitScaleY = fit.height / static_cast<float>(kPresentTextureHeight);
    EXPECT_TRUE(near(fitScaleX, fitScaleY));
    EXPECT_TRUE(near(mapTextureY(fit, 24.0f), 0.0f));
    EXPECT_TRUE(near(mapTextureY(fit, 215.0f), 720.0f));
    EXPECT_TRUE(mapTextureX(fit, 32.0f) > 0.0f);
    EXPECT_TRUE(mapTextureX(fit, 288.0f) < 1280.0f);
}

TEST(presentation_wide_screen_letterboxes_in_narrow_window) {
    // On a 4:3 window Wide Screen keeps a 16:9 box; the active band maps into
    // that box and the blank source rows stay cropped.
    PresentSourceRect source{32, 24, 256, 191};
    const PresentViewport vp = computePresentViewport(1024, 768, source, false, true, false);
    const float boxLeft = mapTextureX(vp, 32.0f);
    const float boxRight = mapTextureX(vp, 288.0f);
    const float boxTop = mapTextureY(vp, 24.0f);
    const float boxBottom = mapTextureY(vp, 215.0f);
    EXPECT_TRUE(near(boxLeft, 0.0f));
    EXPECT_TRUE(near(boxRight, 1024.0f));
    EXPECT_TRUE(near(boxTop, (768.0f - 576.0f) * 0.5f));
    EXPECT_TRUE(near(boxBottom, 768.0f - (768.0f - 576.0f) * 0.5f));
    EXPECT_TRUE(near((boxRight - boxLeft) / (boxBottom - boxTop), 1024.0f / 576.0f, 0.001f));
    EXPECT_TRUE(mapTextureY(vp, 0.0f) < boxTop);
    EXPECT_TRUE(mapTextureY(vp, 224.0f) > boxBottom);
}

TEST(presentation_clamps_invalid_source_rect) {
    PresentSourceRect empty{32, 224, 256, 0};
    const PresentViewport vp = computePresentViewport(1280, 720, empty, false, false, true);
    EXPECT_TRUE(vp.width > 0.0f);
    EXPECT_TRUE(vp.height > 0.0f);
    const PresentViewport zeroWindow = computePresentViewport(0, 0, PresentSourceRect{}, true, false, false);
    EXPECT_TRUE(near(zeroWindow.width, 0.0f));
    EXPECT_TRUE(near(zeroWindow.height, 0.0f));
}
