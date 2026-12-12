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

/* NTS: When generating code, do NOT use &TOP (address of TOP) because TOP is
 *      a 3-bit bitfield within the FPU status word. &TOP in reality resolves
 *      to the address of the FPU status word! Instead, use &FPUSW (address of
 *      the status word), shift right 11 bits, add whatever offset you need,
 *      and AND by 7 to produce the correct index. If you use &TOP directly
 *      you are in reality calling src/fpu.cpp code with the entire FPU status
 *      word as the FPU register index which can cause memory corruption and
 *      unexpected things. */

#include "dosbox.h"
#if C_FPU

#include "cpu/lazyflags.h"
#include "fpu.h"
#include "mem.h"

static void FPU_FDECSTP(){
	TOP = (TOP - 1) & 7;
}

static void FPU_FINCSTP(){
	TOP = (TOP + 1) & 7;
}

static void FPU_FNSTCW(PhysPt addr){
	mem_writew(addr,fpu.cw);
}

static INLINE void dyn_fpu_top() {
	gen_mov_word_to_reg(FC_OP2,(void*)(&FPUSW),true);
	gen_shr_imm(FC_OP2,11); /* stack top is 3-bit value starting at bit 11 */
	gen_add_imm(FC_OP2,decode.modrm.rm);
	gen_and_imm(FC_OP2,7);
	gen_mov_word_to_reg(FC_OP1,(void*)(&FPUSW),true);
	gen_shr_imm(FC_OP1,11); /* stack top is 3-bit value starting at bit 11 */
	gen_and_imm(FC_OP1,7);
}

static INLINE void dyn_fpu_top_swapped() {
	gen_mov_word_to_reg(FC_OP1,(void*)(&FPUSW),true);
	gen_shr_imm(FC_OP1,11); /* stack top is 3-bit value starting at bit 11 */
	gen_add_imm(FC_OP1,decode.modrm.rm);
	gen_and_imm(FC_OP1,7);
	gen_mov_word_to_reg(FC_OP2,(void*)(&FPUSW),true);
	gen_shr_imm(FC_OP2,11); /* stack top is 3-bit value starting at bit 11 */
	gen_and_imm(FC_OP2,7);
}


#ifdef DRC_FPU_HOST_DOUBLES
static bool dyn_fpu_arith_kind(void (*f)(int,int),FpuArith &op) {
	if (f==FPU_FADD) op=FPU_ARITH_ADD;
	else if (f==FPU_FMUL) op=FPU_ARITH_MUL;
	else if (f==FPU_FSUB) op=FPU_ARITH_SUB;
	else if (f==FPU_FSUBR) op=FPU_ARITH_SUBR;
	else if (f==FPU_FDIV) op=FPU_ARITH_DIV;
	else if (f==FPU_FDIVR) op=FPU_ARITH_DIVR;
	else return false;
	return true;
}

static bool dyn_fpu_mem_type(const void* f,FpuMemType &type) {
	if (f==(const void*)FPU_FLD_F32_Value || f==(const void*)FPU_FLD_F32_EA_Value) type=FPU_MEM_F32;
	else if (f==(const void*)FPU_FLD_F64_Value || f==(const void*)FPU_FLD_F64_EA_Value) type=FPU_MEM_F64;
	else if (f==(const void*)FPU_FLD_I16_Value || f==(const void*)FPU_FLD_I16_EA_Value) type=FPU_MEM_I16;
	else if (f==(const void*)FPU_FLD_I32_Value || f==(const void*)FPU_FLD_I32_EA_Value) type=FPU_MEM_I32;
	else return false;
	return true;
}

static bool dyn_fpu_is_ea_value(const void* f) {
	return f==(const void*)FPU_FLD_F32_EA_Value || f==(const void*)FPU_FLD_F64_EA_Value ||
	       f==(const void*)FPU_FLD_I16_EA_Value || f==(const void*)FPU_FLD_I32_EA_Value;
}
#endif

#ifdef DRC_FPU_HOST_DOUBLES
// Runs fast, the host-double code, while every x87 exception is masked, else
// slow, the C helpers that raise them.
template <typename Fast,typename Slow> static void dyn_fpu_guarded(Fast fast,Slow slow) {
	gen_fpu_base();
	cache_addd( LDRH_IMM(temp3, fpu_base, gen_fpu_offset(&fpu.cw.reg)) );
	cache_addd( UBFM(temp3, temp3, 0, 5) );            // and temp3, temp3, #0x3f
	cache_addd( SUB_IMM(temp3, temp3, 0x3f, 0) );
	const DRC_PTR_SIZE_IM unmasked=gen_create_branch_on_nonzero(temp3,true);
	fast();
	const DRC_PTR_SIZE_IM done=gen_create_jump();
	gen_fill_branch(unmasked);
	const bool out_of_line=gen_pinned_out_of_line;
	gen_pinned_out_of_line=true;
	slow();
	gen_pinned_out_of_line=out_of_line;
	gen_fill_jump(done);
}
#endif

// An x87 op on registers FC_OP1 and FC_OP2 (stack indices), in generated
// code when it is arithmetic, FXCH or FST.
static void dyn_fpu_rr(void (*f)(int,int)) {
#ifdef DRC_FPU_HOST_DOUBLES
	FpuArith op;
	const auto slow=[f]{ gen_call_function_RR(f,FC_OP1,FC_OP2); };
	if (dyn_fpu_arith_kind(f,op)) { dyn_fpu_guarded([op]{ gen_fpu_arith(op,FC_OP1,FC_OP2); },slow); return; }
	if (f==FPU_FXCH) { dyn_fpu_guarded([]{ gen_fpu_xchg(FC_OP1,FC_OP2); },slow); return; }
	if (f==FPU_FST) { dyn_fpu_guarded([]{ gen_fpu_fst_reg(FC_OP1,FC_OP2); },slow); return; }
	if (f==FPU_FCOM) { dyn_fpu_guarded([]{ gen_fpu_compare(FC_OP1,FC_OP2); },slow); return; }
#endif
	gen_call_function_RR(f,FC_OP1,FC_OP2);
}

// The arithmetic op of an _EA C helper on ST(FC_OP1) and the operand in
// x87 register 8.
static void dyn_fpu_ea(void (*f)(int)) {
#ifdef DRC_FPU_HOST_DOUBLES
	void (*rr)(int,int)=nullptr;
	if (f==FPU_FADD_EA) rr=FPU_FADD;
	else if (f==FPU_FMUL_EA) rr=FPU_FMUL;
	else if (f==FPU_FSUB_EA) rr=FPU_FSUB;
	else if (f==FPU_FSUBR_EA) rr=FPU_FSUBR;
	else if (f==FPU_FDIV_EA) rr=FPU_FDIV;
	else if (f==FPU_FDIVR_EA) rr=FPU_FDIVR;
	if (rr) {
		gen_mov_dword_to_reg_imm(FC_OP2,8);
		dyn_fpu_rr(rr);
		return;
	}
#endif
	gen_call_function_R(f,FC_OP1);
}

static void dyn_fpu_fcom_ea(void) {
#ifdef DRC_FPU_HOST_DOUBLES
	gen_mov_dword_to_reg_imm(FC_OP2,8);
	dyn_fpu_rr(FPU_FCOM);
#else
	gen_call_function_R(FPU_FCOM_EA,FC_OP1);
#endif
}

static void dyn_fpu_pop(void) {
#ifdef DRC_FPU_HOST_DOUBLES
	dyn_fpu_guarded([]{ gen_fpu_pop(); },[]{ gen_call_function_raw(FPU_FPOP); });
#else
	gen_call_function_raw(FPU_FPOP);
#endif
}

static void dyn_fpu_fld_reg(void) {
#ifdef DRC_FPU_HOST_DOUBLES
	dyn_fpu_guarded([]{ gen_fpu_fld_reg(FC_OP1); },[]{ gen_call_function_R(FPU_FLD,FC_OP1); });
#else
	gen_call_function_R(FPU_FLD,FC_OP1);
#endif
}

// The raw operand in FC_OP1 (and FC_OP2) goes to value(): a push, or x87
// register 8 for an _EA form.
template <typename F> static void dyn_fpu_value(F value,bool two) {
#ifdef DRC_FPU_HOST_DOUBLES
	FpuMemType type;
	if (dyn_fpu_mem_type((const void*)value,type)) {
		const auto slow=[value,two]{
			if (two) gen_call_function_RR(value,FC_OP1,FC_OP2);
			else gen_call_function_R(value,FC_OP1);
		};
		if (!dyn_fpu_is_ea_value((const void*)value)) {
			dyn_fpu_guarded([type]{ gen_fpu_fld_mem(type); },slow);
			return;
		}
		dyn_fpu_guarded([type]{
			gen_fpu_from_raw(type);
			gen_fpu_base();
			gen_mov_dword_to_reg_imm(HOST_x13,8);
			cache_addd( 0x1e604000 + fpu_d0 + (fpu_d1 << 5) );   // fmov d0, d1
			gen_fpu_store(fpu_d0,HOST_x13);
			cache_addd( STRB_IMM(HOST_zr, fpu_base, gen_fpu_offset(&fpu.ea_denormal)) );
		},slow);
		return;
	}
#endif
	if (two) gen_call_function_RR(value,FC_OP1,FC_OP2);
	else gen_call_function_R(value,FC_OP1);
}

// Load an FPU operand of the instruction's memory form through the checked
// inline reads, so a fault leaves the block before the FPU changes.
static void dyn_fpu_load16(void (*value)(uint16_t)) {
	dyn_fill_ea(FC_ADDR);
	dyn_read_word(FC_ADDR,FC_OP1,false);
	dyn_fpu_value(value,false);
}

static void dyn_fpu_load32(void (*value)(uint32_t)) {
	dyn_fill_ea(FC_ADDR);
	dyn_read_word(FC_ADDR,FC_OP1,true);
	dyn_fpu_value(value,false);
}

static uint32_t dyn_fpu_load_low;

static void dyn_fpu_load64(void (*value)(uint32_t,uint32_t)) {
	dyn_fill_ea(FC_ADDR);
	gen_protect_addr_reg();
	dyn_read_word(FC_ADDR,FC_OP1,true);
	gen_mov_word_from_reg(FC_OP1,&dyn_fpu_load_low,true);
	gen_restore_addr_reg();
	gen_add_imm(FC_ADDR,4);
	dyn_read_word(FC_ADDR,FC_OP2,true);
	gen_mov_word_to_reg(FC_OP1,&dyn_fpu_load_low,true);
	dyn_fpu_value(value,true);
}

// Store the result of an FPU store of the instruction's memory form through
// the checked inline writes, unless an unmasked exception suppresses it.
// The C helper value() makes the result; FC_ADDR holds the address.
static void dyn_fpu_store_c(bool (*value)(),Bitu size) {
	gen_protect_addr_reg();
	gen_call_function_raw(value);
	gen_and_imm(FC_RETOP,0xff);
	const DRC_PTR_SIZE_IM skip=gen_create_branch_long_leqzero(FC_RETOP);
	gen_restore_addr_reg();
	gen_mov_word_to_reg(FC_OP2,&FPU_StoreResult,true);
	dyn_write_word(FC_ADDR,FC_OP2,size!=2);
	if (size==8) {
		gen_restore_addr_reg();
		gen_add_imm(FC_ADDR,4);
		gen_mov_word_to_reg(FC_OP2,(uint8_t*)&FPU_StoreResult+4,true);
		dyn_write_word(FC_ADDR,FC_OP2,true);
	}
	gen_fill_branch_long(skip);
}

static void dyn_fpu_store(bool (*value)(),Bitu size) {
	dyn_fill_ea(FC_ADDR);
#ifdef DRC_FPU_HOST_DOUBLES
	if (value==FPU_FST_I32_Value || value==FPU_FST_I16_Value) {
		gen_protect_addr_reg();
		dyn_fpu_guarded([size]{
			gen_fpu_st0_to_int(FC_OP2);
			dyn_write_word(FC_ADDR,FC_OP2,size!=2);
		},[value,size]{ dyn_fpu_store_c(value,size); });
		return;
	}
	if (value==FPU_FST_F32_Value || value==FPU_FST_F64_Value) {
		const FpuMemType type=value==FPU_FST_F32_Value ? FPU_MEM_F32 : FPU_MEM_F64;
		gen_protect_addr_reg();
		dyn_fpu_guarded([type]{
			gen_fpu_st0_to_raw(type,FC_OP2);
			dyn_write_word(FC_ADDR,FC_OP2,true);
			if (type==FPU_MEM_F64) {
				gen_restore_addr_reg();
				gen_add_imm(FC_ADDR,4);
				gen_fpu_st0_to_raw(type,FC_OP2);
				cache_addd( UBFM64(FC_OP2, FC_OP2, 32, 63) );   // lsr x1, x1, #32
				dyn_write_word(FC_ADDR,FC_OP2,true);
			}
		},[value,size]{ dyn_fpu_store_c(value,size); });
		return;
	}
#endif
	dyn_fpu_store_c(value,size);
}

static void dyn_eatree() {
	auto group = decode.modrm.reg; //It is already that, but compilers.
	switch (group){
	case 0x00:		// FADD ST,STi
		dyn_fpu_ea(FPU_FADD_EA);
		break;
	case 0x01:		// FMUL  ST,STi
		dyn_fpu_ea(FPU_FMUL_EA);
		break;
	case 0x02:		// FCOM  STi
		dyn_fpu_fcom_ea();
		break;
	case 0x03:		// FCOMP STi
		dyn_fpu_fcom_ea();
		dyn_fpu_pop();
		break;
	case 0x04:		// FSUB  ST,STi
		dyn_fpu_ea(FPU_FSUB_EA);
		break;	
	case 0x05:		// FSUBR ST,STi
		dyn_fpu_ea(FPU_FSUBR_EA);
		break;
	case 0x06:		// FDIV  ST,STi
		dyn_fpu_ea(FPU_FDIV_EA);
		break;
	case 0x07:		// FDIVR ST,STi
		dyn_fpu_ea(FPU_FDIVR_EA);
		break;
	default:
		break;
	}
}


static void dyn_fpu_esc0(){
	DYN_UNCONDITIONAL_CALLS_NO_REG_WRITES;
	dyn_get_modrm(); 
	if (decode.modrm.mod == 3) { 
		dyn_fpu_top();
		switch (decode.modrm.reg){
		case 0x00:		//FADD ST,STi
			dyn_fpu_rr(FPU_FADD);
			break;
		case 0x01:		// FMUL  ST,STi
			dyn_fpu_rr(FPU_FMUL);
			break;
		case 0x02:		// FCOM  STi
			dyn_fpu_rr(FPU_FCOM);
			break;
		case 0x03:		// FCOMP STi
			dyn_fpu_rr(FPU_FCOM);
			dyn_fpu_pop();
			break;
		case 0x04:		// FSUB  ST,STi
			dyn_fpu_rr(FPU_FSUB);
			break;	
		case 0x05:		// FSUBR ST,STi
			dyn_fpu_rr(FPU_FSUBR);
			break;
		case 0x06:		// FDIV  ST,STi
			dyn_fpu_rr(FPU_FDIV);
			break;
		case 0x07:		// FDIVR ST,STi
			dyn_fpu_rr(FPU_FDIVR);
			break;
		default:
			break;
		}
	} else { 
		dyn_fpu_load32(FPU_FLD_F32_EA_Value); 
		gen_mov_word_to_reg(FC_OP1,(void*)(&FPUSW),true);
		gen_shr_imm(FC_OP1,11); /* stack top is 3-bit value starting at bit 11 */
		gen_and_imm(FC_OP1,7);
		dyn_eatree();
	}
}


static void dyn_fpu_esc1(){
	DYN_UNCONDITIONAL_CALLS_NO_REG_WRITES;
	dyn_get_modrm();
	if (decode.modrm.mod == 3) {
		switch (decode.modrm.reg){
		case 0x00: /* FLD STi */
			gen_mov_word_to_reg(FC_OP1,(void*)(&FPUSW),true);
			gen_shr_imm(FC_OP1,11); /* stack top is 3-bit value starting at bit 11 */
			gen_add_imm(FC_OP1,decode.modrm.rm);
			gen_and_imm(FC_OP1,7);
			dyn_fpu_fld_reg();
			break;
		case 0x01: /* FXCH STi */
			dyn_fpu_top();
			dyn_fpu_rr(FPU_FXCH);
			break;
		case 0x02: /* FNOP */
			gen_call_function_raw(FPU_FNOP);
			break;
		case 0x03: /* FSTP STi */
			dyn_fpu_top();
			dyn_fpu_rr(FPU_FST);
			dyn_fpu_pop();
			break;   
		case 0x04:
			switch(decode.modrm.rm){
			case 0x00:       /* FCHS */
				gen_call_function_raw(FPU_FCHS);
				break;
			case 0x01:       /* FABS */
				gen_call_function_raw(FPU_FABS);
				break;
			case 0x02:       /* UNKNOWN */
			case 0x03:       /* ILLEGAL */
				LOG(LOG_FPU,LOG_WARN)("ESC 1:Unhandled group %X subfunction %X",(unsigned int)decode.modrm.reg,(unsigned int)decode.modrm.rm);
				break;
			case 0x04:       /* FTST */
				gen_call_function_raw(FPU_FTST);
				break;
			case 0x05:       /* FXAM */
				gen_call_function_raw(FPU_FXAM);
				break;
			case 0x06:       /* FTSTP (cyrix)*/
			case 0x07:       /* UNKNOWN */
				LOG(LOG_FPU,LOG_WARN)("ESC 1:Unhandled group %X subfunction %X",(unsigned int)decode.modrm.reg,(unsigned int)decode.modrm.rm);
				break;
			}
			break;
		case 0x05:
			switch(decode.modrm.rm){	
			case 0x00:       /* FLD1 */
				gen_call_function_raw(FPU_FLD1);
				break;
			case 0x01:       /* FLDL2T */
				gen_call_function_raw(FPU_FLDL2T);
				break;
			case 0x02:       /* FLDL2E */
				gen_call_function_raw(FPU_FLDL2E);
				break;
			case 0x03:       /* FLDPI */
				gen_call_function_raw(FPU_FLDPI);
				break;
			case 0x04:       /* FLDLG2 */
				gen_call_function_raw(FPU_FLDLG2);
				break;
			case 0x05:       /* FLDLN2 */
				gen_call_function_raw(FPU_FLDLN2);
				break;
			case 0x06:       /* FLDZ*/
				gen_call_function_raw(FPU_FLDZ);
				break;
			case 0x07:       /* ILLEGAL */
				LOG(LOG_FPU,LOG_WARN)("ESC 1:Unhandled group %X subfunction %X",(unsigned int)decode.modrm.reg,(unsigned int)decode.modrm.rm);
				break;
			}
			break;
		case 0x06:
			switch(decode.modrm.rm){
			case 0x00:	/* F2XM1 */
				gen_call_function_raw(FPU_F2XM1);
				break;
			case 0x01:	/* FYL2X */
				gen_call_function_raw(FPU_FYL2X);
				break;
			case 0x02:	/* FPTAN  */
				gen_call_function_raw(FPU_FPTAN);
				break;
			case 0x03:	/* FPATAN */
				gen_call_function_raw(FPU_FPATAN);
				break;
			case 0x04:	/* FXTRACT */
				gen_call_function_raw(FPU_FXTRACT);
				break;
			case 0x05:	/* FPREM1 */
				gen_call_function_raw(FPU_FPREM1);
				break;
			case 0x06:	/* FDECSTP */
				gen_call_function_raw(FPU_FDECSTP);
				break;
			case 0x07:	/* FINCSTP */
				gen_call_function_raw(FPU_FINCSTP);
				break;
			default:
				LOG(LOG_FPU,LOG_WARN)("ESC 1:Unhandled group %X subfunction %X",(unsigned int)decode.modrm.reg,(unsigned int)decode.modrm.rm);
				break;
			}
			break;
		case 0x07:
			switch(decode.modrm.rm){
			case 0x00:		/* FPREM */
				gen_call_function_raw(FPU_FPREM);
				break;
			case 0x01:		/* FYL2XP1 */
				gen_call_function_raw(FPU_FYL2XP1);
				break;
			case 0x02:		/* FSQRT */
				gen_call_function_raw(FPU_FSQRT);
				break;
			case 0x03:		/* FSINCOS */
				gen_call_function_raw(FPU_FSINCOS);
				break;
			case 0x04:		/* FRNDINT */
				gen_call_function_raw(FPU_FRNDINT);
				break;
			case 0x05:		/* FSCALE */
				gen_call_function_raw(FPU_FSCALE);
				break;
			case 0x06:		/* FSIN */
				gen_call_function_raw(FPU_FSIN);
				break;
			case 0x07:		/* FCOS */
				gen_call_function_raw(FPU_FCOS);
				break;
			default:
				LOG(LOG_FPU,LOG_WARN)("ESC 1:Unhandled group %X subfunction %X",(unsigned int)decode.modrm.reg,(unsigned int)decode.modrm.rm);
				break;
			}
			break;
		default:
			LOG(LOG_FPU,LOG_WARN)("ESC 1:Unhandled group %X subfunction %X",(unsigned int)decode.modrm.reg,(unsigned int)decode.modrm.rm);
			break;
		}
	} else {
		switch(decode.modrm.reg){
		case 0x00: /* FLD float*/
			dyn_fpu_load32(FPU_FLD_F32_Value);
			break;
		case 0x01: /* UNKNOWN */
			dyn_skip_ea();
			LOG(LOG_FPU,LOG_WARN)("ESC EA 1:Unhandled group %d subfunction %d",(unsigned int)decode.modrm.reg,(unsigned int)decode.modrm.rm);
			break;
		case 0x02: /* FST float*/
			dyn_fpu_store(FPU_FST_F32_Value,4);
			break;
		case 0x03: /* FSTP float*/
			dyn_fpu_store(FPU_FST_F32_Value,4);
			dyn_fpu_pop();
			break;
		case 0x04: /* FLDENV */
			dyn_fill_ea(FC_ADDR);
			gen_call_function_RI(FPU_FLDENV, FC_ADDR, !decode.big_op);
			break;
		case 0x05: /* FLDCW */
			dyn_fill_ea(FC_ADDR);
#ifdef DRC_FPU_HOST_DOUBLES
			// with exceptions masked no host exceptions wait to be collected
			dyn_fpu_guarded([]{
				dyn_read_word(FC_ADDR,FC_OP1,false);
				gen_fpu_base();
				cache_addd( STRH_IMM(FC_OP1, fpu_base, gen_fpu_offset(&fpu.cw.reg)) );
			},[]{ gen_call_function_R(FPU_FLDCW,FC_ADDR); });
#else
			gen_call_function_R(FPU_FLDCW,FC_ADDR);
#endif
			break;
		case 0x06: /* FSTENV */
			dyn_fill_ea(FC_ADDR);
			gen_call_function_RI(FPU_FSTENV, FC_ADDR, !decode.big_op);
			break;
		case 0x07:  /* FNSTCW*/
			dyn_fill_ea(FC_ADDR);
			gen_call_function_R(FPU_FNSTCW,FC_ADDR);
			break;
		default:
			dyn_skip_ea();
			LOG(LOG_FPU,LOG_WARN)("ESC EA 1:Unhandled group %d subfunction %d",(unsigned int)decode.modrm.reg,(unsigned int)decode.modrm.rm);
			break;
		}
	}
}

static void dyn_fpu_esc2(){
	DYN_UNCONDITIONAL_CALLS_NO_REG_WRITES;
	dyn_get_modrm();
	if (decode.modrm.mod == 3) {
		switch(decode.modrm.reg){
		case 0x00: /* FCMOVB STi */
			dyn_fpu_top();
			gen_call_function_RR(FPU_FCMOV_B,FC_OP1,FC_OP2);
			break;
		case 0x01: /* FCMOVE STi */
			dyn_fpu_top();
			gen_call_function_RR(FPU_FCMOV_E,FC_OP1,FC_OP2);
			break;
		case 0x02: /* FCMOVBE STi */
			dyn_fpu_top();
			gen_call_function_RR(FPU_FCMOV_BE,FC_OP1,FC_OP2);
			break;
		case 0x03: /* FCMOVU STi */
			dyn_fpu_top();
			gen_call_function_RR(FPU_FCMOV_U,FC_OP1,FC_OP2);
			break;
		case 0x05:
			switch(decode.modrm.rm){
			case 0x01:		/* FUCOMPP */
				gen_mov_word_to_reg(FC_OP2,(void*)(&FPUSW),true);
				gen_shr_imm(FC_OP2,11); /* stack top is 3-bit value starting at bit 11 */
				gen_add_imm(FC_OP2,1);
				gen_and_imm(FC_OP2,7);
				gen_mov_word_to_reg(FC_OP1,(void*)(&FPUSW),true);
				gen_shr_imm(FC_OP1,11); /* stack top is 3-bit value starting at bit 11 */
				gen_and_imm(FC_OP1,7);
				gen_call_function_RR(FPU_FUCOM,FC_OP1,FC_OP2);
				dyn_fpu_pop();
				dyn_fpu_pop();
				break;
			default:
				LOG(LOG_FPU,LOG_WARN)("ESC 2:Unhandled group %d subfunction %d",(unsigned int)decode.modrm.reg,(unsigned int)decode.modrm.rm); 
				break;
			}
			break;
		default:
	   		LOG(LOG_FPU,LOG_WARN)("ESC 2:Unhandled group %d subfunction %d",(unsigned int)decode.modrm.reg,(unsigned int)decode.modrm.rm);
			break;
		}
	} else {
		dyn_fpu_load32(FPU_FLD_I32_EA_Value); 
		gen_mov_word_to_reg(FC_OP1,(void*)(&FPUSW),true);
		gen_shr_imm(FC_OP1,11); /* stack top is 3-bit value starting at bit 11 */
		gen_and_imm(FC_OP1,7);
		dyn_eatree();
	}
}

static void dyn_fpu_esc3(){
	DYN_UNCONDITIONAL_CALLS_NO_REG_WRITES;
	dyn_get_modrm();
	if (decode.modrm.mod == 3) {
		switch (decode.modrm.reg) {
		case 0x00: /* FCMOVNB STi */
			dyn_fpu_top();
			gen_call_function_RR(FPU_FCMOV_NB,FC_OP1,FC_OP2);
			break;
		case 0x01: /* FCMOVNE STi */
			dyn_fpu_top();
			gen_call_function_RR(FPU_FCMOV_NE,FC_OP1,FC_OP2);
			break;
		case 0x02: /* FCMOVNBE STi */
			dyn_fpu_top();
			gen_call_function_RR(FPU_FCMOV_NBE,FC_OP1,FC_OP2);
			break;
		case 0x03: /* FCMOVNU STi */
			dyn_fpu_top();
			gen_call_function_RR(FPU_FCMOV_NU,FC_OP1,FC_OP2);
			break;
		case 0x04:
			switch (decode.modrm.rm) {
			case 0x00:				//FNENI
			case 0x01:				//FNDIS
				LOG(LOG_FPU,LOG_ERROR)("8087 only fpu code used esc 3: group 4: subfunction: %d",(int)decode.modrm.rm);
				break;
			case 0x02:				//FNCLEX FCLEX
				gen_call_function_raw(FPU_FCLEX);
				break;
			case 0x03:				//FNINIT FINIT
				gen_call_function_raw(FPU_FINIT);
				break;
			case 0x04:				//FNSETPM
			case 0x05:				//FRSTPM
//				LOG(LOG_FPU,LOG_ERROR)("80267 protected mode (un)set. Nothing done");
				break;
			default:
				E_Exit("ESC 3:ILLEGAL OPCODE group %d subfunction %d",(unsigned int)decode.modrm.reg,(unsigned int)decode.modrm.rm);
			}
			break;
		case 0x05: /* FUCOMI STi */
			dyn_fpu_top();
			gen_call_function_RR(FPU_FUCOMI,FC_OP1,FC_OP2);
			break;
		case 0x06: /* FCOMI STi */
			dyn_fpu_top();
			gen_call_function_RR(FPU_FCOMI,FC_OP1,FC_OP2);
			break;
		default:
			LOG(LOG_FPU,LOG_WARN)("ESC 3:Unhandled group %d subfunction %d",(unsigned int)decode.modrm.reg,(unsigned int)decode.modrm.rm);
			break;
		}
	} else {
		switch(decode.modrm.reg){
		case 0x00:	/* FILD */
			dyn_fpu_load32(FPU_FLD_I32_Value);
			break;
		case 0x01:	/* FISTTP */
			if (CPU_ArchitectureType == CPU_ARCHTYPE_EXPERIMENTAL) {
				dyn_fill_ea(FC_ADDR);
				gen_call_function_R(FPU_FISTTP_I32,FC_ADDR);
			} else {
				dyn_skip_ea();
				FPU_LOG_WARN(3,true,decode.modrm.reg,decode.modrm.rm);
			}
			break;
		case 0x02:	/* FIST */
			dyn_fpu_store(FPU_FST_I32_Value,4);
			break;
		case 0x03:	/* FISTP */
			dyn_fpu_store(FPU_FST_I32_Value,4);
			dyn_fpu_pop();
			break;
		case 0x05:	/* FLD 80 Bits Real */
			dyn_fill_ea(FC_ADDR); 
			gen_call_function_R(FPU_FLD_F80,FC_ADDR);
			break;
		case 0x07:	/* FSTP 80 Bits Real */
			dyn_fill_ea(FC_ADDR); 
			gen_call_function_R(FPU_FST_F80,FC_ADDR);
			dyn_fpu_pop();
			break;
		default:
			dyn_skip_ea();
			LOG(LOG_FPU,LOG_WARN)("ESC 3 EA:Unhandled group %d subfunction %d",(unsigned int)decode.modrm.reg,(unsigned int)decode.modrm.rm);
		}
	}
}

static void dyn_fpu_esc4(){
	DYN_UNCONDITIONAL_CALLS_NO_REG_WRITES;
	dyn_get_modrm();
	if (decode.modrm.mod == 3) {
		switch(decode.modrm.reg){
		case 0x00:	/* FADD STi,ST*/
			dyn_fpu_top_swapped();
			dyn_fpu_rr(FPU_FADD);
			break;
		case 0x01:	/* FMUL STi,ST*/
			dyn_fpu_top_swapped();
			dyn_fpu_rr(FPU_FMUL);
			break;
		case 0x02:  /* FCOM*/
			dyn_fpu_top();
			dyn_fpu_rr(FPU_FCOM);
			break;
		case 0x03:  /* FCOMP*/
			dyn_fpu_top();
			dyn_fpu_rr(FPU_FCOM);
			dyn_fpu_pop();
			break;
		case 0x04:  /* FSUBR STi,ST*/
			dyn_fpu_top_swapped();
			dyn_fpu_rr(FPU_FSUBR);
			break;
		case 0x05:  /* FSUB  STi,ST*/
			dyn_fpu_top_swapped();
			dyn_fpu_rr(FPU_FSUB);
			break;
		case 0x06:  /* FDIVR STi,ST*/
			dyn_fpu_top_swapped();
			dyn_fpu_rr(FPU_FDIVR);
			break;
		case 0x07:  /* FDIV STi,ST*/
			dyn_fpu_top_swapped();
			dyn_fpu_rr(FPU_FDIV);
			break;
		default:
			break;
		}
	} else { 
		dyn_fpu_load64(FPU_FLD_F64_EA_Value); 
		gen_mov_word_to_reg(FC_OP1,(void*)(&FPUSW),true);
		gen_shr_imm(FC_OP1,11); /* stack top is 3-bit value starting at bit 11 */
		gen_and_imm(FC_OP1,7);
		dyn_eatree();
	}
}

static void dyn_fpu_esc5(){
	DYN_UNCONDITIONAL_CALLS_NO_REG_WRITES;
	dyn_get_modrm();
	if (decode.modrm.mod == 3) {
		dyn_fpu_top();
		switch(decode.modrm.reg){
		case 0x00: /* FFREE STi */
			gen_call_function_R(FPU_FFREE,FC_OP2);
			break;
		case 0x01: /* FXCH STi*/
			dyn_fpu_rr(FPU_FXCH);
			break;
		case 0x02: /* FST STi */
			dyn_fpu_rr(FPU_FST);
			break;
		case 0x03:  /* FSTP STi*/
			dyn_fpu_rr(FPU_FST);
			dyn_fpu_pop();
			break;
		case 0x04:	/* FUCOM STi */
			gen_call_function_RR(FPU_FUCOM,FC_OP1,FC_OP2);
			break;
		case 0x05:	/*FUCOMP STi */
			gen_call_function_RR(FPU_FUCOM,FC_OP1,FC_OP2);
			dyn_fpu_pop();
			break;
		default:
			LOG(LOG_FPU,LOG_WARN)("ESC 5:Unhandled group %d subfunction %d",(unsigned int)decode.modrm.reg,(unsigned int)decode.modrm.rm);
			break;
        }
	} else {
		switch(decode.modrm.reg){
		case 0x00:  /* FLD double real*/
			dyn_fpu_load64(FPU_FLD_F64_Value);
			break;
		case 0x01:  /* FISTTP longint*/
			if (CPU_ArchitectureType == CPU_ARCHTYPE_EXPERIMENTAL) {
				dyn_fill_ea(FC_ADDR);
				gen_call_function_R(FPU_FISTTP_I64,FC_ADDR);
			} else {
				dyn_skip_ea();
				FPU_LOG_WARN(5,true,decode.modrm.reg,decode.modrm.rm);
			}
			break;
		case 0x02:   /* FST double real*/
			dyn_fpu_store(FPU_FST_F64_Value,8);
			break;
		case 0x03:	/* FSTP double real*/
			dyn_fpu_store(FPU_FST_F64_Value,8);
			dyn_fpu_pop();
			break;
		case 0x04:	/* FRSTOR */
			dyn_fill_ea(FC_ADDR); 
			gen_call_function_RI(FPU_FRSTOR, FC_ADDR, !decode.big_op);
			break;
		case 0x06:	/* FSAVE */
			dyn_fill_ea(FC_ADDR); 
			gen_call_function_RI(FPU_FSAVE, FC_ADDR, !decode.big_op);
			break;
		case 0x07:   /*FNSTSW */
			dyn_fill_ea(FC_ADDR);
			gen_call_function_R(FPU_FNSTSW,FC_ADDR);
			break;
		default:
			dyn_skip_ea();
			LOG(LOG_FPU,LOG_WARN)("ESC 5 EA:Unhandled group %d subfunction %d",(unsigned int)decode.modrm.reg,(unsigned int)decode.modrm.rm);
		}
	}
}

static void dyn_fpu_esc6(){
	DYN_UNCONDITIONAL_CALLS_NO_REG_WRITES;
	dyn_get_modrm();
	if (decode.modrm.mod == 3) {
		switch(decode.modrm.reg){
		case 0x00:	/*FADDP STi,ST*/
			dyn_fpu_top_swapped();
			dyn_fpu_rr(FPU_FADD);
			break;
		case 0x01:	/* FMULP STi,ST*/
			dyn_fpu_top_swapped();
			dyn_fpu_rr(FPU_FMUL);
			break;
		case 0x02:  /* FCOMP5*/
			dyn_fpu_top();
			dyn_fpu_rr(FPU_FCOM);
			break;	/* TODO IS THIS ALRIGHT ????????? */
		case 0x03:  /*FCOMPP*/
			if(decode.modrm.rm != 1) {
				LOG(LOG_FPU,LOG_WARN)("ESC 6:Unhandled group %d subfunction %d",(unsigned int)decode.modrm.reg,(unsigned int)decode.modrm.rm);
				return;
			}
			gen_mov_word_to_reg(FC_OP2,(void*)(&FPUSW),true);
			gen_shr_imm(FC_OP2,11); /* stack top is 3-bit value starting at bit 11 */
			gen_add_imm(FC_OP2,1);
			gen_and_imm(FC_OP2,7);
			gen_mov_word_to_reg(FC_OP1,(void*)(&FPUSW),true);
			gen_shr_imm(FC_OP1,11); /* stack top is 3-bit value starting at bit 11 */
			gen_and_imm(FC_OP1,7);
			dyn_fpu_rr(FPU_FCOM);
			dyn_fpu_pop(); /* extra pop at the bottom*/
			break;
		case 0x04:  /* FSUBRP STi,ST*/
			dyn_fpu_top_swapped();
			dyn_fpu_rr(FPU_FSUBR);
			break;
		case 0x05:  /* FSUBP  STi,ST*/
			dyn_fpu_top_swapped();
			dyn_fpu_rr(FPU_FSUB);
			break;
		case 0x06:	/* FDIVRP STi,ST*/
			dyn_fpu_top_swapped();
			dyn_fpu_rr(FPU_FDIVR);
			break;
		case 0x07:  /* FDIVP STi,ST*/
			dyn_fpu_top_swapped();
			dyn_fpu_rr(FPU_FDIV);
			break;
		default:
			break;
		}
		dyn_fpu_pop();		
	} else {
		dyn_fpu_load16(FPU_FLD_I16_EA_Value); 
		gen_mov_word_to_reg(FC_OP1,(void*)(&FPUSW),true);
		gen_shr_imm(FC_OP1,11); /* stack top is 3-bit value starting at bit 11 */
		gen_and_imm(FC_OP1,7);
		dyn_eatree();
	}
}

static void dyn_fpu_esc7(){
	DYN_UNCONDITIONAL_CALLS_NO_REG_WRITES;
	dyn_get_modrm();
	if (decode.modrm.mod == 3) {
		switch (decode.modrm.reg){
		case 0x00: /* FFREEP STi */
			dyn_fpu_top();
			gen_call_function_R(FPU_FFREE,FC_OP2);
			dyn_fpu_pop();
			break;
		case 0x01: /* FXCH STi*/
			dyn_fpu_top();
			dyn_fpu_rr(FPU_FXCH);
			break;
		case 0x02:  /* FSTP STi*/
		case 0x03:  /* FSTP STi*/
			dyn_fpu_top();
			dyn_fpu_rr(FPU_FST);
			dyn_fpu_pop();
			break;
		case 0x04:
			switch(decode.modrm.rm){
				case 0x00:     /* FNSTSW AX*/
#ifdef DRC_FPU_HOST_DOUBLES
					dyn_fpu_guarded([]{ cache_addd( LDRH_IMM(FC_RETOP, fpu_base, gen_fpu_offset(&fpu.sw.reg)) ); },
					                []{ gen_call_function_raw(FPU_GetStatusWord); });
#else
					gen_call_function_raw(FPU_GetStatusWord);
#endif
					MOV_REG_WORD16_FROM_HOST_REG(FC_RETOP,DRC_REG_EAX);
					break;
				default:
					LOG(LOG_FPU,LOG_WARN)("ESC 7:Unhandled group %d subfunction %d",(unsigned int)decode.modrm.reg,(unsigned int)decode.modrm.rm);
					break;
			}
			break;
		case 0x05: /* FUCOMIP STi */
			dyn_fpu_top();
			gen_call_function_RR(FPU_FUCOMI,FC_OP1,FC_OP2);
			dyn_fpu_pop();
			break;
		case 0x06: /* FCOMIP STi */
			dyn_fpu_top();
			gen_call_function_RR(FPU_FCOMI,FC_OP1,FC_OP2);
			dyn_fpu_pop();
			break;
		default:
			LOG(LOG_FPU,LOG_WARN)("ESC 7:Unhandled group %d subfunction %d",(unsigned int)decode.modrm.reg,(unsigned int)decode.modrm.rm);
			break;
		}
	} else {
		switch(decode.modrm.reg){
		case 0x00:  /* FILD int16_t */
			dyn_fpu_load16(FPU_FLD_I16_Value);
			break;
		case 0x01:
			if (CPU_ArchitectureType == CPU_ARCHTYPE_EXPERIMENTAL) {
				dyn_fill_ea(FC_ADDR);
				gen_call_function_R(FPU_FISTTP_I16,FC_ADDR);
			} else {
				dyn_skip_ea();
				FPU_LOG_WARN(7,true,decode.modrm.reg,decode.modrm.rm);
			}
			break;
		case 0x02:   /* FIST int16_t */
			dyn_fpu_store(FPU_FST_I16_Value,2);
			break;
		case 0x03:	/* FISTP int16_t */
			dyn_fpu_store(FPU_FST_I16_Value,2);
			dyn_fpu_pop();
			break;
		case 0x04:   /* FBLD packed BCD */
			dyn_fill_ea(FC_OP1);
			gen_call_function_R(FPU_FBLD,FC_OP1);
			break;
		case 0x05:  /* FILD int64_t */
			dyn_fill_ea(FC_OP1);
			gen_call_function_R(FPU_FLD_I64,FC_OP1);
			break;
		case 0x06:	/* FBSTP packed BCD */
			dyn_fill_ea(FC_ADDR); 
			gen_call_function_R(FPU_FBST,FC_ADDR);
			dyn_fpu_pop();
			break;
		case 0x07:  /* FISTP int64_t */
			dyn_fill_ea(FC_ADDR); 
			gen_call_function_R(FPU_FST_I64,FC_ADDR);
			dyn_fpu_pop();
			break;
		default:
			dyn_skip_ea();
			LOG(LOG_FPU,LOG_WARN)("ESC 7 EA:Unhandled group %d subfunction %d",(unsigned int)decode.modrm.reg,(unsigned int)decode.modrm.rm);
			break;
		}
	}
}

#endif
