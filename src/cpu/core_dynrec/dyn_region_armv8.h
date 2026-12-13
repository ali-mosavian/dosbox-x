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

// arm64 code for regions, see dyn_region.h. Values live in the caller-saved
// registers below; the guest registers in their pinned callee-saved ones.
// temp1-temp3 and x13 stay free for the helpers emission calls, x16 and x17
// for TLB lookups.

static const HostReg region_pool[]={HOST_x0,HOST_x1,HOST_x2,HOST_x3,HOST_x4,HOST_x5,HOST_x6,HOST_x7,HOST_x8,HOST_x14,HOST_x15};
static const HostReg REGION_NO_REG=HOST_zr;

static struct {
	HostReg home[REGION_MAX_NODES];		// register a node's value lives in
	int16_t last_use[REGION_MAX_NODES];
	bool live[REGION_MAX_NODES];
	uint32_t across[REGION_MAX_NODES];	// pool registers a memory helper must preserve
} region_alloc;

static bool region_is_const(int16_t n) { return n!=REGION_NONE && region.node[n].kind==RK_CONST; }

template <typename F> static void region_inputs(const RegionNode &n,F f) {
	if (n.a!=REGION_NONE) f(n.a);
	if (n.b!=REGION_NONE) f(n.b);
	if (n.c!=REGION_NONE) f(n.c);
	if (n.oldcf!=REGION_NONE) f(n.oldcf);
}

// On a miss the stub needs the flag operands before calling the helper.
template <typename F> static void region_operands(const RegionNode &n,F f) {
	if ((n.kind==RK_LOAD || n.kind==RK_STORE) && n.c!=REGION_NONE) {
		f(n.a);
		if (n.b!=REGION_NONE) f(n.b);
		region_inputs(region.node[n.c],f);
	} else region_inputs(n,f);
}

static bool region_has_effect(RegionKind k) {
	return k==RK_STORE || k==RK_PUT || k==RK_SETVAR || k==RK_FLAGS || k==RK_BRANCH || k==RK_X87 || k==RK_GUARD ||
	       k==RK_LOAD;	// a load may fault
}

// Single precision transfers use s16 between adjacent nodes. MOVQ
// transfers directly to and from the x87 file.
static bool region_effect_has_value(const RegionNode &n) {
	if (n.kind==RK_LOAD) return n.op!=RM_SINGLE && n.op!=RM_MMX;
	return n.kind==RK_X87 && (n.op==RX_STSW || (n.op==RX_OUT && dyn_fpu_mem_type(n.g)!=FPU_MEM_F32));
}

static void* region_var(Bitu g) {
	switch (g) {
		case REGION_STACK_MASK: return &cpu.stack.mask;
		case REGION_STACK_NOTMASK: return &cpu.stack.notmask;
		case REGION_EIP: return &reg_eip;
		default: return &Segs.phys[g];
	}
}

static uint32_t region_host_cond(BranchTypes btype) {
	static const uint32_t cond[16]={ARM_VS,ARM_VC,ARM_LO,ARM_HS,ARM_EQ,ARM_NE,ARM_LS,ARM_HI,
	                                4/*mi*/,5/*pl*/,0,0,ARM_LT,ARM_GE,ARM_LE,ARM_GT};
	return cond[btype];
}


static bool region_is_pure(RegionKind k) {
	return k==RK_LEA || k==RK_ALU || k==RK_ALUI || k==RK_SHIFTI || k==RK_EXT || k==RK_EXTR;
}

// A digital search tree per bucket. Each collision consumes one more
// key bit, so even a single bucket needs at most 128 steps per lookup.
// Links are node indices plus one, zero for an empty subtree.
struct RegionValues {
	struct Entry {
		uint64_t lo,hi;
		int16_t child[2];
	} entries[REGION_MAX_NODES];
	int16_t root[64]={};

	int16_t intern(int16_t i) {
		const RegionNode &n=region.node[i];
		const uint64_t lo=(uint16_t)n.a | ((uint64_t)(uint16_t)n.b<<16) | ((uint64_t)n.imm<<32);
		const uint64_t hi=n.kind | ((uint64_t)n.op<<8) | ((uint64_t)n.size<<16) |
		                  ((uint64_t)n.g<<24) | ((uint64_t)n.scale<<32) | ((uint64_t)(uint16_t)n.c<<40);
		int16_t *link=&root[((lo^hi)*0x9e3779b97f4a7c15ULL)>>58];
		for (unsigned bit=0;*link;bit++) {
			Entry &e=entries[*link-1];
			if (e.lo==lo && e.hi==hi) return *link-1;
			link=&e.child[((bit<64 ? lo : hi)>>(bit&63))&1];
		}
		entries[i]={lo,hi,{0,0}};
		*link=i+1;
		return i;
	}
};

// Merges each segment base, and each guest register read no write separates,
// into its first instance; with values, each pure computation as well.
static void region_cse(bool values) {
	int16_t seg[REGION_VARS], guest[8];
	RegionValues pure;
	for (Bitu i=0;i<REGION_VARS;i++) seg[i]=REGION_NONE;
	for (Bitu i=0;i<8;i++) guest[i]=REGION_NONE;
	int16_t map[REGION_MAX_NODES];
	for (Bitu i=0;i<region.nodes;i++) {
		RegionNode &n=region.node[i];
		map[i]=(int16_t)i;
		const auto remap=[&](int16_t &x) { if (x!=REGION_NONE) x=map[x]; };
		remap(n.a); remap(n.b); remap(n.c); remap(n.oldcf);
		// The segment was selected before any exchange of base and index.
		if (n.kind==RK_LEA && !n.scale && n.b!=REGION_NONE && n.a>n.b)
			std::swap(n.a,n.b);
		if (n.kind==RK_SEGBASE) {
			if (seg[n.g]!=REGION_NONE) map[i]=seg[n.g];
			else seg[n.g]=(int16_t)i;
		} else if (n.kind==RK_GUEST) {
			if (guest[n.g]!=REGION_NONE) map[i]=guest[n.g];
			else guest[n.g]=(int16_t)i;
		} else if (n.kind==RK_PUT) guest[n.g]=REGION_NONE;
		else if (values && region_is_pure(n.kind)) map[i]=pure.intern((int16_t)i);
	}
}

// In-region carry consumers use values directly. Between two complete
// flag writes only memory exits need the old record. The intervals are
// disjoint. The unmerged allocation retry keeps the shorter live ranges.
static void region_defer_flags(void) {
	int16_t first=REGION_NONE,last=REGION_NONE;
	for (int16_t i=0;i<(int16_t)region.nodes;i++) {
		RegionNode &n=region.node[i];
		if (n.kind==RK_FLAGS && n.op) {
			first=last=i;
		} else if (n.kind==RK_FLAGS && !n.imm) {
			last=i;
		} else if ((n.kind==RK_FLAGS && n.imm!=t_INCd && n.imm!=t_DECd) ||
		           (n.kind==RK_BRANCH && last!=region.flags.behind)) {
			// A fused branch can move its producer's record to fall-through.
			if (last!=REGION_NONE) {
				RegionNode &record=region.node[last];
				record.a=region.node[first].a;
				record.b=region.node[first].b;
				record.oldcf=region.node[first].oldcf;
				record.imm=region.node[first].imm;
				// Undo a wrapping add or subtract on a miss instead of
				// copying the original register on every RAM hit.
				if ((record.imm==t_ADDd || record.imm==t_SUBd) &&
				    region.node[record.a].kind==RK_GUEST && !region_is_const(record.b))
					record.a=REGION_NONE;
				record.kind=region.node[first].kind=RK_NOP;
				for (int16_t j=last+1;j<i;j++) {
					auto &access=region.node[j];
					if (access.kind==RK_LOAD || access.kind==RK_STORE) access.c=last;
				}
			}
			if (n.kind==RK_BRANCH) break;
			first=i;
			last=n.c==REGION_NONE ? REGION_NONE : i;
		} else if (n.kind==RK_GUARD || n.kind==RK_BRANCH || n.kind==RK_FLAGS ||
		           (n.kind==RK_STORE && last!=REGION_NONE && n.insn==region.node[last].insn)) {
			first=last=REGION_NONE;
		}
	}
}

static void region_liveness(void) {
	for (Bitu i=0;i<region.nodes;i++) {
		region_alloc.live[i]=region_has_effect(region.node[i].kind);
		region_alloc.last_use[i]=(int16_t)i;
	}
	for (Bitu i=region.nodes;i-->0;) {
		if (!region_alloc.live[i]) continue;
		region_operands(region.node[i],[&](int16_t x) {
			region_alloc.live[x]=true;
			if (region_alloc.last_use[x]<(int16_t)i) region_alloc.last_use[x]=(int16_t)i;
		});
	}
}

// A later consumer (including a fault stub) may still use the value
// in its guest register up to that register's next write.
static void region_coalesce(void) {
	int16_t next_write[8],next_put[REGION_MAX_NODES];
	std::fill_n(next_write,8,(int16_t)region.nodes);
	for (Bitu i=region.nodes;i-->0;) {
		const RegionNode &n=region.node[i];
		if (n.kind!=RK_PUT) continue;
		next_put[i]=next_write[n.g];
		next_write[n.g]=(int16_t)i;
	}

	int16_t available[8]={};
	int16_t fault=REGION_NONE;
	int8_t writes[REGION_MAX_NODES];
	for (int16_t i=0;i<(int16_t)region.nodes;i++) {
		const RegionNode &n=region.node[i];
		writes[i]=-1;
		if (n.kind==RK_GUEST && region_alloc.live[i])
			available[n.g]=std::max(available[n.g],i);
		if (n.kind==RK_LOAD || n.kind==RK_STORE) fault=i;
		if (n.kind!=RK_PUT) continue;

		// Moving a write past a fault would expose the wrong register
		// on restart. A fault at the defining load itself is safe.
		const int16_t v=n.a;
		const RegionKind kind=region.node[v].kind;
		int16_t at=i;
		if (n.size==4 && kind!=RK_CONST && kind!=RK_GUEST && kind!=RK_SEGBASE &&
		    region_alloc.home[v]==REGION_NO_REG && region_alloc.last_use[v]<next_put[i] &&
		    available[n.g]<=v && fault<=v) {
			region_alloc.home[v]=pinned_guest_reg[n.g];
			at=v;
			available[n.g]=region_alloc.last_use[v];
		} else {
			available[n.g]=i;
		}
		writes[at]=(int8_t)n.g;
	}

	// Reads can stay pinned unless the next write precedes their final use.
	std::fill_n(next_write,8,(int16_t)region.nodes);
	for (Bitu i=region.nodes;i-->0;) {
		const RegionNode &n=region.node[i];
		if (writes[i]>=0) next_write[writes[i]]=(int16_t)i;
		if (n.kind==RK_GUEST && region_alloc.live[i] && next_write[n.g]>=region_alloc.last_use[i])
			region_alloc.home[i]=pinned_guest_reg[n.g];
	}
}

// MOVQ runs keep the x87 file and the exponent of an MMX result handy.
static const HostReg mmx_base=HOST_x14, mmx_exponent=HOST_x15;
// Zero on block entry. A positive budget marks a direct backedge.
static const HostReg loop_cmp_pending=HOST_x15;

static uint32_t region_reserved(uint32_t pages) {
	return pages | (region.mmx ? (1u<<mmx_base)|(1u<<mmx_exponent) :
	                region.loop_cmp_end ? 1u<<loop_cmp_pending : 0);
}

static bool region_allocate(uint32_t pages=0) {
	for (Bitu i=0;i<region.nodes;i++) region_alloc.home[i]=REGION_NO_REG;
	region_coalesce();
	const uint32_t reserved=region_reserved(pages);
	uint32_t used=reserved;
	for (Bitu i=0;i<region.nodes;i++) {
		const RegionNode &n=region.node[i];
		if (!region_alloc.live[i]) continue;
		region_operands(n,[&](int16_t x) {
			const HostReg r=region_alloc.home[x];
			if (region_alloc.last_use[x]==(int16_t)i && r!=REGION_NO_REG) used&=~(1u<<r);
		});
		// The inputs dying here have been released, the result is not live yet.
		region_alloc.across[i]=used & ~reserved;
		if (region_alloc.home[i]!=REGION_NO_REG || n.kind==RK_CONST || (region_has_effect(n.kind) && !region_effect_has_value(n))) continue;
		HostReg r=REGION_NO_REG;
		for (HostReg c : region_pool) if (!(used & (1u<<c))) { r=c; break; }
		if (r==REGION_NO_REG) return false;
		region_alloc.home[i]=r;
		if (region_alloc.last_use[i]>(int16_t)i) used|=1u<<r;
	}
	return true;
}

// The register holding node n's value; a constant is put in scratch.
static HostReg region_reg(int16_t n,HostReg scratch) {
	const RegionNode &v=region.node[n];
	if (v.kind!=RK_CONST) return region_alloc.home[n];
	if (!v.imm) return HOST_wzr;
	gen_mov_dword_to_reg_imm(scratch,v.imm);
	return scratch;
}

// dst = src + imm, by the shortest form.
static void region_add_imm(HostReg dst,HostReg src,uint32_t imm) {
	const uint32_t neg=(uint32_t)-imm;
	if (imm<4096) cache_addd( ADD_IMM(dst, src, imm, 0) );
	else if (!(imm&0xfff) && imm<(1u<<24)) cache_addd( ADD_IMM(dst, src, imm>>12, 1) );
	else if (neg<4096) cache_addd( SUB_IMM(dst, src, neg, 0) );
	else if (!(neg&0xfff) && neg<(1u<<24)) cache_addd( SUB_IMM(dst, src, neg>>12, 1) );
	else {
		gen_mov_dword_to_reg_imm(temp3,imm);
		cache_addd( ADD_REG_LSL_IMM(dst, src, temp3, 0) );
	}
}

static uint32_t region_alu_code(uint8_t alu,HostReg d,HostReg a,HostReg b,Bitu shift=0) {
	switch (alu) {
		case RA_ADD: return ADD_REG_LSL_IMM(d, a, b, shift);
		case RA_SUB: return SUB_REG_LSL_IMM(d, a, b, shift);
		case RA_AND: return AND_REG_LSL_IMM(d, a, b, shift);
		case RA_OR: return ORR_REG_LSL_IMM(d, a, b, shift);
		default: return EOR_REG_LSL_IMM(d, a, b, shift);
	}
}

// x87 arithmetic preserves these mappings. A stack writeback uses both
// registers as scratch, and a memory helper may change either mapping.
static const HostReg region_entry[2]={HOST_x13,HOST_x9};

// Specialize one segment per region. Its base is checked before any guest
// effects. Only the linear address is constant, never the TLB contents.
static int16_t region_fold_segment(void) {
	if (!decode.entry_assumed || !region.accesses) return REGION_NONE;
	unsigned uses[REGION_STACK_MASK]={};
	unsigned best=0;
	int16_t seg=REGION_NONE;
	for (Bitu i=0;i<region.nodes;i++) {
		const RegionNode &n=region.node[i];
		if ((n.kind!=RK_LOAD && n.kind!=RK_STORE) || n.size==1) continue;
		const RegionNode &addr=region.node[n.a];
		if (addr.kind!=RK_LEA || addr.b!=REGION_NONE || addr.a==REGION_NONE) continue;
		const RegionNode &base=region.node[addr.a];
		if (base.kind!=RK_SEGBASE || base.g>=REGION_STACK_MASK) continue;
		if ((Segs.phys[base.g]+addr.imm) & (n.size-1)) continue;
		if (++uses[base.g]>best) {
			best=uses[base.g];
			seg=base.g;
		}
	}
	if (seg==REGION_NONE) return seg;
	for (Bitu i=0;i<region.nodes;i++) {
		RegionNode &n=region.node[i];
		if (n.kind!=RK_LEA || n.b!=REGION_NONE || n.a==REGION_NONE) continue;
		const RegionNode &base=region.node[n.a];
		if (base.kind!=RK_SEGBASE || base.g!=seg) continue;
		n.imm+=Segs.phys[seg];
		n.a=REGION_NONE;
	}
	return seg;
}

static void region_guard_segment(int16_t seg,bool repeat) {
	// Reuse the guard load if the allocated register is free at entry
	// and no intervening helper can clobber it.
	HostReg value=temp2;
	uint32_t used=0;
	for (Bitu i=0;!repeat && i<region.nodes;i++) {
		if (!region_alloc.live[i]) continue;
		const RegionNode &n=region.node[i];
		if (region_has_effect(n.kind)) break;
		const HostReg r=region_alloc.home[i];
		if (n.kind==RK_SEGBASE && n.g==seg && !(used & (1u<<r))) {
			value=r;
			region_alloc.live[i]=false;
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
}

static bool region_absolute(const RegionNode &addr) {
	return addr.kind==RK_LEA && addr.a==REGION_NONE && addr.b==REGION_NONE;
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

// One host pointer covers accesses with the same base and alignment.
// LDUR/STUR use a signed nine-bit byte displacement.
struct RegionRange {
	int16_t first=REGION_NONE;
	int16_t low=0,high=0;
	int count=0;

	bool match(const RegionNode &n,int32_t &delta) const {
		const RegionNode &start=region.node[first];
		const RegionNode &base=region.node[start.a], &addr=region.node[n.a];
		delta=(int32_t)(addr.imm-base.imm);
		return addr.kind==RK_LEA && addr.a==base.a && addr.b==base.b && addr.scale==base.scale &&
		       n.size==start.size && delta>=-256 && delta<=255 && !(delta & (n.size-1));
	}

	bool within_page() const {
		const auto &access=region.node[first];
		const auto &addr=region.node[access.a];
		const int offset=addr.imm&4095;
		return region_absolute(addr) && offset+low>=0 && offset+high+access.size<=4096;
	}
};

struct RegionMappings {
	RegionRange range[2];
	int16_t repeat=REGION_NONE;	// range to check again at the top of the loop
	int16_t offset[REGION_MAX_NODES]={};
	int16_t first=REGION_NONE;	// loop's first access
	int16_t fixed[2]={REGION_NONE,REGION_NONE};
	bool reuse[REGION_MAX_NODES]={};
	uint8_t invalidate=0;	// bit 0 for reads, bit 1 for writes

	HostReg entry(Bitu i,bool write) const {
		if (range[write].first!=REGION_NONE) return reuse[i] ? region_entry[write] : tlb_entry;
		if (reuse[i]) return region_entry[write];
		// A different address must leave a loop mapping untouched.
		if (fixed[write]!=REGION_NONE || !(invalidate & (1u<<write))) return tlb_entry;
		return region_entry[write];
	}
};

// Fold a small positive displacement into the signed offsets of the
// accesses. Guard from the unadjusted base, so a group beyond the end of
// its page still runs through the individual checked accesses.
static void region_fold_range_base(RegionMappings &m,bool write) {
	auto &r=m.range[write];
	const int16_t base=region.node[r.first].a;
	auto &addr=region.node[base];
	if (!addr.imm || addr.imm>255 || region_absolute(addr)) return;
	const int16_t bias=(int16_t)addr.imm;
	if (bias+r.low<0 || bias+r.high>255) return;
	const RegionKind kind=write ? RK_STORE : RK_LOAD;
	// CSE may have shared the address with other operations.
	for (Bitu i=base+1;i<region.nodes;i++) {
		const auto &n=region.node[i];
		if (n.b==base || n.c==base || (n.a==base && (n.kind!=kind || !m.reuse[i]))) return;
	}
	addr.imm=0;
	r.low=0;
	r.high+=bias;
	for (Bitu i=r.first;i<region.nodes;i++)
		if (region.node[i].kind==kind && m.reuse[i]) m.offset[i]+=bias;
}

// Limit the number of candidates independently of region length. Rewrite
// addresses before liveness so unused LEAs disappear.
static void region_plan_ranges(RegionMappings &m) {
	if (region.accesses<2) return;
	RegionRange candidates[2][8];
	for (int16_t i=0;i<(int16_t)region.nodes;i++) {
		const RegionNode &n=region.node[i];
		if (n.kind==RK_X87 && n.op==RX_FLUSH) break;
		if ((n.kind!=RK_LOAD && n.kind!=RK_STORE) || region.node[n.a].kind!=RK_LEA) continue;
		for (auto &r:candidates[n.kind==RK_STORE]) {
			int32_t delta=0;
			if (r.first==REGION_NONE) r.first=i;
			else if (!r.match(n,delta)) continue;
			r.low=std::min(r.low,(int16_t)delta);
			r.high=std::max(r.high,(int16_t)delta);
			r.count++;
			break;
		}
	}
	for (unsigned j=0;j<2;j++) {
		for (const auto &r:candidates[j]) {
			if (r.low==r.high || r.count<=m.range[j].count) continue;
			// A word or dword pair already saves two alignment checks.
			if (region.node[r.first].size==1 && r.count<4 && !r.within_page()) continue;
			m.range[j]=r;
		}
		const auto &r=m.range[j];
		if (r.first==REGION_NONE) continue;
		m.invalidate|=1u<<j;
		for (Bitu i=r.first;i<region.nodes;i++) {
			RegionNode &n=region.node[i];
			int32_t delta;
			if (n.kind==RK_X87 && n.op==RX_FLUSH) break;
			if (n.kind!=(j ? RK_STORE : RK_LOAD) || !r.match(n,delta)) continue;
			if (delta<r.low || delta>r.high) continue;
			m.reuse[i]=true;
			m.offset[i]=(int16_t)delta;
			n.a=region.node[r.first].a;
		}
		region_fold_range_base(m,j!=0);
	}
}

static bool region_same_access(const RegionNode &n,int16_t prev) {
	if (prev==REGION_NONE) return false;
	const auto &p=region.node[prev];
	if (n.a==p.a && n.size==p.size) return true;
	const auto &a=region.node[n.a], &b=region.node[p.a];
	return region_absolute(a) && region_absolute(b) && (a.imm>>12)==(b.imm>>12) &&
	       !(a.imm & (n.size-1)) && !(b.imm & (p.size-1));
}

// Only move a pure prefix. Its inputs must be unchanged throughout the
// loop, and everything the body reads from it must survive the backedge.
static void region_loop_prefix(RegionMappings &m) {
	if (!region.self) return;
	uint8_t written=0;
	for (Bitu i=0;i<region.nodes;i++) {
		const RegionNode &n=region.node[i];
		if (n.kind==RK_PUT) written|=1u<<n.g;
		if (n.kind==RK_X87 && n.op!=RX_FLUSH) return;
	}
	// A range entry holds a host pointer, not a TLB offset. Repeat
	// its page check each iteration. No earlier access may invoke a
	// handler before the entry is set, and any later miss clears it.
	if (m.range[0].first!=REGION_NONE || m.range[1].first!=REGION_NONE) {
		for (int16_t i=0;i<(int16_t)region.nodes;i++) {
			const RegionNode &n=region.node[i];
			if (n.kind!=RK_LOAD && n.kind!=RK_STORE) continue;
			const int16_t write=n.kind==RK_STORE;
			if (m.range[write].first==i) m.repeat=write;
			break;
		}
		return;
	}
	if (region.mmx) return;
	for (Bitu i=0;i<region.nodes;i++) {
		if (!region_alloc.live[i]) continue;
		const RegionNode &n=region.node[i];
		if (n.kind==RK_GUEST && !(written & (1u<<n.g))) continue;
		if (n.kind==RK_SEGBASE && n.g<REGION_STACK_MASK) continue;
		if (n.kind==RK_CONST || region_is_pure(n.kind)) continue;
		if (n.kind!=RK_LOAD && n.kind!=RK_STORE) return;
		m.first=(int16_t)i;
		break;
	}
	if (m.first==REGION_NONE) return;
	for (int16_t i=0;i<m.first;i++)
		if (region_alloc.last_use[i]>=m.first) region_alloc.last_use[i]=(int16_t)region.nodes;
	for (Bitu i=m.first;i<region.nodes;i++) {
		const RegionNode &n=region.node[i];
		if ((n.kind==RK_LOAD || n.kind==RK_STORE) && n.a==region.node[m.first].a) {
			const bool write=n.kind==RK_STORE;
			if (m.fixed[write]==REGION_NONE) m.fixed[write]=(int16_t)i;
		}
	}
}

// A loop mapping owns its register throughout the body. Elsewhere reuse
// the previous access of the same kind until an x87 stack writeback.
static void region_plan_mappings(RegionMappings &m) {
	int16_t prev[2]={REGION_NONE,REGION_NONE};
	for (Bitu i=0;i<region.nodes;i++) {
		const RegionNode &n=region.node[i];
		if (n.kind==RK_X87 && n.op==RX_FLUSH) prev[0]=prev[1]=REGION_NONE;
		if (n.kind!=RK_LOAD && n.kind!=RK_STORE) continue;
		const bool write=n.kind==RK_STORE;
		if (m.range[write].first!=REGION_NONE) continue;
		if (m.fixed[write]!=REGION_NONE) m.reuse[i]=region_same_access(n,m.fixed[write]);
		else {
			m.reuse[i]=region_same_access(n,prev[write]);
			prev[write]=(int16_t)i;
		}
		if (m.reuse[i]) m.invalidate|=1u<<write;
	}
}

// Each stream retains its own TLB offset and the last guest address at
// which the entire access fits. Read and write permissions stay separate.
struct RegionPage {
	HostReg offset,limit;
};
static constexpr RegionPage region_pages[]={{HOST_x8,HOST_x7},{HOST_x6,HOST_x5}};
static constexpr unsigned region_page_count=sizeof(region_pages)/sizeof(region_pages[0]);

struct RegionStreams {
	int16_t access[region_page_count];
	unsigned count=0;

	int slot(int16_t i) const {
		for (unsigned j=0;j<count;j++) if (access[j]==i) return (int)j;
		return REGION_NONE;
	}

	uint32_t registers() const {
		uint32_t regs=0;
		for (unsigned j=0;j<count;j++)
			regs|=(1u<<region_pages[j].offset)|(1u<<region_pages[j].limit);
		return regs;
	}
};

static void region_plan_streams(RegionStreams &streams,const RegionMappings &m) {
	if (m.first==REGION_NONE && m.repeat==REGION_NONE) return;
	// Inline flag helpers clobber the caller-saved register pool.
	for (Bitu i=0;i<region.nodes;i++)
		if (region.node[i].kind==RK_FLAGS && region.node[i].op) return;
	for (int16_t i=0;i<(int16_t)region.nodes && streams.count<region_page_count;i++) {
		const auto &n=region.node[i];
		if (n.kind!=RK_LOAD && n.kind!=RK_STORE) continue;
		const bool write=n.kind==RK_STORE;
		if (region_absolute(region.node[n.a])) continue;
		// A byte lookup is already three instructions. Leave mappings
		// shared by other accesses to their existing owner.
		if (m.range[write].first!=i && (n.size==1 || m.entry(i,write)!=tlb_entry)) continue;
		streams.access[streams.count++]=i;
	}
}

// The block tail is emitted after the region's allocation has gone away.
struct RegionFlagStores {
	uint32_t type,imm;
	HostReg a,b,c,oldcf;
	bool partial;
};

static RegionFlagStores region_flag_stores(const RegionNode &n) {
	const auto reg=[](int16_t v) { return v==REGION_NONE ? REGION_NO_REG : region_alloc.home[v]; };
	return {n.imm,region_is_const(n.b) ? region.node[n.b].imm : 0,reg(n.a),reg(n.b),reg(n.c),reg(n.oldcf),n.op!=0};
}

static void region_emit_flags(const RegionFlagStores &s);

// The slow path of a load or store, emitted in the block's tail.
struct RegionStub {
	DRC_PTR_SIZE_IM branch;		// the fast path's branch to the stub
	const uint8_t* resume;		// where the stub returns to
	uint32_t saved;				// registers it saves around its call
	RegionInsn insn;			// the guest instruction, for its exception exit
	DynFpuStack fpu;			// the x87 stack there
	HostReg addr, value;		// value: the load's destination or the store's source
	HostReg budget;
	uint32_t imm;				// the store's value when value is HOST_zr
	int16_t offset;
	uint8_t size;
	bool store, sign, single, loop_cmp;
	uint8_t mmx_reg;
	uint8_t invalidate;
	int8_t stream;
	uint8_t streams;
	uint16_t last,span;
	RegionFlagStores flags;
};

static const Bitu REGION_FLAG_WORDS=10; // a partial update saves the two memory arguments around its call
static const Bitu REGION_REFILL_WORDS=10;

// Bytes of a slow path that saves regs around its call.
static Bitu region_stub_size(const RegionStub &s) {
	Bitu n=17+(s.invalidate&1)+(s.invalidate>>1)+s.single+(s.size==8 ? 5 : 0);
	if (s.flags.type) n+=REGION_FLAG_WORDS;
	if (s.budget!=REGION_NO_REG) n+=2;
	n+=s.streams+(s.stream==REGION_NONE ? 0 : REGION_REFILL_WORDS);
	for (uint32_t regs=s.saved;regs;regs&=regs-1) n+=2;
	return n*4;
}

// The budget's store and reload replace a save/restore pair in the pool.
static const Bitu REGION_STUB_MAX=(20+2*sizeof(region_pool)/sizeof(region_pool[0]))*4;
static const Bitu REGION_X87_MAX=64*4;	// bytes an x87 step emits at most, a write-back included

static struct {
	RegionStub stub[128];
	DRC_PTR_SIZE_IM exhausted[2];
	RegionFlagStores exit_flags;
	Bitu stubs;
	Bitu reserved;		// bytes the stubs not yet emitted take
} region_tail;

// Whether the open region could fill the stubs left with one more instruction.
static bool region_tail_full(void) {
	return region_tail.stubs+region.accesses+2>sizeof(region_tail.stub)/sizeof(region_tail.stub[0]);
}

// Bytes the open region and the block's slow paths may still emit.
static Bitu region_size_bound(void) {
	// an x87 step changes the stack a slow path writes back
	const Bitu writeback=region.x87 ? gen_fpu_writeback_size(0xff,0,1) : dyn_fpu_stack_writeback_size(decode.fpu_stack);
	const Bitu guard=decode.entry_assumed && region.accesses ? 36+DYN_SAVE_INFO_MAX+writeback : 0;
	const Bitu mmx=region.mmx ? 48+region.accesses*20 : 0;
	// A guest register needs at most one move. Constants are emitted
	// by their consumers. Count both as one word to keep the bound cheap.
	const Bitu body=region.inputs*4+(region.nodes-region.inputs)*40;
	const Bitu flags=region.mmx ? 0 : region.accesses*REGION_FLAG_WORDS*4;
	const Bitu pages=region.accesses>=2 ? region_page_count*(1+REGION_REFILL_WORDS+region.accesses)*4 : 0;
	return guard+mmx+body+flags+pages+region.x87*REGION_X87_MAX+region_tail.reserved+
	       region.accesses*(REGION_STUB_MAX+DYN_SAVE_INFO_MAX+writeback);
}

static bool region_x87_compares(const RegionNode &n) {
	return n.kind==RK_X87 && (n.op==RX_IN || n.op==RX_REG) &&
	       !(n.g&1) && (n.scale==2 || n.scale==3);
}

// x87 steps call the emitters of dyn_fpu_stack.h, which use only scratch
// registers outside region_pool.
static void region_x87_emit(Bitu i,HostReg d) {
	const RegionNode &n=region.node[i];
	switch (n.op) {
		case RX_IN: {
			HostReg src=region_alloc.home[n.a];
			if (n.b!=REGION_NONE) {
				gen_fpu_raw64(temp3,src,region_alloc.home[n.b]);
				src=temp3;
			}
			dyn_fpu_stack_in(n.g,n.scale,src);
			break;
		}
		case RX_OUT: dyn_fpu_stack_out(n.g,d,n.imm!=0); break;
		case RX_POP: dyn_fpu_popst(); break;
		case RX_REG: dyn_fpu_stack_reg(n.g,n.scale,n.imm); break;
		case RX_STSW: {
			// FCOM and FCOMP leave the updated status in w16. A stack
			// pop only changes the compile-time TOP until writeback.
			const bool compared=i && region_x87_compares(region.node[i-1]);
			gen_fpu_status(d,decode.fpu_stack.top,decode.fpu_stack.mem_top,compared);
			break;
		}
		default: dyn_fpu_stack_flush(); break;
	}
}

static void region_load_code(HostReg d,HostReg addr,Bitu size,bool sign,HostReg entry) {
	switch (size) {
		case 1: cache_addd( (sign ? 0x38e04800 : 0x38604800) + d + (entry << 5) + (addr << 16) ); break;	// ldr(s)b d, [entry, addr, uxtw]
		case 2: cache_addd( (sign ? 0x78e04800 : 0x78604800) + d + (entry << 5) + (addr << 16) ); break;	// ldr(s)h d, [entry, addr, uxtw]
		default: cache_addd( LDR_REG_UXTW(d, entry, addr) ); break;
	}
}

static void region_extend(HostReg d,HostReg a,Bitu size,bool sign,Bitu lsb=0) {
	if (size==4) {
		if (d!=a) cache_addd( MOV_REG_LSL_IMM(d, a, 0) );
		return;
	}
	const Bitu msb=lsb+size*8-1;
	cache_addd( sign ? SBFM(d, a, lsb, msb) : UBFM(d, a, lsb, msb) );
}

// Saves (or restores) the registers in regs to core_dynrec.protected_regs.
static void region_protect(uint32_t regs,bool save) {
	if (!regs) return;
	gen_mov_qword_to_reg_imm(temp1,(uint64_t)core_dynrec.protected_regs);
	for (Bitu r=0;r<32;r++) {
		if (!(regs & (1u<<r))) continue;
		cache_addd( save ? STR_IMM((HostReg)r, temp1, r*4) : LDR_IMM((HostReg)r, temp1, r*4) );
	}
}

static void region_mmx_regs(void) {
	gen_mov_qword_to_reg_imm(mmx_base,(uint64_t)&fpu);
	cache_addd( MOVZ(mmx_exponent,0xffff,0) );
}

// EnterMMX once per run. Each tag occupies one byte, including use80
// for the temporary ninth register.
static void region_mmx_enter(void) {
	static_assert(sizeof(fpu.regvalid[0])==1 && sizeof(fpu.use80[0])==1 &&
	              offsetof(FPU,regvalid)<256 && offsetof(FPU,use80)<256,"MMX tag layout");
	region_mmx_regs();
	const uint32_t sw=gen_fpu_offset(&fpu.sw.reg);
	cache_addd( LDRH_IMM(temp1,mmx_base,sw) );
	cache_addd( BFI(temp1,HOST_zr,11,3) );
	cache_addd( STRH_IMM(temp1,mmx_base,sw) );
	cache_addd( 0xb200c3e0 + temp1 ); // mov x10, #0x0101010101010101
	cache_addd( STUR64_IMM(temp1,mmx_base,gen_fpu_offset(&fpu.regvalid[0])) );
	cache_addd( STUR64_IMM(temp1,mmx_base,gen_fpu_offset(&fpu.use80[0])) );
	cache_addd( STRB_IMM(temp1,mmx_base,gen_fpu_offset(&fpu.use80[8])) );
}

// Match LoadMq and SaveMq. A failed read leaves the destination intact.
static bool region_mmx_read(PhysPt addr,Bitu reg) {
	uint32_t lo,hi;
	if (mem_readd_checked(addr+4,&hi) || mem_readd_checked(addr,&lo)) return true;
	reg_mmx[reg]->q=((uint64_t)hi<<32)|lo;
	reg_mmx[reg]->fpu.e=0xffff;
	return false;
}

static bool region_mmx_write(PhysPt addr,Bitu reg) {
	const uint64_t value=reg_mmx[reg]->q;
	return mem_writed_checked(addr,(uint32_t)value) || mem_writed_checked(addr+4,(uint32_t)(value>>32));
}

static void region_partial_flags(uint32_t result,uint32_t type) {
	if (type==t_INCd || type==t_DECd) {
		LoadCF;
		lf_resd=result;
		lflags.type=type;
	} else {
		FillFlagsNoCFOF();
		const uint32_t carry=type==t_ROLd ? result&1 : result>>31;
		SETFLAGBIT(CF,carry);
		SETFLAGBIT(OF,(result>>31) ^ (type==t_ROLd ? carry : (result>>30)&1));
	}
}

static void region_emit_partial(HostReg result,uint32_t type) {
	DYN_CALLS_PURE;
	gen_mov_regs(FC_OP1,result);
	gen_mov_dword_to_reg_imm(FC_OP2,type);
	gen_call_function_raw(region_partial_flags);
}

static void region_forget_pages(unsigned count) {
	for (unsigned j=0;j<count;j++)
		cache_addd( 0x92800000 + region_pages[j].limit ); // movn xLimit,#0
}

// Unsigned 64-bit subtraction rejects addresses on either side of the
// interval. The invalid limit (~0ull) cannot match any 32-bit address.
static void region_page_compare(const RegionStub &s) {
	const auto limit=region_pages[s.stream].limit;
	cache_addd( 0xcb204000 + temp1 + (limit << 5) + (s.addr << 16) ); // sub x10,limit,addr,uxtw
	cache_addd( CMP_IMM(temp1,4096-s.span,0) | 0x80000000 ); // cmp x10,#max_distance
}

static void region_refill_page(const RegionStub &s) {
	const auto page=region_pages[s.stream];
	gen_tlb_entry(s.store,s.addr,1,page.offset);
	const auto missing=(DRC_PTR_SIZE_IM)cache.pos;
	cache_addd( CBZ64_FWD(page.offset,0) );
	cache_addd( 0x12144c00 + page.limit + (s.addr << 5) ); // and wLimit,addr,#0xfffff000
	cache_addd( ADD_IMM(page.limit,page.limit,4096-s.last,0) );
	region_page_compare(s);
	const auto hit=(const uint8_t *)s.branch+4;
	cache_addd( 0x54000000 + (((uint32_t)(hit-cache.pos)&0x1ffffc)<<3) + ARM_LS );
	gen_fill_branch(missing);
}

static void region_emit_stub(const RegionStub &s) {
	if (s.branch) gen_fill_branch(s.branch);
	if (s.stream!=REGION_NONE) region_refill_page(s);
	if (s.loop_cmp) {
		const auto first=gen_create_branch_on_zero(loop_cmp_pending,true);
		cache_addd( SUB_REG_LSL_IMM(temp2,s.flags.a,s.flags.b,0) );
		region_emit_flags(s.flags);
		gen_fill_branch(first);
	} else if ((s.flags.type==t_ADDd || s.flags.type==t_SUBd) && s.flags.a==REGION_NO_REG) {
		auto flags=s.flags;
		flags.a=temp2;
		cache_addd( region_alu_code(flags.type==t_ADDd ? RA_SUB : RA_ADD,flags.a,flags.c,flags.b) );
		region_emit_flags(flags);
	} else if (s.flags.partial) gen_mov_regs(temp2,s.flags.c);
	else if (s.flags.type) region_emit_flags(s.flags);
	// The fault exit charges the current instruction from this iteration's
	// starting budget. A returning device handler can change that budget.
	if (s.budget!=REGION_NO_REG) gen_mov_word_from_reg(s.budget,&CPU_Cycles,true);
	region_protect(s.saved,true);
	DYN_CALLS_PURE;
	if (s.store && !s.single && s.size!=8) cache_addd( MOV_REG_LSL_IMM(HOST_x9, s.value, 0) );	// value may be FC_OP1
	if (s.offset) region_add_imm(FC_OP1,s.addr,(uint32_t)s.offset);
	else gen_mov_regs(FC_OP1,s.addr);
	if (s.size==8) gen_mov_dword_to_reg_imm(FC_OP2,s.mmx_reg);
	else if (s.store) {
		if (s.single) cache_addd( 0x1e260000 + FC_OP2 + (fpu_d0 << 5) ); // fmov w1, s16
		else if (s.value==HOST_zr) gen_mov_dword_to_reg_imm(FC_OP2,s.imm);
		else gen_mov_regs(FC_OP2,HOST_x9);
	}
	if (s.flags.partial) {
		// All live temporaries are saved. Preserve the checked access
		// arguments too, including a possible single-precision store.
		cache_addd( 0xa9bf07e0 ); // stp x0, x1, [sp, #-16]!
		region_emit_partial(temp2,s.flags.type);
		cache_addd( 0xa8c107e0 ); // ldp x0, x1, [sp], #16
	}
	switch (s.size*2+s.store) {
		case 2: gen_call_function_raw(mem_readb_checked_drc); break;
		case 3: gen_call_function_raw(mem_writeb_checked_drc); break;
		case 4: gen_call_function_raw(mem_readw_checked_drc); break;
		case 5: gen_call_function_raw(mem_writew_checked_drc); break;
		case 8: gen_call_function_raw(mem_readd_checked_drc); break;
		case 9: gen_call_function_raw(mem_writed_checked_drc); break;
		case 16: gen_call_function_raw(region_mmx_read); break;
		case 17: gen_call_function_raw(region_mmx_write); break;
	}
	const Bitu i=dyn_add_save_info(db_exception,gen_create_branch_long_nonzero(FC_RETOP,false));
	save_info_dynrec[i].cycles=s.insn.cycles;
	save_info_dynrec[i].eip_change=dyn_eip_change(s.insn.op_start);
	save_info_dynrec[i].fpu=s.fpu;
	if (s.size==8) {
		if (s.resume) region_mmx_regs();
	} else if (!s.store && s.single) {
		gen_mov_word_to_reg(temp3,&core_dynrec.readdata,true);
		cache_addd( 0x1e270000 + fpu_d0 + (temp3 << 5) ); // fmov s16, w12
	} else if (!s.store) {
		gen_mov_word_to_reg(s.value,&core_dynrec.readdata,true);
		region_extend(s.value,s.value,s.size,s.sign);
	}
	region_protect(s.saved,false);
	if (s.budget!=REGION_NO_REG) gen_mov_word_to_reg(s.budget,&CPU_Cycles,true);
	// Any later miss this iteration sees the flags already in memory.
	if (s.loop_cmp) cache_addd( MOVZ(loop_cmp_pending,0,0) );
	// A handler may change either mapping. Never restore a host pointer.
	region_forget_pages(s.streams);
	for (unsigned j=0;j<2;j++)
		if (s.invalidate & (1u<<j)) cache_addd( MOVZ(region_entry[j],0,0) );
	if (s.resume) gen_branch_to(s.resume);
}

// Emits the slow paths of the block's regions, after its last exit.
static void region_emit_stubs(void) {
	if (decode.block->page.checked_links) {
		for (unsigned j=0;j<2;j++)
			if (decode.block->page.checked_links & (1u<<j)) gen_fill_branch(region_tail.exhausted[j]);
		region_emit_flags(region_tail.exit_flags);
		gen_mov_word_from_reg(DRC_LINK_BUDGET,&CPU_Cycles,true);
		dyn_return(BR_Cycles);
	}
	for (Bitu i=0;i<region_tail.stubs;i++) region_emit_stub(region_tail.stub[i]);
	region_tail.stubs=0;
	region_tail.reserved=0;
}

#ifdef DRC_REGION_PROFILE
#include <deque>

// Count entries, then weight the emitted fast path by its execution count.
// Keep records alive across cache invalidation for short profiling runs.
struct RegionProfile {
	uint64_t entries=0;
	PhysPt start=0;
	uint32_t guest=0, tlb=0;
	bool trace=false;
	uint32_t words[RK_NOP+1]={};
};

static RegionProfile& region_profile_start(bool trace=false) {
	struct Profiles {
		std::deque<RegionProfile> records;
		~Profiles() {
			uint64_t guest=0, tlb=0, hottest=0, words[RK_NOP+1]={};
			uint64_t iterations=0,trace_guest=0,trace_host=0;
			PhysPt start=0;
			for (const auto &r:records) {
				guest+=r.entries*r.guest;
				tlb+=r.entries*r.tlb;
				uint64_t cost=0;
				for (int k=0;k<=RK_NOP;k++) {
					words[k]+=r.entries*r.words[k];
					cost+=r.entries*r.words[k];
				}
				if (r.trace) {
					if (r.guest) iterations+=r.entries;
					trace_guest+=r.entries*r.guest;
					trace_host+=cost;
				}
				if (cost>hottest) {
					hottest=cost;
					start=r.start;
				}
			}
			static const char *names[]={
				"const","code","guest","segbase","alu","alui","shift","extr","lea","ext",
				"load","store","put","setvar","flags","branch","guard","x87","nop"
			};
			static_assert(sizeof(names)/sizeof(*names)==RK_NOP+1,"region profile labels");
			fprintf(stderr,"Call traces %llu iterations, %llu guest instructions, %llu fast-path instructions\n",
			        (unsigned long long)iterations,(unsigned long long)trace_guest,(unsigned long long)trace_host);
			fprintf(stderr,"Hottest region at %08x, %llu fast-path instructions\n",
			        (unsigned)start,(unsigned long long)hottest);
			fprintf(stderr,"TLB instructions within loads and stores %llu\n",(unsigned long long)tlb);
			fprintf(stderr,"Region guest instructions %llu\n",(unsigned long long)guest);
			for (int k=0;k<=RK_NOP;k++)
				fprintf(stderr,"Region %-8s %llu\n",names[k],(unsigned long long)words[k]);
		}
	};
	static Profiles profiles;
	profiles.records.emplace_back();
	auto &r=profiles.records.back();
	r.trace=trace;
	r.start=trace ? decode.op_start : region.insn[0].op_start;
	gen_mov_qword_to_reg_imm(temp1,(uint64_t)&r.entries);
	cache_addd( LDR64_IMM(temp2,temp1,0) );
	cache_addd( 0x91000400 + temp2 + (temp2 << 5) ); // add x11, x11, #1
	cache_addd( STR64_IMM(temp2,temp1,0) );
	return r;
}
#endif

static void region_emit_flags(const RegionFlagStores &s) {
	uint32_t var1,var2,res,type;
	if (!gen_flags_field_offset(&lflags.var1,4,var1) || !gen_flags_field_offset(&lflags.var2,4,var2) ||
	    !gen_flags_field_offset(&lflags.res,4,res) || !gen_flags_field_offset(&lflags.type,8,type))
		IllegalOptionDynrec("region_emit");
	if (s.a!=REGION_NO_REG) cache_addd( gen_flags_store(s.a, var1, 4) );
	if (s.type==t_ADCd || s.type==t_SBBd) {
		uint32_t oldcf;
		if (!gen_flags_field_offset(&lflags.oldcf,1,oldcf)) IllegalOptionDynrec("region_emit_flags");
		cache_addd( gen_flags_store(s.oldcf,oldcf,1) );
	}
	if (s.type==t_INCd || s.type==t_DECd) {
		uint32_t flags;
		if (!gen_flags_field_offset(&reg_flags,4,flags)) IllegalOptionDynrec("region_emit_flags");
		cache_addd( LDR_IMM(temp1,FC_REGS_ADDR,flags) );
		cache_addd( BFI(temp1,s.b,0,1) );
		cache_addd( STR_IMM(temp1,FC_REGS_ADDR,flags) );
	} else if (s.a!=REGION_NO_REG) {
		if (s.imm) gen_mov_dword_to_reg_imm(temp3,s.imm);
		cache_addd( gen_flags_store(s.imm ? temp3 : s.b, var2, 4) );
	}
	if (s.c!=REGION_NO_REG) cache_addd( gen_flags_store(s.c, res, 4) );
	if (s.type) {
		cache_addd( MOVZ64(temp3, s.type, 0) );
		cache_addd( gen_flags_store(temp3, type, 8) );
	}
}

static const uint8_t *region_loop_body;
static HostReg region_loop_entry;
static HostReg region_budget;

// When only an interrupt needs the flags, both exits can share one
// cold record. Check here while its operands are still available.
static void region_charge_link(Bitu index) {
	cache_addd( SUB_IMM(DRC_LINK_BUDGET,DRC_LINK_BUDGET,decode.cycles,0) | 0x20000000 ); // subs
	if (!region.exit_flags || (!index && region.fallthrough_flags)) return;
	if (!decode.block->page.checked_links) {
		region_tail.exit_flags=region_flag_stores(region.node[region.exit_flags]);
		region_tail.reserved+=(REGION_FLAG_WORDS+3)*4;
	}
	decode.block->page.checked_links|=1u<<index;
	region_tail.exhausted[index]=(DRC_PTR_SIZE_IM)cache.pos;
	cache_addd( 0x5400000d ); // b.le
	if (index) region.exit_flags=0;
}

// Use a spare register only when every side exit can publish the budget.
static HostReg region_budget_register(const RegionMappings &m,const RegionStreams &streams,int16_t segment) {
	const bool loop=m.first!=REGION_NONE || m.repeat!=REGION_NONE;
	// A linked budget must survive from the entry check to both exits.
	// Only a single region covering the entire block can prove this.
	if (!loop && (region.self || !cpu.code.big || !decode.big_op || segment!=REGION_NONE ||
	              cache.pos!=decode.body_start || region.insn[0].op_start!=decode.code_start ||
	              !decode.ir_op || !region_is_jcc(*decode.ir_op))) return REGION_NO_REG;
	uint32_t offset;
	if (!decode.cycles || decode.cycles>=4096 || !gen_flags_field_offset(&CPU_Cycles,4,offset))
		return REGION_NO_REG;
	uint32_t used=region_reserved(streams.registers());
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

// CMP r32,[mem] or CMP [mem],r32 followed by JE/JNE back to the CMP.
// Only a direct RAM hit may repeat without returning to the normal path.
static const RegionNode *region_poll_branch(const RegionMappings &m) {
	if (m.first==REGION_NONE || region.insns!=1 || region.flags.type!=t_CMPd ||
	    decode.cycles!=2 || region.accesses!=1) return nullptr;
	const auto &branch=region.node[region.nodes-1-(region.exit_flags!=0)];
	if (branch.kind!=RK_BRANCH || (branch.imm!=ARM_EQ && branch.imm!=ARM_NE)) return nullptr;
	const int16_t other=branch.a==m.first ? branch.b : branch.b==m.first ? branch.a : REGION_NONE;
	if (other==REGION_NONE || region.node[other].kind!=RK_GUEST) return nullptr;
	return &branch;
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
	            (branch.imm==ARM_NE ? 4 : 0) ); // ccmp value, reg, nzcv, gt
	cache_addd( 0x54000000 + (((uint32_t)(body-cache.pos)&0x1ffffc)<<3) + branch.imm );
}

static void region_emit(void) {
	// Merged values live longer; when they need more registers than there
	// are, the region is emitted unmerged.
	static RegionNode unmerged[REGION_MAX_NODES];
	std::copy(region.node,region.node+region.nodes,unmerged);
	int16_t segment=region_fold_segment();
	region_cse(true);
	RegionMappings mappings;
	region_plan_ranges(mappings);
	region_defer_flags();
	region_liveness();
	region_loop_body=nullptr;
	region_loop_prefix(mappings);
	if (mappings.first==REGION_NONE && mappings.repeat==REGION_NONE) region.loop_cmp_end=0;
	region_plan_mappings(mappings);
	RegionStreams streams;
	region_plan_streams(streams,mappings);
	if (streams.count && !region_allocate(streams.registers())) streams.count=0;
	if (!streams.count && !region_allocate()) {
		segment=REGION_NONE;
		region.loop_cmp_end=0;
		mappings=RegionMappings();
		std::copy(unmerged,unmerged+region.nodes,region.node);
		region_cse(false);
		region_liveness();
		if (!region_allocate()) IllegalOptionDynrec("region_allocate");
		region_plan_mappings(mappings);
	}
	const RegionNode *poll=region_poll_branch(mappings);
	region_budget=poll ? REGION_NO_REG : region_budget_register(mappings,streams,segment);
	const bool cached=region_budget!=REGION_NO_REG;
	const bool loop_budget=cached && !decode.block->page.carries_budget;
	RegionStub *previous_range=nullptr;
	const RegionNode *sub=nullptr;
	const uint8_t *after_sub=nullptr;
#ifdef DRC_REGION_PROFILE
	RegionProfile *profile=&region_profile_start();
	if (mappings.first==REGION_NONE) profile->guest=(uint32_t)region.insns;
	const auto guard_start=cache.pos;
#endif
	if (segment!=REGION_NONE) region_guard_segment(segment,mappings.repeat!=REGION_NONE);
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
		if (!region_alloc.live[i]) continue;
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
			if (n.op==RA_BELOW) {
				cache_addd( 0x6b00001f + (region_reg(n.b,temp3) << 16) + (region_reg(n.a,temp2) << 5) );	// cmp a, b
				cache_addd( 0x1a9f27e0 + d );	// cset d, lo
			} else if (region_is_const(n.b) && !region_is_const(n.a) && (n.op==RA_ADD || n.op==RA_SUB))
				region_add_imm(d,region_alloc.home[n.a],n.op==RA_ADD ? region.node[n.b].imm : (uint32_t)-region.node[n.b].imm);
			else {
				const uint32_t op=region_alu_code(n.op,d,region_reg(n.a,temp2),region_reg(n.b,temp3));
				if (n.op==RA_SUB) {
					cache_addd( op | 0x20000000 ); // subs
					sub=&n;
					after_sub=cache.pos;
				} else cache_addd( op );
			}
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
		case RK_STORE: {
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
			s.value=s.store && n.b!=REGION_NONE ? (region_is_const(n.b) ? HOST_zr : region_alloc.home[n.b]) : d;
			s.imm=s.store && region_is_const(n.b) ? region.node[n.b].imm : 0;
			s.invalidate=mappings.invalidate;
			s.flags=n.c==REGION_NONE ? RegionFlagStores{} : region_flag_stores(region.node[n.c]);
			s.loop_cmp=i<region.loop_cmp_end;
			if (s.loop_cmp) {
				const auto a=pinned_guest_reg[region.node[region.flags.a].g];
				const auto b=pinned_guest_reg[region.node[region.flags.b].g];
				s.flags={t_CMPd,0,a,b,temp2,REGION_NO_REG,false};
			}
			s.streams=(uint8_t)streams.count;
			s.stream=(int8_t)streams.slot((int16_t)i);
			region_tail.reserved+=region_stub_size(s)+DYN_SAVE_INFO_MAX+dyn_fpu_stack_writeback_size(s.fpu);
			HostReg entry=mappings.entry(i,s.store);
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
			if (s.stream==REGION_NONE && first && !range.within_page()) {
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
				continue;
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
				continue;
			}
#endif
			break;
		}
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
			else if (region_is_const(n.a)) gen_mov_dword_to_reg_imm(to,region.node[n.a].imm);
			else if (region_alloc.home[n.a]!=to) cache_addd( MOV_REG_LSL_IMM(to, region_alloc.home[n.a], 0) );
			break;
		}
		case RK_BRANCH: {
			if (n.b==REGION_NONE && (n.imm==ARM_EQ || n.imm==ARM_NE)) {
				const HostReg result=region_alloc.home[n.a];
				if (!cached) dyn_reduce_cycles();
				region.branch_site=(DRC_PTR_SIZE_IM)cache.pos;
				cache_addd( n.imm==ARM_EQ ? CBZ_FWD(result,0) : CBNZ_FWD(result,0) );
				break;
			}
			if (!sub || after_sub!=cache.pos || sub->a!=n.a || sub->b!=n.b) {
				const HostReg a=region_reg(n.a,temp2);
				const uint32_t imm=region_is_const(n.b) ? region.node[n.b].imm : 0;
				if (n.b==REGION_NONE || (region_is_const(n.b) && imm<4096)) cache_addd( CMP_IMM(a, imm, 0) );
				else if (region_is_const(n.b) && (uint32_t)-imm<4096)
					cache_addd( 0x3100001f + (a << 5) + (((uint32_t)-imm) << 10) );	// cmn a, #-imm
				else cache_addd( 0x6b00001f + (region_reg(n.b,temp3) << 16) + (a << 5) );	// cmp a, b
			}
			if (!cached) dyn_reduce_cycles();	// leaves the host flags
			region.branch_site=(DRC_PTR_SIZE_IM)cache.pos;
			cache_addd( 0x54000000 + n.imm );	// b.cond, which gen_fill_branch points at its target
			break;
		}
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
}
