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

// Regions: runs of guest instructions lifted to values instead of emitted
// one by one. The translator lifts each instruction it can into the open
// region; one it cannot closes the region, which is then emitted as a whole
// before that instruction's own code. Only guest state crosses a region's
// edge: the guest registers in their host registers, memory, the lazy flags
// record. Values inside it live in host registers an allocator assigns, and
// the slow paths of memory accesses run out of line, saving what they clobber
// themselves, so the fast path keeps nothing for them.

#ifdef DRC_REGION_IR

enum RegionKind : uint8_t {
	RK_CONST,		// imm
	RK_CODE,		// size bytes at host address region.code[imm], zero- or sign-extended: a patched immediate
	RK_GUEST,		// guest register g as it is in its host register
	RK_SEGBASE,		// Segs.phys[g], or the cpu variable g names past the segments (REGION_STACK_MASK..)
	RK_ALU,			// a alu b
	RK_ALUI,		// a alu imm
	RK_SHIFTI,		// a shifted by imm (1-31)
	RK_EXTR,		// the low half of a:b shifted right by imm (1-31): rotates, shld, shrd
	RK_LEA,			// a + (b << scale) + imm; a, b or both may be absent
	RK_EXT,			// size bytes of a from bit scale, zero- or sign-extended
	RK_LOAD,		// size bytes at linear address a, zero- or sign-extended; c: flags on a miss
	RK_STORE,		// size bytes of b to linear address a; c: flags on a miss
	RK_PUT,			// guest register g = a, or its size bytes from bit scale
	RK_SETVAR,		// the cpu variable g = a; the region's last node when g is REGION_EIP
	RK_FLAGS,		// lazy flags record fields: var1 a, var2 b (kept CF for inc/dec), res c and type imm, each if present
	RK_BRANCH,		// compares a with b, or with 0 without b, then reduces the cycles and
					// branches on host condition imm; only the fall-through's flags follow
	RK_GUARD,		// require a 32-bit stack mask and, when present, a zero SS base
	RK_X87,			// step op of the x87 instruction of escape g, modrm reg scale and rm imm:
					// raw memory operand a (high dword b), or the high dword out when imm is 1
	RK_NOP			// a node taken out
};

enum RegionAlu : uint8_t { RA_ADD, RA_SUB, RA_AND, RA_OR, RA_XOR, RA_BELOW };	// below: a < b unsigned, 0 or 1
enum RegionShift : uint8_t { RS_SHL, RS_SHR, RS_SAR };
enum RegionMemory : uint8_t { RM_PLAIN, RM_SIGNED, RM_SINGLE, RM_MMX };
// x87 steps: an operand in, a value out to store, a pop after the stores, a
// register form, the status word out, the stack written back to memory
enum RegionX87 : uint8_t { RX_IN, RX_OUT, RX_POP, RX_REG, RX_STSW, RX_FLUSH };

struct RegionNode {
	RegionKind kind;
	uint8_t op;			// RegionAlu, RegionShift, RegionMemory, RegionX87, or signed for RK_EXT
	uint8_t size;		// bytes
	uint8_t g;			// guest register or segment
	uint8_t scale;
	uint8_t insn;		// the guest instruction it belongs to, see region.insn
	int16_t a,b,c;		// operand nodes, or -1
	int16_t oldcf;		// incoming carry for an ADC or SBB flags record
	uint32_t imm;
};

// What an exit from inside a guest instruction needs.
struct RegionInsn {
	PhysPt op_start;
	Bitu cycles;
};

enum { REGION_MAX_NODES=256, REGION_MAX_INSNS=32, REGION_NONE=-1 };
enum { REGION_STACK_MASK=6, REGION_STACK_NOTMASK=7, REGION_EIP=8, REGION_VARS=9 };

static struct {
	RegionNode node[REGION_MAX_NODES];
	Bitu nodes;
	Bitu inputs;			// RK_GUEST and RK_CONST
	RegionInsn insn[REGION_MAX_INSNS];
	Bitu insns;
	Bitu accesses;		// loads and stores, each with a slow path
	bool mmx;			// a run of MOVQ memory transfers
	Bitu x87;			// RK_X87 nodes
	struct {
		int16_t a,b,res;	// operands and result of the last op that set the flags
		Bitu type;
		Bitu after;			// region.insns right after it, 0 for none
		int16_t before,behind;	// its flags nodes, ahead of and behind its ALU node
	} flags;
	Bitu exit_flags;		// deferred flags node at a cycle exit, zero if none
	bool fallthrough_flags;
	Bitu loop_cmp_end;	// accesses before this node may need the last iteration's CMP
	bool self;			// this region is the entire body of a self-loop
	DRC_PTR_SIZE_IM branch_site;	// the branch RK_BRANCH emitted
	Bitu code_ptr[REGION_MAX_INSNS];	// see RK_CODE
	Bitu code_ptrs;
} region;

static int16_t region_add(RegionKind kind,int16_t a=REGION_NONE,int16_t b=REGION_NONE,uint32_t imm=0) {
	RegionNode &n=region.node[region.nodes];
	if (kind==RK_GUEST || kind==RK_CONST) region.inputs++;
	n.kind=kind; n.op=0; n.size=4; n.g=0; n.scale=0;
	n.insn=(uint8_t)(region.insns-1);
	n.a=a; n.b=b; n.c=n.oldcf=REGION_NONE; n.imm=imm;
	return (int16_t)region.nodes++;
}

static int16_t region_const(uint32_t imm) { return region_add(RK_CONST,REGION_NONE,REGION_NONE,imm); }

// The next size-byte immediate of the instruction, sign-extended if sign. One
// the guest has rewritten is read where it lives each time, so rewriting it
// again keeps the translation.
static int16_t region_imm(Bitu size,bool sign=false) {
	Bitu v;
	const bool at=size==1 ? decode_fetchb_imm(v) : size==2 ? decode_fetchw_imm(v) : decode_fetchd_imm(v);
	if (!at) {
		const uint32_t u=(uint32_t)v;
		return region_const(!sign || size==4 ? u : size==1 ? (uint32_t)(int32_t)(int8_t)u : (uint32_t)(int32_t)(int16_t)u);
	}
	if (region.code_ptrs==REGION_MAX_INSNS) IllegalOptionDynrec("region_imm");
	region.code_ptr[region.code_ptrs]=v;
	const int16_t n=region_add(RK_CODE,REGION_NONE,REGION_NONE,(uint32_t)region.code_ptrs++);
	region.node[n].size=(uint8_t)size;
	region.node[n].op=sign;
	return n;
}

static int16_t region_guest(Bitu g) {
	const int16_t n=region_add(RK_GUEST);
	region.node[n].g=(uint8_t)g;
	return n;
}

static int16_t region_reg_operand(Bitu r,Bitu size,bool sign=false) {
	if (size==4) return region_guest(r);
	const int16_t n=region_add(RK_EXT,region_guest(size==1 ? r&3 : r));
	region.node[n].size=(uint8_t)size;
	region.node[n].op=sign;
	region.node[n].scale=(uint8_t)(size==1 && r>=4 ? 8 : 0);
	return n;
}

static void region_put(Bitu g,int16_t v) {
	const int16_t n=region_add(RK_PUT,v);
	region.node[n].g=(uint8_t)g;
}

// Byte register r (al..bh): its value in the low byte, and writing it.
static int16_t region_byte_reg(Bitu r) {
	return r<4 ? region_guest(r) : region_reg_operand(r,1);
}

// size bytes of guest register g, from bit at, = v.
static void region_put_part(Bitu g,int16_t v,Bitu size,Bitu at) {
	const int16_t n=region_add(RK_PUT,v);
	region.node[n].g=(uint8_t)g;
	region.node[n].size=(uint8_t)size;
	region.node[n].scale=(uint8_t)at;
}

static void region_put_byte(Bitu r,int16_t v) {
	region_put_part(r&3,v,1,r&4 ? 8 : 0);
}

static int16_t region_alu(RegionAlu alu,int16_t a,int16_t b) {
	const int16_t n=region_add(RK_ALU,a,b);
	region.node[n].op=alu;
	return n;
}

static int16_t region_load(int16_t addr,Bitu size,RegionMemory type=RM_PLAIN) {
	region.accesses++;
	const int16_t n=region_add(RK_LOAD,addr);
	region.node[n].size=(uint8_t)size;
	region.node[n].op=type;
	return n;
}

static void region_store(int16_t addr,int16_t v,Bitu size,RegionMemory type=RM_PLAIN) {
	region.accesses++;
	const int16_t n=region_add(RK_STORE,addr,v);
	region.node[n].size=(uint8_t)size;
	region.node[n].op=type;
}

static int16_t region_segbase(Bitu seg) {
	const int16_t n=region_add(RK_SEGBASE);
	region.node[n].g=(uint8_t)seg;
	return n;
}

static void region_setvar(Bitu g,int16_t v) {
	const int16_t n=region_add(RK_SETVAR,v);
	region.node[n].g=(uint8_t)g;
}

// The linear address of the current modrm's memory operand, for 32-bit
// addressing; without the segment base for lea.
static int16_t region_ea(bool addseg=true) {
	uint8_t seg=DRC_SEG_DS;
	int16_t base=REGION_NONE, index=REGION_NONE;
	Bitu scale=0;
	uint32_t disp=0;
	Bitu base_reg=decode.modrm.rm;
	if (base_reg==4) {
		const Bitu sib=decode_fetchb();
		base_reg=sib&7;
		if (((sib>>3)&7)!=4) {
			index=region_guest((sib>>3)&7);
			scale=sib>>6;
		}
		if (base_reg==5 && !decode.modrm.mod) base_reg=8;	// disp32 instead of a base
	} else if (base_reg==5 && !decode.modrm.mod) base_reg=8;
	if (base_reg<8) {
		base=region_guest(base_reg);
		if (base_reg==DRC_REG_ESP || base_reg==DRC_REG_EBP) seg=DRC_SEG_SS;
	}
	switch (decode.modrm.mod) {
		case 1: disp=(uint32_t)(int32_t)(int8_t)decode_fetchb(); break;
		case 2: disp=decode_fetchd(); break;
		default: if (base_reg==8) disp=decode_fetchd(); break;
	}
	// A segment base can fill either unused input of the shifted add.
	// Keep the default segment selected by the original ModR/M base.
	if (addseg && (base==REGION_NONE || index==REGION_NONE)) {
		int16_t segment=region_segbase(decode.seg_prefix_used ? decode.seg_prefix : seg);
		// Share the upper displacement across indices. Both parts fit
		// ADD/SUB immediates and the final address still gets a page check.
		const uint32_t high=disp&~4095u;
		if ((base!=REGION_NONE || index!=REGION_NONE) && high && high!=~4095u &&
		    (disp&4095) && (high<(1u<<24) || -high<(1u<<24))) {
			segment=region_add(RK_ALUI,segment,REGION_NONE,high);
			region.node[segment].op=RA_ADD;
			disp-=high;
		}
		if (base==REGION_NONE) base=segment;
		else {
			index=segment;
			scale=0;
		}
		addseg=false;
	}
	// Keep the displacement on the outer address so different fields
	// of one indexed element can share the scaled sum and page guard.
	const int16_t off=region_add(RK_LEA,base,index,addseg ? 0 : disp);
	region.node[off].scale=(uint8_t)scale;
	if (!addseg) return off;
	return region_add(RK_LEA,region_segbase(decode.seg_prefix_used ? decode.seg_prefix : seg),off,disp);
}

static void region_finish_flags(Bitu flags_type,int16_t before,int16_t a,int16_t b,int16_t res) {
	if (decode.flags_live & FLG_ALL) {
		const bool logic=before==REGION_NONE; // only the result is needed
		region.flags.behind=region_add(RK_FLAGS,REGION_NONE,REGION_NONE,logic ? (uint32_t)flags_type : 0);
		region.flags.before=logic ? region.flags.behind : before;
		region.node[region.flags.behind].c=res;
		RecordFlagsType(flags_type);
		region.flags.a=a; region.flags.b=b; region.flags.res=res;
		region.flags.type=flags_type;
		region.flags.after=region.insns;
	} else region.flags.after=0;
}

// res = a alu b with the lazy flags of flags_type, stored only when code after
// it reads them. The operands are stored before the result is computed, so
// the result can go straight to a guest register an operand came from.
static int16_t region_flags_op(RegionAlu alu,Bitu flags_type,int16_t a,int16_t b,int16_t cf=REGION_NONE) {
	InvalidateFlags();
	const bool live=(decode.flags_live & FLG_ALL)!=0;
	const bool logic=alu==RA_AND || alu==RA_OR || alu==RA_XOR;
	const int16_t before=live && !logic ? region_add(RK_FLAGS,a,b,(uint32_t)flags_type) : REGION_NONE;
	if (before!=REGION_NONE) region.node[before].oldcf=cf;
	// SBB of a register from itself computes -CF. Keep the original
	// operands in the lazy record for the arithmetic flags.
	const bool cancel=alu==RA_SUB && cf!=REGION_NONE && region.node[a].kind==RK_GUEST &&
	                  region.node[b].kind==RK_GUEST && region.node[a].g==region.node[b].g;
	int16_t res=cancel ? region_const(0) : region_alu(alu,a,b);
	if (cf!=REGION_NONE) res=region_alu(alu,res,cf);
	region_finish_flags(flags_type,before,a,b,res);
	return res;
}

static const Bitu region_alu_flags[8]={t_ADDd,t_ORd,t_ADCd,t_SBBd,t_ANDd,t_SUBd,t_XORd,t_CMPd};
static const RegionAlu region_alu_op[8]={RA_ADD,RA_OR,RA_ADD,RA_SUB,RA_AND,RA_SUB,RA_XOR,RA_SUB};

// CF as the region's last flags op left it, when its type gives it.
static bool region_carry_known(void) {
	if (!region.flags.after) return false;
	switch (region.flags.type) {
		case t_ADDd: case t_SUBd: case t_CMPd: case t_ANDd: case t_ORd: case t_XORd: case t_TESTd: return true;
		default: return false;
	}
}

static int16_t region_carry(void) {
	switch (region.flags.type) {
		case t_ADDd: return region_alu(RA_BELOW,region.flags.res,region.flags.a);
		case t_SUBd: case t_CMPd: return region_alu(RA_BELOW,region.flags.a,region.flags.b);
		default: return region_const(0);
	}
}

// INC and DEC keep CF. When both CF and the result flags are live,
// replace the producer's record only across a fault-free boundary.
static bool region_inc_dec_lifts(bool reg) {
	const uint8_t live=decode.flags_live & FLG_ALL;
	if (!(live & FLG_CF) || !(live & ~FLG_CF)) return true;
	return reg && region_carry_known() && region.flags.after==region.insns &&
	       region.node[region.nodes-1].kind!=RK_STORE;
}

static int16_t region_inc_dec(int16_t a,bool dec) {
	const RegionAlu op=dec ? RA_SUB : RA_ADD;
	const bool sets=decode.flags_live & (FLG_ALL & ~FLG_CF);
	if (sets && !(decode.flags_live & FLG_CF))
		return region_flags_op(op,dec ? t_SUBd : t_ADDd,a,region_const(1));
	const int16_t n=region_add(RK_ALUI,a,REGION_NONE,1);
	region.node[n].op=op;
	if (sets) {
		const int16_t cf=region_carry();
		region.node[region.flags.before].kind=region.node[region.flags.behind].kind=RK_NOP;
		// INC/DEC derive all other flags from the result alone.
		const Bitu type=dec ? t_DECd : t_INCd;
		const int16_t record=region_add(RK_FLAGS,REGION_NONE,cf,(uint32_t)type);
		region.node[record].c=n;
		region.flags.before=region.flags.behind=record;
		region.flags.type=type;
		region.flags.res=n;
		region.flags.after=region.insns;
		RecordFlagsType(type);
	}
	return n;
}

// A read-modify-write must not publish the new flags before the write succeeds.
static bool region_adc_lifts(bool memory_dst) {
	return region_carry_known() && (!memory_dst || !(decode.flags_live & FLG_ALL));
}

// a = a alu b for ALU instruction which (0-7), writing back through put
// unless it is cmp.
template <typename Put> static void region_alu_insn(Bitu which,int16_t a,int16_t b,Put put) {
	const int16_t cf=which==2 || which==3 ? region_carry() : REGION_NONE;
	const int16_t res=region_flags_op(region_alu_op[which],region_alu_flags[which],a,b,cf);
	if (which!=7) put(res);
}

// The r/m operand of the current modrm: its value, and where it lives.
struct RegionRm {
	int16_t addr;	// REGION_NONE for a register
	int16_t value;
};

static RegionRm region_rm(Bitu size=4,bool sign=false) {
	RegionRm rm;
	if (decode.modrm.mod==3) {
		rm.addr=REGION_NONE;
		rm.value=region_reg_operand(decode.modrm.rm,size,sign);
	} else {
		rm.addr=region_ea();
		rm.value=region_load(rm.addr,size,sign ? RM_SIGNED : RM_PLAIN);
	}
	return rm;
}

// The linear address of a moffs operand.
static int16_t region_moffs(void) {
	const int16_t seg=region_segbase(decode.seg_prefix_used ? decode.seg_prefix : DRC_SEG_DS);
	const int16_t off=region_imm(4);
	// Give constant moffs and ModR/M displacements the same value for CSE.
	if (region.node[off].kind==RK_CONST)
		return region_add(RK_LEA,seg,REGION_NONE,region.node[off].imm);
	return region_alu(RA_ADD,seg,off);
}

// ESP moved by delta within the stack's size, and the linear address of the
// stack top: the moved one for a push, the old one for a pop.
struct RegionStack {
	int16_t esp;
	int16_t addr;
};

static RegionStack region_stack_move(int32_t delta) {
	RegionStack s;
	if (decode.stack_flat) {
		const int16_t ss_base=region_segbase(DRC_SEG_SS);
		const bool zero_base=SegPhys(ss)==0;
		if (!decode.stack_checked) {
			region.accesses++;
			region_add(RK_GUARD,region_segbase(REGION_STACK_MASK),zero_base ? ss_base : REGION_NONE);
			decode.stack_checked=true;
		}
		const int16_t esp=region_guest(DRC_REG_ESP);
		s.esp=region_alu(RA_ADD,esp,region_const((uint32_t)delta));
		s.addr=delta<0 ? s.esp : esp;
		if (!zero_base) s.addr=region_alu(RA_ADD,ss_base,s.addr);
		return s;
	}
	const int16_t esp=region_guest(DRC_REG_ESP), mask=region_segbase(REGION_STACK_MASK);
	const int16_t moved=region_alu(RA_AND,region_alu(RA_ADD,esp,region_const((uint32_t)delta)),mask);
	s.esp=region_alu(RA_OR,region_alu(RA_AND,esp,region_segbase(REGION_STACK_NOTMASK)),moved);
	s.addr=region_alu(RA_ADD,region_segbase(DRC_SEG_SS),delta<0 ? moved : region_alu(RA_AND,esp,mask));
	return s;
}

static void region_push(int16_t v) {
	const RegionStack s=region_stack_move(-4);
	region_store(s.addr,v,4);
	region_put(DRC_REG_ESP,s.esp);
}

static void region_rm_write(const RegionRm &rm,int16_t v) {
	if (rm.addr==REGION_NONE) region_put(decode.modrm.rm,v);
	else region_store(rm.addr,v,4);
}

static bool dyn_fpu_loads_cw(const DynIrOp &op);

// x87 ops once the block has checked CR0 and the exception masks for them,
// see dyn_fpu_pre_instruction, but not those loading the control word.
static bool region_x87_lifts(const DynIrOp &h) {
	return decode.fpu_cr0_checked && decode.fpu_masks_checked && !dyn_fpu_loads_cw(h);
}

// Regions require 32-bit addressing and exclude REP and LOCK.
static bool region_can_lift(bool &partial) {
	const DynIrOp &h=decode.head;
	if (!decode.ir_op) return false;	// liveness unknown: trap flag, or off the page
	if (!h.big_addr || h.rep || h.lock_next) return false;
	if (!dyn_fpu_stack_keeps(h)) return false;
	const Bitu o=h.opcode, mod=h.modrm>>6, which=(h.modrm>>3)&7;
	switch (o) {
		case 0x38: case 0x3a: case 0x3c: return true;
		case 0x80: return which==7;
		case 0x84: case 0x85: case 0xa8: case 0xa9: return true;
		case 0xf6: case 0xf7: return which==0;
		case 0x88: case 0x8a: case 0x8b: case 0xa0: case 0xa2: return true;
		case 0xc6: return which==0;
	}
	if (o>=0xb0 && o<=0xb7) return true;
	if (o>=0xd8 && o<=0xdf) return region_x87_lifts(h);
	if (!h.big_op) return false;
	const bool incdec=(o>=0x40 && o<=0x4f) || (o==0xff && which<=1 && mod==3);
	const bool rotate=(o==0xc1 || o==0xd1) && which<=1 && mod==3;
	if ((incdec && !region_inc_dec_lifts(true)) || (rotate && (decode.flags_live & FLG_ALL))) {
		partial=true;
		return true;
	}
	if (o<0x40 && (o&7)<6) return (o&1) && (((o>>3)!=2 && (o>>3)!=3) || region_adc_lifts((o&7)==1 && mod!=3));
	switch (o) {
		case 0x81: case 0x83: return (which!=2 && which!=3) || region_adc_lifts(mod!=3);
		case 0x89: case 0x90: case 0xa1: case 0xa3: return true;
		case 0x68: case 0x6a: return true;
		case 0x8d: return mod!=3;
		case 0xc7: return which==0;
		case 0xc1: case 0xd1:
			return mod==3 && (which==4 || which==5 || which==7 ||
			                  (which<=1 && !(decode.flags_live & FLG_ALL)));
		case 0x0fa4: case 0x0fac: return mod==3 && !(decode.flags_live & FLG_ALL);	// shld, shrd
		case 0x0fb6: case 0x0fb7: case 0x0fbe: case 0x0fbf: return true;
		case 0xff: return which<=1 && region_inc_dec_lifts(mod==3);
	}
	if (o>=0xb8 && o<=0xbf) return true;
	if (o>=0x50 && o<=0x5f) return true;	// push, pop
	if (o>=0x40 && o<=0x4f) return region_inc_dec_lifts(true);
	return false;
}

static void region_begin_insn(void) {
	if (region.insns==REGION_MAX_INSNS) IllegalOptionDynrec("region_begin_insn");
	region.insn[region.insns].op_start=decode.op_start;
	region.insn[region.insns].cycles=decode.cycles;
	region.insns++;
}

static int16_t region_x87_step(RegionX87 op,int16_t a=REGION_NONE,int16_t b=REGION_NONE,uint32_t imm=0) {
	region.x87++;
	const int16_t n=region_add(RK_X87,a,b,imm);
	region.node[n].op=op;
	region.node[n].g=(uint8_t)(decode.head.opcode-0xd8);
	region.node[n].scale=(uint8_t)decode.modrm.reg;
	return n;
}

// The x87 instruction in decode.head as steps on the stack of host registers
// dyn_fpu_stack.h keeps, its memory operand through the region's accesses.
static void region_x87(void) {
	const Bitu esc=decode.head.opcode-0xd8, reg=decode.modrm.reg;
	if (decode.modrm.mod==3) {
		if (esc==7) region_put_part(DRC_REG_EAX,region_x87_step(RX_STSW),2,0);	// fnstsw ax
		else region_x87_step(RX_REG,REGION_NONE,REGION_NONE,decode.modrm.rm);
		return;
	}
	const FpuMemType type=dyn_fpu_mem_type(esc);
	const Bitu size=dyn_fpu_mem_size(type);
	// A single goes straight between memory and the adjacent x87 step.
	const RegionMemory transfer=type==FPU_MEM_F32 ? RM_SINGLE : RM_PLAIN;
	const int16_t addr=region_ea();
	const auto high=[&]() { return region_alu(RA_ADD,addr,region_const(4)); };
	if (dyn_fpu_mem_reads(esc,reg)) {
		const int16_t lo=region_load(addr,size==8 ? 4 : size,transfer);
		region_x87_step(RX_IN,lo,size==8 ? region_load(high(),4) : REGION_NONE);
		return;
	}
	region_store(addr,region_x87_step(RX_OUT),size==8 ? 4 : size,transfer);
	if (size==8) region_store(high(),region_x87_step(RX_OUT,REGION_NONE,REGION_NONE,1),4);
	if (reg==3) region_x87_step(RX_POP);
}

// A partial update needs the incoming lazy flags. Start a region so
// its helper, if still needed inline, has no live temporaries to save.
static void region_lift_partial(void) {
	const Bitu o=decode.head.opcode;
	region_begin_insn();
	if (decode.head.has_modrm) dyn_get_modrm();
	const Bitu dst=decode.head.has_modrm ? decode.modrm.rm : o&7;
	const bool rotate=o==0xc1 || o==0xd1;
	const uint8_t count=o==0xc1 ? decode_fetchb()&31 : 1;
	if (!count) return;
	AcquireFlags(FMASK_TEST);
	decode.flags_type=t_UNKNOWN;
	const int16_t a=region_guest(dst);
	const bool right=decode.head.has_modrm ? decode.modrm.reg!=0 : o>=0x48;
	const Bitu type=rotate ? (right ? t_RORd : t_ROLd) : (right ? t_DECd : t_INCd);
	const int16_t result=rotate ? region_add(RK_EXTR,a,a,right ? count : 32-count)
	                            : region_add(RK_ALUI,a,REGION_NONE,1);
	if (!rotate) region.node[result].op=right ? RA_SUB : RA_ADD;
	region_put(dst,result);
	const int16_t record=region_add(RK_FLAGS,REGION_NONE,REGION_NONE,(uint32_t)type);
	region.node[record].c=result;
	region.node[record].op=1; // merge with incoming flags
	if (!rotate) {
		// Read the committed register after any helper clobbers.
		region.flags.res=region_guest(dst);
		region.flags.before=region.flags.behind=record;
		region.flags.type=type;
		region.flags.after=region.insns;
		RecordFlagsType(type);
	}
}

// Lifts the instruction region_can_lift accepted.
static void region_lift(void) {
	region_begin_insn();
	const Bitu o=decode.head.opcode;
	if (decode.head.has_modrm) dyn_get_modrm();
	if (o>=0xd8 && o<=0xdf) {
		region_x87();
		return;
	}
	const Bitu reg=decode.modrm.reg;
	if (o==0x38 || o==0x3a || o==0x3c || o==0x80) {
		const int16_t a=o==0x3c ? region_reg_operand(DRC_REG_EAX,1) : region_rm(1).value;
		const int16_t b=o==0x3c || o==0x80 ? region_imm(1) : region_reg_operand(reg,1);
		region_flags_op(RA_SUB,t_CMPb,o==0x3a ? b : a,o==0x3a ? a : b);
		return;
	}
	if (o<0x40) {
		const Bitu which=o>>3;
		switch (o&7) {
			case 1: {	// op r/m32,r32
				const RegionRm rm=region_rm();
				region_alu_insn(which,rm.value,region_guest(reg),[&](int16_t v) { region_rm_write(rm,v); });
				return;
			}
			case 3: {	// op r32,r/m32
				const int16_t a=region_guest(reg);
				region_alu_insn(which,a,region_rm().value,[&](int16_t v) { region_put(reg,v); });
				return;
			}
			default:	// op eax,imm32
				region_alu_insn(which,region_guest(DRC_REG_EAX),region_imm(4),
				                [](int16_t v) { region_put(DRC_REG_EAX,v); });
				return;
		}
	}
	if (o>=0x40 && o<=0x4f) {
		region_put(o&7,region_inc_dec(region_guest(o&7),o>=0x48));
		return;
	}
	if (o>=0xb8 && o<=0xbf) {
		region_put(o&7,region_imm(4));
		return;
	}
	if (o>=0xb0 && o<=0xb7) {
		region_put_byte(o&7,region_imm(1));
		return;
	}
	if (o>=0x50 && o<=0x57) {
		region_push(region_guest(o&7));
		return;
	}
	if (o>=0x58 && o<=0x5f) {
		const RegionStack s=region_stack_move(4);
		const int16_t v=region_load(s.addr,4);
		region_put(DRC_REG_ESP,s.esp);
		region_put(o&7,v);	// pop esp keeps the value popped
		return;
	}
	switch (o) {
		case 0x81: case 0x83: {
			const RegionRm rm=region_rm();
			const int16_t imm=region_imm(o==0x81 ? 4 : 1,true);
			region_alu_insn(reg,rm.value,imm,[&](int16_t v) { region_rm_write(rm,v); });
			return;
		}
		case 0x84: case 0x85: case 0xa8: case 0xa9: case 0xf6: case 0xf7: {
			const Bitu size=!(o&1) ? 1 : decode.big_op ? 4 : 2;
			const int16_t a=decode.head.has_modrm ? region_rm(size).value : region_reg_operand(DRC_REG_EAX,size);
			const int16_t b=o==0x84 || o==0x85 ? region_reg_operand(reg,size) : region_imm(size);
			region_flags_op(RA_AND,size==1 ? t_TESTb : size==2 ? t_TESTw : t_TESTd,a,b);
			return;
		}
		case 0x89: {
			if (decode.modrm.mod==3) region_put(decode.modrm.rm,region_guest(reg));
			else {
				const int16_t addr=region_ea();
				region_store(addr,region_guest(reg),4);
			}
			return;
		}
		case 0x8b:
			if (decode.big_op) region_put(reg,region_rm().value);
			else region_put_part(reg,region_rm(2).value,2,0);
			return;
		case 0x68:
			region_push(region_imm(4));
			return;
		case 0xff: {
			const RegionRm rm=region_rm();
			region_rm_write(rm,region_inc_dec(rm.value,reg==1));
			return;
		}
		case 0x6a:
			region_push(region_imm(1,true));
			return;
		case 0x88:
			if (decode.modrm.mod==3) region_put_byte(decode.modrm.rm,region_byte_reg(reg));
			else {
				const int16_t addr=region_ea();
				region_store(addr,region_byte_reg(reg),1);
			}
			return;
		case 0x8a:
			region_put_byte(reg,decode.modrm.mod==3 ? region_byte_reg(decode.modrm.rm) : region_load(region_ea(),1));
			return;
		case 0xc6:
			if (decode.modrm.mod==3) region_put_byte(decode.modrm.rm,region_imm(1));
			else {
				const int16_t addr=region_ea();
				region_store(addr,region_imm(1),1);
			}
			return;
		case 0xa0:
			region_put_byte(0,region_load(region_moffs(),1));
			return;
		case 0xa1:
			region_put(DRC_REG_EAX,region_load(region_moffs(),4));
			return;
		case 0xa2: {
			const int16_t addr=region_moffs();
			region_store(addr,region_guest(DRC_REG_EAX),1);
			return;
		}
		case 0xa3: {
			const int16_t addr=region_moffs();
			region_store(addr,region_guest(DRC_REG_EAX),4);
			return;
		}
		case 0x8d:
			region_put(reg,region_ea(false));
			return;
		case 0x90:
			return;
		case 0xc7: {
			if (decode.modrm.mod==3) region_put(decode.modrm.rm,region_imm(4));
			else {
				const int16_t addr=region_ea();
				region_store(addr,region_imm(4),4);
			}
			return;
		}
		case 0xc1: case 0xd1: {	// rol, ror, shl, shr, sar r32,imm8 or 1
			const uint8_t count=o==0xd1 ? 1 : decode_fetchb()&0x1f;
			if (!count) return;
			InvalidateFlags();
			const int16_t r=region_guest(decode.modrm.rm);
			int16_t n;
			if (reg<=1) {
				n=region_add(RK_EXTR,r,r,reg ? count : 32-count);
				region.flags.after=0;
			} else {
				const Bitu type=reg==4 ? t_SHLd : reg==5 ? t_SHRd : t_SARd;
				const int16_t b=(decode.flags_live & FLG_ALL) ? region_const(count) : REGION_NONE;
				const int16_t before=b==REGION_NONE ? REGION_NONE : region_add(RK_FLAGS,r,b,(uint32_t)type);
				n=region_add(RK_SHIFTI,r,REGION_NONE,count);
				region.node[n].op=reg==4 ? RS_SHL : reg==5 ? RS_SHR : RS_SAR;
				region_finish_flags(type,before,r,b,n);
			}
			region_put(decode.modrm.rm,n);
			return;
		}
		case 0x0fa4: case 0x0fac: {	// shld, shrd r32,r32,imm8 with dead flags
			const uint8_t count=decode_fetchb()&0x1f;
			if (!count) return;
			InvalidateFlags();
			const int16_t dst=region_guest(decode.modrm.rm), src=region_guest(reg);
			region_put(decode.modrm.rm,o==0x0fa4 ? region_add(RK_EXTR,dst,src,32-count)
			                                     : region_add(RK_EXTR,src,dst,count));
			return;
		}
		case 0x0fb6: case 0x0fb7: case 0x0fbe: case 0x0fbf: {
			const Bitu size=(o&1) ? 2 : 1;
			region_put(reg,region_rm(size,o>=0x0fbe).value);
			return;
		}
	}
	IllegalOptionDynrec("region_lift");
}

static void region_emit(void);
static Bitu region_size_bound(void);
static bool region_tail_full(void);

#if C_DEBUG
static Bitu region_bytes=0;
#endif

// Emits the open region, if any, and starts a new one.
static void region_flush(void) {
	if (region.nodes) {
#if C_DEBUG
		const auto start=cache.pos;
#endif
		region_emit();
#if C_DEBUG
		region_bytes+=cache.pos-start;
#endif
	}
	decode.stack_checked=false;
	region.nodes=0;
	region.inputs=0;
	region.insns=0;
	region.accesses=0;
	region.x87=0;
	region.mmx=false;
	region.code_ptrs=0;
	region.flags.after=0;
}

// How a jcc of btype right after the region's last instruction reads its
// flags from a host compare: of its operands (sub, cmp), or of its result
// with 0 (logic ops; add for ZF and SF only).
enum RegionCompare { RC_NONE, RC_OPERANDS, RC_RESULT };

static RegionCompare region_branch_compare(BranchTypes btype) {
	if (!region.flags.after || btype==BR_P || btype==BR_NP) return RC_NONE;
	if (region.flags.after!=region.insns) {
		// The decoder forwards the producer across flag-neutral instructions.
		if (decode.flags_type!=region.flags.type || decode.flags_op_start!=decode.prev_op_start) return RC_NONE;
		if (btype!=BR_Z && btype!=BR_NZ) return RC_NONE;
		return RC_RESULT;
	}
	switch (region.flags.type) {
		// Zero-extended operands preserve equality and unsigned order.
		// Signed conditions must use the guest operand width.
		case t_CMPb:
			return btype>=BR_B && btype<=BR_NBE ? RC_OPERANDS : RC_NONE;
		case t_TESTb: case t_TESTw:
			return btype==BR_Z || btype==BR_NZ ? RC_RESULT : RC_NONE;
		case t_SUBd: case t_CMPd:
			return RC_OPERANDS;
		case t_ANDd: case t_ORd: case t_XORd: case t_TESTd:
			return RC_RESULT;
		case t_INCd: case t_DECd: case t_ADDd:
			return btype==BR_Z || btype==BR_NZ || btype==BR_S || btype==BR_NS ? RC_RESULT : RC_NONE;
		default:
			return RC_NONE;
	}
}

static bool region_is_jcc(const DynIrOp &h) {
	return (h.opcode>=0x70 && h.opcode<=0x7f) || (h.opcode>=0x0f80 && h.opcode<=0x0f8f);
}

static uint32_t region_host_cond(BranchTypes btype);

// Whether code at page offset off may read the flags.
static bool region_flags_read_at(Bitu off) {
	return (ir_flags_live_in(off) & FLG_ALL)!=0;
}

// On a direct backedge, the preceding CMP can be reconstructed at a
// memory exit until either operand changes. Stop at a full flag write.
static Bitu region_loop_cmp_end(void) {
	if (!region.self || region.mmx || region.flags.type!=t_CMPd ||
	    region.flags.after!=region.insns) return 0;
	const auto &a=region.node[region.flags.a], &b=region.node[region.flags.b];
	if (a.kind!=RK_GUEST || b.kind!=RK_GUEST) return 0;
	bool changed=false;
	for (Bitu i=0;i<region.nodes;i++) {
		const auto &n=region.node[i];
		if (n.kind==RK_PUT && (n.g==a.g || n.g==b.g)) changed=true;
		if (changed && (n.kind==RK_LOAD || n.kind==RK_STORE)) return 0;
		if (n.kind==RK_GUARD || n.kind==RK_X87) return 0;
		if (n.kind==RK_FLAGS)
			return n.op || n.imm==t_INCd || n.imm==t_DECd ? 0 : i;
	}
	return 0;
}

// Emits the open region, and when it ends in a compare the jcc of btype can
// branch on, the cycles and that branch too, returning it in site.
static bool region_branch(BranchTypes btype,DRC_PTR_SIZE_IM &site,bool self) {
	const RegionCompare how=region_branch_compare(btype);
	if (how==RC_NONE) {
		region_flush();
		return false;
	}
	// the flags record moves behind the branch when only the fall-through may read it
	const DynIrOp* jcc=decode.ir_op;
	// A partial update also publishes the previous instruction's carry.
	region.self=self && cpu.code.big && decode.big_op && region.insn[0].op_start==decode.code_start;
	const bool reads=region.flags.after!=region.insns || region.flags.type==t_INCd || region.flags.type==t_DECd ||
	                 !jcc || jcc->target==IR_OFF_PAGE || region_flags_read_at((Bitu)jcc->target);
	region.loop_cmp_end=reads ? region_loop_cmp_end() : 0;
	const bool taken_reads=reads && !region.loop_cmp_end;
	RegionNode record=region.node[region.flags.before];
	if (!taken_reads) {
		record.c=region.node[region.flags.behind].c;
		region.node[region.flags.before].kind=region.node[region.flags.behind].kind=RK_NOP;
	}
	const uint32_t cond=region_host_cond(btype);
	if (how==RC_OPERANDS) region_add(RK_BRANCH,region.flags.a,region.flags.b,cond);
	else region_add(RK_BRANCH,region.flags.res,REGION_NONE,cond);
	// Even a successor that overwrites the flags can take an interrupt
	// before its first instruction. Keep the operands live to that exit.
	region.exit_flags=taken_reads ? 0 : region.nodes;
	region.fallthrough_flags=!taken_reads && (self || region_flags_read_at(jcc->off+jcc->len));
	if (!taken_reads) region.node[region.nodes++]=record;
	region_flush();
	region.self=false;
	site=region.branch_site;
	return true;
}

static bool region_has_room(void) {
	return region.nodes+16<=REGION_MAX_NODES && region.insns<REGION_MAX_INSNS && !region_tail_full();
}

// Writes the x87 stack back to memory where the region has reached.
static void region_fpu_flush(void) {
	if (region.nodes) region_x87_step(RX_FLUSH);
	else dyn_fpu_stack_flush();
}

// Whether a near call or ret in decode.head can end the region, see
// region_call_near.
static bool region_takes_call(void) {
	const DynIrOp &h=decode.head;
	return (h.opcode==0xe8 || h.opcode==0xc2 || h.opcode==0xc3) && h.big_op && cpu.code.big && region_has_room();
}

static void dyn_trace_call(uint32_t end,uint32_t imm);

// Emits the open region ending in a near call to eip end+imm, end being the
// offset of the next instruction, or else emits it as it is and returns false.
static bool region_call_near(uint32_t end,uint32_t imm) {
	if (!region_takes_call()) {
		region_flush();
		return false;
	}
	dyn_trace_call(end,imm);
	region_begin_insn();
	const int16_t eip=region_segbase(REGION_EIP);
	region_push(region_alu(RA_ADD,eip,region_const(end)));
	region_setvar(REGION_EIP,region_alu(RA_ADD,eip,region_const(end+imm)));
	region_flush();
	return true;
}

// The same for a near ret that frees bytes of arguments.
static bool region_ret_near(Bitu bytes) {
	if (!region_takes_call()) {
		region_flush();
		return false;
	}
	region_begin_insn();
	const RegionStack s=region_stack_move((int32_t)(4+bytes));
	const int16_t to=region_load(s.addr,4);
	region_put(DRC_REG_ESP,s.esp);
	region_setvar(REGION_EIP,to);
	region_flush();
	return true;
}

static void dyn_check_coprocessor(bool mmx);

// Start a region at MOVQ. Entering MMX aliases the entire x87 stack,
// and a later x87 instruction must reload it with TOP reset.
static bool region_take_movq(const DynIrOp &h) {
	if (!decode.ir_op || h.modrm>=0xc0) return false;
	if (!region.mmx || region.insns!=region.accesses || !region_has_room()) {
		region_flush();
		dyn_fpu_stack_flush();
		dyn_fpu_stack_unchecked();
		dyn_check_coprocessor(true);
		region.mmx=true;
	}
	region_begin_insn();
	dyn_get_modrm();
	const int16_t addr=region_ea();
	const int16_t i=region_add(h.opcode==0x0f6f ? RK_LOAD : RK_STORE,addr);
	region.node[i].size=8;
	region.node[i].op=RM_MMX;
	region.node[i].g=decode.modrm.reg;
	region.accesses++;
	return true;
}

// Lifts the instruction in decode.head into the open region, or else emits
// the region so the instruction's template code can follow it.
static bool region_take(void) {
	const DynIrOp &h=decode.head;
	if (h.opcode==0x0f6f || h.opcode==0x0f7f) {
		if (region_take_movq(h)) return true;
	}
	if (region_is_jcc(h) && region.nodes+2<REGION_MAX_NODES &&
	    region_branch_compare((BranchTypes)(h.opcode&0xf))!=RC_NONE) return false;	// see region_branch
	// A register-only tail may branch back without re-entering MMX.
	// Keep other memory operands and x87 operations in their own region.
	if (region.mmx) {
		const Bitu o=h.opcode;
		const bool reg=h.has_modrm ? h.modrm>=0xc0 && (o<0xd8 || o>0xdf)
		                           : o<0x50 || (o>=0xb0 && o<=0xbf);
		if (!reg) region_flush();
	}
	if (region_takes_call()) return false;
	bool partial=false;
	if (!region_has_room() || !region_can_lift(partial)) {
		region_flush();
		return false;
	}
	if (partial) {
		region_flush();
		region_lift_partial();
	} else region_lift();
	return true;
}

#include "dyn_region_armv8.h"
#include "dyn_call_trace_armv8.h"

#else

static void region_flush(void) {}
static void region_fpu_flush(void) { dyn_fpu_stack_flush(); }
static void region_emit_stubs(void) {}
static bool region_branch(BranchTypes,DRC_PTR_SIZE_IM &,bool) { return false; }
static void region_loop_backedge(void) {}
static bool region_call_near(uint32_t,uint32_t) { return false; }
static bool region_ret_near(Bitu) { return false; }
static bool region_take(void) { return false; }
static Bitu region_size_bound(void) { return 0; }

#endif
