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

static const uint8_t *region_loop_body;
static HostReg region_loop_entry;
static HostReg region_budget;

// Incoming links skip the normal entry and its EIP load. Both outgoing
// edges check exhaustion while their flag operands are still available.
static void region_begin_links() {
	gen_mov_word_to_reg(DRC_LINK_EIP,&reg_eip,true);
	gen_set_budget_entry(decode.block);
	region_tail.reserved+=4*4; // EIP, cycles and dyn_return
	region_tail.restore_flags=0;
	if (region.exit_flags) {
		region_tail.restore_flags=region.fallthrough_flags ? 2 : 3;
		region_tail.exit_flags=region_flag_stores(region.node[region.exit_flags]);
		region_tail.reserved+=REGION_FLAG_WORDS*4;
	}
}

static void region_charge_link(Bitu index,uint32_t delta) {
	if (delta) region_add_imm(DRC_LINK_EIP,DRC_LINK_EIP,delta);
	cache_addd( SUB_IMM(DRC_LINK_BUDGET,DRC_LINK_BUDGET,decode.cycles,0) | 0x20000000 ); // subs
	region_tail.exhausted[index]=(DRC_PTR_SIZE_IM)cache.pos;
	cache_addd( 0x5400000d ); // b.le
	if (index) region.exit_flags=0;
}

// Use a spare register only when every side exit can publish the budget.
static HostReg region_budget_register(const RegionMappings &m,const RegionStreams &streams,int16_t segment) {
	const bool loop=m.loop();
	if (!loop && (region.self || !cpu.code.big || !decode.big_op || segment!=REGION_NONE ||
	              !region_at_block_entry() ||
	              !decode.ir_op || !region_is_jcc(*decode.ir_op))) return REGION_NO_REG;
	uint32_t offset;
	if (!decode.cycles || decode.cycles>=4096 || !gen_flags_field_offset(&CPU_Cycles,4,offset))
		return REGION_NO_REG;
	uint32_t used=region_reserved(region,streams.count);
	bool branch=false;
	for (Bitu i=0;i<region.nodes;i++) {
		const auto &n=region.node[i];
		if (n.kind==RK_GUARD || (n.kind==RK_FLAGS && n.op) ||
		    (n.kind==RK_X87 && n.op!=RX_FLUSH)) return REGION_NO_REG;
		if (n.kind==RK_BRANCH) branch=true;
		used|=1u<<region_alloc.home[i];
	}
	if (!loop) {
		if (!branch || (used & (1u<<DRC_LINK_BUDGET))) return REGION_NO_REG;
		decode.block->page.carries_budget=true;
		return DRC_LINK_BUDGET;
	}
	for (HostReg r:region_pool) if (!(used & (1u<<r))) return r;
	return REGION_NO_REG;
}

// On exhaustion or after a handler use the ordinary link and entry checks.
static void region_loop_backedge(void) {
	if (decode.block->page.carries_budget) return;
	const bool cached=region_budget!=REGION_NO_REG;
	if (region_loop_body) {
#ifdef DRC_REGION_PROFILE
		region_profile_start().words[RK_BRANCH]=3+(region.loop_cmp_end!=0);
#endif
		if (cached) cache_addd( SUB_IMM(region_budget,region_budget,decode.cycles,0) | 0x20000000 ); // subs
		else cache_addd( CMP_IMM(temp3,0,0) );
		if (region.loop_cmp_end) gen_mov_regs(loop_cmp_pending,cached ? region_budget : temp3);
		cache_addd( CBZ64_FWD(region_loop_entry,8) );
		cache_addd( BGT_FWD((uint32_t)(region_loop_body-cache.pos)&0x1ffffc) );
	}
	if (cached || region.exit_flags) {
#ifdef DRC_REGION_PROFILE
		auto &profile=region_profile_start();
		profile.words[RK_BRANCH]=cached;
		const auto start=cache.pos;
#endif
		if (region.exit_flags) {
			region_emit_flags(region_flag_stores(region.node[region.exit_flags]));
			region.exit_flags=0;
			region.loop_cmp_end=0;
		}
#ifdef DRC_REGION_PROFILE
		profile.words[RK_FLAGS]=(uint32_t)(cache.pos-start)/4;
#endif
		if (cached) gen_mov_word_from_reg(region_budget,&CPU_Cycles,true);
	}
}

inline DRC_PTR_SIZE_IM Arm64Emitter::emit_branch(const RegionNode &n,bool cached) {
	if (n.b==REGION_NONE && (n.imm==BR_Z || n.imm==BR_NZ)) {
		const HostReg result=region_alloc.home[n.a];
		if (!cached) dyn_reduce_cycles();
		const auto site=(DRC_PTR_SIZE_IM)cache.pos;
		cache_addd( n.imm==BR_Z ? CBZ_FWD(result,0) : CBNZ_FWD(result,0) );
		return site;
	}
	if (!sub || after_sub!=cache.pos || sub->a!=n.a || sub->b!=n.b) {
		const HostReg a=region_reg(n.a,temp2);
		const uint32_t imm=region.is_const(n.b) ? region.node[n.b].imm : 0;
		if (n.b==REGION_NONE || (region.is_const(n.b) && imm<4096)) cache_addd( CMP_IMM(a, imm, 0) );
		else if (region.is_const(n.b) && (uint32_t)-imm<4096)
			cache_addd( 0x3100001f + (a << 5) + (((uint32_t)-imm) << 10) );	// cmn a, #-imm
		else cache_addd( 0x6b00001f + (region_reg(n.b,temp3) << 16) + (a << 5) );	// cmp a, b
	}
	if (!cached) dyn_reduce_cycles();	// leaves the host flags
	const auto site=(DRC_PTR_SIZE_IM)cache.pos;
	cache_addd( 0x54000000 + region_host_cond((BranchTypes)n.imm) );	// b.cond, which gen_fill_branch points at its target
	return site;
}
