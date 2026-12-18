#pragma once
// DMA is performed by the VDP; this header documents the component boundary.
namespace RetroRecomp {
struct DmaStatus {
    unsigned transfers = 0;
    unsigned bytes = 0;
};
} // namespace RetroRecomp
