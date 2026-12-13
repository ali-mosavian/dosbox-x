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
#include "../../flag_types.h"

// In-region carry consumers use values directly. Between two complete
// flag writes only memory exits need the old record. The intervals are
// disjoint. The unmerged allocation retry keeps the shorter live ranges.
static inline void region_defer_flags(DynRegion &ir) {
	int16_t first=REGION_NONE,last=REGION_NONE;
	for (int16_t i=0;i<(int16_t)ir.nodes;i++) {
		RegionNode &n=ir.node[i];
		if (n.kind==RK_FLAGS && n.op) {
			first=last=i;
		} else if (n.kind==RK_FLAGS && !n.imm) {
			last=i;
		} else if ((n.kind==RK_FLAGS && n.imm!=t_INCd && n.imm!=t_DECd) ||
		           (n.kind==RK_BRANCH && last!=ir.flags.behind)) {
			// A fused branch can move its producer's record to fall-through.
			if (last!=REGION_NONE) {
				RegionNode &record=ir.node[last];
				record.a=ir.node[first].a;
				record.b=ir.node[first].b;
				record.oldcf=ir.node[first].oldcf;
				record.imm=ir.node[first].imm;
				// Undo a wrapping add or subtract on a miss instead of
				// copying the original register on every RAM hit.
				if ((record.imm==t_ADDd || record.imm==t_SUBd) &&
				    ir.node[record.a].kind==RK_GUEST && !ir.is_const(record.b))
					record.a=REGION_NONE;
				record.kind=ir.node[first].kind=RK_NOP;
				for (int16_t j=last+1;j<i;j++) {
					auto &access=ir.node[j];
					if (access.is_memory()) access.c=last;
				}
			}
			if (n.kind==RK_BRANCH) break;
			first=i;
			last=n.c==REGION_NONE ? REGION_NONE : i;
		} else if (n.kind==RK_GUARD || n.kind==RK_BRANCH || n.kind==RK_FLAGS ||
		           (n.kind==RK_STORE && last!=REGION_NONE && n.insn==ir.node[last].insn)) {
			first=last=REGION_NONE;
		}
	}
}
