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

#include "liveness.h"
#include "memory.h"
#include "../../flag_types.h"

// Only move a pure prefix. Its inputs must be unchanged throughout the
// loop, and everything the body reads from it must survive the backedge.
static inline void region_loop_prefix(const DynRegion &ir,RegionLiveness &life,RegionMappings &m) {
	if (!ir.self) return;
	uint8_t written=0;
	for (Bitu i=0;i<ir.nodes;i++) {
		const RegionNode &n=ir.node[i];
		if (n.kind==RK_PUT) written|=1u<<n.g;
		if (n.kind==RK_X87 && n.op!=RX_FLUSH) return;
	}
	// A range entry holds a host pointer, not a TLB offset. Repeat
	// its page check each iteration. No earlier access may invoke a
	// handler before the entry is set, and any later miss clears it.
	if (m.range[0].first!=REGION_NONE || m.range[1].first!=REGION_NONE) {
		for (int16_t i=0;i<(int16_t)ir.nodes;i++) {
			const RegionNode &n=ir.node[i];
			if (!n.is_memory()) continue;
			const int16_t write=n.kind==RK_STORE;
			if (m.range[write].first==i) m.repeat=write;
			break;
		}
		return;
	}
	if (ir.mmx) return;
	for (Bitu i=0;i<ir.nodes;i++) {
		if (!life.live[i]) continue;
		const RegionNode &n=ir.node[i];
		if (n.kind==RK_GUEST && !(written & (1u<<n.g))) continue;
		if (n.kind==RK_SEGBASE && n.g<REGION_STACK_MASK) continue;
		if (n.kind==RK_CONST || region_is_pure(n.kind)) continue;
		if (!n.is_memory()) return;
		m.first=(int16_t)i;
		break;
	}
	if (m.first==REGION_NONE) return;
	for (int16_t i=0;i<m.first;i++)
		if (life.last_use[i]>=m.first) life.last_use[i]=(int16_t)ir.nodes;
	for (Bitu i=m.first;i<ir.nodes;i++) {
		const RegionNode &n=ir.node[i];
		if (n.is_memory() && n.a==ir.node[m.first].a) {
			const bool write=n.kind==RK_STORE;
			if (m.fixed[write]==REGION_NONE) m.fixed[write]=(int16_t)i;
		}
	}
}

// Store slot plus one to keep lookups constant-time even with many streams.
struct RegionStreams {
	uint16_t index[REGION_MAX_NODES];
	unsigned count=0;

	int slot(Bitu i) const { return count ? (int)index[i]-1 : REGION_NONE; }
};

static inline void region_plan_streams(const DynRegion &ir,const RegionMappings &m,RegionStreams &streams,unsigned limit) {
	if (!m.loop() || !limit) return;
	// Inline flag helpers clobber the caller-saved register pool.
	for (Bitu i=0;i<ir.nodes;i++)
		if (ir.node[i].kind==RK_FLAGS && ir.node[i].op) return;
	std::fill_n(streams.index,ir.nodes,0);
	for (int16_t i=0;i<(int16_t)ir.nodes && streams.count<limit;i++) {
		const auto &n=ir.node[i];
		if (!n.is_memory()) continue;
		const bool write=n.kind==RK_STORE;
		if (region_absolute(ir.node[n.a])) continue;
		// Leave shared mappings with their existing owner.
		if (m.range[write].first!=i && (n.size==1 || m.shared(i,write))) continue;
		streams.index[i]=(uint16_t)++streams.count;
	}
}

// CMP r32,[mem] or CMP [mem],r32 followed by JE/JNE back to the CMP.
// Only a direct RAM hit may repeat without returning to the normal path.
static inline const RegionNode *region_poll_branch(const DynRegion &ir,const RegionMappings &m,Bitu cycles) {
	if (m.first==REGION_NONE || ir.insns!=1 || ir.flags.type!=t_CMPd ||
	    cycles!=2 || ir.accesses!=1) return nullptr;
	const auto &branch=ir.node[ir.nodes-1-(ir.exit_flags!=0)];
	if (branch.kind!=RK_BRANCH || (branch.imm!=BR_Z && branch.imm!=BR_NZ)) return nullptr;
	const int16_t other=branch.a==m.first ? branch.b : branch.b==m.first ? branch.a : REGION_NONE;
	if (other==REGION_NONE || ir.node[other].kind!=RK_GUEST) return nullptr;
	return &branch;
}
