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

// The block tail is emitted after the region's allocation has gone away.
struct RegionFlagStores {
	uint32_t type, imm;
	HostReg a, b, c, oldcf;
	bool partial;
};

static RegionFlagStores region_flag_stores(const RegionNode &node)
{
	const auto home = [](const int16_t index) {
		return index == REGION_NONE ? REGION_NO_REG : region_alloc.home[index];
	};
	const uint32_t immediate = region.is_const(node.b) ? region.node[node.b].imm : 0;
	return {node.imm,     immediate,        home(node.a), home(node.b),
	        home(node.c), home(node.oldcf), node.op != 0};
}

// The slow path of a load or store, emitted in the block's tail.
struct RegionStub {
	DRC_PTR_SIZE_IM branch; // the fast path's branch to the stub
	const uint8_t *resume;  // where the stub returns to
	uint32_t saved;         // registers it saves around its call
	RegionInsn insn;        // the guest instruction, for its exception exit
	DynFpuStack fpu;        // the x87 stack there
	HostReg addr, value;    // value: the load's destination or the store's source
	HostReg budget;
	uint32_t imm; // the store's value when value is HOST_zr
	int16_t offset;
	uint8_t size;
	bool store, sign, single, loop_cmp;
	uint8_t mmx_reg;
	uint8_t invalidate;
	int8_t stream;
	uint8_t streams;
	uint16_t last, span;
	RegionFlagStores flags;
};

static const Bitu REGION_FLAG_WORDS =
    10; // a partial update saves the two memory arguments around its call
static const Bitu REGION_REFILL_WORDS = 10;

// Publish EIP and reload it after BLR. At most four store pairs publish
// the eight pinned registers inherited from the preceding block.
static constexpr Bitu REGION_LINK_STATE_WORDS = 2 + 4;

// Bytes of a slow path that saves regs around its call.
static Bitu region_stub_size(const RegionStub &stub)
{
	Bitu words = 17 + (stub.invalidate & 1) + (stub.invalidate >> 1) + stub.single +
	             (stub.size == 8 ? 5 : 0);
	if (stub.flags.type)
		words += REGION_FLAG_WORDS;
	if (stub.budget != REGION_NO_REG)
		words += 2;
	if (decode.block->page.carries_budget)
		words += REGION_LINK_STATE_WORDS;
	words += stub.streams + (stub.stream == REGION_NONE ? 0 : REGION_REFILL_WORDS);
	for (uint32_t regs = stub.saved; regs; regs &= regs - 1)
		words += 2;
	return words * 4;
}

// The budget's store and reload replace a save/restore pair in the pool.
static const Bitu REGION_STUB_MAX = (20 + 2 * sizeof(region_pool) / sizeof(region_pool[0])) * 4;
static const Bitu REGION_X87_MAX = 64 * 4; // bytes an x87 step emits at most, a write-back included

static struct {
	RegionStub stub[128];
	DRC_PTR_SIZE_IM exhausted[2];
	uint8_t restore_flags;
	RegionFlagStores exit_flags;
	Bitu stubs;
	Bitu reserved; // bytes the stubs not yet emitted take
} region_tail;

// Whether the open region could fill the stubs left with one more instruction.
static bool region_tail_full(void)
{
	return region_tail.stubs + region.accesses + 2 >
	       sizeof(region_tail.stub) / sizeof(region_tail.stub[0]);
}

// Only a single region covering the whole block can inherit link state.
static bool region_at_block_entry()
{
	return cache.pos == decode.body_start && region.insns &&
	       region.insn[0].op_start == decode.code_start;
}

// Bytes the open region and the block's slow paths may still emit.
static Bitu region_size_bound(void)
{
	// an x87 step changes the stack a slow path writes back
	const Bitu writeback = region.x87 ? gen_fpu_writeback_size(0xff, 0, 1)
	                                  : dyn_fpu_stack_writeback_size(decode.fpu_stack);
	const Bitu guard =
	    decode.entry_assumed && region.accesses ? 36 + DYN_SAVE_INFO_MAX + writeback : 0;
	const Bitu mmx = region.mmx ? 48 + region.accesses * 20 : 0;
	// A guest register needs at most one move. Constants are emitted
	// by their consumers. Count both as one word to keep the bound cheap.
	const Bitu body = region.inputs * 4 + (region.nodes - region.inputs) * 40;
	const Bitu flags = region.mmx ? 0 : region.accesses * REGION_FLAG_WORDS * 4;
	const Bitu pages = region.accesses >= 2
	                       ? region_page_count * (1 + REGION_REFILL_WORDS + region.accesses) * 4
	                       : 0;
	const Bitu link = region_at_block_entry() ? REGION_LINK_STATE_WORDS * 4 : 0;
	return guard + mmx + body + flags + pages + region.x87 * REGION_X87_MAX + region_tail.reserved +
	       region.accesses * (REGION_STUB_MAX + link + DYN_SAVE_INFO_MAX + writeback);
}

static void region_prepare_flag_operands(RegionFlagStores &record)
{
	// A zero immediate already uses WZR. Load any other constant once
	// for both the inverse operation and the lazy flags record.
	if (record.imm) {
		gen_mov_dword_to_reg_imm(temp3, record.imm);
		record.b = temp3;
	}

	// A fault-only ADD or SUB can omit its original left operand.
	if (record.a == REGION_NO_REG && (record.type == t_ADDd || record.type == t_SUBd)) {
		const RegionAlu inverse = record.type == t_ADDd ? RA_SUB : RA_ADD;
		record.a = temp2;
		cache_addd(region_alu_code(inverse, record.a, record.c, record.b));
	}
}

static void region_emit_flags(RegionFlagStores flags_record)
{
	uint32_t var1, var2, res, type;
	if (!gen_flags_field_offset(&lflags.var1, 4, var1) ||
	    !gen_flags_field_offset(&lflags.var2, 4, var2) ||
	    !gen_flags_field_offset(&lflags.res, 4, res) ||
	    !gen_flags_field_offset(&lflags.type, 8, type))
		IllegalOptionDynrec("region_emit");

	region_prepare_flag_operands(flags_record);
	if (flags_record.a != REGION_NO_REG)
		cache_addd(gen_flags_store(flags_record.a, var1, 4));
	if (flags_record.type == t_ADCd || flags_record.type == t_SBBd) {
		uint32_t oldcf;
		if (!gen_flags_field_offset(&lflags.oldcf, 1, oldcf))
			IllegalOptionDynrec("region_emit_flags");
		cache_addd(gen_flags_store(flags_record.oldcf, oldcf, 1));
	}
	if (flags_record.type == t_INCd || flags_record.type == t_DECd) {
		uint32_t flags;
		if (!gen_flags_field_offset(&reg_flags, 4, flags))
			IllegalOptionDynrec("region_emit_flags");
		cache_addd(LDR_IMM(temp1, FC_REGS_ADDR, flags));
		cache_addd(BFI(temp1, flags_record.b, 0, 1));
		cache_addd(STR_IMM(temp1, FC_REGS_ADDR, flags));
	} else if (flags_record.a != REGION_NO_REG) {
		cache_addd(gen_flags_store(flags_record.b, var2, 4));
	}
	if (flags_record.c != REGION_NO_REG)
		cache_addd(gen_flags_store(flags_record.c, res, 4));
	if (flags_record.type) {
		cache_addd(MOVZ64(temp3, flags_record.type, 0));
		cache_addd(gen_flags_store(temp3, type, 8));
	}
}

// Saves (or restores) the registers in regs to core_dynrec.protected_regs.
static void region_protect(const uint32_t regs, const bool save)
{
	if (!regs)
		return;
	gen_mov_qword_to_reg_imm(temp1, (uint64_t) core_dynrec.protected_regs);
	for (Bitu r = 0; r < 32; r++) {
		if (!(regs & (1u << r)))
			continue;
		cache_addd(save ? STR_IMM((HostReg) r, temp1, r * 4) : LDR_IMM((HostReg) r, temp1, r * 4));
	}
}

// Match LoadMq and SaveMq. A failed read leaves the destination intact.
static bool region_mmx_read(const PhysPt addr, const Bitu reg)
{
	uint32_t lo, hi;
	if (mem_readd_checked(addr + 4, &hi) || mem_readd_checked(addr, &lo))
		return true;
	reg_mmx[reg]->q = ((uint64_t) hi << 32) | lo;
	reg_mmx[reg]->fpu.e = 0xffff;
	return false;
}

static bool region_mmx_write(const PhysPt addr, const Bitu reg)
{
	const uint64_t value = reg_mmx[reg]->q;
	return mem_writed_checked(addr, (uint32_t) value) ||
	       mem_writed_checked(addr + 4, (uint32_t) (value >> 32));
}

static void region_partial_flags(const uint32_t result, const uint32_t type)
{
	if (type == t_INCd || type == t_DECd) {
		LoadCF;
		lf_resd = result;
		lflags.type = type;
	} else {
		FillFlagsNoCFOF();
		const uint32_t carry = type == t_ROLd ? result & 1 : result >> 31;
		SETFLAGBIT(CF, carry);
		SETFLAGBIT(OF, (result >> 31) ^ (type == t_ROLd ? carry : (result >> 30) & 1));
	}
}

static void region_emit_partial(const HostReg result, const uint32_t type)
{
	DYN_CALLS_PURE;
	gen_mov_regs(FC_OP1, result);
	gen_mov_dword_to_reg_imm(FC_OP2, type);
	gen_call_function_raw(region_partial_flags);
}

static void region_forget_pages(const unsigned count)
{
	for (unsigned j = 0; j < count; j++)
		cache_addd(0x92800000 + region_pages[j].limit); // movn xLimit,#0
}

// Unsigned 64-bit subtraction rejects addresses on either side of the
// interval. The invalid limit (~0ull) cannot match any 32-bit address.
static void region_page_compare(const RegionStub &stub)
{
	const auto limit = region_pages[stub.stream].limit;
	cache_addd(0xcb204000 + temp1 + (limit << 5) + (stub.addr << 16)); // sub x10,limit,addr,uxtw
	cache_addd(CMP_IMM(temp1, 4096 - stub.span, 0) | 0x80000000);      // cmp x10,#max_distance
}

static void region_refill_page(const RegionStub &stub)
{
	const auto page = region_pages[stub.stream];
	gen_tlb_entry(stub.store, stub.addr, 1, page.offset);
	const auto missing = (DRC_PTR_SIZE_IM) cache.pos;
	cache_addd(CBZ64_FWD(page.offset, 0));
	cache_addd(0x12144c00 + page.limit + (stub.addr << 5)); // and wLimit,addr,#0xfffff000
	cache_addd(ADD_IMM(page.limit, page.limit, 4096 - stub.last, 0));
	region_page_compare(stub);
	const auto hit = (const uint8_t *) stub.branch + 4;
	cache_addd(0x54000000 + (((uint32_t) (hit - cache.pos) & 0x1ffffc) << 3) + ARM_LS);
	gen_fill_branch(missing);
}

static void region_restore_fault_flags(const RegionStub &stub)
{
	if (stub.loop_cmp) {
		const auto first = gen_create_branch_on_zero(loop_cmp_pending, true);
		cache_addd(SUB_REG_LSL_IMM(temp2, stub.flags.a, stub.flags.b, 0));
		region_emit_flags(stub.flags);
		gen_fill_branch(first);
	} else if (stub.flags.partial)
		gen_mov_regs(temp2, stub.flags.c);
	else if (stub.flags.type)
		region_emit_flags(stub.flags);
}

// The fault exit charges the current instruction from this iteration's
// starting budget. A returning device handler can change that budget.
static void region_call_memory_helper(const RegionStub &stub)
{
	if (decode.block->page.carries_budget) {
		gen_publish_link_state();
		// A load can fault or call a device before it overwrites its destination.
		gen_sync_pinned_regs(true);
	} else if (stub.budget != REGION_NO_REG) {
		gen_mov_word_from_reg(stub.budget, &CPU_Cycles, true);
	}

	region_protect(stub.saved, true);
	DYN_CALLS_PURE;
	if (stub.store && !stub.single && stub.size != 8)
		cache_addd(MOV_REG_LSL_IMM(HOST_x9, stub.value, 0)); // value may be FC_OP1
	if (stub.offset)
		region_add_imm(FC_OP1, stub.addr, (uint32_t) stub.offset);
	else
		gen_mov_regs(FC_OP1, stub.addr);
	if (stub.size == 8)
		gen_mov_dword_to_reg_imm(FC_OP2, stub.mmx_reg);
	else if (stub.store) {
		if (stub.single)
			cache_addd(0x1e260000 + FC_OP2 + (fpu_d0 << 5)); // fmov w1, s16
		else if (stub.value == HOST_zr)
			gen_mov_dword_to_reg_imm(FC_OP2, stub.imm);
		else
			gen_mov_regs(FC_OP2, HOST_x9);
	}
	if (stub.flags.partial) {
		// All live temporaries are saved. Preserve the checked access
		// arguments too, including a possible single-precision store.
		cache_addd(0xa9bf07e0); // stp x0, x1, [sp, #-16]!
		region_emit_partial(temp2, stub.flags.type);
		cache_addd(0xa8c107e0); // ldp x0, x1, [sp], #16
	}

	switch (stub.size) {
		case 1:
			if (stub.store)
				gen_call_function_raw(mem_writeb_checked_drc);
			else
				gen_call_function_raw(mem_readb_checked_drc);
			break;
		case 2:
			if (stub.store)
				gen_call_function_raw(mem_writew_checked_drc);
			else
				gen_call_function_raw(mem_readw_checked_drc);
			break;
		case 4:
			if (stub.store)
				gen_call_function_raw(mem_writed_checked_drc);
			else
				gen_call_function_raw(mem_readd_checked_drc);
			break;
		case 8:
			if (stub.store)
				gen_call_function_raw(region_mmx_write);
			else
				gen_call_function_raw(region_mmx_read);
			break;
	}
}

static void region_emit_stub(const RegionStub &stub)
{
	if (stub.branch)
		gen_fill_branch(stub.branch);
	if (stub.stream != REGION_NONE)
		region_refill_page(stub);

	region_restore_fault_flags(stub);
	region_call_memory_helper(stub);

	const Bitu i = dyn_add_save_info(db_exception, gen_create_branch_long_nonzero(FC_RETOP, false));
	save_info_dynrec[i].cycles = stub.insn.cycles;
	save_info_dynrec[i].eip_change = dyn_eip_change(stub.insn.op_start);
	save_info_dynrec[i].fpu = stub.fpu;

	if (stub.size == 8) {
		if (stub.resume)
			region_mmx_regs();
	} else if (!stub.store && stub.single) {
		gen_mov_word_to_reg(temp3, &core_dynrec.readdata, true);
		cache_addd(0x1e270000 + fpu_d0 + (temp3 << 5)); // fmov s16, w12
	} else if (!stub.store) {
		gen_mov_word_to_reg(stub.value, &core_dynrec.readdata, true);
		region_extend(stub.value, stub.value, stub.size, stub.sign);
	}

	region_protect(stub.saved, false);
	if (decode.block->page.carries_budget)
		gen_mov_word_to_reg(DRC_LINK_EIP, &reg_eip, true);
	if (stub.budget != REGION_NO_REG)
		gen_mov_word_to_reg(stub.budget, &CPU_Cycles, true);

	// Any later miss this iteration sees the flags already in memory.
	if (stub.loop_cmp)
		cache_addd(MOVZ(loop_cmp_pending, 0, 0));

	// A handler may change either mapping. Never restore a host pointer.
	region_forget_pages(stub.streams);
	for (unsigned slot = 0; slot < RegionMappings::access_kinds; ++slot) {
		if (stub.invalidate & (1u << slot))
			cache_addd(MOVZ(region_entry[slot], 0, 0));
	}

	if (stub.resume)
		gen_branch_to(stub.resume);
}

// Emits the slow paths of the block's regions, after its last exit.
static void region_emit_stubs(void)
{
	if (decode.block->page.carries_budget) {
		for (unsigned j = 0; j < 2; j++)
			if (region_tail.restore_flags & (1u << j))
				gen_fill_branch(region_tail.exhausted[j]);
		if (region_tail.restore_flags)
			region_emit_flags(region_tail.exit_flags);
		for (unsigned j = 0; j < 2; j++)
			if (!(region_tail.restore_flags & (1u << j)))
				gen_fill_branch(region_tail.exhausted[j]);
		gen_publish_link_state();
		dyn_return(BR_Cycles);
	}
	for (Bitu i = 0; i < region_tail.stubs; i++)
		region_emit_stub(region_tail.stub[i]);
	region_tail.stubs = 0;
	region_tail.reserved = 0;
}
