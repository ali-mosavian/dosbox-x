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

// The x87 stack of a block translated for every exception masked lives in
// host registers. Each op works on the registers of the slots it names, known
// when translating, with TOP in memory left as it was at block entry. Memory
// catches up where the block can be left: before an instruction that is not
// translated here or may leave other than through the block's exception
// checks, and in the out-of-line code those checks branch to.

#ifdef DRC_FPU_HOST_DOUBLES

static void dyn_fpu_stack_reset(void) {
	DynFpuStack &f=decode.fpu_stack;
	f.top=0;
	f.loaded=f.written=f.freed=0;
	for (uint8_t s=0;s<8;s++) f.reg[s]=(uint8_t)(fpu_stack_d+s);
}

static void dyn_fpu_stack_writeback(const DynFpuStack &f) {
	if (f.written || f.freed || f.top) gen_fpu_writeback(f.reg,f.written,f.freed,f.top,f.mem_top);
}

static Bitu dyn_fpu_stack_writeback_size(const DynFpuStack &f) {
	return gen_fpu_writeback_size(f.written,f.freed,f.top);
}

static void dyn_fpu_stack_flush(void) {
	DynFpuStack &f=decode.fpu_stack;
	dyn_fpu_stack_writeback(f);
	if (f.mem_top>=0) f.mem_top=(int8_t)((f.mem_top+f.top)&7);
	dyn_fpu_stack_reset();
}

// Blocks, by the physical address they start at, retranslated because the
// x87 state they assumed did not hold: physical address + 1, a collision
// forgetting the older.
static uint32_t dyn_fpu_varies[1024];

static uint32_t &dyn_fpu_varies_at(uint32_t phys) {
	return dyn_fpu_varies[(phys^(phys>>10))&1023];
}

static uint32_t dyn_fpu_block_phys(const CodePageHandlerDynRec *page,Bitu index) {
	return (uint32_t)((page->GetPhysPage()<<12)|index);
}

// Translations of the block from now on assume nothing of the x87 state at
// its entry: it varies.
static void dyn_fpu_stack_varies(const CacheBlockDynRec &block) {
	const uint32_t phys=dyn_fpu_block_phys(block.page.handler,block.page.start);
	dyn_fpu_varies_at(phys)=phys+1;
}

static void dyn_fpu_stack_forget_varies(void) {
	std::fill(std::begin(dyn_fpu_varies),std::end(dyn_fpu_varies),0);
}

// Whether the block starting at index of page may assume the x87 state.
static bool dyn_fpu_stack_may_assume(const CodePageHandlerDynRec *page,Bitu index) {
	const uint32_t phys=dyn_fpu_block_phys(page,index);
	return dyn_fpu_varies_at(phys)!=phys+1;
}

// FC_OP1 = nonzero unless the exception masks are all set and TOP and the
// rounding control are as they are while translating, at block entry, which
// the code after is then translated for. False, emitting nothing, where the
// block has loaded the control word, may not keep the stack or may not
// assume its state.
static bool dyn_fpu_stack_state_differs(void) {
	if (!decode.fpu_masked || decode.fpu_masks_loaded || !decode.fpu_state_assumed) return false;
	gen_fpu_state_differs(FC_OP1,TOP,fpu.cw.RC);
	decode.fpu_stack.mem_top=(int8_t)TOP;
	decode.fpu_stack.rc=(int8_t)fpu.cw.RC;
	return true;
}

// C code may change what the block's check found.
static void dyn_fpu_stack_unchecked(void) {
	decode.fpu_stack.mem_top=-1;
	decode.fpu_stack.rc=-1;
}

static Bitu dyn_fpu_slot(Bitu i) {
	return (decode.fpu_stack.top+i)&7;
}

// The d-register of ST(i), loaded.
static uint32_t dyn_fpu_st(Bitu i) {
	DynFpuStack &f=decode.fpu_stack;
	const Bitu s=dyn_fpu_slot(i);
	if (!((f.loaded>>s)&1)) {
		gen_fpu_load_slot(f.reg[s],s,f.mem_top);
		f.loaded|=(uint8_t)(1<<s);
	}
	return f.reg[s];
}

// The d-register of ST(i), which the caller writes.
static uint32_t dyn_fpu_set(Bitu i) {
	DynFpuStack &f=decode.fpu_stack;
	const uint8_t bit=(uint8_t)(1<<dyn_fpu_slot(i));
	f.loaded|=bit;
	f.written|=bit;
	f.freed&=(uint8_t)~bit;
	return f.reg[dyn_fpu_slot(i)];
}

// The d-register of the new ST(0), which the caller writes.
static uint32_t dyn_fpu_push(void) {
	decode.fpu_stack.top=(uint8_t)((decode.fpu_stack.top-1)&7);
	return dyn_fpu_set(0);
}

static void dyn_fpu_popst(void) {
	DynFpuStack &f=decode.fpu_stack;
	const uint8_t bit=(uint8_t)(1<<dyn_fpu_slot(0));
	f.loaded&=(uint8_t)~bit;
	f.written&=(uint8_t)~bit;
	f.freed|=bit;
	f.top=(uint8_t)((f.top+1)&7);
}

static void dyn_fpu_xchg(Bitu i) {
	DynFpuStack &f=decode.fpu_stack;
	dyn_fpu_st(0);
	dyn_fpu_st(i);
	const Bitu a=dyn_fpu_slot(0), b=dyn_fpu_slot(i);
	std::swap(f.reg[a],f.reg[b]);
	f.written|=(uint8_t)((1<<a)|(1<<b));
}

// ST(dst) = ST(0)
static void dyn_fpu_copy_st0(Bitu dst) {
	if (!dst) return;
	const uint32_t from=dyn_fpu_st(0);
	gen_fpu_mov(dyn_fpu_set(dst),from);
}

static void dyn_fpu_compare(Bitu i) {
	const uint32_t a=dyn_fpu_st(0);
	gen_fpu_compare(a,dyn_fpu_st(i));
}

// ST(dst) = ST(dst) op ST(src)
static void dyn_fpu_arith_st(FpuArith op,Bitu dst,Bitu src) {
	const uint32_t a=dyn_fpu_st(dst), b=dyn_fpu_st(src);
	gen_fpu_arith(op,a,b);
	dyn_fpu_set(dst);
}

// Arithmetic of groups 0-7 as ST(0) = ST(0) op x, and as ST(i) = ST(i) op ST(0).
static const FpuArith dyn_fpu_st0_op[8]={FPU_ARITH_ADD,FPU_ARITH_MUL,FPU_ARITH_ADD,FPU_ARITH_ADD,
                                         FPU_ARITH_SUB,FPU_ARITH_SUBR,FPU_ARITH_DIV,FPU_ARITH_DIVR};
static const FpuArith dyn_fpu_sti_op[8]={FPU_ARITH_ADD,FPU_ARITH_MUL,FPU_ARITH_ADD,FPU_ARITH_ADD,
                                         FPU_ARITH_SUBR,FPU_ARITH_SUB,FPU_ARITH_DIVR,FPU_ARITH_DIV};

// The memory operand type of escape esc's loads and stores (1, 3, 5, 7) or
// arithmetic (0, 2, 4, 6).
static FpuMemType dyn_fpu_mem_type(Bitu esc) {
	switch (esc) {
		case 0: case 1: return FPU_MEM_F32;
		case 4: case 5: return FPU_MEM_F64;
		case 2: case 3: return FPU_MEM_I32;
		default: return FPU_MEM_I16;
	}
}

static Bitu dyn_fpu_mem_size(FpuMemType type) {
	return type==FPU_MEM_F64 ? 8 : type==FPU_MEM_I16 ? 2 : 4;
}

// Whether the x87 instruction op is translated here.
static bool dyn_fpu_stack_handles(const DynIrOp &op) {
	if (op.opcode<0xd8 || op.opcode>0xdf) return false;
	const Bitu esc=op.opcode-0xd8, reg=(op.modrm>>3)&7, rm=op.modrm&7;
	if (op.modrm<0xc0) {
		if (!(esc&1)) return true;                                  // arithmetic and compares
		if (esc==1 && reg==5) return true;                          // fldcw
		return reg==0 || reg==2 || reg==3;                          // fld, fst, fstp; fild, fist, fistp
	}
	switch (esc) {
		case 0: case 4: return true;
		case 6: return reg!=3 || rm==1;                             // fcompp
		case 1:
			switch (reg) {
				case 0: case 1: case 3: return true;                // fld, fxch, fstp
				case 2: return rm==0;                               // fnop
				case 4: return rm<=1;                               // fchs, fabs
				case 5: return rm==0 || rm==6;                      // fld1, fldz
			}
			return false;
		case 5: return reg==2 || reg==3;                            // fst, fstp
		case 7: return reg==4 && rm==0;                             // fnstsw ax
	}
	return false;
}

// Whether escape esc's memory form reg reads its operand: arithmetic,
// compares and loads.
static bool dyn_fpu_mem_reads(Bitu esc,Bitu reg) {
	return !(esc&1) || reg==0;
}

// The memory form of escape esc that dyn_fpu_mem_reads, with its operand raw
// in src (all 64 bits of it for F64).
static void dyn_fpu_stack_in(Bitu esc,Bitu reg,HostReg src) {
	const FpuMemType type=dyn_fpu_mem_type(esc);
	if (esc&1) {
		gen_fpu_from_raw(type,dyn_fpu_push(),src);
		return;
	}
	gen_fpu_from_raw(type,fpu_d1,src);
	if (reg==2 || reg==3) {
		gen_fpu_compare(dyn_fpu_st(0),fpu_d1);
		if (reg==3) dyn_fpu_popst();
		return;
	}
	gen_fpu_arith(dyn_fpu_st0_op[reg],dyn_fpu_st(0),fpu_d1);
	dyn_fpu_set(0);
}

// dst = what the store form of escape esc writes of ST(0): its dword, word or
// float, or the low or high dword of its double.
static void dyn_fpu_stack_out(Bitu esc,HostReg dst,bool high) {
	const FpuMemType type=dyn_fpu_mem_type(esc);
	const uint32_t st0=dyn_fpu_st(0);
	if (type==FPU_MEM_I16 || type==FPU_MEM_I32) gen_fpu_to_int(dst,st0,type==FPU_MEM_I32,decode.fpu_stack.rc);
	else gen_fpu_to_raw(type,dst,st0,high);
}

static void dyn_fpu_stack_mem(Bitu esc,Bitu reg) {
	const FpuMemType type=dyn_fpu_mem_type(esc);
	const Bitu size=dyn_fpu_mem_size(type);
	if (dyn_fpu_mem_reads(esc,reg)) {
		dyn_fpu_read(size);
		if (size==8) gen_fpu_raw64(FC_OP1,FC_OP1,FC_OP2);
		dyn_fpu_stack_in(esc,reg,FC_OP1);
		return;
	}
	if (reg==5) {  // fldcw
		dyn_fill_ea(FC_ADDR);
		dyn_read_word(FC_ADDR,FC_OP1,false);
		gen_mov_word_from_reg(FC_OP1,&fpu.cw.reg,false);
		return;
	}
	dyn_fill_ea(FC_ADDR);
	if (size==8) gen_protect_addr_reg();
	dyn_fpu_stack_out(esc,FC_OP2,false);
	dyn_write_word(FC_ADDR,FC_OP2,size==4 || size==8);
	if (size==8) {
		gen_restore_addr_reg();
		gen_add_imm(FC_ADDR,4);
		dyn_fpu_stack_out(esc,FC_OP2,true);
		dyn_write_word(FC_ADDR,FC_OP2,true);
	}
	if (reg==3) dyn_fpu_popst();
}

static void dyn_fpu_stack_reg(Bitu esc,Bitu reg,Bitu rm) {
	switch (esc) {
		case 0:
			if (reg==2 || reg==3) {
				dyn_fpu_compare(rm);
				if (reg==3) dyn_fpu_popst();
			} else dyn_fpu_arith_st(dyn_fpu_st0_op[reg],0,rm);
			return;
		case 4: case 6:
			if (esc==6 && reg==3) {  // fcompp
				dyn_fpu_compare(1);
				dyn_fpu_popst();
			} else if (reg==2 || reg==3) dyn_fpu_compare(rm);
			else dyn_fpu_arith_st(dyn_fpu_sti_op[reg],rm,0);
			if (esc==6 || reg==3) dyn_fpu_popst();
			return;
		case 1:
			switch (reg) {
				case 0: {
					const uint32_t from=dyn_fpu_st(rm);
					gen_fpu_mov(dyn_fpu_push(),from);
					return;
				}
				case 1: dyn_fpu_xchg(rm); return;
				case 2: return;
				case 3:
					dyn_fpu_copy_st0(rm);
					dyn_fpu_popst();
					return;
				case 4: {
					const uint32_t d=dyn_fpu_st(0);
					if (rm==0) gen_fpu_neg(d);
					else gen_fpu_abs(d);
					dyn_fpu_set(0);
					return;
				}
				default:
					gen_fpu_const(dyn_fpu_push(),rm==0);
					return;
			}
		case 5:
			dyn_fpu_copy_st0(rm);
			if (reg==3) dyn_fpu_popst();
			return;
		default:  // fnstsw ax
			gen_fpu_status(FC_RETOP,decode.fpu_stack.top,decode.fpu_stack.mem_top);
			MOV_REG_WORD16_FROM_HOST_REG(FC_RETOP,DRC_REG_EAX);
			return;
	}
}

// Translates the x87 instruction at op_start, which dyn_fpu_stack_handles.
static void dyn_fpu_stack_translate(void) {
	DYN_CALLS_NO_REG_WRITES;
	dyn_get_modrm();
	const Bitu esc=decode.head.opcode-0xd8;
	if (decode.modrm.mod<3) dyn_fpu_stack_mem(esc,decode.modrm.reg);
	else dyn_fpu_stack_reg(esc,decode.modrm.reg,decode.modrm.rm);
}

#else

static void dyn_fpu_stack_reset(void) {}
static bool dyn_fpu_stack_state_differs(void) { return false; }
static void dyn_fpu_stack_varies(const CacheBlockDynRec &) {}
static void dyn_fpu_stack_forget_varies(void) {}
static bool dyn_fpu_stack_may_assume(const CodePageHandlerDynRec *,Bitu) { return false; }
static void dyn_fpu_stack_unchecked(void) {}
static Bitu dyn_fpu_stack_writeback_size(const DynFpuStack &) { return 0; }
static void dyn_fpu_stack_writeback(const DynFpuStack &) {}
static void dyn_fpu_stack_flush(void) {}
static bool dyn_fpu_stack_handles(const DynIrOp &) { return false; }
static void dyn_fpu_stack_translate(void) {}

#endif

// Whether the instruction op leaves the x87 stack of a block in host
// registers: it is translated here, or it runs in generated code and leaves
// the block only through its exception checks, calling no C code that reads
// the x87 state.
static bool dyn_fpu_stack_keeps(const DynIrOp &op) {
	const Bitu o=op.opcode, reg=(op.modrm>>3)&7;
	if (o>=0xd8 && o<=0xdf) return decode.fpu_masked && dyn_fpu_stack_handles(op);
	if (o<0x40) return (o&7)<6;
	if (o<0x60 || (o>=0x80 && o<=0x8b) || o==0x8d || (o>=0x8f && o<=0x99) || (o>=0xa0 && o<=0xa3) ||
	    (o>=0xb0 && o<=0xbf)) return true;
	switch (o) {
		case 0x69: case 0x6b: case 0xa8: case 0xa9: case 0xc0: case 0xc1: case 0xc6: case 0xc7:
		case 0xd0: case 0xd1: case 0xd2: case 0xd3: case 0xf6: case 0xf7:
		case 0x0fb6: case 0x0fb7: case 0x0fbe: case 0x0fbf: case 0x0faf: case 0x0fa4: case 0x0fac:
			return true;
		case 0xfe: case 0xff: return reg<=1;   // inc, dec
	}
	return false;
}
