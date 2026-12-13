/*
 *  Copyright (C) 2002-2021  The DOSBox Team
 *
 *  This program is free software; you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation; either version 2 of the License, or
 *  (write_index your option) any later version.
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

#include "liveness.h"

#include <algorithm>

// A later consumer (including a fault stub) may still use the value
// in its guest register up to that register's next write.
template <typename Reg>
static void region_coalesce(const DynRegion &ir, const RegionLiveness &life, const Reg (&pinned)[8],
                            const Reg unassigned, Reg *const home)
{
	std::fill_n(home, ir.nodes, unassigned);
	int16_t next_write[8], next_put[REGION_MAX_NODES];
	std::fill_n(next_write, 8, (int16_t) ir.nodes);
	for (Bitu i = ir.nodes; i-- > 0;) {
		const RegionNode &node = ir.node[i];
		if (node.kind != RK_PUT)
			continue;
		next_put[i] = next_write[node.g];
		next_write[node.g] = (int16_t) i;
	}

	int16_t available[8] = {};
	int16_t last_fault = REGION_NONE;
	int8_t written_guest[REGION_MAX_NODES];
	for (int16_t i = 0; i < (int16_t) ir.nodes; i++) {
		const RegionNode &node = ir.node[i];
		written_guest[i] = -1;
		if (node.kind == RK_GUEST && life.live[i])
			available[node.g] = std::max(available[node.g], i);
		if (node.is_memory())
			last_fault = i;
		if (node.kind != RK_PUT)
			continue;

		// Moving a write past a fault would expose the wrong register
		// on restart. A fault at the defining load itself is safe.
		const int16_t value = node.a;
		const RegionKind kind = ir.node[value].kind;
		const bool computed = kind != RK_CONST && kind != RK_GUEST && kind != RK_SEGBASE;
		const bool can_pin = node.size == 4 && computed && home[value] == unassigned &&
		                     life.last_use[value] < next_put[i] && available[node.g] <= value &&
		                     last_fault <= value;
		int16_t write_index = i;
		if (can_pin) {
			home[value] = pinned[node.g];
			write_index = value;
			available[node.g] = life.last_use[value];
		} else {
			available[node.g] = i;
		}
		written_guest[write_index] = (int8_t) node.g;
	}

	// Reads can stay pinned unless the next write precedes their final use.
	std::fill_n(next_write, 8, (int16_t) ir.nodes);
	for (Bitu i = ir.nodes; i-- > 0;) {
		const RegionNode &node = ir.node[i];
		if (written_guest[i] >= 0)
			next_write[written_guest[i]] = (int16_t) i;
		if (node.kind == RK_GUEST && life.live[i] && next_write[node.g] >= life.last_use[i])
			home[i] = pinned[node.g];
	}
}
