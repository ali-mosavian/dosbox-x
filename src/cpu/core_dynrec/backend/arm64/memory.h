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

static int16_t region_guard_segment(const RegionPlan &plan) {
	const int16_t seg=plan.segment;
	if (seg==REGION_NONE) return REGION_NONE;
	int16_t loaded=REGION_NONE;
	// Reuse the guard load if the allocated register is free at entry
	// and no intervening helper can clobber it.
	HostReg value=temp2;
	uint32_t used=0;
	for (Bitu i=0;plan.mappings.repeat==REGION_NONE && i<region.nodes;i++) {
		if (!plan.life.live[i]) continue;
		const RegionNode &n=region.node[i];
		if (region_has_effect(n.kind)) break;
		const HostReg r=region_alloc.home[i];
		if (n.kind==RK_SEGBASE && n.g==seg && !(used & (1u<<r))) {
			value=r;
			loaded=(int16_t)i;
			break;
		}
		used|=1u<<r;
	}
	gen_mov_word_to_reg(value,region_var(seg),true);
	const uint32_t base=Segs.phys[seg];
	if (base && !(base & (base-1))) {
		unsigned shift=0;
		while ((1u<<shift)!=base) ++shift;
		cache_addd( 0x52000000 + (((32-shift)&31) << 16) + (value << 5) + temp2 ); // eor wTmp, value, #base
	} else if (base) region_add_imm(temp2,value,-base);
	const Bitu e=dyn_add_save_info(retranslate,gen_create_branch_long_nonzero(base ? temp2 : value,true));
	save_info_dynrec[e].cycles=region.insn[0].cycles-1;
	save_info_dynrec[e].eip_change=dyn_eip_change(region.insn[0].op_start);
	return loaded;
}

static void region_tlb_entry(const RegionNode &access,HostReg entry,bool range=false) {
	const RegionNode &addr=region.node[access.a];
	const bool write=access.kind==RK_STORE;
	if (!region_absolute(addr) || (addr.imm & (access.size-1))) {
		// The range check covers every byte, including unaligned accesses
		// within a single direct RAM page.
		gen_tlb_entry(write,region_alloc.home[access.a],range ? 1 : access.size,entry);
		return;
	}
	constexpr uint32_t write_offset=offsetof(PagingBlock,tlb.write)-offsetof(PagingBlock,tlb.read);
	uint32_t slot=(addr.imm>>12)*sizeof(HostPt)+(write ? write_offset : 0);
	HostReg base=tlb_read_addr;
	if (slot>=32768) {
		cache_addd( 0x91400000 + entry + (base << 5) + ((slot >> 12) << 10) ); // add xEntry, xBase, #hi, lsl #12
		base=entry;
		slot&=4095;
	}
	cache_addd( LDR64_IMM(entry,base,slot) );
}

static void region_load_code(HostReg d,HostReg addr,Bitu size,bool sign,HostReg entry) {
	switch (size) {
		case 1: cache_addd( (sign ? 0x38e04800 : 0x38604800) + d + (entry << 5) + (addr << 16) ); break;	// ldr(s)b d, [entry, addr, uxtw]
		case 2: cache_addd( (sign ? 0x78e04800 : 0x78604800) + d + (entry << 5) + (addr << 16) ); break;	// ldr(s)h d, [entry, addr, uxtw]
		default: cache_addd( LDR_REG_UXTW(d, entry, addr) ); break;
	}
}

static void region_range_access(const RegionStub &s,HostReg entry,HostReg value,bool first) {
	if (first) {
		const HostReg base=s.stream==REGION_NONE ? entry : region_pages[s.stream].offset;
		cache_addd( 0x8b204000 + entry + (base << 5) + (s.addr << 16) ); // add entry,base,addr,uxtw
	}
	const uint32_t width=s.size==1 ? 0 : s.size==2 ? 1 : s.size==4 ? 2 : 3;
	const uint32_t op=s.store ? 0 : s.sign && s.size<4 ? 3 : 1;
	cache_addd( (s.single ? 0x3c000000u : 0x38000000u) + (width << 30) + (op << 22) +
	            (((uint32_t)s.offset & 511) << 12) + (entry << 5) + value ); // ldur/stur
}

static void region_poll_body(const RegionNode &branch,const RegionStub &s,HostReg entry,HostReg reg,const uint8_t *body) {
	const HostReg budget=tlb_page;
	region_load_code(s.value,s.addr,s.size,s.sign,entry);
	// Exhaustion forces the branch false. The regular comparison below
	// publishes the final flags and charges the last iteration.
	cache_addd( SUB_IMM(budget,budget,2,0) | 0x20000000 ); // subs
	cache_addd( 0x7a400000 + (reg << 16) + (ARM_GT << 12) + (s.value << 5) +
	            (branch.imm==BR_NZ ? 4 : 0) ); // ccmp value, reg, nzcv, gt
	cache_addd( 0x54000000 + (((uint32_t)(body-cache.pos)&0x1ffffc)<<3) + region_host_cond((BranchTypes)branch.imm) );
}

static RegionStub &region_access_stub(const RegionPlan &plan,Bitu i) {
	const auto &n=region.node[i];
	const auto &streams=plan.streams;
	const HostReg addr=region_alloc.home[n.a];
	RegionStub &s=region_tail.stub[region_tail.stubs++];
	s.saved=region_alloc.across[i];
	s.insn=region.insn[n.insn];
	s.fpu=decode.fpu_stack;
	s.addr=addr;
	s.budget=region_budget;
	s.size=n.size;
	s.store=n.kind==RK_STORE;
	s.sign=n.op==RM_SIGNED;
	s.single=n.op==RM_SINGLE;
	s.mmx_reg=n.g;
	s.value=s.store && n.b!=REGION_NONE ? (region.is_const(n.b) ? HOST_zr : region_alloc.home[n.b]) : region_alloc.home[i];
	s.imm=s.store && region.is_const(n.b) ? region.node[n.b].imm : 0;
	s.invalidate=plan.mappings.invalidate;
	s.flags=n.c==REGION_NONE ? RegionFlagStores{} : region_flag_stores(region.node[n.c]);
	s.loop_cmp=i<region.loop_cmp_end;
	if (s.loop_cmp) {
		const auto a=pinned_guest_reg[region.node[region.flags.a].g];
		const auto b=pinned_guest_reg[region.node[region.flags.b].g];
		s.flags={t_CMPd,0,a,b,temp2,REGION_NO_REG,false};
	}
	s.streams=(uint8_t)streams.count;
	s.stream=(int8_t)streams.slot(i);
	region_tail.reserved+=region_stub_size(s)+DYN_SAVE_INFO_MAX+dyn_fpu_stack_writeback_size(s.fpu);
	return s;
}

inline void Arm64Emitter::emit_memory(Bitu i) {
	const auto &mappings=plan.mappings;
	const auto &n=region.node[i];
	const HostReg d=region_alloc.home[i];
#ifdef DRC_REGION_PROFILE
	const auto start=cache.pos;
#endif
	RegionStub &s=region_access_stub(plan,i);
	const HostReg addr=s.addr;
	HostReg entry=mappings.shared(i,s.store) ? region_entry[s.store] : tlb_entry;
	const auto &range=mappings.range[s.store];
	const bool grouped=range.first!=REGION_NONE && mappings.reuse[i];
	const bool first=range.first==(int16_t)i;
	s.offset=mappings.offset[i];
	if (s.stream!=REGION_NONE) {
		s.last=n.size+(first ? range.high : 0);
		s.span=s.last-(first ? range.low : 0);
		if (!first) entry=region_pages[s.stream].offset;
		region_page_compare(s);
	} else if (!mappings.reuse[i] || first) region_tlb_entry(n,entry,first);
	if (s.stream==REGION_NONE && first && !range.within_page(region)) {
		// Unsigned underflow also rejects a range starting on the previous page.
		cache_addd( UBFM(temp1,addr,0,11) );
		if (range.low) cache_addd( SUB_IMM(temp1,temp1,-range.low,0) );
		cache_addd( CMP_IMM(temp1,4096-(range.high-range.low+n.size),0) );
		cache_addd( 0x9a8083e0 + entry + (entry << 16) ); // csel entry, xzr, entry, hi
	}
	// Adjacent MOVQs in one range either all hit RAM or all use
	// checked accesses. Chain their stubs in guest order on a miss.
	if (s.stream!=REGION_NONE) {
		s.branch=(DRC_PTR_SIZE_IM)cache.pos;
		cache_addd( 0x54000000 + ARM_HI );
	} else if (previous_range && grouped && previous_range->store==s.store && previous_range->resume==cache.pos) {
		previous_range->resume=nullptr;
		s.branch=0;
	} else {
		s.branch=(DRC_PTR_SIZE_IM)cache.pos;
		cache_addd( CBZ64_FWD(entry,0) );
	}
	previous_range=region.mmx && grouped ? &s : nullptr;
#ifdef DRC_REGION_PROFILE
	profile->tlb+=(uint32_t)(cache.pos-start)/4;
#endif
	if (poll && (int16_t)i==mappings.first) {
		const HostReg budget=tlb_page;
		gen_mov_word_to_reg(budget,&CPU_Cycles,true);
#ifdef DRC_REGION_PROFILE
		profile->words[n.kind]+=(uint32_t)(cache.pos-start)/4;
#endif
		const auto body=cache.pos;
#ifdef DRC_REGION_PROFILE
		profile=&region_profile_start();
		profile->guest=2;
		profile->words[RK_LOAD]=1;
		profile->words[RK_BRANCH]=3;
#endif
		const auto other=poll->a==(int16_t)i ? poll->b : poll->a;
		region_poll_body(*poll,s,entry,pinned_guest_reg[region.node[other].g],body);
#ifdef DRC_REGION_PROFILE
		profile=&region_profile_start();
		const auto exit_start=cache.pos;
#endif
		cache_addd( ADD_IMM(budget,budget,2,0) );
		gen_mov_word_from_reg(budget,&CPU_Cycles,true);
		s.resume=cache.pos;
#ifdef DRC_REGION_PROFILE
		profile->words[RK_BRANCH]+=(uint32_t)(s.resume-exit_start)/4;
#endif
		return;
	}
	// The backedge checks this entry itself. Repeat the access only.
	if ((int16_t)i==mappings.first) {
		region_loop_entry=entry;
		region_loop_body=cache.pos;
	}
	if (n.op==RM_MMX) {
		const uint32_t off=gen_fpu_offset(reg_mmx[n.g]);
		if (s.store) cache_addd( LDR64_IMM(temp3,mmx_base,off) );
		if (grouped) region_range_access(s,entry,temp3,first);
		else cache_addd( (s.store ? 0xf8204800 : 0xf8604800) + temp3 +
		                 (entry << 5) + (addr << 16) ); // str/ldr x12, [entry, addr, uxtw]
		if (!s.store) cache_addd( STP64_IMM(temp3,mmx_exponent,mmx_base,off) );
	} else if (s.single) {
		if (grouped) region_range_access(s,entry,fpu_d0,first);
		else cache_addd( (s.store ? 0xbc204800 : 0xbc604800) + fpu_d0 +
		                 (entry << 5) + (addr << 16) ); // str/ldr s16, [entry, addr, uxtw]
	} else if (grouped) {
		region_range_access(s,entry,s.store ? region_reg(n.b,temp3) : d,first);
	} else if (!s.store) region_load_code(d,addr,n.size,s.sign,entry);
	else {
		const HostReg v=region_reg(n.b,temp3);
		switch (n.size) {
			case 1: cache_addd( STRB_REG_UXTW(v, entry, addr) ); break;
			case 2: cache_addd( STRH_REG_UXTW(v, entry, addr) ); break;
			default: cache_addd( STR_REG_UXTW(v, entry, addr) ); break;
		}
	}
	s.resume=cache.pos;
#ifdef DRC_REGION_PROFILE
	if ((int16_t)i==mappings.first) {
		// Count the body on both the fast path and the stub's return.
		profile->words[n.kind]+=(uint32_t)(region_loop_body-start)/4;
		profile=&region_profile_start();
		profile->guest=(uint32_t)region.insns;
		profile->words[n.kind]+=(uint32_t)(s.resume-region_loop_body)/4;
		return;
	}
#endif
#ifdef DRC_REGION_PROFILE
	profile->words[n.kind]+=(uint32_t)(cache.pos-start)/4;
#endif
}
