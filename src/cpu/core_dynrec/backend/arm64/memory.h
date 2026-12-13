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

static int16_t region_guard_segment(const RegionPlan &plan)
{
	const int16_t segment = plan.segment;
	if (segment == REGION_NONE)
		return REGION_NONE;
	int16_t loaded = REGION_NONE;
	// Reuse the guard load if the allocated register is free at entry
	// and no intervening helper can clobber it.
	HostReg value = temp2;
	uint32_t used = 0;
	for (Bitu i = 0; plan.mappings.repeat == REGION_NONE && i < region.nodes; i++) {
		if (!plan.life.live[i])
			continue;
		const RegionNode &node = region.node[i];
		if (region_has_effect(node.kind))
			break;
		const HostReg reg = region_alloc.home[i];
		if (node.kind == RK_SEGBASE && node.g == segment && !(used & (1u << reg))) {
			value = reg;
			loaded = (int16_t) i;
			break;
		}
		used |= 1u << reg;
	}
	gen_mov_word_to_reg(value, region_var(segment), true);
	const uint32_t base = Segs.phys[segment];
	if (base && !(base & (base - 1))) {
		unsigned shift = 0;
		while ((1u << shift) != base)
			++shift;
		cache_addd(0x52000000 + (((32 - shift) & 31) << 16) + (value << 5) +
		           temp2); // eor wTmp, value, #base
	} else if (base)
		region_add_imm(temp2, value, -base);
	const Bitu exit_index =
	    dyn_add_save_info(retranslate, gen_create_branch_long_nonzero(base ? temp2 : value, true));
	save_info_dynrec[exit_index].cycles = region.insn[0].cycles - 1;
	save_info_dynrec[exit_index].eip_change = dyn_eip_change(region.insn[0].op_start);
	return loaded;
}

static void region_tlb_entry(const RegionNode &access, const HostReg entry,
                             const bool range = false)
{
	const RegionNode &addr = region.node[access.a];
	const bool write = access.kind == RK_STORE;
	if (!region_absolute(addr) || (addr.imm & (access.size - 1))) {
		// The range check covers every byte, including unaligned accesses
		// within a single direct RAM page.
		gen_tlb_entry(write, region_alloc.home[access.a], range ? 1 : access.size, entry);
		return;
	}
	constexpr uint32_t write_offset =
	    offsetof(PagingBlock, tlb.write) - offsetof(PagingBlock, tlb.read);
	uint32_t slot = (addr.imm >> 12) * sizeof(HostPt) + (write ? write_offset : 0);
	HostReg base = tlb_read_addr;
	if (slot >= 32768) {
		cache_addd(0x91400000 + entry + (base << 5) +
		           ((slot >> 12) << 10)); // add xEntry, xBase, #hi, lsl #12
		base = entry;
		slot &= 4095;
	}
	cache_addd(LDR64_IMM(entry, base, slot));
}

static void region_load_code(const HostReg dest, const HostReg addr, const Bitu size,
                             const bool sign, const HostReg entry)
{
	switch (size) {
		case 1:
			cache_addd((sign ? 0x38e04800 : 0x38604800) + dest + (entry << 5) + (addr << 16));
			break; // ldr(s)b d, [entry, addr, uxtw]
		case 2:
			cache_addd((sign ? 0x78e04800 : 0x78604800) + dest + (entry << 5) + (addr << 16));
			break; // ldr(s)h d, [entry, addr, uxtw]
		default:
			cache_addd(LDR_REG_UXTW(dest, entry, addr));
			break;
	}
}

static void region_range_access(const RegionStub &stub, const HostReg entry, const HostReg value,
                                const bool first)
{
	if (first) {
		const HostReg base = stub.stream == REGION_NONE ? entry : region_pages[stub.stream].offset;
		cache_addd(0x8b204000 + entry + (base << 5) +
		           (stub.addr << 16)); // add entry,base,addr,uxtw
	}
	const uint32_t width = stub.size == 1 ? 0 : stub.size == 2 ? 1 : stub.size == 4 ? 2 : 3;
	const uint32_t op = stub.store ? 0 : stub.sign && stub.size < 4 ? 3 : 1;
	cache_addd((stub.single ? 0x3c000000u : 0x38000000u) + (width << 30) + (op << 22) +
	           (((uint32_t) stub.offset & 511) << 12) + (entry << 5) + value); // ldur/stur
}

static void region_poll_body(const RegionNode &branch, const RegionStub &stub, const HostReg entry,
                             const HostReg reg, const uint8_t *const body)
{
	const HostReg budget = tlb_page;
	region_load_code(stub.value, stub.addr, stub.size, stub.sign, entry);
	// Exhaustion forces the branch false. The regular comparison below
	// publishes the final flags and charges the last iteration.
	cache_addd(SUB_IMM(budget, budget, 2, 0) | 0x20000000); // subs
	cache_addd(0x7a400000 + (reg << 16) + (ARM_GT << 12) + (stub.value << 5) +
	           (branch.imm == BR_NZ ? 4 : 0)); // ccmp value, reg, nzcv, gt
	cache_addd(0x54000000 + (((uint32_t) (body - cache.pos) & 0x1ffffc) << 3) +
	           region_host_cond((BranchTypes) branch.imm));
}

static RegionStub &region_access_stub(const RegionPlan &plan, const Bitu index)
{
	const auto &node = region.node[index];
	const auto &streams = plan.streams;
	const HostReg addr = region_alloc.home[node.a];
	RegionStub &stub = region_tail.stub[region_tail.stubs++];
	stub.saved = region_alloc.across[index];
	stub.insn = region.insn[node.insn];
	stub.fpu = decode.fpu_stack;
	stub.addr = addr;
	stub.budget = region_budget;
	stub.size = node.size;
	stub.store = node.kind == RK_STORE;
	stub.sign = node.op == RM_SIGNED;
	stub.single = node.op == RM_SINGLE;
	stub.mmx_reg = node.g;
	stub.value = region_alloc.home[index];
	if (stub.store && node.b != REGION_NONE)
		stub.value = region.is_const(node.b) ? HOST_zr : region_alloc.home[node.b];
	stub.imm = stub.store && region.is_const(node.b) ? region.node[node.b].imm : 0;
	stub.invalidate = plan.mappings.invalidate;
	stub.flags =
	    node.c == REGION_NONE ? RegionFlagStores{} : region_flag_stores(region.node[node.c]);

	stub.loop_cmp = index < region.loop_cmp_end;
	if (stub.loop_cmp) {
		const auto a = pinned_guest_reg[region.node[region.flags.a].g];
		const auto b = pinned_guest_reg[region.node[region.flags.b].g];
		stub.flags = {t_CMPd, 0, a, b, temp2, REGION_NO_REG, false};
	}

	stub.streams = (uint8_t) streams.count;
	stub.stream = (int8_t) streams.slot(index);
	region_tail.reserved +=
	    region_stub_size(stub) + DYN_SAVE_INFO_MAX + dyn_fpu_stack_writeback_size(stub.fpu);
	return stub;
}

inline HostReg Arm64Emitter::emit_mapping_check(const Bitu index, RegionStub &stub)
{
	const auto &mappings = plan.mappings;
	const auto &node = region.node[index];
	const HostReg addr = stub.addr;
	HostReg entry = mappings.shared(index, stub.store) ? region_entry[stub.store] : tlb_entry;
	const auto &range = mappings.range[stub.store];
	const bool grouped = mappings.grouped(index, stub.store);
	const bool first_in_range = range.first == (int16_t) index;
	stub.offset = mappings.offset[index];

	if (stub.stream != REGION_NONE) {
		stub.last = node.size + (first_in_range ? range.high : 0);
		stub.span = stub.last - (first_in_range ? range.low : 0);
		if (!first_in_range)
			entry = region_pages[stub.stream].offset;
		region_page_compare(stub);
	} else if (!mappings.reuse[index] || first_in_range)
		region_tlb_entry(node, entry, first_in_range);

	if (stub.stream == REGION_NONE && first_in_range && !range.within_page(region)) {
		// Unsigned underflow also rejects a range starting on the previous page.
		cache_addd(UBFM(temp1, addr, 0, 11));
		if (range.low)
			cache_addd(SUB_IMM(temp1, temp1, -range.low, 0));
		cache_addd(CMP_IMM(temp1, 4096 - (range.high - range.low + node.size), 0));
		cache_addd(0x9a8083e0 + entry + (entry << 16)); // csel entry, xzr, entry, hi
	}

	// Adjacent MOVQs in one range either all hit RAM or all use
	// checked accesses. Chain their stubs in guest order on a miss.
	if (stub.stream != REGION_NONE) {
		stub.branch = (DRC_PTR_SIZE_IM) cache.pos;
		cache_addd(0x54000000 + ARM_HI);
	} else if (previous_range && grouped && previous_range->store == stub.store &&
	           previous_range->resume == cache.pos) {
		previous_range->resume = nullptr;
		stub.branch = 0;
	} else {
		stub.branch = (DRC_PTR_SIZE_IM) cache.pos;
		cache_addd(CBZ64_FWD(entry, 0));
	}
	previous_range = region.mmx && grouped ? &stub : nullptr;
	return entry;
}

static void region_emit_ram_access(const RegionNode &node, const RegionStub &stub,
                                   const HostReg entry, const bool grouped,
                                   const bool first_in_range)
{
	const HostReg addr = stub.addr;
	if (node.op == RM_MMX) {
		const uint32_t off = gen_fpu_offset(reg_mmx[node.g]);
		if (stub.store)
			cache_addd(LDR64_IMM(temp3, mmx_base, off));
		if (grouped)
			region_range_access(stub, entry, temp3, first_in_range);
		else
			cache_addd((stub.store ? 0xf8204800 : 0xf8604800) + temp3 + (entry << 5) +
			           (addr << 16)); // str/ldr x12, [entry, addr, uxtw]
		if (!stub.store)
			cache_addd(STP64_IMM(temp3, mmx_exponent, mmx_base, off));
	} else if (stub.single) {
		if (grouped)
			region_range_access(stub, entry, fpu_d0, first_in_range);
		else
			cache_addd((stub.store ? 0xbc204800 : 0xbc604800) + fpu_d0 + (entry << 5) +
			           (addr << 16)); // str/ldr s16, [entry, addr, uxtw]
	} else if (grouped) {
		region_range_access(stub, entry, stub.store ? region_reg(node.b, temp3) : stub.value,
		                    first_in_range);
	} else if (!stub.store)
		region_load_code(stub.value, addr, node.size, stub.sign, entry);
	else {
		const HostReg value = region_reg(node.b, temp3);
		switch (node.size) {
			case 1:
				cache_addd(STRB_REG_UXTW(value, entry, addr));
				break;
			case 2:
				cache_addd(STRH_REG_UXTW(value, entry, addr));
				break;
			default:
				cache_addd(STR_REG_UXTW(value, entry, addr));
				break;
		}
	}
}

inline void Arm64Emitter::emit_memory(const Bitu index)
{
	const auto &mappings = plan.mappings;
	const auto &node = region.node[index];
#ifdef DRC_REGION_PROFILE
	const auto *const start = cache.pos;
#endif
	RegionStub &stub = region_access_stub(plan, index);
	const HostReg entry = emit_mapping_check(index, stub);

#ifdef DRC_REGION_PROFILE
	profile->tlb += (uint32_t) (cache.pos - start) / 4;
#endif

	const bool loop_entry = static_cast<int16_t>(index) == mappings.first;
	if (poll && loop_entry) {
		const HostReg budget = tlb_page;
		gen_mov_word_to_reg(budget, &CPU_Cycles, true);
#ifdef DRC_REGION_PROFILE
		profile->words[node.kind] += (uint32_t) (cache.pos - start) / 4;
#endif
		const auto *const body = cache.pos;
#ifdef DRC_REGION_PROFILE
		profile = &region_profile_start();
		profile->guest = 2;
		profile->words[RK_LOAD] = 1;
		profile->words[RK_BRANCH] = 3;
#endif
		const auto other = poll->a == (int16_t) index ? poll->b : poll->a;
		region_poll_body(*poll, stub, entry, pinned_guest_reg[region.node[other].g], body);
#ifdef DRC_REGION_PROFILE
		profile = &region_profile_start();
		const auto *const exit_start = cache.pos;
#endif
		cache_addd(ADD_IMM(budget, budget, 2, 0));
		gen_mov_word_from_reg(budget, &CPU_Cycles, true);
		stub.resume = cache.pos;
#ifdef DRC_REGION_PROFILE
		profile->words[RK_BRANCH] += (uint32_t) (stub.resume - exit_start) / 4;
#endif
		return;
	}
	// The backedge checks this entry itself. Repeat the access only.
	if (loop_entry) {
		region_loop_entry = entry;
		region_loop_body = cache.pos;
	}

	const auto &range = mappings.range[stub.store];
	const bool grouped = mappings.grouped(index, stub.store);
	region_emit_ram_access(node, stub, entry, grouped, range.first == static_cast<int16_t>(index));
	stub.resume = cache.pos;
#ifdef DRC_REGION_PROFILE
	if (loop_entry) {
		// Count the body on both the fast path and the stub's return.
		profile->words[node.kind] += (uint32_t) (region_loop_body - start) / 4;
		profile = &region_profile_start();
		profile->guest = (uint32_t) region.insns;
		profile->words[node.kind] += (uint32_t) (stub.resume - region_loop_body) / 4;
		return;
	}
	profile->words[node.kind] += (uint32_t) (cache.pos - start) / 4;
#endif
}
