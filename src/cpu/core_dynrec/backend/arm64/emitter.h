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

#include "register_allocator.h"
#include "profile.h"

struct RegionStub;

namespace {
struct Arm64Emitter {
	const RegionPlan &plan;
	const RegionNode *poll;
	RegionStub *previous_range=nullptr;
	const RegionNode *sub=nullptr;
	const uint8_t *after_sub=nullptr;
#ifdef DRC_REGION_PROFILE
	RegionProfile *profile=nullptr;
#endif

	void emit_alu(const RegionNode &n,HostReg d);
	DRC_PTR_SIZE_IM emit_branch(const RegionNode &n,bool cached);
	void emit_memory(Bitu i);
	DRC_PTR_SIZE_IM emit();
};
}

#include "instruction_selection.h"
#include "exits.h"
#include "control_flow.h"
#include "memory.h"

inline DRC_PTR_SIZE_IM Arm64Emitter::emit() {
	const auto &mappings=plan.mappings;
	const auto &streams=plan.streams;
	DRC_PTR_SIZE_IM site=0;
	region_loop_body=nullptr;
	region_budget=poll ? REGION_NO_REG : region_budget_register(mappings,streams,plan.segment);
	const bool cached=region_budget!=REGION_NO_REG;
	const bool loop_budget=cached && !decode.block->page.carries_budget;
	if (decode.block->page.carries_budget) region_begin_links();
#ifdef DRC_REGION_PROFILE
	profile=&region_profile_start();
	if (mappings.first==REGION_NONE) profile->guest=(uint32_t)region.insns;
	const auto guard_start=cache.pos;
#endif
	const int16_t loaded=region_guard_segment(plan);
	if (loop_budget) gen_mov_word_to_reg(region_budget,&CPU_Cycles,true);
	if (region.loop_cmp_end) cache_addd( MOVZ(loop_cmp_pending,0,0) );
	region_forget_pages(streams.count);
	if (region.mmx) region_mmx_enter();
#ifdef DRC_REGION_PROFILE
	profile->words[RK_GUARD]+=(uint32_t)(cache.pos-guard_start)/4;
#endif
	if (mappings.repeat!=REGION_NONE) {
		region_loop_entry=region_entry[mappings.repeat];
		region_loop_body=cache.pos;
#ifdef DRC_REGION_PROFILE
		profile->guest=0;
		profile=&region_profile_start();
		profile->guest=(uint32_t)region.insns;
#endif
	}
	for (Bitu i=0;i<region.nodes;i++) {
		if (!plan.life.live[i] || (int16_t)i==loaded) continue;
		const RegionNode &n=region.node[i];
		const HostReg d=region_alloc.home[i];
		if ((int16_t)i==mappings.first) {
			for (unsigned j=0;j<2;j++) {
				if (mappings.fixed[j]==REGION_NONE) continue;
				const RegionNode &access=region.node[mappings.fixed[j]];
#ifdef DRC_REGION_PROFILE
				const auto before=cache.pos;
#endif
				region_tlb_entry(access,region_entry[j]);
#ifdef DRC_REGION_PROFILE
				const auto count=(uint32_t)(cache.pos-before)/4;
				profile->words[access.kind]+=count;
				profile->tlb+=count;
#endif
			}
		}
#ifdef DRC_REGION_PROFILE
		const auto start=cache.pos;
#endif
		switch (n.kind) {
		case RK_CONST:
			break;
		case RK_CODE:
			gen_mov_qword_to_reg_imm(d,(uint64_t)region.code_ptr[n.imm]);
			switch (n.size) {
				case 1: cache_addd( (n.op ? 0x39c00000 : 0x39400000) + d + (d << 5) ); break;	// ldr(s)b
				case 2: cache_addd( (n.op ? 0x79c00000 : 0x79400000) + d + (d << 5) ); break;	// ldr(s)h
				default: cache_addd( LDR_IMM(d, d, 0) ); break;
			}
			break;
		case RK_GUEST:
			if (d!=pinned_guest_reg[n.g]) cache_addd( MOV_REG_LSL_IMM(d, pinned_guest_reg[n.g], 0) );
			break;
		case RK_SEGBASE:
			gen_mov_word_to_reg(d,region_var(n.g),true);
			break;
		case RK_SETVAR:
			gen_mov_word_from_reg(region_reg(n.a,temp2),region_var(n.g),true);
			break;
		case RK_ALU:
			emit_alu(n,d);
			break;
		case RK_ALUI:
			region_add_imm(d,region_alloc.home[n.a],n.op==RA_ADD ? n.imm : (uint32_t)-n.imm);
			break;
		case RK_EXTR:
			cache_addd( 0x13800000 + (region_reg(n.b,temp3) << 16) + (n.imm << 10) + (region_reg(n.a,temp2) << 5) + d );	// extr d, a, b, #imm
			break;
		case RK_SHIFTI: {
			const HostReg a=region_alloc.home[n.a];
			const Bitu s=n.imm;
			if (n.op==RS_SHL) cache_addd( UBFM(d, a, (32-s)&31, 31-s) );
			else if (n.op==RS_SHR) cache_addd( UBFM(d, a, s, 31) );
			else cache_addd( SBFM(d, a, s, 31) );
			break;
		}
		case RK_LEA: {
			const bool a=n.a!=REGION_NONE, b=n.b!=REGION_NONE;
			if (a && b) cache_addd( ADD_REG_LSL_IMM(d, region_alloc.home[n.a], region_alloc.home[n.b], n.scale) );
			else if (b) cache_addd( UBFM(d, region_alloc.home[n.b], (32-n.scale)&31, 31-n.scale) );
			else if (!a) {
				gen_mov_dword_to_reg_imm(d,n.imm);
				break;
			}
			if (n.imm || !b) region_add_imm(d,b ? d : region_alloc.home[n.a],n.imm);
			break;
		}
		case RK_EXT:
			region_extend(d,region_alloc.home[n.a],n.size,n.op!=0,n.scale);
			break;
		case RK_LOAD:
		case RK_STORE:
			emit_memory(i);
			continue;
		case RK_X87:
			region_x87_emit(i,d);
			break;
		case RK_GUARD: {
			const HostReg ss_base=n.b==REGION_NONE ? HOST_zr : region_alloc.home[n.b];
			cache_addd( ORN_REG_LSL_IMM(temp3,ss_base,region_alloc.home[n.a],0) );
			const RegionInsn &insn=region.insn[n.insn];
			const Bitu e=dyn_add_save_info(retranslate,gen_create_branch_long_nonzero(temp3,true));
			save_info_dynrec[e].cycles=insn.cycles-1;
			save_info_dynrec[e].eip_change=dyn_eip_change(insn.op_start);
			break;
		}
		case RK_PUT: {
			const HostReg to=gen_pinned_guest(n.g,true);
			if (n.size<4) cache_addd( BFI(to, region_reg(n.a,temp2), n.scale, n.size*8) );
			else if (region.is_const(n.a)) gen_mov_dword_to_reg_imm(to,region.node[n.a].imm);
			else if (region_alloc.home[n.a]!=to) cache_addd( MOV_REG_LSL_IMM(to, region_alloc.home[n.a], 0) );
			break;
		}
		case RK_BRANCH:
			site=emit_branch(n,cached);
			break;
		case RK_NOP:
			break;
		case RK_FLAGS: {
			if (decode.block->page.carries_budget && i==region.exit_flags && !region.fallthrough_flags) break;
			if (n.op) {
				region_emit_partial(region_alloc.home[n.c],n.imm);
				break;
			}
			// Storing the lazy result leaves SUBS conditions intact.
			const bool adjacent=after_sub==cache.pos;
			region_emit_flags(region_flag_stores(n));
			if (adjacent) after_sub=cache.pos;
			break;
		}
		}
#ifdef DRC_REGION_PROFILE
		profile->words[n.kind]+=(uint32_t)(cache.pos-start)/4;
		if (n.kind==RK_BRANCH) {
			// A fused Jcc has no RegionInsn. Only fall-through runs the trailing flags.
			if (!poll) profile->guest++;
			if (decode.block->page.carries_budget) profile->words[RK_BRANCH]++; // SUBS on either link
			if (loop_budget || i+1<region.nodes) profile=&region_profile_start();
		}
#endif
		if (loop_budget && n.kind==RK_BRANCH) {
			// Only the fall-through reaches this charge. The taken edge
			// combines it with the check for exhaustion.
			cache_addd( SUB_IMM(region_budget,region_budget,decode.cycles,0) );
			gen_mov_word_from_reg(region_budget,&CPU_Cycles,true);
#ifdef DRC_REGION_PROFILE
			profile->words[RK_BRANCH]=2;
#endif
		}
	}
	return site;
}

static DRC_PTR_SIZE_IM region_emit_plan(const RegionPlan &plan) {
	const auto *poll=region_poll_branch(region,plan.mappings,decode.cycles);
	Arm64Emitter emitter{plan,poll};
	return emitter.emit();
}

#include "call_trace.h"
