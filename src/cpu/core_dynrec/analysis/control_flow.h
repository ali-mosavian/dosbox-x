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

// How a jcc of btype right after the region's last instruction reads its
// flags from a host compare: of its operands (sub, cmp), or of its result
// with 0 (logic ops; add for ZF and SF only).
enum RegionCompare { RC_NONE, RC_OPERANDS, RC_RESULT };

static inline RegionCompare region_branch_compare(const DynRegion &ir, const BranchTypes condition,
                                                  const bool forwarded)
{
	if (!ir.flags.after || condition == BR_P || condition == BR_NP)
		return RC_NONE;
	if (ir.flags.after != ir.insns) {
		// The decoder forwards the producer across flag-neutral instructions.
		if (!forwarded)
			return RC_NONE;
		if (condition != BR_Z && condition != BR_NZ)
			return RC_NONE;
		return RC_RESULT;
	}
	switch (ir.flags.type) {
		// Zero-extended operands preserve equality and unsigned order.
		// Signed conditions must use the guest operand width.
		case t_CMPb:
			return condition >= BR_B && condition <= BR_NBE ? RC_OPERANDS : RC_NONE;
		case t_TESTb:
		case t_TESTw:
			return condition == BR_Z || condition == BR_NZ ? RC_RESULT : RC_NONE;
		case t_SUBd:
		case t_CMPd:
			return RC_OPERANDS;
		case t_ANDd:
		case t_ORd:
		case t_XORd:
		case t_TESTd:
			return RC_RESULT;
		case t_INCd:
		case t_DECd:
		case t_ADDd:
			return condition == BR_Z || condition == BR_NZ || condition == BR_S ||
			               condition == BR_NS
			           ? RC_RESULT
			           : RC_NONE;
		default:
			return RC_NONE;
	}
}

// On a direct backedge, the preceding CMP can be reconstructed at a
// memory exit until either operand changes. Stop at a full flag write.
static inline Bitu region_loop_cmp_end(const DynRegion &ir)
{
	if (!ir.self || ir.mmx || ir.flags.type != t_CMPd || ir.flags.after != ir.insns)
		return 0;
	const auto &a = ir.node[ir.flags.a];
	const auto &b = ir.node[ir.flags.b];
	if (a.kind != RK_GUEST || b.kind != RK_GUEST)
		return 0;
	bool operand_changed = false;
	for (Bitu i = 0; i < ir.nodes; i++) {
		const auto &node = ir.node[i];
		if (node.kind == RK_PUT && (node.g == a.g || node.g == b.g))
			operand_changed = true;
		if (operand_changed && node.is_memory())
			return 0;
		if (node.kind == RK_GUARD || node.kind == RK_X87)
			return 0;
		if (node.kind == RK_FLAGS)
			return node.op || node.imm == t_INCd || node.imm == t_DECd ? 0 : i;
	}
	return 0;
}
