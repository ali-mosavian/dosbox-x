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

// A split flag update has its inputs before the ALU operation and its
// result after it. Keep them together for the memory exits in this interval.
static inline void region_attach_fault_flags(DynRegion &ir, const int16_t first, const int16_t last,
                                             const int16_t end)
{
	auto &inputs = ir.node[first];
	auto &record = ir.node[last];
	record.a = inputs.a;
	record.b = inputs.b;
	record.oldcf = inputs.oldcf;
	record.imm = inputs.imm;

	// On a miss, undo a wrapping add or subtract to recover the original register.
	const bool reversible = record.imm == t_ADDd || record.imm == t_SUBd;
	if (reversible && ir.node[record.a].kind == RK_GUEST && !ir.is_const(record.b))
		record.a = REGION_NONE;

	inputs.kind = RK_NOP;
	record.kind = RK_NOP;
	for (int16_t i = last + 1; i < end; ++i) {
		auto &access = ir.node[i];
		if (access.is_memory())
			access.c = last;
	}
}

// Carry consumers use values directly. Between two complete flag writes,
// only memory exits need the old record. The intervals are disjoint.
static inline void region_defer_flags(DynRegion &ir)
{
	int16_t first = REGION_NONE;
	int16_t last = REGION_NONE;
	for (int16_t i = 0; i < static_cast<int16_t>(ir.nodes); ++i) {
		const auto &node = ir.node[i];
		if (node.kind == RK_FLAGS && node.op) {
			first = last = i;
			continue;
		}
		if (node.kind == RK_FLAGS && !node.imm) {
			last = i;
			continue;
		}

		// A fused branch can move its producer's record to fall-through.
		const bool overwrites_flags =
		    node.kind == RK_FLAGS && node.imm != t_INCd && node.imm != t_DECd;
		const bool fused_branch = node.kind == RK_BRANCH && last != ir.flags.behind;
		if (overwrites_flags || fused_branch) {
			if (last != REGION_NONE)
				region_attach_fault_flags(ir, first, last, i);
			if (fused_branch)
				break;

			first = i;
			last = node.c == REGION_NONE ? REGION_NONE : i;
			continue;
		}

		const bool same_instruction_store =
		    node.kind == RK_STORE && last != REGION_NONE && node.insn == ir.node[last].insn;
		if (node.kind == RK_GUARD || node.kind == RK_BRANCH || node.kind == RK_FLAGS ||
		    same_instruction_store)
			first = last = REGION_NONE;
	}
}
