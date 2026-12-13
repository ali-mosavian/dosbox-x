/*
 *  Copyright (C) 2002-2021  The DOSBox Team
 *
 *  This program is free software; you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation; either version 2 of the License, or
 *  (at your option) any later version.
 *
 *  This program is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.
 *
 *  You should have received a copy of the GNU General Public License along
 *  with this program; if not, write to the Free Software Foundation, Inc.,
 *  51 Franklin Street, Fifth Floor, Boston, MA 02110-1301, USA.
 */

#pragma once

#include "analysis/control_flow.h"
#include "analysis/value_numbering.h"
#include "analysis/flags.h"
#include "analysis/loops.h"
#include "analysis/coalescing.h"

struct RegionPlan {
	RegionLiveness life;
	RegionMappings mappings;
	RegionStreams streams;
	int16_t segment = REGION_NONE;
};

class RegionPlanner {
	// Keep the retry copy off the translator stack.
	RegionNode original[REGION_MAX_NODES];

	// Rewriting operands must precede liveness. Loop invariants extend
	// live ranges through the backedge before register allocation.
	static INLINE void analyze(DynRegion &ir, RegionPlan &plan, const RegionMemoryLimits &limits,
	                           const uint32_t *const segments, const bool merge)
	{
		plan.mappings = RegionMappings();
		plan.streams.count = 0;
		plan.segment = merge ? region_fold_segment(ir, segments) : REGION_NONE;
		region_cse(ir, merge);

		if (merge) {
			if (limits.reuse)
				region_plan_ranges(ir, plan.mappings, limits);
			region_defer_flags(ir);
		}

		region_liveness(ir, plan.life);
		if (limits.reuse && ir.accesses) {
			if (merge)
				region_loop_prefix(ir, plan.life, plan.mappings);
			region_plan_mappings(ir, plan.mappings);
			if (merge)
				region_plan_streams(ir, plan.mappings, plan.streams, limits.streams);
		}
		if (!plan.mappings.loop())
			ir.loop_cmp_end = 0;
	}

public:
	template <typename Allocate>
	bool build(DynRegion &ir, RegionPlan &plan, const RegionMemoryLimits &limits,
	           const uint32_t *const segments, Allocate &&allocate)
	{
		std::copy_n(ir.node, ir.nodes, original);
		analyze(ir, plan, limits, segments, true);
		if (allocate(ir, plan))
			return true;

		// Release stream registers first. If merged values still live too
		// long, restore the original operands and recompute all live ranges.
		if (plan.streams.count) {
			plan.streams.count = 0;
			if (allocate(ir, plan))
				return true;
		}

		std::copy_n(original, ir.nodes, ir.node);
		analyze(ir, plan, limits, segments, false);
		return allocate(ir, plan);
	}
};
