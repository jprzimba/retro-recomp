#pragma once
#include "core/megadrive/recompiler/ir/ir.h"

namespace RetroRecomp::ir {

	struct OptimizeStats {
		u32 nopsRemoved = 0;
		u32 flagsRemoved = 0;
		u32 movesFolded = 0;
		u32 constantsFolded = 0;
	};

	// Local, block-scoped optimization:
	//  - removes NOPs
	//  - suppresses flag computation whose results are dead before the next write
	//  - folds immediate arithmetic on constants when flags are dead
	//  - removes adjacent overwritten register moves
	OptimizeStats optimize(Block &block);

} // namespace RetroRecomp::ir
