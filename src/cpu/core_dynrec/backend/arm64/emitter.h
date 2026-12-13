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
	const RegionNode *const poll;
	DRC_PTR_SIZE_IM branch_site = 0;
	RegionStub *previous_range = nullptr;
	const RegionNode *sub = nullptr;
	const uint8_t *after_sub = nullptr;
#ifdef DRC_REGION_PROFILE
	RegionProfile *profile = nullptr;
#endif

	int16_t emit_prologue(const bool loop_budget);
	void emit_fixed_mappings();
	void emit_alu(const RegionNode &node, const HostReg dest);
	void emit_flags(const Bitu index);
#ifdef DRC_REGION_PROFILE
	void profile_node(const Bitu index, const uint8_t *const start, const bool loop_budget);
#endif
	void emit_node(const Bitu index);
	void emit_memory(const Bitu index);
	HostReg emit_mapping_check(const Bitu index, RegionStub &stub);

	DRC_PTR_SIZE_IM emit_branch(const RegionNode &node, const bool budget_in_register);
	DRC_PTR_SIZE_IM emit();
};
}

#include "instruction_selection.h"
#include "exits.h"
#include "control_flow.h"
#include "memory.h"

inline int16_t Arm64Emitter::emit_prologue(const bool loop_budget)
{
	const auto &mappings = plan.mappings;
	if (decode.block->page.carries_budget)
		region_begin_links();
#ifdef DRC_REGION_PROFILE
	profile = &region_profile_start();
	if (mappings.first == REGION_NONE)
		profile->guest = (uint32_t) region.insns;
	const auto *const guard_start = cache.pos;
#endif

	const int16_t preloaded_segment = region_guard_segment(plan);
	if (loop_budget)
		gen_mov_word_to_reg(region_budget, &CPU_Cycles, true);
	if (region.loop_cmp_end)
		cache_addd(MOVZ(loop_cmp_pending, 0, 0));
	region_forget_pages(plan.streams.count);
	if (region.mmx)
		region_mmx_enter();
#ifdef DRC_REGION_PROFILE
	profile->words[RK_GUARD] += (uint32_t) (cache.pos - guard_start) / 4;
#endif

	if (mappings.repeat != REGION_NONE) {
		region_loop_entry = region_entry[mappings.repeat];
		region_loop_body = cache.pos;
#ifdef DRC_REGION_PROFILE
		profile->guest = 0;
		profile = &region_profile_start();
		profile->guest = (uint32_t) region.insns;
#endif
	}

	return preloaded_segment;
}

// The first access establishes the entries reused by the backedge.
inline void Arm64Emitter::emit_fixed_mappings()
{
	const auto &fixed = plan.mappings.fixed;
	for (unsigned slot = 0; slot < RegionMappings::access_kinds; ++slot) {
		if (fixed[slot] == REGION_NONE)
			continue;

		const RegionNode &access = region.node[fixed[slot]];
#ifdef DRC_REGION_PROFILE
		const auto *const before = cache.pos;
#endif
		region_tlb_entry(access, region_entry[slot]);
#ifdef DRC_REGION_PROFILE
		const auto count = (uint32_t) (cache.pos - before) / 4;
		profile->words[access.kind] += count;
		profile->tlb += count;
#endif
	}
}

inline void Arm64Emitter::emit_flags(const Bitu index)
{
	const auto &node = region.node[index];
	if (decode.block->page.carries_budget && index == region.exit_flags &&
	    (region.deferred_flag_edges & RE_FALLTHROUGH))
		return;

	if (node.op) {
		region_emit_partial(region_alloc.home[node.c], node.imm);
		return;
	}

	// Storing the lazy result leaves SUBS conditions intact.
	const bool adjacent = after_sub == cache.pos;
	region_emit_flags(region_flag_stores(node));
	if (adjacent)
		after_sub = cache.pos;
}

inline void Arm64Emitter::emit_node(const Bitu index)
{
	const auto &node = region.node[index];
	const HostReg dest = region_alloc.home[index];

	switch (node.kind) {
		case RK_CONST:
		case RK_NOP:
			break;
		case RK_CODE:
			gen_mov_qword_to_reg_imm(dest, (uint64_t) region.code_ptr[node.imm]);
			switch (node.size) {
				case 1:
					cache_addd((node.op ? 0x39c00000 : 0x39400000) + dest + (dest << 5));
					break; // ldr(s)b
				case 2:
					cache_addd((node.op ? 0x79c00000 : 0x79400000) + dest + (dest << 5));
					break; // ldr(s)h
				default:
					cache_addd(LDR_IMM(dest, dest, 0));
					break;
			}
			break;
		case RK_GUEST:
			if (dest != pinned_guest_reg[node.g])
				cache_addd(MOV_REG_LSL_IMM(dest, pinned_guest_reg[node.g], 0));
			break;
		case RK_SEGBASE:
			gen_mov_word_to_reg(dest, region_var(node.g), true);
			break;
		case RK_SETVAR:
			gen_mov_word_from_reg(region_reg(node.a, temp2), region_var(node.g), true);
			break;
		case RK_ALU:
			emit_alu(node, dest);
			break;
		case RK_ALUI:
			region_add_imm(dest, region_alloc.home[node.a],
			               node.op == RA_ADD ? node.imm : (uint32_t) -node.imm);
			break;
		case RK_EXTR:
			cache_addd(0x13800000 + (region_reg(node.b, temp3) << 16) + (node.imm << 10) +
			           (region_reg(node.a, temp2) << 5) + dest); // extr d, a, b, #imm
			break;
		case RK_SHIFTI: {
			const HostReg source = region_alloc.home[node.a];
			const Bitu shift = node.imm;
			if (node.op == RS_SHL)
				cache_addd(UBFM(dest, source, (32 - shift) & 31, 31 - shift));
			else if (node.op == RS_SHR)
				cache_addd(UBFM(dest, source, shift, 31));
			else
				cache_addd(SBFM(dest, source, shift, 31));
			break;
		}
		case RK_LEA:
			region_emit_address(node, dest);
			break;
		case RK_EXT:
			region_extend(dest, region_alloc.home[node.a], node.size, node.op != 0, node.scale);
			break;
		case RK_X87:
			region_x87_emit(index, dest);
			break;
		case RK_GUARD: {
			const HostReg ss_base = node.b == REGION_NONE ? HOST_zr : region_alloc.home[node.b];
			cache_addd(ORN_REG_LSL_IMM(temp3, ss_base, region_alloc.home[node.a], 0));
			const RegionInsn &insn = region.insn[node.insn];
			const Bitu exit_index =
			    dyn_add_save_info(retranslate, gen_create_branch_long_nonzero(temp3, true));
			save_info_dynrec[exit_index].cycles = insn.cycles - 1;
			save_info_dynrec[exit_index].eip_change = dyn_eip_change(insn.op_start);
			break;
		}
		case RK_PUT: {
			const HostReg to = gen_pinned_guest(node.g, true);
			if (node.size < 4)
				cache_addd(BFI(to, region_reg(node.a, temp2), node.scale, node.size * 8));
			else if (region.is_const(node.a))
				gen_mov_dword_to_reg_imm(to, region.node[node.a].imm);
			else if (region_alloc.home[node.a] != to)
				cache_addd(MOV_REG_LSL_IMM(to, region_alloc.home[node.a], 0));
			break;
		}
		case RK_FLAGS:
			emit_flags(index);
			break;
		case RK_LOAD:
		case RK_STORE:
			emit_memory(index);
			break;
		case RK_BRANCH:
			branch_site = emit_branch(node, region_budget != REGION_NO_REG);
			break;
	}
}

#ifdef DRC_REGION_PROFILE
inline void Arm64Emitter::profile_node(const Bitu index, const uint8_t *const start,
                                       const bool loop_budget)
{
	const auto &node = region.node[index];
	// Memory emission accounts for the guard and loop body separately.
	if (node.is_memory())
		return;
	profile->words[node.kind] += (uint32_t) (cache.pos - start) / 4;
	if (node.kind == RK_BRANCH) {
		// A fused Jcc has no RegionInsn. Only fall-through runs the trailing flags.
		if (!poll)
			profile->guest++;
		if (decode.block->page.carries_budget)
			profile->words[RK_BRANCH]++; // SUBS on either link
		if (loop_budget || region.exit_flags)
			profile = &region_profile_start();
	}
}
#endif

inline DRC_PTR_SIZE_IM Arm64Emitter::emit()
{
	region_loop_body = nullptr;
	region_budget =
	    poll ? REGION_NO_REG : region_budget_register(plan.mappings, plan.streams, plan.segment);
	const bool budget_in_register = region_budget != REGION_NO_REG;
	const bool loop_budget = budget_in_register && !decode.block->page.carries_budget;
	const int16_t preloaded_segment = emit_prologue(loop_budget);

	const auto emit_with_profile = [&](const Bitu index) {
#ifdef DRC_REGION_PROFILE
		const auto *const start = cache.pos;
#endif
		emit_node(index);
#ifdef DRC_REGION_PROFILE
		profile_node(index, start, loop_budget);
#endif
	};

	// Ordinary exits both check cycles in the successor. Share one flag
	// record before the branch while all its operands are still live.
	const bool shared_flags = region.exit_flags && !budget_in_register && !plan.mappings.loop();
	const Bitu end = shared_flags ? region.exit_flags - 1 : region.nodes;
	for (Bitu index = 0; index < end; ++index) {
		if (!plan.life.live[index] || static_cast<int16_t>(index) == preloaded_segment)
			continue;

		if (static_cast<int16_t>(index) == plan.mappings.first)
			emit_fixed_mappings();

		emit_with_profile(index);
		if (loop_budget && region.node[index].kind == RK_BRANCH) {
			// Only the fall-through reaches this charge. The taken edge
			// combines it with the check for exhaustion.
			cache_addd(SUB_IMM(region_budget, region_budget, decode.cycles, 0));
			gen_mov_word_from_reg(region_budget, &CPU_Cycles, true);
#ifdef DRC_REGION_PROFILE
			profile->words[RK_BRANCH] = 2;
#endif
		}
	}
	if (shared_flags) {
		assert(region.node[end].kind == RK_BRANCH);
		emit_with_profile(region.exit_flags);
		region.exit_flags = 0;
		emit_with_profile(end);
	}
	return branch_site;
}

static DRC_PTR_SIZE_IM region_emit_plan(const RegionPlan &plan)
{
	const auto *const poll = region_poll_branch(region, plan.mappings, decode.cycles);
	Arm64Emitter emitter{plan, poll};
	return emitter.emit();
}

#include "call_trace.h"
