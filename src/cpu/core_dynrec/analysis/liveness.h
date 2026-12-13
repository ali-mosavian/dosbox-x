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

struct RegionLiveness {
	int16_t last_use[REGION_MAX_NODES];
	bool live[REGION_MAX_NODES];
};

static inline void region_liveness(const DynRegion &ir, RegionLiveness &life)
{
	for (Bitu i = 0; i < ir.nodes; i++) {
		life.live[i] = region_has_effect(ir.node[i].kind);
		life.last_use[i] = (int16_t) i;
	}

	for (Bitu i = ir.nodes; i-- > 0;) {
		if (!life.live[i])
			continue;
		region_operands(ir, ir.node[i], [&](const int16_t operand) {
			life.live[operand] = true;
			if (life.last_use[operand] < (int16_t) i)
				life.last_use[operand] = (int16_t) i;
		});
	}
}
