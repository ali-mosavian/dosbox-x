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

#include "../region_ir.h"

#include <algorithm>

// A digital search tree per bucket. Each collision consumes one more
// key bit, so even a single bucket needs at most 128 steps per lookup.
// Links are node indices plus one, zero for an empty subtree.
struct RegionValues {
	struct Entry {
		uint64_t lo, hi;
		int16_t child[2];
	} entries[REGION_MAX_NODES];
	int16_t root[64] = {};

	int16_t intern(const int16_t i, const RegionNode &node)
	{
		const uint64_t lo =
		    (uint16_t) node.a | ((uint64_t) (uint16_t) node.b << 16) | ((uint64_t) node.imm << 32);
		const uint64_t hi = node.kind | ((uint64_t) node.op << 8) | ((uint64_t) node.size << 16) |
		                    ((uint64_t) node.g << 24) | ((uint64_t) node.scale << 32) |
		                    ((uint64_t) (uint16_t) node.c << 40);
		int16_t *link = &root[((lo ^ hi) * 0x9e3779b97f4a7c15ULL) >> 58];
		for (unsigned bit = 0; *link; bit++) {
			Entry &entry = entries[*link - 1];
			if (entry.lo == lo && entry.hi == hi)
				return *link - 1;
			link = &entry.child[((bit < 64 ? lo : hi) >> (bit & 63)) & 1];
		}
		entries[i] = {lo, hi, {0, 0}};
		*link = i + 1;
		return i;
	}
};

// Merge repeated segment bases and guest reads up to the next write.
// The allocation retry skips merging pure expressions to shorten live ranges.
static inline void region_cse(DynRegion &ir, const bool merge_values)
{
	int16_t segments[REGION_VARS], guest[8];
	RegionValues pure;
	std::fill_n(segments, REGION_VARS, REGION_NONE);
	std::fill_n(guest, 8, REGION_NONE);

	int16_t canonical[REGION_MAX_NODES];
	for (Bitu i = 0; i < ir.nodes; i++) {
		RegionNode &node = ir.node[i];
		canonical[i] = (int16_t) i;

		const auto remap = [&](int16_t &operand) {
			if (operand != REGION_NONE)
				operand = canonical[operand];
		};
		remap(node.a);
		remap(node.b);
		remap(node.c);
		remap(node.oldcf);

		// The segment was selected before any exchange of base and index.
		if (node.kind == RK_LEA && !node.scale && node.b != REGION_NONE && node.a > node.b)
			std::swap(node.a, node.b);

		if (node.kind == RK_SEGBASE) {
			if (segments[node.g] != REGION_NONE)
				canonical[i] = segments[node.g];
			else
				segments[node.g] = (int16_t) i;
		} else if (node.kind == RK_GUEST) {
			if (guest[node.g] != REGION_NONE)
				canonical[i] = guest[node.g];
			else
				guest[node.g] = (int16_t) i;
		} else if (node.kind == RK_PUT) {
			guest[node.g] = REGION_NONE;
		} else if (merge_values && node.kind == RK_ALU && node.a == node.b &&
		           (node.op == RA_AND || node.op == RA_OR)) {
			// TEST, AND and OR can reuse the input for both the result and flags.
			canonical[i] = node.a;
		} else if (merge_values && region_is_pure(node.kind)) {
			canonical[i] = pure.intern(static_cast<int16_t>(i), node);
		}
	}
}
