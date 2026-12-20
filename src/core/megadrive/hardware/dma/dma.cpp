#include "core/megadrive/hardware/dma/dma.h"
// DMA transfers are implemented by the VDP (see src/hardware/vdp/vdp.cpp).
// This translation unit exists to keep the hardware/dma component in the build
// graph and to document that DMA is handled at the VDP boundary.
