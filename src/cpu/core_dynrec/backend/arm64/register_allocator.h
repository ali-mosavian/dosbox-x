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

// arm64 code for regions, see dyn_region.h. Values live in the caller-saved
// registers below; the guest registers in their pinned callee-saved ones.
// temp1-temp3 and x13 stay free for the helpers emission calls, x16 and x17
// for TLB lookups.

static const HostReg region_pool[]={HOST_x0,HOST_x1,HOST_x2,HOST_x3,HOST_x4,HOST_x5,HOST_x6,HOST_x7,HOST_x8,HOST_x14,HOST_x15};
static const HostReg REGION_NO_REG=HOST_zr;

namespace {
struct Arm64Allocator {
	HostReg home[REGION_MAX_NODES];
	uint32_t across[REGION_MAX_NODES];	// registers a memory helper must preserve

	bool operator()(const DynRegion &ir,const RegionPlan &plan);
};
}

// The branch exits can still read flag operands after region_flush.
static Arm64Allocator region_alloc;

// Single precision transfers use s16 between adjacent nodes. MOVQ
// transfers directly to and from the x87 file.
static bool region_effect_has_value(const RegionNode &n) {
	if (n.kind==RK_LOAD) return n.op!=RM_SINGLE && n.op!=RM_MMX;
	return n.kind==RK_X87 && (n.op==RX_STSW || (n.op==RX_OUT && dyn_fpu_mem_type(n.g)!=FPU_MEM_F32));
}

// x87 arithmetic preserves these mappings. A stack writeback uses both
// registers as scratch, and a memory helper may change either mapping.
static const HostReg region_entry[2]={HOST_x13,HOST_x9};

// Each stream retains its own TLB offset and the last guest address at
// which the entire access fits. Read and write permissions stay separate.
struct RegionPage {
	HostReg offset,limit;
};
static constexpr RegionPage region_pages[]={{HOST_x8,HOST_x7},{HOST_x6,HOST_x5}};
static constexpr unsigned region_page_count=sizeof(region_pages)/sizeof(region_pages[0]);

// LDUR/STUR accept a signed nine-bit byte displacement.
static constexpr RegionMemoryLimits region_limits={true,-256,255,region_page_count};

static uint32_t region_stream_registers(unsigned count) {
	uint32_t regs=0;
	for (unsigned j=0;j<count;j++)
		regs|=(1u<<region_pages[j].offset)|(1u<<region_pages[j].limit);
	return regs;
}

// MOVQ runs keep the x87 file and the exponent of an MMX result handy.
static const HostReg mmx_base=HOST_x14, mmx_exponent=HOST_x15;
// Zero on block entry. A positive budget marks a direct backedge.
static const HostReg loop_cmp_pending=HOST_x15;

static uint32_t region_reserved(const DynRegion &ir,unsigned streams) {
	return region_stream_registers(streams) | (ir.mmx ? (1u<<mmx_base)|(1u<<mmx_exponent) :
	                ir.loop_cmp_end ? 1u<<loop_cmp_pending : 0);
}

inline bool Arm64Allocator::operator()(const DynRegion &ir,const RegionPlan &plan) {
	region_coalesce(ir,plan.life,pinned_guest_reg,REGION_NO_REG,home);
	const uint32_t reserved=region_reserved(ir,plan.streams.count);
	uint32_t used=reserved;
	for (Bitu i=0;i<ir.nodes;i++) {
		const RegionNode &n=ir.node[i];
		if (!plan.life.live[i]) continue;
		region_operands(ir,n,[&](int16_t x) {
			const HostReg r=home[x];
			if (plan.life.last_use[x]==(int16_t)i && r!=REGION_NO_REG) used&=~(1u<<r);
		});
		// The inputs dying here have been released, the result is not live yet.
		across[i]=used & ~reserved;
		if (home[i]!=REGION_NO_REG || n.kind==RK_CONST || (region_has_effect(n.kind) && !region_effect_has_value(n))) continue;
		HostReg r=REGION_NO_REG;
		for (HostReg c : region_pool) if (!(used & (1u<<c))) { r=c; break; }
		if (r==REGION_NO_REG) return false;
		home[i]=r;
		if (plan.life.last_use[i]>(int16_t)i) used|=1u<<r;
	}
	return true;
}
