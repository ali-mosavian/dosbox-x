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

#include <stddef.h>

/*
	The functions in this file are called almost exclusively by	decoder.h,
	they translate an (or a set of) instruction(s) into hostspecific code
	and use the lower-level functions from decoder_basic.h and generating
	functions from risc_?.h
	Some complex instructions as well as most instructions that can modify
	the condition flags are translated by generating a call to a C-function
	(see operators.h). Parameter loading and result writeback is done
	according to the instruction.
*/

static void dyn_dop_ebgb(DualOps op) {
	dyn_get_modrm();
	if (decode.modrm.mod<3) {
		dyn_fill_ea(FC_ADDR);
		gen_protect_addr_reg();
		dyn_read_byte_canuseword(FC_ADDR,FC_OP1);
		MOV_REG_BYTE_TO_HOST_REG_LOW_CANUSEWORD(FC_OP2,decode.modrm.reg&3,((decode.modrm.reg>>2)&1));
		dyn_dop_byte_gencall(op);

		if ((op!=DOP_CMP) && (op!=DOP_TEST)) {
			gen_restore_addr_reg();
			dyn_write_byte(FC_ADDR,FC_RETOP);
		}
	} else {
		MOV_REG_BYTE_TO_HOST_REG_LOW_CANUSEWORD(FC_OP1,decode.modrm.rm&3,((decode.modrm.rm>>2)&1));
		MOV_REG_BYTE_TO_HOST_REG_LOW_CANUSEWORD(FC_OP2,decode.modrm.reg&3,((decode.modrm.reg>>2)&1));
		dyn_dop_byte_gencall(op);
		if ((op!=DOP_CMP) && (op!=DOP_TEST)) MOV_REG_BYTE_FROM_HOST_REG_LOW(FC_RETOP,decode.modrm.rm&3,((decode.modrm.rm>>2)&1));
	}
}

static void dyn_dop_ebgb_mov(void) {
	dyn_get_modrm();
	if (decode.modrm.mod<3) {
		dyn_fill_ea(FC_ADDR);
		MOV_REG_BYTE_TO_HOST_REG_LOW(FC_TMP_BA1,decode.modrm.reg&3,((decode.modrm.reg>>2)&1));
		dyn_write_byte(FC_ADDR,FC_TMP_BA1);
	} else {
		MOV_REG_BYTE_TO_HOST_REG_LOW(FC_TMP_BA1,decode.modrm.reg&3,((decode.modrm.reg>>2)&1));
		MOV_REG_BYTE_FROM_HOST_REG_LOW(FC_TMP_BA1,decode.modrm.rm&3,((decode.modrm.rm>>2)&1));
	}
}

static void dyn_dop_ebib_mov(void) {
	dyn_get_modrm();
	if (decode.modrm.mod<3) {
		dyn_fill_ea(FC_ADDR);
		gen_mov_byte_to_reg_low_imm(FC_TMP_BA1,decode_fetchb());
		dyn_write_byte(FC_ADDR,FC_TMP_BA1);
	} else {
		gen_mov_byte_to_reg_low_imm(FC_TMP_BA1,decode_fetchb());
		MOV_REG_BYTE_FROM_HOST_REG_LOW(FC_TMP_BA1,decode.modrm.rm&3,((decode.modrm.rm>>2)&1));
	}
}

static void dyn_dop_ebgb_xchg(void) {
	dyn_get_modrm();
	if (decode.modrm.mod<3) {
		dyn_fill_ea(FC_ADDR);
		gen_protect_addr_reg();
		dyn_read_byte(FC_ADDR,FC_TMP_BA1);
		MOV_REG_BYTE_TO_HOST_REG_LOW(FC_TMP_BA2,decode.modrm.reg&3,((decode.modrm.reg>>2)&1));

		gen_protect_reg(FC_TMP_BA1);
		gen_restore_addr_reg();
		dyn_write_byte(FC_ADDR,FC_TMP_BA2);
		gen_restore_reg(FC_TMP_BA1);
		MOV_REG_BYTE_FROM_HOST_REG_LOW(FC_TMP_BA1,decode.modrm.reg&3,((decode.modrm.reg>>2)&1));
	} else {
		MOV_REG_BYTE_TO_HOST_REG_LOW(FC_TMP_BA1,decode.modrm.rm&3,((decode.modrm.rm>>2)&1));
		MOV_REG_BYTE_TO_HOST_REG_LOW(FC_TMP_BA2,decode.modrm.reg&3,((decode.modrm.reg>>2)&1));
		MOV_REG_BYTE_FROM_HOST_REG_LOW(FC_TMP_BA1,decode.modrm.reg&3,((decode.modrm.reg>>2)&1));
		MOV_REG_BYTE_FROM_HOST_REG_LOW(FC_TMP_BA2,decode.modrm.rm&3,((decode.modrm.rm>>2)&1));
	}
}

static void dyn_dop_gbeb(DualOps op) {
	dyn_get_modrm();
	if (decode.modrm.mod<3) {
		dyn_fill_ea(FC_ADDR);
		dyn_read_byte_canuseword(FC_ADDR,FC_OP2);
		MOV_REG_BYTE_TO_HOST_REG_LOW_CANUSEWORD(FC_OP1,decode.modrm.reg&3,((decode.modrm.reg>>2)&1));
		dyn_dop_byte_gencall(op);
		if ((op!=DOP_CMP) && (op!=DOP_TEST)) MOV_REG_BYTE_FROM_HOST_REG_LOW(FC_RETOP,decode.modrm.reg&3,((decode.modrm.reg>>2)&1));
	} else {
		MOV_REG_BYTE_TO_HOST_REG_LOW_CANUSEWORD(FC_OP2,decode.modrm.rm&3,((decode.modrm.rm>>2)&1));
		MOV_REG_BYTE_TO_HOST_REG_LOW_CANUSEWORD(FC_OP1,decode.modrm.reg&3,((decode.modrm.reg>>2)&1));
		dyn_dop_byte_gencall(op);
		if ((op!=DOP_CMP) && (op!=DOP_TEST)) MOV_REG_BYTE_FROM_HOST_REG_LOW(FC_RETOP,decode.modrm.reg&3,((decode.modrm.reg>>2)&1));
	}
}

static void dyn_dop_gbeb_mov(void) {
	dyn_get_modrm();
	if (decode.modrm.mod<3) {
		dyn_fill_ea(FC_ADDR);
		dyn_read_byte(FC_ADDR,FC_TMP_BA1);
		MOV_REG_BYTE_FROM_HOST_REG_LOW(FC_TMP_BA1,decode.modrm.reg&3,((decode.modrm.reg>>2)&1));
	} else {
		MOV_REG_BYTE_TO_HOST_REG_LOW(FC_TMP_BA1,decode.modrm.rm&3,((decode.modrm.rm>>2)&1));
		MOV_REG_BYTE_FROM_HOST_REG_LOW(FC_TMP_BA1,decode.modrm.reg&3,((decode.modrm.reg>>2)&1));
	}
}

#ifdef DRC_PINNED_GUEST_REGS
template <typename T> static void dyn_dop_pinned_op(const T func,Bitu type,HostReg dst,HostReg a,HostReg b) {
	DYN_CALLS_PURE;
	if (gen_flags_op(type,4,dst,a,b)) return;
	gen_mov_regs(FC_OP1,a);
	gen_mov_regs(FC_OP2,b);
	gen_call_function_raw(func);
	gen_mov_regs(dst,FC_RETOP);
}
#endif

// Whether dyn_dop_pinned_to handles op at the current operand size.
static bool dyn_dop_pinnable(DualOps op) {
#ifdef DRC_PINNED_GUEST_REGS
	if (!decode.big_op) return false;
	switch (op) {
		case DOP_ADD: case DOP_SUB: case DOP_CMP: case DOP_XOR:
		case DOP_AND: case DOP_OR: case DOP_TEST:
			return true;
		default:
			return false;
	}
#else
	(void)op;
	return false;
#endif
}

// 32-bit guest register dst = dst op b, where dst stays in its host register;
// only for ops dyn_dop_pinnable accepts.
static void dyn_dop_pinned_to(DualOps op,uint8_t dst,HostReg b) {
#ifdef DRC_PINNED_GUEST_REGS
	const bool writes=(op!=DOP_CMP) && (op!=DOP_TEST);
	const HostReg a=gen_pinned_guest(dst,false);
	const HostReg d=writes ? gen_pinned_guest(dst,true) : FC_RETOP;
	switch (op) {
		case DOP_ADD:
			InvalidateFlags(dynrec_add_dword_simple,t_ADDd);
			dyn_dop_pinned_op(dynrec_add_dword,t_ADDd,d,a,b);
			break;
		case DOP_SUB:
			InvalidateFlags(dynrec_sub_dword_simple,t_SUBd);
			dyn_dop_pinned_op(dynrec_sub_dword,t_SUBd,d,a,b);
			break;
		case DOP_CMP:
			InvalidateFlags(dynrec_cmp_dword_simple,t_CMPd);
			dyn_dop_pinned_op(dynrec_cmp_dword,t_CMPd,d,a,b);
			break;
		case DOP_XOR:
			InvalidateFlags(dynrec_xor_dword_simple,t_XORd);
			dyn_dop_pinned_op(dynrec_xor_dword,t_XORd,d,a,b);
			break;
		case DOP_AND:
			InvalidateFlags(dynrec_and_dword_simple,t_ANDd);
			dyn_dop_pinned_op(dynrec_and_dword,t_ANDd,d,a,b);
			break;
		case DOP_OR:
			InvalidateFlags(dynrec_or_dword_simple,t_ORd);
			dyn_dop_pinned_op(dynrec_or_dword,t_ORd,d,a,b);
			break;
		case DOP_TEST:
			InvalidateFlags(dynrec_test_dword_simple,t_TESTd);
			dyn_dop_pinned_op(dynrec_test_dword,t_TESTd,d,a,b);
			break;
		default:
			break;
	}
#else
	(void)op; (void)dst; (void)b;
#endif
}

// 32-bit adc/sbb dst,b in generated code when the previous instruction's
// flags type gives CF here.
static bool dyn_adcsbb_inlinable(DualOps op) {
#if defined(DRC_PINNED_GUEST_REGS) && defined(DRC_USE_INLINE_FLAGS_OPS)
	return decode.big_op && (op==DOP_ADC || op==DOP_SBB) && decode.flags_type!=t_UNKNOWN &&
	       decode.flags_op_start==decode.prev_op_start;
#else
	(void)op;
	return false;
#endif
}

static bool dyn_adcsbb_pinned(DualOps op,uint8_t dst,HostReg b) {
#ifdef DRC_PINNED_GUEST_REGS
	if (!dyn_adcsbb_inlinable(op)) return false;
	return dyn_adcsbb_inline(op,gen_pinned_guest(dst,true),gen_pinned_guest(dst,false),b);
#else
	(void)op; (void)dst; (void)b;
	return false;
#endif
}

// 32-bit dst = dst op src with both guest registers in host registers, so no
// copies; false if op needs the general path.
static bool dyn_dop_pinned(DualOps op,uint8_t dst,uint8_t src) {
#ifdef DRC_PINNED_GUEST_REGS
	if (dyn_adcsbb_pinned(op,dst,gen_pinned_guest(src,false))) return true;
#endif
	if (!dyn_dop_pinnable(op)) return false;
#ifdef DRC_PINNED_GUEST_REGS
	dyn_dop_pinned_to(op,dst,gen_pinned_guest(src,false));
#else
	(void)dst; (void)src;
#endif
	return true;
}

static void dyn_dop_evgv(DualOps op) {
	dyn_get_modrm();
	if (decode.modrm.mod<3) {
		dyn_fill_ea(FC_ADDR);
		dyn_read_word(FC_ADDR,FC_OP1,decode.big_op);
		gen_protect_addr_reg();
		MOV_REG_WORD_TO_HOST_REG(FC_OP2,decode.modrm.reg,decode.big_op);
		dyn_dop_word_gencall(op,decode.big_op);
		if ((op!=DOP_CMP) && (op!=DOP_TEST)) {
			gen_restore_addr_reg();
			dyn_write_word(FC_ADDR,FC_RETOP,decode.big_op);
		}
	} else if (!dyn_dop_pinned(op,decode.modrm.rm,decode.modrm.reg)) {
		MOV_REG_WORD_TO_HOST_REG(FC_OP1,decode.modrm.rm,decode.big_op);
		MOV_REG_WORD_TO_HOST_REG(FC_OP2,decode.modrm.reg,decode.big_op);
		dyn_dop_word_gencall(op,decode.big_op);
		if ((op!=DOP_CMP) && (op!=DOP_TEST)) MOV_REG_WORD_FROM_HOST_REG(FC_RETOP,decode.modrm.rm,decode.big_op);
	}
}

// Copies a 32-bit guest register without going through FC_OP1.
static bool dyn_mov_pinned(uint8_t dst,uint8_t src) {
#ifdef DRC_PINNED_GUEST_REGS
	if (!decode.big_op) return false;
	const HostReg s=gen_pinned_guest(src,false);
	cache_addd( MOV_REG_LSL_IMM(gen_pinned_guest(dst,true), s, 0) );  // mov dst, src
	return true;
#else
	(void)dst; (void)src;
	return false;
#endif
}

static void dyn_dop_evgv_mov(void) {
	dyn_get_modrm();
	if (decode.modrm.mod<3) {
		dyn_fill_ea(FC_ADDR);
#ifdef DRC_PINNED_GUEST_REGS
		if (decode.big_op) {
			dyn_write_word(FC_ADDR,gen_pinned_guest(decode.modrm.reg,false),true);
			return;
		}
#endif
		MOV_REG_WORD_TO_HOST_REG(FC_OP1,decode.modrm.reg,decode.big_op);
		dyn_write_word(FC_ADDR,FC_OP1,decode.big_op);
	} else if (!dyn_mov_pinned(decode.modrm.rm,decode.modrm.reg)) {
		MOV_REG_WORD_TO_HOST_REG(FC_OP1,decode.modrm.reg,decode.big_op);
		MOV_REG_WORD_FROM_HOST_REG(FC_OP1,decode.modrm.rm,decode.big_op);
	}
}

static void dyn_dop_eviv_mov(void) {
	dyn_get_modrm();
	if (decode.modrm.mod<3) {
		dyn_fill_ea(FC_ADDR);
		if (decode.big_op) gen_mov_dword_to_reg_imm(FC_OP1,decode_fetchd());
		else gen_mov_word_to_reg_imm(FC_OP1,decode_fetchw());
		dyn_write_word(FC_ADDR,FC_OP1,decode.big_op);
	} else {
		if (decode.big_op) gen_mov_dword_to_reg_imm(FC_OP1,decode_fetchd());
		else gen_mov_word_to_reg_imm(FC_OP1,decode_fetchw());
		MOV_REG_WORD_FROM_HOST_REG(FC_OP1,decode.modrm.rm,decode.big_op);
	}
}

static void dyn_dop_evgv_xchg(void) {
	dyn_get_modrm();
	if (decode.modrm.mod<3) {
		dyn_fill_ea(FC_ADDR);
		gen_protect_addr_reg();
		dyn_read_word(FC_ADDR,FC_OP1,decode.big_op);
		MOV_REG_WORD_TO_HOST_REG(FC_OP2,decode.modrm.reg,decode.big_op);

		gen_protect_reg(FC_OP1);
		gen_restore_addr_reg();
		dyn_write_word(FC_ADDR,FC_OP2,decode.big_op);
		gen_restore_reg(FC_OP1);
		MOV_REG_WORD_FROM_HOST_REG(FC_OP1,decode.modrm.reg,decode.big_op);
	} else {
		MOV_REG_WORD_TO_HOST_REG(FC_OP1,decode.modrm.rm,decode.big_op);
		MOV_REG_WORD_TO_HOST_REG(FC_OP2,decode.modrm.reg,decode.big_op);
		MOV_REG_WORD_FROM_HOST_REG(FC_OP1,decode.modrm.reg,decode.big_op);
		MOV_REG_WORD_FROM_HOST_REG(FC_OP2,decode.modrm.rm,decode.big_op);
	}
}

static void dyn_xchg_ax(uint8_t reg) {
	MOV_REG_WORD_TO_HOST_REG(FC_OP1,DRC_REG_EAX,decode.big_op);
	MOV_REG_WORD_TO_HOST_REG(FC_OP2,reg,decode.big_op);
	MOV_REG_WORD_FROM_HOST_REG(FC_OP1,reg,decode.big_op);
	MOV_REG_WORD_FROM_HOST_REG(FC_OP2,DRC_REG_EAX,decode.big_op);
}

static void dyn_dop_gvev(DualOps op) {
	dyn_get_modrm();
	if (decode.modrm.mod<3) {
		dyn_fill_ea(FC_ADDR);
		gen_protect_addr_reg();
		dyn_read_word(FC_ADDR,FC_OP2,decode.big_op);
		MOV_REG_WORD_TO_HOST_REG(FC_OP1,decode.modrm.reg,decode.big_op);
		dyn_dop_word_gencall(op,decode.big_op);
		if ((op!=DOP_CMP) && (op!=DOP_TEST)) {
			gen_restore_addr_reg();
			MOV_REG_WORD_FROM_HOST_REG(FC_RETOP,decode.modrm.reg,decode.big_op);
		}
	} else if (!dyn_dop_pinned(op,decode.modrm.reg,decode.modrm.rm)) {
		MOV_REG_WORD_TO_HOST_REG(FC_OP2,decode.modrm.rm,decode.big_op);
		MOV_REG_WORD_TO_HOST_REG(FC_OP1,decode.modrm.reg,decode.big_op);
		dyn_dop_word_gencall(op,decode.big_op);
		if ((op!=DOP_CMP) && (op!=DOP_TEST)) MOV_REG_WORD_FROM_HOST_REG(FC_RETOP,decode.modrm.reg,decode.big_op);
	}
}

static void dyn_dop_gvev_mov(void) {
	dyn_get_modrm();
	if (decode.modrm.mod<3) {
		dyn_fill_ea(FC_ADDR);
#ifdef DRC_PINNED_GUEST_REGS
		if (decode.big_op) {
			dyn_read_word(FC_ADDR,gen_pinned_guest(decode.modrm.reg,true),true);
			return;
		}
#endif
		dyn_read_word(FC_ADDR,FC_OP1,decode.big_op);
		MOV_REG_WORD_FROM_HOST_REG(FC_OP1,decode.modrm.reg,decode.big_op);
	} else if (!dyn_mov_pinned(decode.modrm.reg,decode.modrm.rm)) {
		MOV_REG_WORD_TO_HOST_REG(FC_OP1,decode.modrm.rm,decode.big_op);
		MOV_REG_WORD_FROM_HOST_REG(FC_OP1,decode.modrm.reg,decode.big_op);
	}
}

static void dyn_dop_byte_imm(DualOps op,uint8_t reg,uint8_t idx) {
	MOV_REG_BYTE_TO_HOST_REG_LOW_CANUSEWORD(FC_OP1,reg,idx);
	gen_mov_byte_to_reg_low_imm_canuseword(FC_OP2,decode_fetchb());
	dyn_dop_byte_gencall(op);
	if ((op!=DOP_CMP) && (op!=DOP_TEST)) MOV_REG_BYTE_FROM_HOST_REG_LOW(FC_RETOP,reg,idx);
}

static void dyn_dop_byte_imm_mem(DualOps op,uint8_t reg,uint8_t idx) {
	MOV_REG_BYTE_TO_HOST_REG_LOW_CANUSEWORD(FC_OP1,reg,idx);
	Bitu val;
	if (decode_fetchb_imm(val)) {
		gen_mov_byte_to_reg_low_canuseword(FC_OP2,(void*)val);
	} else {
		gen_mov_byte_to_reg_low_imm_canuseword(FC_OP2,(uint8_t)val);
	}
	dyn_dop_byte_gencall(op);
	if ((op!=DOP_CMP) && (op!=DOP_TEST)) MOV_REG_BYTE_FROM_HOST_REG_LOW(FC_RETOP,reg,idx);
}

static void dyn_prep_word_imm(uint8_t reg) {
	(void)reg;

	Bitu val;
	if (decode.big_op) {
		if (decode_fetchd_imm(val)) {
			gen_mov_word_to_reg(FC_OP2,(void*)val,true);
			return;
		}
	} else {
		if (decode_fetchw_imm(val)) {
			gen_mov_word_to_reg(FC_OP2,(void*)val,false);
			return;
		}
	}
	if (decode.big_op) gen_mov_dword_to_reg_imm(FC_OP2,(uint32_t)val);
	else gen_mov_word_to_reg_imm(FC_OP2,(uint16_t)val);
}

static void dyn_dop_word_imm(DualOps op,uint8_t reg) {
	if (dyn_adcsbb_inlinable(op)) {
		dyn_prep_word_imm(reg);
		if (dyn_adcsbb_pinned(op,reg,FC_OP2)) return;
		MOV_REG_WORD_TO_HOST_REG(FC_OP1,reg,true);
		dyn_dop_word_gencall(op,true);
		MOV_REG_WORD_FROM_HOST_REG(FC_RETOP,reg,true);
		return;
	}
	if (dyn_dop_pinnable(op)) {
		dyn_prep_word_imm(reg);
		dyn_dop_pinned_to(op,reg,FC_OP2);
		return;
	}
	MOV_REG_WORD_TO_HOST_REG(FC_OP1,reg,decode.big_op);
	dyn_prep_word_imm(reg);
	dyn_dop_word_gencall(op,decode.big_op);
	if ((op!=DOP_CMP) && (op!=DOP_TEST)) MOV_REG_WORD_FROM_HOST_REG(FC_RETOP,reg,decode.big_op);
}

static void dyn_dop_word_imm_old(DualOps op,uint8_t reg,Bitu imm) {
	if (dyn_adcsbb_inlinable(op)) {
		gen_mov_dword_to_reg_imm(FC_OP2,(uint32_t)imm);
		if (dyn_adcsbb_pinned(op,reg,FC_OP2)) return;
		MOV_REG_WORD_TO_HOST_REG(FC_OP1,reg,true);
		dyn_dop_word_gencall(op,true);
		MOV_REG_WORD_FROM_HOST_REG(FC_RETOP,reg,true);
		return;
	}
	if (dyn_dop_pinnable(op)) {
		gen_mov_dword_to_reg_imm(FC_OP2,(uint32_t)imm);
		dyn_dop_pinned_to(op,reg,FC_OP2);
		return;
	}
	MOV_REG_WORD_TO_HOST_REG(FC_OP1,reg,decode.big_op);
	if (decode.big_op) gen_mov_dword_to_reg_imm(FC_OP2,(uint32_t)imm);
	else gen_mov_word_to_reg_imm(FC_OP2,(uint16_t)imm);
	dyn_dop_word_gencall(op,decode.big_op);
	if ((op!=DOP_CMP) && (op!=DOP_TEST)) MOV_REG_WORD_FROM_HOST_REG(FC_RETOP,reg,decode.big_op);
}

static void dyn_mov_byte_imm(uint8_t reg,uint8_t idx,uint8_t imm) {
	gen_mov_byte_to_reg_low_imm(FC_TMP_BA1,imm);
	MOV_REG_BYTE_FROM_HOST_REG_LOW(FC_TMP_BA1,reg,idx);
}

static void dyn_mov_word_imm(uint8_t reg) {
	Bitu val;
	if (decode.big_op) {
		if (decode_fetchd_imm(val)) {
			gen_mov_word_to_reg(FC_OP1,(void*)val,true);
			MOV_REG_WORD32_FROM_HOST_REG(FC_OP1,reg);
			return;
		}
	} else {
		if (decode_fetchw_imm(val)) {
			gen_mov_word_to_reg(FC_OP1,(void*)val,false);
			MOV_REG_WORD16_FROM_HOST_REG(FC_OP1,reg);
			return;
		}
	}
#ifdef DRC_PINNED_GUEST_REGS
	if (decode.big_op) {
		gen_mov_dword_to_reg_imm(gen_pinned_guest(reg,true),(uint32_t)val);
		return;
	}
#endif
	if (decode.big_op) gen_mov_dword_to_reg_imm(FC_OP1,(uint32_t)val);
	else gen_mov_word_to_reg_imm(FC_OP1,(uint16_t)val);
	MOV_REG_WORD_FROM_HOST_REG(FC_OP1,reg,decode.big_op);
}


static bool dyn_incdec_inlinable(SingleOps op) {
#if defined(DRC_PINNED_GUEST_REGS) && defined(DRC_USE_INLINE_FLAGS_OPS)
	return decode.big_op && (op==SOP_INC || op==SOP_DEC);
#else
	(void)op;
	return false;
#endif
}

// Writes the previous instruction's CF to reg_flags, as the C helpers' LoadCF
// does, for an inc/dec; a C call when its flags type is unknown here.
static void dyn_incdec_load_cf(void) {
	if (!(decode.flags_live & FLG_CF)) return;
#ifdef DRC_USE_INLINE_FLAGS_OPS
	const bool known=decode.flags_type!=t_UNKNOWN && decode.flags_op_start==decode.prev_op_start;
	if (known && gen_load_cf(decode.flags_type)) return;
#endif
	DYN_CALLS_PURE;
	gen_call_function_raw(dynrec_load_cf);
}

// 32-bit inc/dec of dst (a host register) in generated code, after
// dyn_incdec_load_cf emitted [cf_start,cf_end).
static void dyn_incdec_inline(SingleOps op,HostReg dst,HostReg a,const uint8_t* cf_start,const uint8_t* cf_end) {
#if defined(DRC_PINNED_GUEST_REGS) && defined(DRC_USE_INLINE_FLAGS_OPS)
	const bool dec=op==SOP_DEC;
	const DRC_PTR_SIZE_IM pos=(DRC_PTR_SIZE_IM)gen_incdec_flags(dec,dst,a,cf_start,cf_end);
	if (!pos) IllegalOptionDynrec("dyn_incdec_inline");
	if (dec) InvalidateFlagsPartially(dynrec_dec_dword_simple,pos,t_DECd);
	else InvalidateFlagsPartially(dynrec_inc_dword_simple,pos,t_INCd);
#else
	(void)op; (void)dst; (void)a; (void)cf_start; (void)cf_end;
#endif
}

static void dyn_sop_word(SingleOps op,uint8_t reg) {
#ifdef DRC_PINNED_GUEST_REGS
	if (dyn_incdec_inlinable(op)) {
		const uint8_t* const cf_start=cache.pos;
		dyn_incdec_load_cf();
		dyn_incdec_inline(op,gen_pinned_guest(reg,true),gen_pinned_guest(reg,false),cf_start,cache.pos);
		return;
	}
#endif
	MOV_REG_WORD_TO_HOST_REG(FC_OP1,reg,decode.big_op);
	dyn_sop_word_gencall(op,decode.big_op);
	MOV_REG_WORD_FROM_HOST_REG(FC_RETOP,reg,decode.big_op);
}


static void dyn_mov_byte_al_direct(uint32_t imm) {
	MOV_SEG_PHYS_TO_HOST_REG(FC_ADDR,(decode.seg_prefix_used ? decode.seg_prefix : DRC_SEG_DS));
	gen_add_imm(FC_ADDR,imm);
	dyn_read_byte(FC_ADDR,FC_TMP_BA1);
	MOV_REG_BYTE_FROM_HOST_REG_LOW(FC_TMP_BA1,DRC_REG_EAX,0);
}

static void dyn_mov_byte_ax_direct(uint32_t imm) {
	MOV_SEG_PHYS_TO_HOST_REG(FC_ADDR,(decode.seg_prefix_used ? decode.seg_prefix : DRC_SEG_DS));
	gen_add_imm(FC_ADDR,imm);
	dyn_read_word(FC_ADDR,FC_OP1,decode.big_op);
	MOV_REG_WORD_FROM_HOST_REG(FC_OP1,DRC_REG_EAX,decode.big_op);
}

static void dyn_mov_byte_direct_al() {
	MOV_SEG_PHYS_TO_HOST_REG(FC_ADDR,(decode.seg_prefix_used ? decode.seg_prefix : DRC_SEG_DS));
	if (decode.big_addr) {
		Bitu val;
		if (decode_fetchd_imm(val)) {
			gen_add(FC_ADDR,(void*)val);
		} else {
			gen_add_imm(FC_ADDR,(uint32_t)val);
		}
	} else {
		gen_add_imm(FC_ADDR,decode_fetchw());
	}
	MOV_REG_BYTE_TO_HOST_REG_LOW(FC_TMP_BA1,DRC_REG_EAX,0);
	dyn_write_byte(FC_ADDR,FC_TMP_BA1);
}

static void dyn_mov_byte_direct_ax(uint32_t imm) {
	MOV_SEG_PHYS_TO_HOST_REG(FC_ADDR,(decode.seg_prefix_used ? decode.seg_prefix : DRC_SEG_DS));
	gen_add_imm(FC_ADDR,imm);
	MOV_REG_WORD_TO_HOST_REG(FC_OP1,DRC_REG_EAX,decode.big_op);
	dyn_write_word(FC_ADDR,FC_OP1,decode.big_op);
}


static void dyn_movx_ev_gb(bool sign) {
	dyn_get_modrm();
	if (decode.modrm.mod<3) {
		dyn_fill_ea(FC_ADDR);
		dyn_read_byte(FC_ADDR,FC_TMP_BA1);
		gen_extend_byte(sign,FC_TMP_BA1);
		MOV_REG_WORD_FROM_HOST_REG(FC_TMP_BA1,decode.modrm.reg,decode.big_op);
	} else {
		MOV_REG_BYTE_TO_HOST_REG_LOW(FC_TMP_BA1,decode.modrm.rm&3,((decode.modrm.rm>>2)&1));
		gen_extend_byte(sign,FC_TMP_BA1);
		MOV_REG_WORD_FROM_HOST_REG(FC_TMP_BA1,decode.modrm.reg,decode.big_op);
	}
}

static void dyn_movx_ev_gw(bool sign) {
	dyn_get_modrm();
	if (decode.modrm.mod<3) {
		dyn_fill_ea(FC_ADDR);
		dyn_read_word(FC_ADDR,FC_OP1,false);
		gen_extend_word(sign,FC_OP1);
		MOV_REG_WORD_FROM_HOST_REG(FC_OP1,decode.modrm.reg,decode.big_op);
	} else {
		MOV_REG_WORD16_TO_HOST_REG(FC_OP1,decode.modrm.rm);
		gen_extend_word(sign,FC_OP1);
		MOV_REG_WORD_FROM_HOST_REG(FC_OP1,decode.modrm.reg,decode.big_op);
	}
}


static void dyn_mov_ev_seg(void) {
	dyn_get_modrm();
	MOV_SEG_VAL_TO_HOST_REG(FC_OP1,decode.modrm.reg);
	if (decode.modrm.mod<3) {
		dyn_fill_ea(FC_ADDR);
		dyn_write_word(FC_ADDR,FC_OP1,false);
	} else {
		if (decode.big_op) gen_extend_word(false,FC_OP1);
		MOV_REG_WORD_FROM_HOST_REG(FC_OP1,decode.modrm.rm,decode.big_op);
	}
}


static void dyn_lea(void) {
	dyn_fill_ea(FC_ADDR,false);
	MOV_REG_WORD_FROM_HOST_REG(FC_ADDR,decode.modrm.reg,decode.big_op);
}


static void dyn_push_seg(uint8_t seg) {
	MOV_SEG_VAL_TO_HOST_REG(FC_OP1,seg);
	if (decode.big_op) {
		gen_extend_word(false,FC_OP1);
		dyn_push_dword_call();
	} else {
		dyn_push_word_call();
	}
}

static void dyn_pop_seg(uint8_t seg) {
	gen_call_function_II(CPU_PopSeg,seg,decode.big_op);
	dyn_check_exception(FC_RETOP);
}

static void dyn_push_reg(uint8_t reg) {
	MOV_REG_WORD_TO_HOST_REG(FC_OP1,reg,decode.big_op);
	if (decode.big_op) dyn_push_dword_call();
	else dyn_push_word_call();
}

static void dyn_pop_reg(uint8_t reg) {
	if (decode.big_op) dyn_pop_dword_call();
	else dyn_pop_word_call();
	MOV_REG_WORD_FROM_HOST_REG(FC_RETOP,reg,decode.big_op);
}

static void dyn_push_byte_imm(int8_t imm) {
	gen_mov_dword_to_reg_imm(FC_OP1,(uint32_t)imm);
	if (decode.big_op) dyn_push_dword_call();
	else dyn_push_word_call();
}

static void dyn_push_word_imm(uint32_t imm) {
	if (decode.big_op) {
		gen_mov_dword_to_reg_imm(FC_OP1,imm);
		dyn_push_dword_call();
	} else {
		gen_mov_word_to_reg_imm(FC_OP1,(uint16_t)imm);
		dyn_push_word_call();
	}
}

static void dyn_pop_ev(void) {
	dyn_get_modrm();
	if (decode.modrm.mod<3) {
		// save original ESP
		MOV_REG_WORD32_TO_HOST_REG(FC_OP2,DRC_REG_ESP);
		gen_protect_reg(FC_OP2);
		if (decode.big_op) dyn_pop_dword_call();
		else dyn_pop_word_call();
		dyn_fill_ea(FC_ADDR);
		gen_mov_regs(FC_OP2,FC_RETOP);
		gen_mov_regs(FC_OP1,FC_ADDR);
		if (decode.big_op) gen_call_function_raw(mem_writed_checked_drc);
		else gen_call_function_raw(mem_writew_checked_drc);
		gen_extend_byte(false,FC_RETOP); // bool -> dword
		DRC_PTR_SIZE_IM no_fault = gen_create_branch_on_zero(FC_RETOP, true);
		// restore original ESP
		gen_restore_reg(FC_OP2);
		MOV_REG_WORD32_FROM_HOST_REG(FC_OP2,DRC_REG_ESP);
		dyn_check_exception(FC_RETOP);
		gen_fill_branch(no_fault);
	} else {
		if (decode.big_op) dyn_pop_dword_call();
		else dyn_pop_word_call();
		MOV_REG_WORD_FROM_HOST_REG(FC_RETOP,decode.modrm.rm,decode.big_op);
	}
}


static void dyn_segprefix(uint8_t seg) {
//	if (GCC_UNLIKELY(decode.seg_prefix_used)) IllegalOptionDynrec("dyn_segprefix");
	decode.seg_prefix=seg;
	decode.seg_prefix_used=true;
}

 static void dyn_mov_seg_ev(void) {
	dyn_get_modrm();
	if (GCC_UNLIKELY(decode.modrm.reg==DRC_SEG_CS)) IllegalOptionDynrec("dyn_mov_seg_ev");
	if (decode.modrm.mod<3) {
		dyn_fill_ea(FC_ADDR);
		dyn_read_word(FC_ADDR,FC_RETOP,false);
	} else {
		MOV_REG_WORD16_TO_HOST_REG(FC_RETOP,decode.modrm.rm);
	}
	gen_call_function_IR(CPU_SetSegGeneral,decode.modrm.reg,FC_RETOP);
	dyn_check_exception(FC_RETOP);
}

static void dyn_load_seg_off_ea(uint8_t seg) {
	if (decode.modrm.mod<3) {
		dyn_fill_ea(FC_ADDR);
		gen_protect_addr_reg();
		dyn_read_word(FC_ADDR,FC_OP1,decode.big_op);
		gen_protect_reg(FC_OP1);

		gen_restore_addr_reg();
		gen_add_imm(FC_ADDR,decode.big_op ? 4:2);
		dyn_read_word(FC_ADDR,FC_RETOP,false);

		gen_call_function_IR(CPU_SetSegGeneral,seg,FC_RETOP);
		dyn_check_exception(FC_RETOP);

		gen_restore_reg(FC_OP1);
		MOV_REG_WORD_FROM_HOST_REG(FC_OP1,decode.modrm.reg,decode.big_op);
	} else {
		IllegalOptionDynrec("dyn_load_seg_off_ea");
	}
}



#ifdef DRC_INLINE_IMUL
// Calls flags(FC_OP1 = 64-bit product), which returns its low half in
// FC_RETOP; dropped while no later instruction reads the flags, x0 already
// holds that half then. The flags of the instructions before stay: imul keeps
// their SF, ZF, AF and PF.
template <typename T> static void dyn_imul_flags_call(const T flags) {
	AcquireFlags(FMASK_TEST);
	const DRC_PTR_SIZE_IM pos=(DRC_PTR_SIZE_IM)cache.pos;
	const GenCallSync sync=gen_call_sync;
	gen_call_sync=CALL_SYNC_NONE;
	gen_call_function_raw(flags);
	gen_call_sync=sync;
	InvalidateFlagsPartially((void(*)(void))nullptr,pos,t_UNKNOWN);
}
#endif

static void dyn_imul_gvev(Bitu immsize) {
	dyn_get_modrm();
	if (decode.modrm.mod<3) {
		dyn_fill_ea(FC_ADDR);
		dyn_read_word(FC_ADDR,FC_OP1,decode.big_op);
	} else {
		MOV_REG_WORD_TO_HOST_REG(FC_OP1,decode.modrm.rm,decode.big_op);
	}

	switch (immsize) {
		case 0:
			MOV_REG_WORD_TO_HOST_REG(FC_OP2,decode.modrm.reg,decode.big_op);
			break;
		case 1:
			if (decode.big_op) gen_mov_dword_to_reg_imm(FC_OP2,(int8_t)decode_fetchb());
			else  gen_mov_word_to_reg_imm(FC_OP2,(int8_t)decode_fetchb());
			break;
		case 2:
			if (decode.big_op) gen_mov_dword_to_reg_imm(FC_OP2,(int16_t)decode_fetchw());
			else gen_mov_word_to_reg_imm(FC_OP2,(int16_t)decode_fetchw());
			break;
		case 4:
			if (decode.big_op) gen_mov_dword_to_reg_imm(FC_OP2,(int32_t)decode_fetchd());
			else gen_mov_word_to_reg_imm(FC_OP2,(uint16_t)((int32_t)decode_fetchd()));
			break;
	}

	if (decode.big_op) {
#ifdef DRC_INLINE_IMUL
		gen_imul_dword(FC_OP1,FC_OP1,FC_OP2);
		dyn_imul_flags_call(dynrec_dimul_dword_flags);
#else
		gen_call_function_raw(dynrec_dimul_dword);
#endif
	} else gen_call_function_raw(dynrec_dimul_word);

	MOV_REG_WORD_FROM_HOST_REG(FC_RETOP,decode.modrm.reg,decode.big_op);
}

// Lazy flags type of the 32-bit shift in modrm.reg that dyn_shift_inline
// emits, or t_UNKNOWN.
static Bitu dyn_shift_inline_type(void) {
#if defined(DRC_PINNED_GUEST_REGS) && defined(DRC_USE_INLINE_FLAGS_OPS)
	if (!decode.big_op) return t_UNKNOWN;
	switch ((ShiftOps)decode.modrm.reg) {
		case SHIFT_SHL: case SHIFT_SAL: return t_SHLd;
		case SHIFT_SHR: return t_SHRd;
		case SHIFT_SAR: return t_SARd;
		default: return t_UNKNOWN;
	}
#else
	return t_UNKNOWN;
#endif
}

// 32-bit shift of the modrm operand in generated code, see gen_shift_flags.
// A memory operand is in FC_OP1, its address in FC_ADDR.
#if defined(DRC_PINNED_GUEST_REGS) && defined(DRC_USE_INLINE_FLAGS_OPS)
static void dyn_shift_inline(Bitu ftype,HostReg b,HostReg count_reg,uint8_t imm) {
	const bool mem=decode.modrm.mod<3;
	const HostReg a=mem ? FC_OP1 : gen_pinned_guest(decode.modrm.rm,false);
	const HostReg d=mem ? FC_RETOP : gen_pinned_guest(decode.modrm.rm,true);
	DRC_PTR_SIZE_IM skip;
	const DRC_PTR_SIZE_IM pos=(DRC_PTR_SIZE_IM)gen_shift_flags(ftype,d,a,b,count_reg,imm,skip);
	if (!pos) IllegalOptionDynrec("dyn_shift_inline");
	switch (ftype) {
		case t_SHLd: InvalidateFlagsPartially(dynrec_shl_dword_simple,pos,ftype); break;
		case t_SHRd: InvalidateFlagsPartially(dynrec_shr_dword_simple,pos,ftype); break;
		case t_SARd: InvalidateFlagsPartially(dynrec_sar_dword_simple,pos,ftype); break;
		case t_DSHLd: InvalidateFlagsPartially(dynrec_dshl_dword_simple,pos,ftype); break;
		default: InvalidateFlagsPartially(dynrec_dshr_dword_simple,pos,ftype); break;
	}
	if (skip) gen_fill_branch(skip);
	if (mem) {
		gen_restore_addr_reg();
		dyn_write_word(FC_ADDR,FC_RETOP,true);
	}
}
#endif

static void dyn_dshift_ev_gv(bool left,bool immediate) {
	dyn_get_modrm();
	if (decode.modrm.mod<3) {
		dyn_fill_ea(FC_ADDR);
		gen_protect_addr_reg();
		dyn_read_word(FC_ADDR,FC_OP1,decode.big_op);
	}
#if defined(DRC_PINNED_GUEST_REGS) && defined(DRC_USE_INLINE_FLAGS_OPS)
	if (decode.big_op) {
		const Bitu ftype=left ? t_DSHLd : t_DSHRd;
		const HostReg b=gen_pinned_guest(decode.modrm.reg,false);
		if (!immediate) {
			dyn_shift_inline(ftype,b,gen_pinned_guest(DRC_REG_ECX,false),0);
		} else {
			const uint8_t count=decode_fetchb()&0x1f;
			if (count) dyn_shift_inline(ftype,b,HOST_zr,count);
		}
		return;
	}
#endif
	if (decode.modrm.mod>=3) {
		MOV_REG_WORD_TO_HOST_REG(FC_OP1,decode.modrm.rm,decode.big_op);
	}
	MOV_REG_WORD_TO_HOST_REG(FC_OP2,decode.modrm.reg,decode.big_op);
	if (immediate) gen_mov_byte_to_reg_low_imm(FC_OP3,decode_fetchb());
	else MOV_REG_BYTE_TO_HOST_REG_LOW(FC_OP3,DRC_REG_ECX,0);
	if (decode.big_op) dyn_dpshift_dword_gencall(left);
	else dyn_dpshift_word_gencall(left);

	if (decode.modrm.mod<3) {
		gen_restore_addr_reg();
		dyn_write_word(FC_ADDR,FC_RETOP,decode.big_op);
	} else {
		MOV_REG_WORD_FROM_HOST_REG(FC_RETOP,decode.modrm.rm,decode.big_op);
	}
}


static void dyn_grp1_eb_ib(void) {
	dyn_get_modrm();
	DualOps op=grp1_table[decode.modrm.reg];
	if (decode.modrm.mod<3) {
		dyn_fill_ea(FC_ADDR);
		gen_protect_addr_reg();
		dyn_read_byte_canuseword(FC_ADDR,FC_OP1);
		gen_mov_byte_to_reg_low_imm_canuseword(FC_OP2,decode_fetchb());
		dyn_dop_byte_gencall(op);

		if ((op!=DOP_CMP) && (op!=DOP_TEST)) {
			gen_restore_addr_reg();
			dyn_write_byte(FC_ADDR,FC_RETOP);
		}
	} else {
		dyn_dop_byte_imm_mem(op,decode.modrm.rm&3,(decode.modrm.rm>>2)&1);
	}
}

static void dyn_grp1_ev_iv(bool withbyte) {
	dyn_get_modrm();
	DualOps op=grp1_table[decode.modrm.reg];
	if (decode.modrm.mod<3) {
		dyn_fill_ea(FC_ADDR);
		gen_protect_addr_reg();
		dyn_read_word(FC_ADDR,FC_OP1,decode.big_op);

		if (!withbyte) {
			dyn_prep_word_imm(FC_OP2);
		} else {
			Bits imm=(int8_t)decode_fetchb(); 
			if (decode.big_op) gen_mov_dword_to_reg_imm(FC_OP2,(uint32_t)imm);
			else gen_mov_word_to_reg_imm(FC_OP2,(uint16_t)imm);
		}

		dyn_dop_word_gencall(op,decode.big_op);

		if ((op!=DOP_CMP) && (op!=DOP_TEST)) {
			gen_restore_addr_reg();
			dyn_write_word(FC_ADDR,FC_RETOP,decode.big_op);
		}
	} else {
		if (!withbyte) {
			dyn_dop_word_imm(op,decode.modrm.rm);
		} else {
			Bits imm=withbyte ? (int8_t)decode_fetchb() : (decode.big_op ? decode_fetchd(): decode_fetchw()); 
			dyn_dop_word_imm_old(op,decode.modrm.rm,imm);
		}
	}
}


static void dyn_grp2_eb(grp2_types type) {
	dyn_get_modrm();
	if (decode.modrm.mod<3) {
		dyn_fill_ea(FC_ADDR);
		gen_protect_addr_reg();
		dyn_read_byte_canuseword(FC_ADDR,FC_OP1);
	} else {
		MOV_REG_BYTE_TO_HOST_REG_LOW_CANUSEWORD(FC_OP1,decode.modrm.rm&3,((decode.modrm.rm>>2)&1));
	}
	switch (type) {
	case grp2_1:
		gen_mov_byte_to_reg_low_imm_canuseword(FC_OP2,1);
		dyn_shift_byte_gencall((ShiftOps)decode.modrm.reg);
		break;
	case grp2_imm: {
		uint8_t imm=decode_fetchb();
		if (imm) {
			gen_mov_byte_to_reg_low_imm_canuseword(FC_OP2,imm&0x1f);
			dyn_shift_byte_gencall((ShiftOps)decode.modrm.reg);
		} else return;
		}
		break;
	case grp2_cl:
		MOV_REG_BYTE_TO_HOST_REG_LOW_CANUSEWORD(FC_OP2,DRC_REG_ECX,0);
		gen_and_imm(FC_OP2,0x1f);
		dyn_shift_byte_gencall((ShiftOps)decode.modrm.reg);
		break;
	}
	if (decode.modrm.mod<3) {
		gen_restore_addr_reg();
		dyn_write_byte(FC_ADDR,FC_RETOP);
	} else {
		MOV_REG_BYTE_FROM_HOST_REG_LOW(FC_RETOP,decode.modrm.rm&3,((decode.modrm.rm>>2)&1));
	}
}

static void dyn_grp2_ev(grp2_types type) {
	dyn_get_modrm();
	const Bitu inline_type=dyn_shift_inline_type();
	if (decode.modrm.mod<3) {
		dyn_fill_ea(FC_ADDR);
		gen_protect_addr_reg();
		dyn_read_word(FC_ADDR,FC_OP1,decode.big_op);
	} else if (inline_type==t_UNKNOWN) {
		MOV_REG_WORD_TO_HOST_REG(FC_OP1,decode.modrm.rm,decode.big_op);
	}
	Bitu val=1;
	const bool live=(type==grp2_imm) && decode_fetchb_imm(val);
	if (live && inline_type!=t_UNKNOWN && decode.modrm.mod==3) MOV_REG_WORD_TO_HOST_REG(FC_OP1,decode.modrm.rm,true);
	if (type==grp2_cl) {
#ifdef DRC_PINNED_GUEST_REGS
		if (inline_type!=t_UNKNOWN) {
			dyn_shift_inline(inline_type,HOST_zr,gen_pinned_guest(DRC_REG_ECX,false),0);
			return;
		}
#endif
		MOV_REG_BYTE_TO_HOST_REG_LOW_CANUSEWORD(FC_OP2,DRC_REG_ECX,0);
		gen_and_imm(FC_OP2,0x1f);
	} else if (live) {
		gen_mov_byte_to_reg_low_canuseword(FC_OP2,(void*)val);
		gen_and_imm(FC_OP2,0x1f);
	} else {
		const uint8_t count=(type==grp2_1) ? 1 : (uint8_t)(val&0x1f);
		if (!count) return;
#ifdef DRC_PINNED_GUEST_REGS
		if (inline_type!=t_UNKNOWN) {
			dyn_shift_inline(inline_type,HOST_zr,HOST_zr,count);
			return;
		}
#endif
		gen_mov_byte_to_reg_low_imm_canuseword(FC_OP2,count);
	}
	dyn_shift_word_gencall((ShiftOps)decode.modrm.reg,decode.big_op);
	if (decode.modrm.mod<3) {
		gen_restore_addr_reg();
		dyn_write_word(FC_ADDR,FC_RETOP,decode.big_op);
	} else {
		MOV_REG_WORD_FROM_HOST_REG(FC_RETOP,decode.modrm.rm,decode.big_op);
	}
}


static void dyn_grp3_eb(void) {
	dyn_get_modrm();
	if (decode.modrm.mod<3) {
		dyn_fill_ea(FC_ADDR);
		if ((decode.modrm.reg==2) || (decode.modrm.reg==3)) gen_protect_addr_reg();
		dyn_read_byte_canuseword(FC_ADDR,FC_OP1);
	} else {
		MOV_REG_BYTE_TO_HOST_REG_LOW_CANUSEWORD(FC_OP1,decode.modrm.rm&3,((decode.modrm.rm>>2)&1));
	}
	switch (decode.modrm.reg) {
	case 0x0:	// test eb,ib
	case 0x1:	// its undocumented alias
		gen_mov_byte_to_reg_low_imm_canuseword(FC_OP2,decode_fetchb());
		dyn_dop_byte_gencall(DOP_TEST);
		return;
	case 0x2:	// NOT Eb
		dyn_sop_byte_gencall(SOP_NOT);
		break;
	case 0x3:	// NEG Eb
		dyn_sop_byte_gencall(SOP_NEG);
		break;
	case 0x4:	// mul Eb
		gen_call_function_raw(dynrec_mul_byte);
		return;
	case 0x5:	// imul Eb
		gen_call_function_raw(dynrec_imul_byte);
		return;
	case 0x6:	// div Eb
		gen_call_function_raw(dynrec_div_byte);
		dyn_check_exception(FC_RETOP);
		return;
	case 0x7:	// idiv Eb
		gen_call_function_raw(dynrec_idiv_byte);
		dyn_check_exception(FC_RETOP);
		return;
	}
	// Save the result if memory op
	if (decode.modrm.mod<3) {
		gen_restore_addr_reg();
		dyn_write_byte(FC_ADDR,FC_RETOP);
	} else {
		MOV_REG_BYTE_FROM_HOST_REG_LOW(FC_RETOP,decode.modrm.rm&3,((decode.modrm.rm>>2)&1));
	}
}

static void dyn_grp3_ev(void) {
	dyn_get_modrm();
	if (decode.modrm.mod<3) {
		dyn_fill_ea(FC_ADDR);
		if ((decode.modrm.reg==2) || (decode.modrm.reg==3)) gen_protect_addr_reg();
		dyn_read_word(FC_ADDR,FC_OP1,decode.big_op);
	} else {
		MOV_REG_WORD_TO_HOST_REG(FC_OP1,decode.modrm.rm,decode.big_op);
	}
	switch (decode.modrm.reg) {
	case 0x0:	// test ev,iv
	case 0x1:	// its undocumented alias
		if (decode.big_op) gen_mov_dword_to_reg_imm(FC_OP2,decode_fetchd());
		else gen_mov_word_to_reg_imm(FC_OP2,decode_fetchw());
		dyn_dop_word_gencall(DOP_TEST,decode.big_op);
		return;
	case 0x2:	// NOT Ev
		dyn_sop_word_gencall(SOP_NOT,decode.big_op);
		break;
	case 0x3:	// NEG Eb
		dyn_sop_word_gencall(SOP_NEG,decode.big_op);
		break;
	case 0x4:	// mul Eb
		if (decode.big_op) gen_call_function_raw(dynrec_mul_dword);
		else gen_call_function_raw(dynrec_mul_word);
		return;
	case 0x5:	// imul Eb
#if defined(DRC_INLINE_IMUL) && defined(DRC_PINNED_GUEST_REGS)
		if (decode.big_op) {
			gen_imul_dword(FC_OP1,gen_pinned_guest(DRC_REG_EAX,false),FC_OP1);
			cache_addd( UBFM64(gen_pinned_guest(DRC_REG_EDX,true), FC_OP1, 32, 63) );   // lsr edx, x0, #32
			dyn_imul_flags_call(dynrec_imul_dword_flags);
			gen_mov_regs(gen_pinned_guest(DRC_REG_EAX,true),FC_RETOP);
			return;
		}
#endif
		if (decode.big_op) gen_call_function_raw(dynrec_imul_dword);
		else gen_call_function_raw(dynrec_imul_word);
		return;
	case 0x6:	// div Eb
		if (decode.big_op) gen_call_function_raw(dynrec_div_dword);
		else gen_call_function_raw(dynrec_div_word);
		dyn_check_exception(FC_RETOP);
		return;
	case 0x7:	// idiv Eb
		if (decode.big_op) gen_call_function_raw(dynrec_idiv_dword);
		else gen_call_function_raw(dynrec_idiv_word);
		dyn_check_exception(FC_RETOP);
		return;
	}
	// Save the result if memory op
	if (decode.modrm.mod<3) {
		gen_restore_addr_reg();
		dyn_write_word(FC_ADDR,FC_RETOP,decode.big_op);
	} else {
		MOV_REG_WORD_FROM_HOST_REG(FC_RETOP,decode.modrm.rm,decode.big_op);
	}
}


static bool dyn_grp4_eb(void) {
	dyn_get_modrm();
	switch (decode.modrm.reg) {
	case 0x0://INC Eb
	case 0x1://DEC Eb
		if (decode.modrm.mod<3) {
			dyn_fill_ea(FC_ADDR);
			gen_protect_addr_reg();
			dyn_read_byte_canuseword(FC_ADDR,FC_OP1);
			dyn_sop_byte_gencall(decode.modrm.reg==0 ? SOP_INC : SOP_DEC);
			gen_restore_addr_reg();
			dyn_write_byte(FC_ADDR,FC_RETOP);
		} else {
			MOV_REG_BYTE_TO_HOST_REG_LOW_CANUSEWORD(FC_OP1,decode.modrm.rm&3,((decode.modrm.rm>>2)&1));
			dyn_sop_byte_gencall(decode.modrm.reg==0 ? SOP_INC : SOP_DEC);
			MOV_REG_BYTE_FROM_HOST_REG_LOW(FC_RETOP,decode.modrm.rm&3,((decode.modrm.rm>>2)&1));
		}
		break;
	case 0x7:		//CALLBACK Iw
		gen_mov_direct_dword(&core_dynrec.callback,decode_fetchw());
		dyn_set_eip_end();
		dyn_reduce_cycles();
		dyn_return(BR_CallBack);
		dyn_closeblock();
		return true;
	default:
		IllegalOptionDynrec("dyn_grp4_eb");
		break;
	}
	return false;
}

static Bitu dyn_grp4_ev(void) {
	dyn_get_modrm();
	const SingleOps incdec=decode.modrm.reg==0 ? SOP_INC : SOP_DEC;
	const bool incdec_inline=decode.modrm.reg<2 && dyn_incdec_inlinable(incdec);
	const uint8_t* const cf_start=cache.pos;
	if (incdec_inline) dyn_incdec_load_cf();
	const uint8_t* const cf_end=cache.pos;
	if (decode.modrm.mod<3) {
		dyn_fill_ea(FC_ADDR);
		if ((decode.modrm.reg<2) || (decode.modrm.reg==3) || (decode.modrm.reg==5))  gen_protect_addr_reg();
		dyn_read_word(FC_ADDR,FC_OP1,decode.big_op);
	} else {
		MOV_REG_WORD_TO_HOST_REG(FC_OP1,decode.modrm.rm,decode.big_op);
	}
	switch (decode.modrm.reg) {
	case 0x0://INC Ev
	case 0x1://DEC Ev
		if (incdec_inline) dyn_incdec_inline(incdec,FC_RETOP,FC_OP1,cf_start,cf_end);
		else dyn_sop_word_gencall(incdec,decode.big_op);
		if (decode.modrm.mod<3) {
			gen_restore_addr_reg();
			dyn_write_word(FC_ADDR,FC_RETOP,decode.big_op);
		} else {
			MOV_REG_WORD_FROM_HOST_REG(FC_RETOP,decode.modrm.rm,decode.big_op);
		}
		break;
	case 0x2:	// CALL Ev
		gen_mov_regs(FC_ADDR,FC_OP1);
		gen_protect_addr_reg();
		gen_mov_word_to_reg(FC_OP1,decode.big_op?(void*)(&reg_eip):(void*)(&reg_ip),decode.big_op);
		gen_add_imm(FC_OP1,(uint32_t)(decode.code-decode.code_start));
		if (decode.big_op) dyn_push_dword_call();
		else dyn_push_word_call();

		gen_restore_addr_reg();
		gen_mov_word_from_reg(FC_ADDR,decode.big_op?(void*)(&reg_eip):(void*)(&reg_ip),decode.big_op);
		return 1;
	case 0x4:	// JMP Ev
		gen_mov_word_from_reg(FC_OP1,decode.big_op?(void*)(&reg_eip):(void*)(&reg_ip),decode.big_op);
		return 1;
	case 0x3:	// CALL Ep
	case 0x5:	// JMP Ep
		if (!decode.big_op) gen_extend_word(false,FC_OP1);
		if (decode.modrm.mod<3) gen_restore_addr_reg();
		gen_protect_reg(FC_OP1);
		gen_add_imm(FC_ADDR,decode.big_op?4:2);
		dyn_read_word(FC_ADDR,FC_OP2,decode.big_op);
		gen_extend_word(false,FC_OP2);

		dyn_set_eip_last_end(FC_RETOP);
		gen_restore_reg(FC_OP1,FC_ADDR);
		gen_call_function_IRRR(decode.modrm.reg == 3 ? CPU_CALL : CPU_JMP,
			decode.big_op,FC_OP2,FC_ADDR,FC_RETOP);
		return 1;
	case 0x6:		// PUSH Ev
		if (decode.big_op) dyn_push_dword_call();
		else dyn_push_word_call();
		break;
	default:
//		IllegalOptionDynrec("dyn_grp4_ev");
		return 2;
	}
	return 0;
}


static bool dyn_grp6(void) {
	dyn_get_modrm();
	switch (decode.modrm.reg) {
		case 0x00:	// SLDT
		case 0x01:	// STR
			if (decode.modrm.reg==0) gen_call_function_raw(CPU_SLDT);
			else gen_call_function_raw(CPU_STR);
			if (decode.modrm.mod<3) {
				dyn_fill_ea(FC_ADDR);
				dyn_write_word(FC_ADDR,FC_RETOP,false);
			} else {
				MOV_REG_WORD16_FROM_HOST_REG(FC_RETOP,decode.modrm.rm);
			}
			break;
		case 0x02:	// LLDT
		case 0x03:	// LTR
		case 0x04:	// VERR
		case 0x05:	// VERW
			if (decode.modrm.mod<3) {
				dyn_fill_ea(FC_ADDR);
				dyn_read_word(FC_ADDR,FC_RETOP,false);
			} else {
				MOV_REG_WORD16_TO_HOST_REG(FC_RETOP,decode.modrm.rm);
			}
			gen_extend_word(false,FC_RETOP);
			switch (decode.modrm.reg) {
				case 0x02:	// LLDT
//					if (cpu.cpl) return CPU_PrepareException(EXCEPTION_GP,0);
					if (cpu.cpl) E_Exit("lldt cpl>0");
					gen_call_function_R(CPU_LLDT,FC_RETOP);
					dyn_check_exception(FC_RETOP);
					break;
				case 0x03:	// LTR
//					if (cpu.cpl) return CPU_PrepareException(EXCEPTION_GP,0);
					if (cpu.cpl) E_Exit("ltr cpl>0");
					gen_call_function_R(CPU_LTR,FC_RETOP);
					dyn_check_exception(FC_RETOP);
					break;
				case 0x04:	// VERR
					gen_call_function_R(CPU_VERR,FC_RETOP);
					break;
				case 0x05:	// VERW
					gen_call_function_R(CPU_VERW,FC_RETOP);
					break;
			}
			break;
		default: IllegalOptionDynrec("dyn_grp6");
	}
	return false;
}

static bool dyn_grp7(void) {
	dyn_get_modrm();
	if (decode.modrm.mod<3) {
		switch (decode.modrm.reg) {
			case 0x00:	// SGDT
				gen_call_function_raw(CPU_SGDT_limit);
				dyn_fill_ea(FC_ADDR);
				gen_protect_addr_reg();
				dyn_write_word(FC_ADDR,FC_RETOP,false);
				gen_call_function_raw(CPU_SGDT_base);
				gen_restore_addr_reg();
				gen_add_imm(FC_ADDR,2);
				dyn_write_word(FC_ADDR,FC_RETOP,true);
				break;
			case 0x01:	// SIDT
				gen_call_function_raw(CPU_SIDT_limit);
				dyn_fill_ea(FC_ADDR);
				gen_protect_addr_reg();
				dyn_write_word(FC_ADDR,FC_RETOP,false);
				gen_call_function_raw(CPU_SIDT_base);
				gen_restore_addr_reg();
				gen_add_imm(FC_ADDR,2);
				dyn_write_word(FC_ADDR,FC_RETOP,true);
				break;
			case 0x02:	// LGDT
			case 0x03:	// LIDT
//				if (cpu.pmode && cpu.cpl) EXCEPTION(EXCEPTION_GP);
				if (cpu.pmode && cpu.cpl) IllegalOptionDynrec("lgdt nonprivileged");
				dyn_fill_ea(FC_ADDR);
				gen_protect_addr_reg();
				dyn_read_word(FC_ADDR,FC_OP1,false);
				gen_extend_word(false,FC_OP1);
				gen_protect_reg(FC_OP1);

				gen_restore_addr_reg();
				gen_add_imm(FC_ADDR,2);
				dyn_read_word(FC_ADDR,FC_OP2,true);
				if (!decode.big_op) gen_and_imm(FC_OP2,0xffffff);

				gen_restore_reg(FC_OP1);
				if (decode.modrm.reg==2) gen_call_function_RR(CPU_LGDT,FC_OP1,FC_OP2);
				else gen_call_function_RR(CPU_LIDT,FC_OP1,FC_OP2);
				break;
			case 0x04:	// SMSW
				gen_call_function_raw(CPU_SMSW);
				dyn_fill_ea(FC_ADDR);
				dyn_write_word(FC_ADDR,FC_RETOP,false);
				break;
			case 0x06:	// LMSW
				dyn_fill_ea(FC_ADDR);
				dyn_read_word(FC_ADDR,FC_RETOP,false);
				gen_call_function_R(CPU_LMSW,FC_RETOP);
				dyn_check_exception(FC_RETOP);
				dyn_set_eip_end();
				dyn_reduce_cycles();
				dyn_return(BR_Normal);
				dyn_closeblock();
				return true;
			case 0x07:	// INVLPG
//				if (cpu.pmode && cpu.cpl) EXCEPTION(EXCEPTION_GP);
				if (cpu.pmode && cpu.cpl) IllegalOptionDynrec("invlpg nonprivileged");
				gen_call_function_raw(PAGING_ClearTLB);
				break;
			default: IllegalOptionDynrec("dyn_grp7_1");
		}
	} else {
		switch (decode.modrm.reg) {
			case 0x04:	// SMSW
				gen_call_function_raw(CPU_SMSW);
				MOV_REG_WORD16_FROM_HOST_REG(FC_RETOP,decode.modrm.rm);
				break;
			case 0x06:	// LMSW
				MOV_REG_WORD16_TO_HOST_REG(FC_RETOP,decode.modrm.rm);
				gen_call_function_R(CPU_LMSW,FC_RETOP);
				dyn_check_exception(FC_RETOP);
				dyn_set_eip_end();
				dyn_reduce_cycles();
				dyn_return(BR_Normal);
				dyn_closeblock();
				return true;
			default: IllegalOptionDynrec("dyn_grp7_2");
		}
	}
	return false;
}


/*
static void dyn_larlsl(bool is_lar) {
	dyn_get_modrm();
	if (decode.modrm.mod<3) {
		dyn_fill_ea(FC_ADDR);
		dyn_read_word(FC_ADDR,FC_RETOP,false);
	} else {
		MOV_REG_WORD16_TO_HOST_REG(FC_RETOP,decode.modrm.rm);
	}
	gen_extend_word(false,FC_RETOP);
	if (is_lar) gen_call_function((void*)CPU_LAR,"%R%A",FC_RETOP,(DRC_PTR_SIZE_IM)&core_dynrec.readdata);
	else gen_call_function((void*)CPU_LSL,"%R%A",FC_RETOP,(DRC_PTR_SIZE_IM)&core_dynrec.readdata);
	DRC_PTR_SIZE_IM brnz=gen_create_branch_on_nonzero(FC_RETOP,true);
	gen_mov_word_to_reg(FC_OP2,&core_dynrec.readdata,true);
	MOV_REG_WORD_FROM_HOST_REG(FC_OP2,decode.modrm.reg,decode.big_op);
	gen_fill_branch(brnz);
}
*/


static void dyn_mov_from_crx(void) {
	dyn_get_modrm();
	gen_call_function_IA(CPU_READ_CRX,decode.modrm.reg,(DRC_PTR_SIZE_IM)&core_dynrec.readdata);
	dyn_check_exception(FC_RETOP);
	gen_mov_word_to_reg(FC_OP2,&core_dynrec.readdata,true);
	MOV_REG_WORD32_FROM_HOST_REG(FC_OP2,decode.modrm.rm);
}

static void dyn_mov_to_crx(void) {
	dyn_get_modrm();
	MOV_REG_WORD32_TO_HOST_REG(FC_RETOP,decode.modrm.rm);
	gen_call_function_IR(CPU_WRITE_CRX,decode.modrm.reg,FC_RETOP);
	dyn_check_exception(FC_RETOP);
	dyn_set_eip_end();
	dyn_reduce_cycles();
	dyn_return(BR_Normal);
	dyn_closeblock();
}


static void dyn_cbw(void) {
	if (decode.big_op) {
		MOV_REG_WORD16_TO_HOST_REG(FC_OP1,DRC_REG_EAX);
		gen_call_function_raw(dynrec_cwde);
		MOV_REG_WORD32_FROM_HOST_REG(FC_RETOP,DRC_REG_EAX);
	} else {
		MOV_REG_BYTE_TO_HOST_REG_LOW_CANUSEWORD(FC_OP1,DRC_REG_EAX,0);
		gen_call_function_raw(dynrec_cbw);
		MOV_REG_WORD16_FROM_HOST_REG(FC_RETOP,DRC_REG_EAX);
	}
}

static void dyn_cwd(void) {
	MOV_REG_WORD_TO_HOST_REG(FC_OP1,DRC_REG_EAX,decode.big_op);
	if (decode.big_op) {
		gen_call_function_raw(dynrec_cdq);
		MOV_REG_WORD32_FROM_HOST_REG(FC_RETOP,DRC_REG_EDX);
	} else {
		gen_call_function_raw(dynrec_cwd);
		MOV_REG_WORD16_FROM_HOST_REG(FC_RETOP,DRC_REG_EDX);
	}
}

static void dyn_sahf(void) {
	MOV_REG_WORD16_TO_HOST_REG(FC_OP1,DRC_REG_EAX);
	gen_call_function_raw(dynrec_sahf);
	InvalidateFlags();
}

static void dyn_exit_link(const int32_t eip_change)
{
	gen_add_direct_word(&reg_eip, (decode.code - decode.code_start) + eip_change, decode.big_op);
	dyn_reduce_cycles();
	dyn_jmp_link(0, (uint32_t) (decode.code - decode.code_start) + eip_change);
	dyn_closeblock();
}

static void dyn_branch_link(const Bitu index, const uint32_t delta)
{
#ifdef DRC_LINK_BUDGET
	if (decode.block->page.carries_budget)
		region_charge_link(index, delta);
	else
#endif
		gen_add_direct_word(&reg_eip, delta, decode.big_op);
	dyn_jmp_link(index, delta);
}

static void dyn_branched_exit(const BranchTypes btype, const int32_t eip_add)
{
	const uint32_t eip_base = decode.code - decode.code_start;
	DRC_PTR_SIZE_IM data;
	const bool fused = region_branch(btype, data, eip_base + eip_add == 0);
	if (!fused) {
		dyn_reduce_cycles();
		bool taken_if_zero = false;
		if (dyn_branchflag_from_result(btype, taken_if_zero)) {
			data = taken_if_zero ? gen_create_branch_on_zero(FC_RETOP, true)
			                     : gen_create_branch_on_nonzero(FC_RETOP, true);
		} else {
			dyn_branchflag_to_reg(btype);
			data = gen_create_branch_on_nonzero(FC_RETOP, true);
		}
	}

	// Branch not taken
	dyn_branch_link(0, eip_base);
	gen_fill_branch(data);

	// Branch taken
	if (fused)
		region_loop_backedge();
	dyn_branch_link(1, eip_base + eip_add);
	dyn_closeblock();
}

/*
static void dyn_set_byte_on_condition(BranchTypes btype) {
	dyn_get_modrm();
	dyn_branchflag_to_reg(btype);
	gen_and_imm(FC_RETOP,1);
	if (decode.modrm.mod<3) {
		dyn_fill_ea(FC_ADDR);
		dyn_write_byte(FC_ADDR,FC_RETOP);
	} else {
		MOV_REG_BYTE_FROM_HOST_REG_LOW(FC_RETOP,decode.modrm.rm&3,(decode.modrm.rm>>2)&1);
	}
}
*/

static void dyn_loop(const LoopTypes type)
{
	dyn_reduce_cycles();
	const int8_t eip_add = (int8_t) decode_fetchb();
	const uint32_t eip_base = decode.code - decode.code_start;
	DRC_PTR_SIZE_IM branch1 = 0;
	DRC_PTR_SIZE_IM branch2 = 0;
	switch (type) {
		case LOOP_E:
			dyn_branchflag_to_reg(BR_NZ);
			branch1 = gen_create_branch_on_nonzero(FC_RETOP, true);
			break;
		case LOOP_NE:
			dyn_branchflag_to_reg(BR_Z);
			branch1 = gen_create_branch_on_nonzero(FC_RETOP, true);
			break;
		default:
			break;
	}
	switch (type) {
		case LOOP_E:
		case LOOP_NE:
		case LOOP_NONE:
			MOV_REG_WORD_TO_HOST_REG(FC_OP1, DRC_REG_ECX, decode.big_addr);
			gen_add_imm(FC_OP1, (uint32_t) (-1));
			MOV_REG_WORD_FROM_HOST_REG(FC_OP1, DRC_REG_ECX, decode.big_addr);
			branch2 = gen_create_branch_on_zero(FC_OP1, decode.big_addr);
			break;
		case LOOP_JCXZ:
			MOV_REG_WORD_TO_HOST_REG(FC_OP1, DRC_REG_ECX, decode.big_addr);
			branch2 = gen_create_branch_on_nonzero(FC_OP1, decode.big_addr);
			break;
		default:
			break;
	}
	gen_add_direct_word(&reg_eip, eip_base + eip_add, true);
	dyn_jmp_link(0, eip_base + eip_add);
	if (branch1) {
		gen_fill_branch(branch1);
		MOV_REG_WORD_TO_HOST_REG(FC_OP1, DRC_REG_ECX, decode.big_addr);
		gen_add_imm(FC_OP1, (uint32_t) (-1));
		MOV_REG_WORD_FROM_HOST_REG(FC_OP1, DRC_REG_ECX, decode.big_addr);
	}
	// Branch taken
	gen_fill_branch(branch2);
	gen_add_direct_word(&reg_eip, eip_base, decode.big_op);
	dyn_jmp_link(1, eip_base);
	dyn_closeblock();
}

static void dyn_ret_near(const uint16_t bytes)
{
	const bool lifted = region_ret_near(bytes);
	dyn_reduce_cycles();

	if (!lifted) {
		if (decode.big_op)
			dyn_pop_dword_call();
		else {
			dyn_pop_word_call();
			gen_extend_word(false, FC_RETOP);
		}
		gen_mov_word_from_reg(FC_RETOP, decode.big_op ? (void *) (&reg_eip) : (void *) (&reg_ip),
		                      true);

		if (bytes)
			gen_add_direct_word(&reg_esp, bytes, true);
	}
	dyn_return_via_lookup();
	dyn_closeblock();
}

static void dyn_call_near_imm(void)
{
	const int32_t imm = decode.big_op ? static_cast<int32_t>(decode_fetchd())
	                                  : static_cast<int16_t>(decode_fetchw());

	if (!region_call_near((uint32_t) (decode.code - decode.code_start), (uint32_t) imm)) {
		dyn_set_eip_end(FC_OP1);
		if (decode.big_op)
			dyn_push_dword_call();
		else
			dyn_push_word_call();

		dyn_set_eip_end(FC_OP1, imm);
		gen_mov_word_from_reg(FC_OP1, decode.big_op ? (void *) (&reg_eip) : (void *) (&reg_ip),
		                      decode.big_op);
	}

	dyn_reduce_cycles();
	dyn_jmp_link(0, (uint32_t) (decode.code - decode.code_start) + imm);
	dyn_closeblock();
}

static void dyn_ret_far(Bitu bytes)
{
	dyn_reduce_cycles();
	dyn_set_eip_last_end(FC_RETOP);
	gen_call_function_IIR(CPU_RET,decode.big_op,bytes,FC_RETOP);
	dyn_return_via_lookup();
	dyn_closeblock();
}

static void dyn_call_far_imm(void) {
	Bitu sel,off;
	off=decode.big_op ? decode_fetchd() : decode_fetchw();
	sel=decode_fetchw();
	dyn_reduce_cycles();
	dyn_set_eip_last_end(FC_RETOP);
	gen_call_function_IIIR(CPU_CALL,decode.big_op,sel,off,FC_RETOP);
	dyn_return_via_lookup();
	dyn_closeblock();
}

static void dyn_jmp_far_imm(void) {
    uint16_t sel;
    uint32_t off;
	off=decode.big_op ? decode_fetchd() : decode_fetchw();
	sel=decode_fetchw();
	dyn_reduce_cycles();
	dyn_set_eip_last_end(FC_RETOP);
	gen_call_function_IIIR(CPU_JMP,decode.big_op,sel,off,FC_RETOP);
	dyn_return_via_lookup();
	dyn_closeblock();
}

static void dyn_iret(void) {
	dyn_reduce_cycles();
	dyn_set_eip_last_end(FC_RETOP);
	gen_call_function_IR(CPU_IRET,decode.big_op,FC_RETOP);
	dyn_return(BR_Iret);
	dyn_closeblock();
}

#if !(C_DEBUG)
static void dyn_interrupt(uint8_t num) {
	dyn_reduce_cycles();
	dyn_set_eip_last_end(FC_RETOP);
	gen_call_function_IIR(CPU_Interrupt,num,CPU_INT_SOFTWARE,FC_RETOP);
	dyn_return_via_lookup();
	dyn_closeblock();
}
#endif


static void dyn_string(StringOps op) {
	if (decode.rep) MOV_REG_WORD_TO_HOST_REG(FC_OP1,DRC_REG_ECX,decode.big_addr);
	else gen_mov_dword_to_reg_imm(FC_OP1,1);
	gen_mov_word_to_reg(FC_OP2,&cpu.direction,true);
	uint8_t di_base_addr=decode.seg_prefix_used ? decode.seg_prefix : DRC_SEG_DS;
	switch (op) {
		case STR_MOVSB:
			if (decode.big_addr) gen_call_function_mm(dynrec_movsb_dword,(Bitu)DRCD_SEG_PHYS(di_base_addr),(Bitu)DRCD_SEG_PHYS(DRC_SEG_ES));
			else gen_call_function_mm(dynrec_movsb_word,(Bitu)DRCD_SEG_PHYS(di_base_addr),(Bitu)DRCD_SEG_PHYS(DRC_SEG_ES));
			break;
		case STR_MOVSW:
			if (decode.big_addr) gen_call_function_mm(dynrec_movsw_dword,(Bitu)DRCD_SEG_PHYS(di_base_addr),(Bitu)DRCD_SEG_PHYS(DRC_SEG_ES));
			else gen_call_function_mm(dynrec_movsw_word,(Bitu)DRCD_SEG_PHYS(di_base_addr),(Bitu)DRCD_SEG_PHYS(DRC_SEG_ES));
			break;
		case STR_MOVSD:
			if (decode.big_addr) gen_call_function_mm(dynrec_movsd_dword,(Bitu)DRCD_SEG_PHYS(di_base_addr),(Bitu)DRCD_SEG_PHYS(DRC_SEG_ES));
			else gen_call_function_mm(dynrec_movsd_word,(Bitu)DRCD_SEG_PHYS(di_base_addr),(Bitu)DRCD_SEG_PHYS(DRC_SEG_ES));
			break;

		case STR_LODSB:
			if (decode.big_addr) gen_call_function_m(dynrec_lodsb_dword,(Bitu)DRCD_SEG_PHYS(di_base_addr));
			else gen_call_function_m(dynrec_lodsb_word,(Bitu)DRCD_SEG_PHYS(di_base_addr));
			break;
		case STR_LODSW:
			if (decode.big_addr) gen_call_function_m(dynrec_lodsw_dword,(Bitu)DRCD_SEG_PHYS(di_base_addr));
			else gen_call_function_m(dynrec_lodsw_word,(Bitu)DRCD_SEG_PHYS(di_base_addr));
			break;
		case STR_LODSD:
			if (decode.big_addr) gen_call_function_m(dynrec_lodsd_dword,(Bitu)DRCD_SEG_PHYS(di_base_addr));
			else gen_call_function_m(dynrec_lodsd_word,(Bitu)DRCD_SEG_PHYS(di_base_addr));
			break;

		case STR_STOSB:
			if (decode.big_addr) gen_call_function_m(dynrec_stosb_dword,(Bitu)DRCD_SEG_PHYS(DRC_SEG_ES));
			else gen_call_function_m(dynrec_stosb_word,(Bitu)DRCD_SEG_PHYS(DRC_SEG_ES));
			break;
		case STR_STOSW:
			if (decode.big_addr) gen_call_function_m(dynrec_stosw_dword,(Bitu)DRCD_SEG_PHYS(DRC_SEG_ES));
			else gen_call_function_m(dynrec_stosw_word,(Bitu)DRCD_SEG_PHYS(DRC_SEG_ES));
			break;
		case STR_STOSD:
			if (decode.big_addr) gen_call_function_m(dynrec_stosd_dword,(Bitu)DRCD_SEG_PHYS(DRC_SEG_ES));
			else gen_call_function_m(dynrec_stosd_word,(Bitu)DRCD_SEG_PHYS(DRC_SEG_ES));
			break;
		default: IllegalOptionDynrec("dyn_string");
	}
	if (decode.rep) MOV_REG_WORD_FROM_HOST_REG(FC_RETOP,DRC_REG_ECX,decode.big_addr);

	if (op<STR_SCASB) {
		// those string operations are allowed for premature termination
		// when not enough cycles left
		if (!decode.big_addr) gen_extend_word(false,FC_RETOP);
		const Bitu i=dyn_add_save_info(string_break,gen_create_branch_long_nonzero(FC_RETOP,true));
		save_info_dynrec[i].eip_change=decode.op_start-decode.code_start;
	}
}


static void dyn_read_port_byte_direct(uint8_t port) {
	gen_mov_dword_to_reg_imm(FC_OP1,port);
	gen_call_function_raw(dynrec_io_readB);
	dyn_check_exception(FC_RETOP);
}

static void dyn_read_port_word_direct(uint8_t port) {
    gen_mov_dword_to_reg_imm(FC_OP1, port);
    if(decode.big_op)
        gen_call_function_raw(dynrec_io_readD);
    else
        gen_call_function_raw(dynrec_io_readW);
    dyn_check_exception(FC_RETOP);
}

static void dyn_write_port_byte_direct(uint8_t port) {
	gen_mov_dword_to_reg_imm(FC_OP1,port);
	gen_call_function_raw(dynrec_io_writeB);
	dyn_check_exception(FC_RETOP);
}

static void dyn_write_port_word_direct(uint8_t port) {
    gen_mov_dword_to_reg_imm(FC_OP1, port);
    if(decode.big_op)
        gen_call_function_raw(dynrec_io_writeD);
    else
        gen_call_function_raw(dynrec_io_writeW);
    dyn_check_exception(FC_RETOP);
}


static void dyn_read_port_byte(void) {
	MOV_REG_WORD16_TO_HOST_REG(FC_OP1,DRC_REG_EDX);
	gen_extend_word(false,FC_OP1);
	gen_call_function_raw(dynrec_io_readB);
	dyn_check_exception(FC_RETOP);
}

static void dyn_read_port_word(void) {
    MOV_REG_WORD16_TO_HOST_REG(FC_OP1, DRC_REG_EDX);
    gen_extend_word(false, FC_OP1);
    if(decode.big_op)
        gen_call_function_raw(dynrec_io_readD);
    else
        gen_call_function_raw(dynrec_io_readW);
    dyn_check_exception(FC_RETOP);
}

static void dyn_write_port_byte(void) {
	MOV_REG_WORD16_TO_HOST_REG(FC_OP1,DRC_REG_EDX);
	gen_extend_word(false,FC_OP1);
	gen_call_function_raw(dynrec_io_writeB);
	dyn_check_exception(FC_RETOP);
}

static void dyn_write_port_word(void) {
    MOV_REG_WORD16_TO_HOST_REG(FC_OP1, DRC_REG_EDX);
    gen_extend_word(false, FC_OP1);
    if(decode.big_op)
        gen_call_function_raw(dynrec_io_writeD);
    else
        gen_call_function_raw(dynrec_io_writeW);
    dyn_check_exception(FC_RETOP);
}


static void dyn_enter(void) {
	Bitu bytes=decode_fetchw();
	Bitu level=decode_fetchb();
	gen_call_function_III(CPU_ENTER,decode.big_op,bytes,level);
}

static void dynrec_leave_word(void) {
	reg_esp&=cpu.stack.notmask;
	reg_esp|=(reg_ebp&cpu.stack.mask);
	reg_bp=CPU_Pop16();
}

static void dynrec_leave_dword(void) {
	reg_esp&=cpu.stack.notmask;
	reg_esp|=(reg_ebp&cpu.stack.mask);
	reg_ebp=CPU_Pop32();
}

static void dyn_leave(void) {
	if (decode.big_op) gen_call_function_raw(dynrec_leave_dword);
	else gen_call_function_raw(dynrec_leave_word);
}


static void dynrec_pusha_word(void) {
	uint16_t old_sp=reg_sp;
	CPU_Push16(reg_ax);CPU_Push16(reg_cx);CPU_Push16(reg_dx);CPU_Push16(reg_bx);
	CPU_Push16(old_sp);CPU_Push16(reg_bp);CPU_Push16(reg_si);CPU_Push16(reg_di);
}

static void dynrec_pusha_dword(void) {
	uint32_t tmpesp = reg_esp;
	CPU_Push32(reg_eax);CPU_Push32(reg_ecx);CPU_Push32(reg_edx);CPU_Push32(reg_ebx);
	CPU_Push32(tmpesp);CPU_Push32(reg_ebp);CPU_Push32(reg_esi);CPU_Push32(reg_edi);
}

static void dynrec_popa_word(void) {
	reg_di=CPU_Pop16();reg_si=CPU_Pop16();
	reg_bp=CPU_Pop16();CPU_Pop16();		//Don't save SP
	reg_bx=CPU_Pop16();reg_dx=CPU_Pop16();
	reg_cx=CPU_Pop16();reg_ax=CPU_Pop16();
}

static void dynrec_popa_dword(void) {
	reg_edi=CPU_Pop32();reg_esi=CPU_Pop32();reg_ebp=CPU_Pop32();CPU_Pop32();	//Don't save ESP
	reg_ebx=CPU_Pop32();reg_edx=CPU_Pop32();reg_ecx=CPU_Pop32();reg_eax=CPU_Pop32();
}
