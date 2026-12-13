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



static uint8_t DRC_CALL_CONV dynrec_add_byte(uint8_t op1,uint8_t op2) DRC_FC;
static uint8_t DRC_CALL_CONV dynrec_add_byte(uint8_t op1,uint8_t op2) {
	lf_var1b=op1;
	lf_var2b=op2;
	lf_resb=(uint8_t)(lf_var1b+lf_var2b);
	lflags.type=t_ADDb;
	return lf_resb;
}

static uint8_t DRC_CALL_CONV dynrec_add_byte_simple(uint8_t op1,uint8_t op2) DRC_FC;
static uint8_t DRC_CALL_CONV dynrec_add_byte_simple(uint8_t op1,uint8_t op2) {
	return op1+op2;
}

static uint8_t DRC_CALL_CONV dynrec_adc_byte(uint8_t op1,uint8_t op2) DRC_FC;
static uint8_t DRC_CALL_CONV dynrec_adc_byte(uint8_t op1,uint8_t op2) {
	lflags.oldcf=get_CF()!=0;
	lf_var1b=op1;
	lf_var2b=op2;
	lf_resb=(uint8_t)(lf_var1b+lf_var2b+lflags.oldcf);
	lflags.type=t_ADCb;
	return lf_resb;
}

static uint8_t DRC_CALL_CONV dynrec_adc_byte_simple(uint8_t op1,uint8_t op2) DRC_FC;
static uint8_t DRC_CALL_CONV dynrec_adc_byte_simple(uint8_t op1,uint8_t op2) {
	return (uint8_t)(op1+op2+(Bitu)(get_CF()!=0));
}

static uint8_t DRC_CALL_CONV dynrec_sub_byte(uint8_t op1,uint8_t op2) DRC_FC;
static uint8_t DRC_CALL_CONV dynrec_sub_byte(uint8_t op1,uint8_t op2) {
	lf_var1b=op1;
	lf_var2b=op2;
	lf_resb=(uint8_t)(lf_var1b-lf_var2b);
	lflags.type=t_SUBb;
	return lf_resb;
}

static uint8_t DRC_CALL_CONV dynrec_sub_byte_simple(uint8_t op1,uint8_t op2) DRC_FC;
static uint8_t DRC_CALL_CONV dynrec_sub_byte_simple(uint8_t op1,uint8_t op2) {
	return op1-op2;
}

static uint8_t DRC_CALL_CONV dynrec_sbb_byte(uint8_t op1,uint8_t op2) DRC_FC;
static uint8_t DRC_CALL_CONV dynrec_sbb_byte(uint8_t op1,uint8_t op2) {
	lflags.oldcf=get_CF()!=0;
	lf_var1b=op1;
	lf_var2b=op2;
	lf_resb=(uint8_t)(lf_var1b-(lf_var2b+lflags.oldcf));
	lflags.type=t_SBBb;
	return lf_resb;
}

static uint8_t DRC_CALL_CONV dynrec_sbb_byte_simple(uint8_t op1,uint8_t op2) DRC_FC;
static uint8_t DRC_CALL_CONV dynrec_sbb_byte_simple(uint8_t op1,uint8_t op2) {
	return (uint8_t)(op1-(op2+(Bitu)(get_CF()!=0)));
}

static void DRC_CALL_CONV dynrec_cmp_byte(uint8_t op1,uint8_t op2) DRC_FC;
static void DRC_CALL_CONV dynrec_cmp_byte(uint8_t op1,uint8_t op2) {
	lf_var1b=op1;
	lf_var2b=op2;
	lf_resb=(uint8_t)(lf_var1b-lf_var2b);
	lflags.type=t_CMPb;
}

static void DRC_CALL_CONV dynrec_cmp_byte_simple(uint8_t op1,uint8_t op2) DRC_FC;
static void DRC_CALL_CONV dynrec_cmp_byte_simple(uint8_t op1,uint8_t op2) {
	(void)op1;
	(void)op2;
}

static uint8_t DRC_CALL_CONV dynrec_xor_byte(uint8_t op1,uint8_t op2) DRC_FC;
static uint8_t DRC_CALL_CONV dynrec_xor_byte(uint8_t op1,uint8_t op2) {
	lf_var1b=op1;
	lf_var2b=op2;
	lf_resb=lf_var1b ^ lf_var2b;
	lflags.type=t_XORb;
	return lf_resb;
}

static uint8_t DRC_CALL_CONV dynrec_xor_byte_simple(uint8_t op1,uint8_t op2) DRC_FC;
static uint8_t DRC_CALL_CONV dynrec_xor_byte_simple(uint8_t op1,uint8_t op2) {
	return op1 ^ op2;
}

static uint8_t DRC_CALL_CONV dynrec_and_byte(uint8_t op1,uint8_t op2) DRC_FC;
static uint8_t DRC_CALL_CONV dynrec_and_byte(uint8_t op1,uint8_t op2) {
	lf_var1b=op1;
	lf_var2b=op2;
	lf_resb=lf_var1b & lf_var2b;
	lflags.type=t_ANDb;
	return lf_resb;
}

static uint8_t DRC_CALL_CONV dynrec_and_byte_simple(uint8_t op1,uint8_t op2) DRC_FC;
static uint8_t DRC_CALL_CONV dynrec_and_byte_simple(uint8_t op1,uint8_t op2) {
	return op1 & op2;
}

static uint8_t DRC_CALL_CONV dynrec_or_byte(uint8_t op1,uint8_t op2) DRC_FC;
static uint8_t DRC_CALL_CONV dynrec_or_byte(uint8_t op1,uint8_t op2) {
	lf_var1b=op1;
	lf_var2b=op2;
	lf_resb=lf_var1b | lf_var2b;
	lflags.type=t_ORb;
	return lf_resb;
}

static uint8_t DRC_CALL_CONV dynrec_or_byte_simple(uint8_t op1,uint8_t op2) DRC_FC;
static uint8_t DRC_CALL_CONV dynrec_or_byte_simple(uint8_t op1,uint8_t op2) {
	return op1 | op2;
}

static void DRC_CALL_CONV dynrec_test_byte(uint8_t op1,uint8_t op2) DRC_FC;
static void DRC_CALL_CONV dynrec_test_byte(uint8_t op1,uint8_t op2) {
	lf_var1b=op1;
	lf_var2b=op2;
	lf_resb=lf_var1b & lf_var2b;
	lflags.type=t_TESTb;
}

static void DRC_CALL_CONV dynrec_test_byte_simple(uint8_t op1,uint8_t op2) DRC_FC;
static void DRC_CALL_CONV dynrec_test_byte_simple(uint8_t op1,uint8_t op2) {
	(void)op1;
	(void)op2;
}

static uint16_t DRC_CALL_CONV dynrec_add_word(uint16_t op1,uint16_t op2) DRC_FC;
static uint16_t DRC_CALL_CONV dynrec_add_word(uint16_t op1,uint16_t op2) {
	lf_var1w=op1;
	lf_var2w=op2;
	lf_resw=(uint16_t)(lf_var1w+lf_var2w);
	lflags.type=t_ADDw;
	return lf_resw;
}

static uint16_t DRC_CALL_CONV dynrec_add_word_simple(uint16_t op1,uint16_t op2) DRC_FC;
static uint16_t DRC_CALL_CONV dynrec_add_word_simple(uint16_t op1,uint16_t op2) {
	return op1+op2;
}

static uint16_t DRC_CALL_CONV dynrec_adc_word(uint16_t op1,uint16_t op2) DRC_FC;
static uint16_t DRC_CALL_CONV dynrec_adc_word(uint16_t op1,uint16_t op2) {
	lflags.oldcf=get_CF()!=0;
	lf_var1w=op1;
	lf_var2w=op2;
	lf_resw=(uint16_t)(lf_var1w+lf_var2w+lflags.oldcf);
	lflags.type=t_ADCw;
	return lf_resw;
}

static uint16_t DRC_CALL_CONV dynrec_adc_word_simple(uint16_t op1,uint16_t op2) DRC_FC;
static uint16_t DRC_CALL_CONV dynrec_adc_word_simple(uint16_t op1,uint16_t op2) {
	return (uint16_t)(op1+op2+(Bitu)(get_CF()!=0));
}

static uint16_t DRC_CALL_CONV dynrec_sub_word(uint16_t op1,uint16_t op2) DRC_FC;
static uint16_t DRC_CALL_CONV dynrec_sub_word(uint16_t op1,uint16_t op2) {
	lf_var1w=op1;
	lf_var2w=op2;
	lf_resw=(uint16_t)(lf_var1w-lf_var2w);
	lflags.type=t_SUBw;
	return lf_resw;
}

static uint16_t DRC_CALL_CONV dynrec_sub_word_simple(uint16_t op1,uint16_t op2) DRC_FC;
static uint16_t DRC_CALL_CONV dynrec_sub_word_simple(uint16_t op1,uint16_t op2) {
	return op1-op2;
}

static uint16_t DRC_CALL_CONV dynrec_sbb_word(uint16_t op1,uint16_t op2) DRC_FC;
static uint16_t DRC_CALL_CONV dynrec_sbb_word(uint16_t op1,uint16_t op2) {
	lflags.oldcf=get_CF()!=0;
	lf_var1w=op1;
	lf_var2w=op2;
	lf_resw=(uint16_t)(lf_var1w-(lf_var2w+lflags.oldcf));
	lflags.type=t_SBBw;
	return lf_resw;
}

static uint16_t DRC_CALL_CONV dynrec_sbb_word_simple(uint16_t op1,uint16_t op2) DRC_FC;
static uint16_t DRC_CALL_CONV dynrec_sbb_word_simple(uint16_t op1,uint16_t op2) {
	return (uint16_t)(op1-(op2+(Bitu)(get_CF()!=0)));
}

static void DRC_CALL_CONV dynrec_cmp_word(uint16_t op1,uint16_t op2) DRC_FC;
static void DRC_CALL_CONV dynrec_cmp_word(uint16_t op1,uint16_t op2) {
	lf_var1w=op1;
	lf_var2w=op2;
	lf_resw=(uint16_t)(lf_var1w-lf_var2w);
	lflags.type=t_CMPw;
}

static void DRC_CALL_CONV dynrec_cmp_word_simple(uint16_t op1,uint16_t op2) DRC_FC;
static void DRC_CALL_CONV dynrec_cmp_word_simple(uint16_t op1,uint16_t op2) {
	(void)op1;
	(void)op2;
}

static uint16_t DRC_CALL_CONV dynrec_xor_word(uint16_t op1,uint16_t op2) DRC_FC;
static uint16_t DRC_CALL_CONV dynrec_xor_word(uint16_t op1,uint16_t op2) {
	lf_var1w=op1;
	lf_var2w=op2;
	lf_resw=lf_var1w ^ lf_var2w;
	lflags.type=t_XORw;
	return lf_resw;
}

static uint16_t DRC_CALL_CONV dynrec_xor_word_simple(uint16_t op1,uint16_t op2) DRC_FC;
static uint16_t DRC_CALL_CONV dynrec_xor_word_simple(uint16_t op1,uint16_t op2) {
	return op1 ^ op2;
}

static uint16_t DRC_CALL_CONV dynrec_and_word(uint16_t op1,uint16_t op2) DRC_FC;
static uint16_t DRC_CALL_CONV dynrec_and_word(uint16_t op1,uint16_t op2) {
	lf_var1w=op1;
	lf_var2w=op2;
	lf_resw=lf_var1w & lf_var2w;
	lflags.type=t_ANDw;
	return lf_resw;
}

static uint16_t DRC_CALL_CONV dynrec_and_word_simple(uint16_t op1,uint16_t op2) DRC_FC;
static uint16_t DRC_CALL_CONV dynrec_and_word_simple(uint16_t op1,uint16_t op2) {
	return op1 & op2;
}

static uint16_t DRC_CALL_CONV dynrec_or_word(uint16_t op1,uint16_t op2) DRC_FC;
static uint16_t DRC_CALL_CONV dynrec_or_word(uint16_t op1,uint16_t op2) {
	lf_var1w=op1;
	lf_var2w=op2;
	lf_resw=lf_var1w | lf_var2w;
	lflags.type=t_ORw;
	return lf_resw;
}

static uint16_t DRC_CALL_CONV dynrec_or_word_simple(uint16_t op1,uint16_t op2) DRC_FC;
static uint16_t DRC_CALL_CONV dynrec_or_word_simple(uint16_t op1,uint16_t op2) {
	return op1 | op2;
}

static void DRC_CALL_CONV dynrec_test_word(uint16_t op1,uint16_t op2) DRC_FC;
static void DRC_CALL_CONV dynrec_test_word(uint16_t op1,uint16_t op2) {
	lf_var1w=op1;
	lf_var2w=op2;
	lf_resw=lf_var1w & lf_var2w;
	lflags.type=t_TESTw;
}

static void DRC_CALL_CONV dynrec_test_word_simple(uint16_t op1,uint16_t op2) DRC_FC;
static void DRC_CALL_CONV dynrec_test_word_simple(uint16_t op1,uint16_t op2) {
	(void)op1;
	(void)op2;
}

static uint32_t DRC_CALL_CONV dynrec_add_dword(uint32_t op1,uint32_t op2) DRC_FC;
static uint32_t DRC_CALL_CONV dynrec_add_dword(uint32_t op1,uint32_t op2) {
	lf_var1d=op1;
	lf_var2d=op2;
	lf_resd=lf_var1d+lf_var2d;
	lflags.type=t_ADDd;
	return lf_resd;
}

static uint32_t DRC_CALL_CONV dynrec_add_dword_simple(uint32_t op1,uint32_t op2) DRC_FC;
static uint32_t DRC_CALL_CONV dynrec_add_dword_simple(uint32_t op1,uint32_t op2) {
	return op1 + op2;
}

static uint32_t DRC_CALL_CONV dynrec_adc_dword(uint32_t op1,uint32_t op2) DRC_FC;
static uint32_t DRC_CALL_CONV dynrec_adc_dword(uint32_t op1,uint32_t op2) {
	lflags.oldcf=get_CF()!=0;
	lf_var1d=op1;
	lf_var2d=op2;
	lf_resd=lf_var1d+lf_var2d+lflags.oldcf;
	lflags.type=t_ADCd;
	return lf_resd;
}

static uint32_t DRC_CALL_CONV dynrec_adc_dword_simple(uint32_t op1,uint32_t op2) DRC_FC;
static uint32_t DRC_CALL_CONV dynrec_adc_dword_simple(uint32_t op1,uint32_t op2) {
	return op1+op2+(Bitu)(get_CF()!=0);
}

static uint32_t DRC_CALL_CONV dynrec_sub_dword(uint32_t op1,uint32_t op2) DRC_FC;
static uint32_t DRC_CALL_CONV dynrec_sub_dword(uint32_t op1,uint32_t op2) {
	lf_var1d=op1;
	lf_var2d=op2;
	lf_resd=lf_var1d-lf_var2d;
	lflags.type=t_SUBd;
	return lf_resd;
}

static uint32_t DRC_CALL_CONV dynrec_sub_dword_simple(uint32_t op1,uint32_t op2) DRC_FC;
static uint32_t DRC_CALL_CONV dynrec_sub_dword_simple(uint32_t op1,uint32_t op2) {
	return op1-op2;
}

static uint32_t DRC_CALL_CONV dynrec_sbb_dword(uint32_t op1,uint32_t op2) DRC_FC;
static uint32_t DRC_CALL_CONV dynrec_sbb_dword(uint32_t op1,uint32_t op2) {
	lflags.oldcf=get_CF()!=0;
	lf_var1d=op1;
	lf_var2d=op2;
	lf_resd=lf_var1d-(lf_var2d+lflags.oldcf);
	lflags.type=t_SBBd;
	return lf_resd;
}

static uint32_t DRC_CALL_CONV dynrec_sbb_dword_simple(uint32_t op1,uint32_t op2) DRC_FC;
static uint32_t DRC_CALL_CONV dynrec_sbb_dword_simple(uint32_t op1,uint32_t op2) {
	return op1-(op2+(Bitu)(get_CF()!=0));
}

static void DRC_CALL_CONV dynrec_cmp_dword(uint32_t op1,uint32_t op2) DRC_FC;
static void DRC_CALL_CONV dynrec_cmp_dword(uint32_t op1,uint32_t op2) {
	lf_var1d=op1;
	lf_var2d=op2;
	lf_resd=lf_var1d-lf_var2d;
	lflags.type=t_CMPd;
}

static void DRC_CALL_CONV dynrec_cmp_dword_simple(uint32_t op1,uint32_t op2) DRC_FC;
static void DRC_CALL_CONV dynrec_cmp_dword_simple(uint32_t op1,uint32_t op2) {
	(void)op1;
	(void)op2;
}

static uint32_t DRC_CALL_CONV dynrec_xor_dword(uint32_t op1,uint32_t op2) DRC_FC;
static uint32_t DRC_CALL_CONV dynrec_xor_dword(uint32_t op1,uint32_t op2) {
	lf_var1d=op1;
	lf_var2d=op2;
	lf_resd=lf_var1d ^ lf_var2d;
	lflags.type=t_XORd;
	return lf_resd;
}

static uint32_t DRC_CALL_CONV dynrec_xor_dword_simple(uint32_t op1,uint32_t op2) DRC_FC;
static uint32_t DRC_CALL_CONV dynrec_xor_dword_simple(uint32_t op1,uint32_t op2) {
	return op1 ^ op2;
}

static uint32_t DRC_CALL_CONV dynrec_and_dword(uint32_t op1,uint32_t op2) DRC_FC;
static uint32_t DRC_CALL_CONV dynrec_and_dword(uint32_t op1,uint32_t op2) {
	lf_var1d=op1;
	lf_var2d=op2;
	lf_resd=lf_var1d & lf_var2d;
	lflags.type=t_ANDd;
	return lf_resd;
}

static uint32_t DRC_CALL_CONV dynrec_and_dword_simple(uint32_t op1,uint32_t op2) DRC_FC;
static uint32_t DRC_CALL_CONV dynrec_and_dword_simple(uint32_t op1,uint32_t op2) {
	return op1 & op2;
}

static uint32_t DRC_CALL_CONV dynrec_or_dword(uint32_t op1,uint32_t op2) DRC_FC;
static uint32_t DRC_CALL_CONV dynrec_or_dword(uint32_t op1,uint32_t op2) {
	lf_var1d=op1;
	lf_var2d=op2;
	lf_resd=lf_var1d | lf_var2d;
	lflags.type=t_ORd;
	return lf_resd;
}

static uint32_t DRC_CALL_CONV dynrec_or_dword_simple(uint32_t op1,uint32_t op2) DRC_FC;
static uint32_t DRC_CALL_CONV dynrec_or_dword_simple(uint32_t op1,uint32_t op2) {
	return op1 | op2;
}

static void DRC_CALL_CONV dynrec_test_dword(uint32_t op1,uint32_t op2) DRC_FC;
static void DRC_CALL_CONV dynrec_test_dword(uint32_t op1,uint32_t op2) {
	lf_var1d=op1;
	lf_var2d=op2;
	lf_resd=lf_var1d & lf_var2d;
	lflags.type=t_TESTd;
}

static void DRC_CALL_CONV dynrec_test_dword_simple(uint32_t op1,uint32_t op2) DRC_FC;
static void DRC_CALL_CONV dynrec_test_dword_simple(uint32_t op1,uint32_t op2) {
	(void)op1;
	(void)op2;
}


template <typename T> static void gen_call_flags_op(const T func,Bitu flags_type,Bitu size) {
#ifdef DRC_USE_INLINE_FLAGS_OPS
	if (gen_flags_op(flags_type,size)) return;
#else
	(void)flags_type;
	(void)size;
#endif
	gen_call_function_raw(func);
}

static void dyn_dop_byte_gencall(DualOps op) {
	DYN_CALLS_PURE;
	switch (op) {
		case DOP_ADD:
			InvalidateFlags(dynrec_add_byte_simple,t_ADDb);
			gen_call_flags_op(dynrec_add_byte,t_ADDb,1);
			break;
		case DOP_ADC:
			AcquireFlags(FLAG_CF);
			InvalidateFlagsPartially(dynrec_adc_byte_simple,t_ADCb);
			gen_call_function_raw(dynrec_adc_byte);
			break;
		case DOP_SUB:
			InvalidateFlags(dynrec_sub_byte_simple,t_SUBb);
			gen_call_flags_op(dynrec_sub_byte,t_SUBb,1);
			break;
		case DOP_SBB:
			AcquireFlags(FLAG_CF);
			InvalidateFlagsPartially(dynrec_sbb_byte_simple,t_SBBb);
			gen_call_function_raw(dynrec_sbb_byte);
			break;
		case DOP_CMP:
			InvalidateFlags(dynrec_cmp_byte_simple,t_CMPb);
			gen_call_flags_op(dynrec_cmp_byte,t_CMPb,1);
			break;
		case DOP_XOR:
			InvalidateFlags(dynrec_xor_byte_simple,t_XORb);
			gen_call_flags_op(dynrec_xor_byte,t_XORb,1);
			break;
		case DOP_AND:
			InvalidateFlags(dynrec_and_byte_simple,t_ANDb);
			gen_call_flags_op(dynrec_and_byte,t_ANDb,1);
			break;
		case DOP_OR:
			InvalidateFlags(dynrec_or_byte_simple,t_ORb);
			gen_call_flags_op(dynrec_or_byte,t_ORb,1);
			break;
		case DOP_TEST:
			InvalidateFlags(dynrec_test_byte_simple,t_TESTb);
			gen_call_flags_op(dynrec_test_byte,t_TESTb,1);
			break;
		default: IllegalOptionDynrec("dyn_dop_byte_gencall");
	}
}

// 32-bit adc/sbb dst = a op b in generated code, when the previous
// instruction's flags type gives CF here.
static bool dyn_adcsbb_inline(DualOps op,HostReg dst,HostReg a,HostReg b) {
#if defined(DRC_USE_INLINE_FLAGS_OPS)
	if (!decode.big_op || (op!=DOP_ADC && op!=DOP_SBB)) return false;
	if (decode.flags_type==t_UNKNOWN || decode.flags_op_start!=decode.prev_op_start) return false;
	const bool sbb=op==DOP_SBB;
	// keeps the previous instruction's flags, which CF comes from
	AcquireFlags(FLAG_CF);
	const DRC_PTR_SIZE_IM pos=(DRC_PTR_SIZE_IM)gen_adcsbb_flags(sbb,decode.flags_type,dst,a,b);
	if (!pos) return false;
	if (sbb) InvalidateFlagsPartially(dynrec_sbb_dword_simple,pos,t_SBBd);
	else InvalidateFlagsPartially(dynrec_adc_dword_simple,pos,t_ADCd);
	return true;
#else
	(void)op; (void)dst; (void)a; (void)b;
	return false;
#endif
}

static void dyn_dop_word_gencall(DualOps op,bool dword) {
	DYN_CALLS_PURE;
	if (dword && dyn_adcsbb_inline(op,FC_RETOP,FC_OP1,FC_OP2)) return;
	if (dword) {
		switch (op) {
			case DOP_ADD:
				InvalidateFlags(dynrec_add_dword_simple,t_ADDd);
				gen_call_flags_op(dynrec_add_dword,t_ADDd,4);
				break;
			case DOP_ADC:
				AcquireFlags(FLAG_CF);
				InvalidateFlagsPartially(dynrec_adc_dword_simple,t_ADCd);
				gen_call_function_raw(dynrec_adc_dword);
				break;
			case DOP_SUB:
				InvalidateFlags(dynrec_sub_dword_simple,t_SUBd);
				gen_call_flags_op(dynrec_sub_dword,t_SUBd,4);
				break;
			case DOP_SBB:
				AcquireFlags(FLAG_CF);
				InvalidateFlagsPartially(dynrec_sbb_dword_simple,t_SBBd);
				gen_call_function_raw(dynrec_sbb_dword);
				break;
			case DOP_CMP:
				InvalidateFlags(dynrec_cmp_dword_simple,t_CMPd);
				gen_call_flags_op(dynrec_cmp_dword,t_CMPd,4);
				break;
			case DOP_XOR:
				InvalidateFlags(dynrec_xor_dword_simple,t_XORd);
				gen_call_flags_op(dynrec_xor_dword,t_XORd,4);
				break;
			case DOP_AND:
				InvalidateFlags(dynrec_and_dword_simple,t_ANDd);
				gen_call_flags_op(dynrec_and_dword,t_ANDd,4);
				break;
			case DOP_OR:
				InvalidateFlags(dynrec_or_dword_simple,t_ORd);
				gen_call_flags_op(dynrec_or_dword,t_ORd,4);
				break;
			case DOP_TEST:
				InvalidateFlags(dynrec_test_dword_simple,t_TESTd);
				gen_call_flags_op(dynrec_test_dword,t_TESTd,4);
				break;
			default: IllegalOptionDynrec("dyn_dop_dword_gencall");
		}
	} else {
		switch (op) {
			case DOP_ADD:
				InvalidateFlags(dynrec_add_word_simple,t_ADDw);
				gen_call_flags_op(dynrec_add_word,t_ADDw,2);
				break;
			case DOP_ADC:
				AcquireFlags(FLAG_CF);
				InvalidateFlagsPartially(dynrec_adc_word_simple,t_ADCw);
				gen_call_function_raw(dynrec_adc_word);
				break;
			case DOP_SUB:
				InvalidateFlags(dynrec_sub_word_simple,t_SUBw);
				gen_call_flags_op(dynrec_sub_word,t_SUBw,2);
				break;
			case DOP_SBB:
				AcquireFlags(FLAG_CF);
				InvalidateFlagsPartially(dynrec_sbb_word_simple,t_SBBw);
				gen_call_function_raw(dynrec_sbb_word);
				break;
			case DOP_CMP:
				InvalidateFlags(dynrec_cmp_word_simple,t_CMPw);
				gen_call_flags_op(dynrec_cmp_word,t_CMPw,2);
				break;
			case DOP_XOR:
				InvalidateFlags(dynrec_xor_word_simple,t_XORw);
				gen_call_flags_op(dynrec_xor_word,t_XORw,2);
				break;
			case DOP_AND:
				InvalidateFlags(dynrec_and_word_simple,t_ANDw);
				gen_call_flags_op(dynrec_and_word,t_ANDw,2);
				break;
			case DOP_OR:
				InvalidateFlags(dynrec_or_word_simple,t_ORw);
				gen_call_flags_op(dynrec_or_word,t_ORw,2);
				break;
			case DOP_TEST:
				InvalidateFlags(dynrec_test_word_simple,t_TESTw);
				gen_call_flags_op(dynrec_test_word,t_TESTw,2);
				break;
			default: IllegalOptionDynrec("dyn_dop_word_gencall");
		}
	}
}


static uint8_t DRC_CALL_CONV dynrec_inc_byte(uint8_t op) DRC_FC;
static uint8_t DRC_CALL_CONV dynrec_inc_byte(uint8_t op) {
	LoadCF;
	lf_var1b=op;
	lf_resb=lf_var1b+1;
	lflags.type=t_INCb;
	return lf_resb;
}

static uint8_t DRC_CALL_CONV dynrec_inc_byte_simple(uint8_t op) DRC_FC;
static uint8_t DRC_CALL_CONV dynrec_inc_byte_simple(uint8_t op) {
	return op+1;
}

static uint8_t DRC_CALL_CONV dynrec_dec_byte(uint8_t op) DRC_FC;
static uint8_t DRC_CALL_CONV dynrec_dec_byte(uint8_t op) {
	LoadCF;
	lf_var1b=op;
	lf_resb=lf_var1b-1;
	lflags.type=t_DECb;
	return lf_resb;
}

static uint8_t DRC_CALL_CONV dynrec_dec_byte_simple(uint8_t op) DRC_FC;
static uint8_t DRC_CALL_CONV dynrec_dec_byte_simple(uint8_t op) {
	return op-1;
}

static uint8_t DRC_CALL_CONV dynrec_not_byte(uint8_t op) DRC_FC;
static uint8_t DRC_CALL_CONV dynrec_not_byte(uint8_t op) {
	return ~op;
}

static uint8_t DRC_CALL_CONV dynrec_neg_byte(uint8_t op) DRC_FC;
static uint8_t DRC_CALL_CONV dynrec_neg_byte(uint8_t op) {
	lf_var1b=op;
	lf_resb=0-lf_var1b;
	lflags.type=t_NEGb;
	return lf_resb;
}

static uint8_t DRC_CALL_CONV dynrec_neg_byte_simple(uint8_t op) DRC_FC;
static uint8_t DRC_CALL_CONV dynrec_neg_byte_simple(uint8_t op) {
	return 0-op;
}

static uint16_t DRC_CALL_CONV dynrec_inc_word(uint16_t op) DRC_FC;
static uint16_t DRC_CALL_CONV dynrec_inc_word(uint16_t op) {
	LoadCF;
	lf_var1w=op;
	lf_resw=lf_var1w+1;
	lflags.type=t_INCw;
	return lf_resw;
}

static uint16_t DRC_CALL_CONV dynrec_inc_word_simple(uint16_t op) DRC_FC;
static uint16_t DRC_CALL_CONV dynrec_inc_word_simple(uint16_t op) {
	return op+1;
}

static uint16_t DRC_CALL_CONV dynrec_dec_word(uint16_t op) DRC_FC;
static uint16_t DRC_CALL_CONV dynrec_dec_word(uint16_t op) {
	LoadCF;
	lf_var1w=op;
	lf_resw=lf_var1w-1;
	lflags.type=t_DECw;
	return lf_resw;
}

static uint16_t DRC_CALL_CONV dynrec_dec_word_simple(uint16_t op) DRC_FC;
static uint16_t DRC_CALL_CONV dynrec_dec_word_simple(uint16_t op) {
	return op-1;
}

static uint16_t DRC_CALL_CONV dynrec_not_word(uint16_t op) DRC_FC;
static uint16_t DRC_CALL_CONV dynrec_not_word(uint16_t op) {
	return ~op;
}

static uint16_t DRC_CALL_CONV dynrec_neg_word(uint16_t op) DRC_FC;
static uint16_t DRC_CALL_CONV dynrec_neg_word(uint16_t op) {
	lf_var1w=op;
	lf_resw=0-lf_var1w;
	lflags.type=t_NEGw;
	return lf_resw;
}

static uint16_t DRC_CALL_CONV dynrec_neg_word_simple(uint16_t op) DRC_FC;
static uint16_t DRC_CALL_CONV dynrec_neg_word_simple(uint16_t op) {
	return 0-op;
}

static void DRC_CALL_CONV dynrec_load_cf(void) DRC_FC;
static void DRC_CALL_CONV dynrec_load_cf(void) {
	LoadCF;
}

static uint32_t DRC_CALL_CONV dynrec_inc_dword(uint32_t op) DRC_FC;
static uint32_t DRC_CALL_CONV dynrec_inc_dword(uint32_t op) {
	LoadCF;
	lf_var1d=op;
	lf_resd=lf_var1d+1;
	lflags.type=t_INCd;
	return lf_resd;
}

static uint32_t DRC_CALL_CONV dynrec_inc_dword_simple(uint32_t op) DRC_FC;
static uint32_t DRC_CALL_CONV dynrec_inc_dword_simple(uint32_t op) {
	return op+1;
}

static uint32_t DRC_CALL_CONV dynrec_dec_dword(uint32_t op) DRC_FC;
static uint32_t DRC_CALL_CONV dynrec_dec_dword(uint32_t op) {
	LoadCF;
	lf_var1d=op;
	lf_resd=lf_var1d-1;
	lflags.type=t_DECd;
	return lf_resd;
}

static uint32_t DRC_CALL_CONV dynrec_dec_dword_simple(uint32_t op) DRC_FC;
static uint32_t DRC_CALL_CONV dynrec_dec_dword_simple(uint32_t op) {
	return op-1;
}

static uint32_t DRC_CALL_CONV dynrec_not_dword(uint32_t op) DRC_FC;
static uint32_t DRC_CALL_CONV dynrec_not_dword(uint32_t op) {
	return ~op;
}

static uint32_t DRC_CALL_CONV dynrec_neg_dword(uint32_t op) DRC_FC;
static uint32_t DRC_CALL_CONV dynrec_neg_dword(uint32_t op) {
	lf_var1d=op;
	lf_resd=0-lf_var1d;
	lflags.type=t_NEGd;
	return lf_resd;
}

static uint32_t DRC_CALL_CONV dynrec_neg_dword_simple(uint32_t op) DRC_FC;
static uint32_t DRC_CALL_CONV dynrec_neg_dword_simple(uint32_t op) {
	return 0-op;
}


static void dyn_sop_byte_gencall(SingleOps op) {
	DYN_CALLS_PURE;
	switch (op) {
		case SOP_INC:
			InvalidateFlagsPartially(dynrec_inc_byte_simple,t_INCb);
			gen_call_function_raw(dynrec_inc_byte);
			break;
		case SOP_DEC:
			InvalidateFlagsPartially(dynrec_dec_byte_simple,t_DECb);
			gen_call_function_raw(dynrec_dec_byte);
			break;
		case SOP_NOT:
			gen_call_function_raw(dynrec_not_byte);
			break;
		case SOP_NEG:
			InvalidateFlags(dynrec_neg_byte_simple,t_NEGb);
			gen_call_function_raw(dynrec_neg_byte);
			break;
		default: IllegalOptionDynrec("dyn_sop_byte_gencall");
	}
}

static void dyn_sop_word_gencall(SingleOps op,bool dword) {
	DYN_CALLS_PURE;
	if (dword) {
		switch (op) {
			case SOP_INC:
				InvalidateFlagsPartially(dynrec_inc_dword_simple,t_INCd);
				gen_call_function_raw(dynrec_inc_dword);
				break;
			case SOP_DEC:
				InvalidateFlagsPartially(dynrec_dec_dword_simple,t_DECd);
				gen_call_function_raw(dynrec_dec_dword);
				break;
			case SOP_NOT:
				gen_call_function_raw(dynrec_not_dword);
				break;
			case SOP_NEG:
				InvalidateFlags(dynrec_neg_dword_simple,t_NEGd);
				gen_call_function_raw(dynrec_neg_dword);
				break;
			default: IllegalOptionDynrec("dyn_sop_dword_gencall");
		}
	} else {
		switch (op) {
			case SOP_INC:
				InvalidateFlagsPartially(dynrec_inc_word_simple,t_INCw);
				gen_call_function_raw(dynrec_inc_word);
				break;
			case SOP_DEC:
				InvalidateFlagsPartially(dynrec_dec_word_simple,t_DECw);
				gen_call_function_raw(dynrec_dec_word);
				break;
			case SOP_NOT:
				gen_call_function_raw(dynrec_not_word);
				break;
			case SOP_NEG:
				InvalidateFlags(dynrec_neg_word_simple,t_NEGw);
				gen_call_function_raw(dynrec_neg_word);
				break;
			default: IllegalOptionDynrec("dyn_sop_word_gencall");
		}
	}
}


static uint8_t DRC_CALL_CONV dynrec_rol_byte(uint8_t op1,uint8_t op2) DRC_FC;
static uint8_t DRC_CALL_CONV dynrec_rol_byte(uint8_t op1,uint8_t op2) {
	if (!(op2&0x7)) {
		if (op2&0x18) {
			FillFlagsNoCFOF();
			SETFLAGBIT(CF,op1 & 1);
			SETFLAGBIT(OF,(op1 & 1) ^ (op1 >> 7));
		}
		return op1;
	}
	FillFlagsNoCFOF();
	lf_var1b=op1;
	lf_var2b=op2&0x07;
	lf_resb=(lf_var1b << lf_var2b) | (lf_var1b >> (8-lf_var2b));
	SETFLAGBIT(CF,lf_resb & 1);
	SETFLAGBIT(OF,(lf_resb & 1) ^ (lf_resb >> 7));
	return lf_resb;
}

static uint8_t DRC_CALL_CONV dynrec_rol_byte_simple(uint8_t op1,uint8_t op2) DRC_FC;
static uint8_t DRC_CALL_CONV dynrec_rol_byte_simple(uint8_t op1,uint8_t op2) {
	if (!(op2&0x7)) return op1;
	return (op1 << (op2&0x07)) | (op1 >> (8-(op2&0x07)));
}

static uint8_t DRC_CALL_CONV dynrec_ror_byte(uint8_t op1,uint8_t op2) DRC_FC;
static uint8_t DRC_CALL_CONV dynrec_ror_byte(uint8_t op1,uint8_t op2) {
	if (!(op2&0x7)) {
		if (op2&0x18) {
			FillFlagsNoCFOF();
			SETFLAGBIT(CF,op1>>7);
			SETFLAGBIT(OF,(op1>>7) ^ ((op1>>6) & 1));
		}
		return op1;
	}
	FillFlagsNoCFOF();
	lf_var1b=op1;
	lf_var2b=op2&0x07;
	lf_resb=(lf_var1b >> lf_var2b) | (lf_var1b << (8-lf_var2b));
	SETFLAGBIT(CF,lf_resb & 0x80);
	SETFLAGBIT(OF,(lf_resb ^ (lf_resb<<1)) & 0x80);
	return lf_resb;
}

static uint8_t DRC_CALL_CONV dynrec_ror_byte_simple(uint8_t op1,uint8_t op2) DRC_FC;
static uint8_t DRC_CALL_CONV dynrec_ror_byte_simple(uint8_t op1,uint8_t op2) {
	if (!(op2&0x7)) return op1;
	return (op1 >> (op2&0x07)) | (op1 << (8-(op2&0x07)));
}

static uint8_t DRC_CALL_CONV dynrec_rcl_byte(uint8_t op1,uint8_t op2) DRC_FC;
static uint8_t DRC_CALL_CONV dynrec_rcl_byte(uint8_t op1,uint8_t op2) {
	if (op2%9) {
		uint8_t cf=(uint8_t)FillFlags()&0x1;
		lf_var1b=op1;
		lf_var2b=op2%9;
		lf_resb=(lf_var1b << lf_var2b) | (cf << (lf_var2b-1)) | (lf_var1b >> (9-lf_var2b));
		SETFLAGBIT(CF,((lf_var1b >> (8-lf_var2b)) & 1));
		SETFLAGBIT(OF,(reg_flags & 1) ^ (lf_resb >> 7));
		return lf_resb;
	} else return op1;
}

static uint8_t DRC_CALL_CONV dynrec_rcr_byte(uint8_t op1,uint8_t op2) DRC_FC;
static uint8_t DRC_CALL_CONV dynrec_rcr_byte(uint8_t op1,uint8_t op2) {
	if (op2%9) {
		uint8_t cf=(uint8_t)FillFlags()&0x1;
		lf_var1b=op1;
		lf_var2b=op2%9;
	 	lf_resb=(lf_var1b >> lf_var2b) | (cf << (8-lf_var2b)) | (lf_var1b << (9-lf_var2b));					\
		SETFLAGBIT(CF,(lf_var1b >> (lf_var2b - 1)) & 1);
		SETFLAGBIT(OF,(lf_resb ^ (lf_resb<<1)) & 0x80);
		return lf_resb;
	} else return op1;
}

static uint8_t DRC_CALL_CONV dynrec_shl_byte(uint8_t op1,uint8_t op2) DRC_FC;
static uint8_t DRC_CALL_CONV dynrec_shl_byte(uint8_t op1,uint8_t op2) {
	if (!op2) return op1;
	lf_var1b=op1;
	lf_var2b=op2;
	lf_resb=lf_var1b << lf_var2b;
	lflags.type=t_SHLb;
	return lf_resb;
}

static uint8_t DRC_CALL_CONV dynrec_shl_byte_simple(uint8_t op1,uint8_t op2) DRC_FC;
static uint8_t DRC_CALL_CONV dynrec_shl_byte_simple(uint8_t op1,uint8_t op2) {
	if (!op2) return op1;
	return op1 << op2;
}

static uint8_t DRC_CALL_CONV dynrec_shr_byte(uint8_t op1,uint8_t op2) DRC_FC;
static uint8_t DRC_CALL_CONV dynrec_shr_byte(uint8_t op1,uint8_t op2) {
	if (!op2) return op1;
	lf_var1b=op1;
	lf_var2b=op2;
	lf_resb=lf_var1b >> lf_var2b;
	lflags.type=t_SHRb;
	return lf_resb;
}

static uint8_t DRC_CALL_CONV dynrec_shr_byte_simple(uint8_t op1,uint8_t op2) DRC_FC;
static uint8_t DRC_CALL_CONV dynrec_shr_byte_simple(uint8_t op1,uint8_t op2) {
	if (!op2) return op1;
	return op1 >> op2;
}

static uint8_t DRC_CALL_CONV dynrec_sar_byte(uint8_t op1,uint8_t op2) DRC_FC;
static uint8_t DRC_CALL_CONV dynrec_sar_byte(uint8_t op1,uint8_t op2) {
	if (!op2) return op1;
	lf_var1b=op1;
	lf_var2b=op2;
	if (lf_var2b>8) lf_var2b=8;
    if (lf_var1b & 0x80) {
		lf_resb=(lf_var1b >> lf_var2b)| (0xff << (8 - lf_var2b));
	} else {
		lf_resb=lf_var1b >> lf_var2b;
    }
	lflags.type=t_SARb;
	return lf_resb;
}

static uint8_t DRC_CALL_CONV dynrec_sar_byte_simple(uint8_t op1,uint8_t op2) DRC_FC;
static uint8_t DRC_CALL_CONV dynrec_sar_byte_simple(uint8_t op1,uint8_t op2) {
	if (!op2) return op1;
	if (op2>8) op2=8;
    if (op1 & 0x80) return (op1 >> op2) | (0xff << (8 - op2));
	else return op1 >> op2;
}

static uint16_t DRC_CALL_CONV dynrec_rol_word(uint16_t op1,uint8_t op2) DRC_FC;
static uint16_t DRC_CALL_CONV dynrec_rol_word(uint16_t op1,uint8_t op2) {
	if (!(op2&0xf)) {
		if (op2&0x10) {
			FillFlagsNoCFOF();
			SETFLAGBIT(CF,op1 & 1);
			SETFLAGBIT(OF,(op1 & 1) ^ (op1 >> 15));
		}
		return op1;
	}
	FillFlagsNoCFOF();
	lf_var1w=op1;
	lf_var2b=op2&0xf;
	lf_resw=(lf_var1w << lf_var2b) | (lf_var1w >> (16-lf_var2b));
	SETFLAGBIT(CF,lf_resw & 1);
	SETFLAGBIT(OF,(lf_resw & 1) ^ (lf_resw >> 15));
	return lf_resw;
}

static uint16_t DRC_CALL_CONV dynrec_rol_word_simple(uint16_t op1,uint8_t op2) DRC_FC;
static uint16_t DRC_CALL_CONV dynrec_rol_word_simple(uint16_t op1,uint8_t op2) {
	if (!(op2&0xf)) return op1;
	return (op1 << (op2&0xf)) | (op1 >> (16-(op2&0xf)));
}

static uint16_t DRC_CALL_CONV dynrec_ror_word(uint16_t op1,uint8_t op2) DRC_FC;
static uint16_t DRC_CALL_CONV dynrec_ror_word(uint16_t op1,uint8_t op2) {
	if (!(op2&0xf)) {
		if (op2&0x10) {
			FillFlagsNoCFOF();
			SETFLAGBIT(CF,op1>>15);
			SETFLAGBIT(OF,(op1>>15) ^ ((op1>>14) & 1));
		}
		return op1;
	}
	FillFlagsNoCFOF();
	lf_var1w=op1;
	lf_var2b=op2&0xf;
	lf_resw=(lf_var1w >> lf_var2b) | (lf_var1w << (16-lf_var2b));
	SETFLAGBIT(CF,lf_resw & 0x8000);
	SETFLAGBIT(OF,(lf_resw ^ (lf_resw<<1)) & 0x8000);
	return lf_resw;
}

static uint16_t DRC_CALL_CONV dynrec_ror_word_simple(uint16_t op1,uint8_t op2) DRC_FC;
static uint16_t DRC_CALL_CONV dynrec_ror_word_simple(uint16_t op1,uint8_t op2) {
	if (!(op2&0xf)) return op1;
	return (op1 >> (op2&0xf)) | (op1 << (16-(op2&0xf)));
}

static uint16_t DRC_CALL_CONV dynrec_rcl_word(uint16_t op1,uint8_t op2) DRC_FC;
static uint16_t DRC_CALL_CONV dynrec_rcl_word(uint16_t op1,uint8_t op2) {
	if (op2%17) {
		uint16_t cf=(uint16_t)FillFlags()&0x1;
		lf_var1w=op1;
		lf_var2b=op2%17;
		lf_resw=(lf_var1w << lf_var2b) | (cf << (lf_var2b-1)) | (lf_var1w >> (17-lf_var2b));
		SETFLAGBIT(CF,((lf_var1w >> (16-lf_var2b)) & 1));
		SETFLAGBIT(OF,(reg_flags & 1) ^ (lf_resw >> 15));
		return lf_resw;
	} else return op1;
}

static uint16_t DRC_CALL_CONV dynrec_rcr_word(uint16_t op1,uint8_t op2) DRC_FC;
static uint16_t DRC_CALL_CONV dynrec_rcr_word(uint16_t op1,uint8_t op2) {
	if (op2%17) {
		uint16_t cf=(uint16_t)FillFlags()&0x1;
		lf_var1w=op1;
		lf_var2b=op2%17;
	 	lf_resw=(lf_var1w >> lf_var2b) | (cf << (16-lf_var2b)) | (lf_var1w << (17-lf_var2b));
		SETFLAGBIT(CF,(lf_var1w >> (lf_var2b - 1)) & 1);
		SETFLAGBIT(OF,(lf_resw ^ (lf_resw<<1)) & 0x8000);
		return lf_resw;
	} else return op1;
}

static uint16_t DRC_CALL_CONV dynrec_shl_word(uint16_t op1,uint8_t op2) DRC_FC;
static uint16_t DRC_CALL_CONV dynrec_shl_word(uint16_t op1,uint8_t op2) {
	if (!op2) return op1;
	lf_var1w=op1;
	lf_var2b=op2;
	lf_resw=lf_var1w << lf_var2b;
	lflags.type=t_SHLw;
	return lf_resw;
}

static uint16_t DRC_CALL_CONV dynrec_shl_word_simple(uint16_t op1,uint8_t op2) DRC_FC;
static uint16_t DRC_CALL_CONV dynrec_shl_word_simple(uint16_t op1,uint8_t op2) {
	if (!op2) return op1;
	return op1 << op2;
}

static uint16_t DRC_CALL_CONV dynrec_shr_word(uint16_t op1,uint8_t op2) DRC_FC;
static uint16_t DRC_CALL_CONV dynrec_shr_word(uint16_t op1,uint8_t op2) {
	if (!op2) return op1;
	lf_var1w=op1;
	lf_var2b=op2;
	lf_resw=lf_var1w >> lf_var2b;
	lflags.type=t_SHRw;
	return lf_resw;
}

static uint16_t DRC_CALL_CONV dynrec_shr_word_simple(uint16_t op1,uint8_t op2) DRC_FC;
static uint16_t DRC_CALL_CONV dynrec_shr_word_simple(uint16_t op1,uint8_t op2) {
	if (!op2) return op1;
	return op1 >> op2;
}

static uint16_t DRC_CALL_CONV dynrec_sar_word(uint16_t op1,uint8_t op2) DRC_FC;
static uint16_t DRC_CALL_CONV dynrec_sar_word(uint16_t op1,uint8_t op2) {
	if (!op2) return op1;
	lf_var1w=op1;
	lf_var2b=op2;
	if (lf_var2b>16) lf_var2b=16;
	if (lf_var1w & 0x8000) {
		lf_resw=(lf_var1w >> lf_var2b) | (0xffff << (16 - lf_var2b));
	} else {
		lf_resw=lf_var1w >> lf_var2b;
    }
	lflags.type=t_SARw;
	return lf_resw;
}

static uint16_t DRC_CALL_CONV dynrec_sar_word_simple(uint16_t op1,uint8_t op2) DRC_FC;
static uint16_t DRC_CALL_CONV dynrec_sar_word_simple(uint16_t op1,uint8_t op2) {
	if (!op2) return op1;
	if (op2>16) op2=16;
	if (op1 & 0x8000) return (op1 >> op2) | (0xffff << (16 - op2));
	else return op1 >> op2;
}

static uint32_t DRC_CALL_CONV dynrec_rol_dword(uint32_t op1,uint8_t op2) DRC_FC;
static uint32_t DRC_CALL_CONV dynrec_rol_dword(uint32_t op1,uint8_t op2) {
	if (!op2) return op1;
	FillFlagsNoCFOF();
	lf_var1d=op1;
	lf_var2b=op2;
	lf_resd=(lf_var1d << lf_var2b) | (lf_var1d >> (32-lf_var2b));
	SETFLAGBIT(CF,lf_resd & 1);
	SETFLAGBIT(OF,(lf_resd & 1) ^ (lf_resd >> 31));
	return lf_resd;
}

static uint32_t DRC_CALL_CONV dynrec_rol_dword_simple(uint32_t op1,uint8_t op2) DRC_FC;
static uint32_t DRC_CALL_CONV dynrec_rol_dword_simple(uint32_t op1,uint8_t op2) {
	if (!op2) return op1;
	return (op1 << op2) | (op1 >> (32-op2));
}

static uint32_t DRC_CALL_CONV dynrec_ror_dword(uint32_t op1,uint8_t op2) DRC_FC;
static uint32_t DRC_CALL_CONV dynrec_ror_dword(uint32_t op1,uint8_t op2) {
	if (!op2) return op1;
	FillFlagsNoCFOF();
	lf_var1d=op1;
	lf_var2b=op2;
	lf_resd=(lf_var1d >> lf_var2b) | (lf_var1d << (32-lf_var2b));
	SETFLAGBIT(CF,lf_resd & 0x80000000);
	SETFLAGBIT(OF,(lf_resd ^ (lf_resd<<1)) & 0x80000000);
	return lf_resd;
}

static uint32_t DRC_CALL_CONV dynrec_ror_dword_simple(uint32_t op1,uint8_t op2) DRC_FC;
static uint32_t DRC_CALL_CONV dynrec_ror_dword_simple(uint32_t op1,uint8_t op2) {
	if (!op2) return op1;
	return (op1 >> op2) | (op1 << (32-op2));
}

static uint32_t DRC_CALL_CONV dynrec_rcl_dword(uint32_t op1,uint8_t op2) DRC_FC;
static uint32_t DRC_CALL_CONV dynrec_rcl_dword(uint32_t op1,uint8_t op2) {
	if (!op2) return op1;
	uint32_t cf=(uint32_t)FillFlags()&0x1;
	lf_var1d=op1;
	lf_var2b=op2;
	if (lf_var2b==1) {
		lf_resd=(lf_var1d << 1) | cf;
	} else 	{
		lf_resd=(lf_var1d << lf_var2b) | (cf << (lf_var2b-1)) | (lf_var1d >> (33-lf_var2b));
	}
	SETFLAGBIT(CF,((lf_var1d >> (32-lf_var2b)) & 1));
	SETFLAGBIT(OF,(reg_flags & 1) ^ (lf_resd >> 31));
	return lf_resd;
}

static uint32_t DRC_CALL_CONV dynrec_rcr_dword(uint32_t op1,uint8_t op2) DRC_FC;
static uint32_t DRC_CALL_CONV dynrec_rcr_dword(uint32_t op1,uint8_t op2) {
	if (op2) {
		uint32_t cf=(uint32_t)FillFlags()&0x1;
		lf_var1d=op1;
		lf_var2b=op2;
		if (lf_var2b==1) {
			lf_resd=lf_var1d >> 1 | cf << 31;
		} else {
 			lf_resd=(lf_var1d >> lf_var2b) | (cf << (32-lf_var2b)) | (lf_var1d << (33-lf_var2b));
		}
		SETFLAGBIT(CF,(lf_var1d >> (lf_var2b - 1)) & 1);
		SETFLAGBIT(OF,(lf_resd ^ (lf_resd<<1)) & 0x80000000);
		return lf_resd;
	} else return op1;
}

static uint32_t DRC_CALL_CONV dynrec_shl_dword(uint32_t op1,uint8_t op2) DRC_FC;
static uint32_t DRC_CALL_CONV dynrec_shl_dword(uint32_t op1,uint8_t op2) {
	if (!op2) return op1;
	lf_var1d=op1;
	lf_var2b=op2;
	lf_resd=lf_var1d << lf_var2b;
	lflags.type=t_SHLd;
	return lf_resd;
}

static uint32_t DRC_CALL_CONV dynrec_shl_dword_simple(uint32_t op1,uint8_t op2) DRC_FC;
static uint32_t DRC_CALL_CONV dynrec_shl_dword_simple(uint32_t op1,uint8_t op2) {
	if (!op2) return op1;
	return op1 << op2;
}

static uint32_t DRC_CALL_CONV dynrec_shr_dword(uint32_t op1,uint8_t op2) DRC_FC;
static uint32_t DRC_CALL_CONV dynrec_shr_dword(uint32_t op1,uint8_t op2) {
	if (!op2) return op1;
	lf_var1d=op1;
	lf_var2b=op2;
	lf_resd=lf_var1d >> lf_var2b;
	lflags.type=t_SHRd;
	return lf_resd;
}

static uint32_t DRC_CALL_CONV dynrec_shr_dword_simple(uint32_t op1,uint8_t op2) DRC_FC;
static uint32_t DRC_CALL_CONV dynrec_shr_dword_simple(uint32_t op1,uint8_t op2) {
	if (!op2) return op1;
	return op1 >> op2;
}

static uint32_t DRC_CALL_CONV dynrec_sar_dword(uint32_t op1,uint8_t op2) DRC_FC;
static uint32_t DRC_CALL_CONV dynrec_sar_dword(uint32_t op1,uint8_t op2) {
	if (!op2) return op1;
	lf_var2b=op2;
	lf_var1d=op1;
	if (lf_var1d & 0x80000000) {
		lf_resd=(lf_var1d >> lf_var2b) | (0xffffffff << (32 - lf_var2b));
	} else {
		lf_resd=lf_var1d >> lf_var2b;
    }
	lflags.type=t_SARd;
	return lf_resd;
}

static uint32_t DRC_CALL_CONV dynrec_sar_dword_simple(uint32_t op1,uint8_t op2) DRC_FC;
static uint32_t DRC_CALL_CONV dynrec_sar_dword_simple(uint32_t op1,uint8_t op2) {
	if (!op2) return op1;
	if (op1 & 0x80000000) return (op1 >> op2) | (0xffffffff << (32 - op2));
	else return op1 >> op2;
}

static void dyn_shift_byte_gencall(ShiftOps op) {
	DYN_CALLS_PURE;
	switch (op) {
		case SHIFT_ROL:
			InvalidateFlagsPartially(dynrec_rol_byte_simple,t_ROLb);
			gen_call_function_raw(dynrec_rol_byte);
			break;
		case SHIFT_ROR:
			InvalidateFlagsPartially(dynrec_ror_byte_simple,t_RORb);
			gen_call_function_raw(dynrec_ror_byte);
			break;
		case SHIFT_RCL:
			AcquireFlags(FLAG_CF);
			gen_call_function_raw(dynrec_rcl_byte);
			break;
		case SHIFT_RCR:
			AcquireFlags(FLAG_CF);
			gen_call_function_raw(dynrec_rcr_byte);
			break;
		case SHIFT_SHL:
		case SHIFT_SAL:
			InvalidateFlagsPartially(dynrec_shl_byte_simple,t_SHLb);
			gen_call_function_raw(dynrec_shl_byte);
			break;
		case SHIFT_SHR:
			InvalidateFlagsPartially(dynrec_shr_byte_simple,t_SHRb);
			gen_call_function_raw(dynrec_shr_byte);
			break;
		case SHIFT_SAR:
			InvalidateFlagsPartially(dynrec_sar_byte_simple,t_SARb);
			gen_call_function_raw(dynrec_sar_byte);
			break;
		default: IllegalOptionDynrec("dyn_shift_byte_gencall");
	}
}

static void dyn_shift_word_gencall(ShiftOps op,bool dword) {
	DYN_CALLS_PURE;
	if (dword) {
		switch (op) {
			case SHIFT_ROL:
				InvalidateFlagsPartially(dynrec_rol_dword_simple,t_ROLd);
				gen_call_function_raw(dynrec_rol_dword);
				break;
			case SHIFT_ROR:
				InvalidateFlagsPartially(dynrec_ror_dword_simple,t_RORd);
				gen_call_function_raw(dynrec_ror_dword);
				break;
			case SHIFT_RCL:
				AcquireFlags(FLAG_CF);
				gen_call_function_raw(dynrec_rcl_dword);
				break;
			case SHIFT_RCR:
				AcquireFlags(FLAG_CF);
				gen_call_function_raw(dynrec_rcr_dword);
				break;
			case SHIFT_SHL:
			case SHIFT_SAL:
				InvalidateFlagsPartially(dynrec_shl_dword_simple,t_SHLd);
				gen_call_function_raw(dynrec_shl_dword);
				break;
			case SHIFT_SHR:
				InvalidateFlagsPartially(dynrec_shr_dword_simple,t_SHRd);
				gen_call_function_raw(dynrec_shr_dword);
				break;
			case SHIFT_SAR:
				InvalidateFlagsPartially(dynrec_sar_dword_simple,t_SARd);
				gen_call_function_raw(dynrec_sar_dword);
				break;
			default: IllegalOptionDynrec("dyn_shift_dword_gencall");
		}
	} else {
		switch (op) {
			case SHIFT_ROL:
				InvalidateFlagsPartially(dynrec_rol_word_simple,t_ROLw);
				gen_call_function_raw(dynrec_rol_word);
				break;
			case SHIFT_ROR:
				InvalidateFlagsPartially(dynrec_ror_word_simple,t_RORw);
				gen_call_function_raw(dynrec_ror_word);
				break;
			case SHIFT_RCL:
				AcquireFlags(FLAG_CF);
				gen_call_function_raw(dynrec_rcl_word);
				break;
			case SHIFT_RCR:
				AcquireFlags(FLAG_CF);
				gen_call_function_raw(dynrec_rcr_word);
				break;
			case SHIFT_SHL:
			case SHIFT_SAL:
				InvalidateFlagsPartially(dynrec_shl_word_simple,t_SHLw);
				gen_call_function_raw(dynrec_shl_word);
				break;
			case SHIFT_SHR:
				InvalidateFlagsPartially(dynrec_shr_word_simple,t_SHRw);
				gen_call_function_raw(dynrec_shr_word);
				break;
			case SHIFT_SAR:
				InvalidateFlagsPartially(dynrec_sar_word_simple,t_SARw);
				gen_call_function_raw(dynrec_sar_word);
				break;
			default: IllegalOptionDynrec("dyn_shift_word_gencall");
		}
	}
}

static uint16_t DRC_CALL_CONV dynrec_dshl_word(uint16_t op1,uint16_t op2,uint8_t op3) DRC_FC;
static uint16_t DRC_CALL_CONV dynrec_dshl_word(uint16_t op1,uint16_t op2,uint8_t op3) {
	uint8_t val=op3 & 0x1f;
	if (!val) return op1;
	lf_var2b=val;
	lf_var1d=(op1<<16)|op2;
	uint32_t tempd=lf_var1d << lf_var2b;
  	if (lf_var2b>16) tempd |= (op2 << (lf_var2b - 16));
	lf_resw=(uint16_t)(tempd >> 16);
	lflags.type=t_DSHLw;
	return lf_resw;
}

static uint16_t DRC_CALL_CONV dynrec_dshl_word_simple(uint16_t op1,uint16_t op2,uint8_t op3) DRC_FC;
static uint16_t DRC_CALL_CONV dynrec_dshl_word_simple(uint16_t op1,uint16_t op2,uint8_t op3) {
	uint8_t val=op3 & 0x1f;
	if (!val) return op1;
	uint32_t tempd=(uint32_t)((((uint32_t)op1)<<16)|op2) << val;
  	if (val>16) tempd |= (op2 << (val - 16));
	return (uint16_t)(tempd >> 16);
}

static uint32_t DRC_CALL_CONV dynrec_dshl_dword(uint32_t op1,uint32_t op2,uint8_t op3) DRC_FC;
static uint32_t DRC_CALL_CONV dynrec_dshl_dword(uint32_t op1,uint32_t op2,uint8_t op3) {
	uint8_t val=op3 & 0x1f;
	if (!val) return op1;
	lf_var2b=val;
	lf_var1d=op1;
	lf_resd=(lf_var1d << lf_var2b) | (op2 >> (32-lf_var2b));
	lflags.type=t_DSHLd;
	return lf_resd;
}

static uint32_t DRC_CALL_CONV dynrec_dshl_dword_simple(uint32_t op1,uint32_t op2,uint8_t op3) DRC_FC;
static uint32_t DRC_CALL_CONV dynrec_dshl_dword_simple(uint32_t op1,uint32_t op2,uint8_t op3) {
	uint8_t val=op3 & 0x1f;
	if (!val) return op1;
	return (op1 << val) | (op2 >> (32-val));
}

static uint16_t DRC_CALL_CONV dynrec_dshr_word(uint16_t op1,uint16_t op2,uint8_t op3) DRC_FC;
static uint16_t DRC_CALL_CONV dynrec_dshr_word(uint16_t op1,uint16_t op2,uint8_t op3) {
	uint8_t val=op3 & 0x1f;
	if (!val) return op1;
	lf_var2b=val;
	lf_var1d=(op2<<16)|op1;
	uint32_t tempd=lf_var1d >> lf_var2b;
  	if (lf_var2b>16) tempd |= (op2 << (32-lf_var2b ));
	lf_resw=(uint16_t)(tempd);
	lflags.type=t_DSHRw;
	return lf_resw;
}

static uint16_t DRC_CALL_CONV dynrec_dshr_word_simple(uint16_t op1,uint16_t op2,uint8_t op3) DRC_FC;
static uint16_t DRC_CALL_CONV dynrec_dshr_word_simple(uint16_t op1,uint16_t op2,uint8_t op3) {
	uint8_t val=op3 & 0x1f;
	if (!val) return op1;
	uint32_t tempd=(uint32_t)((((uint32_t)op2)<<16)|op1) >> val;
  	if (val>16) tempd |= (op2 << (32-val));
	return (uint16_t)(tempd);
}

static uint32_t DRC_CALL_CONV dynrec_dshr_dword(uint32_t op1,uint32_t op2,uint8_t op3) DRC_FC;
static uint32_t DRC_CALL_CONV dynrec_dshr_dword(uint32_t op1,uint32_t op2,uint8_t op3) {
	uint8_t val=op3 & 0x1f;
	if (!val) return op1;
	lf_var2b=val;
	lf_var1d=op1;
	lf_resd=(lf_var1d >> lf_var2b) | (op2 << (32-lf_var2b));
	lflags.type=t_DSHRd;
	return lf_resd;
}

static uint32_t DRC_CALL_CONV dynrec_dshr_dword_simple(uint32_t op1,uint32_t op2,uint8_t op3) DRC_FC;
static uint32_t DRC_CALL_CONV dynrec_dshr_dword_simple(uint32_t op1,uint32_t op2,uint8_t op3) {
	uint8_t val=op3 & 0x1f;
	if (!val) return op1;
	return (op1 >> val) | (op2 << (32-val));
}

static void dyn_dpshift_word_gencall(bool left) {
	DYN_CALLS_PURE;
	if (left) {
		DRC_PTR_SIZE_IM proc_addr=gen_call_function_R3(dynrec_dshl_word,FC_OP3);
		InvalidateFlagsPartially(dynrec_dshl_word_simple,proc_addr,t_DSHLw);
	} else {
		DRC_PTR_SIZE_IM proc_addr=gen_call_function_R3(dynrec_dshr_word,FC_OP3);
		InvalidateFlagsPartially(dynrec_dshr_word_simple,proc_addr,t_DSHRw);
	}
}

static void dyn_dpshift_dword_gencall(bool left) {
	DYN_CALLS_PURE;
	if (left) {
		DRC_PTR_SIZE_IM proc_addr=gen_call_function_R3(dynrec_dshl_dword,FC_OP3);
		InvalidateFlagsPartially(dynrec_dshl_dword_simple,proc_addr,t_DSHLd);
	} else {
		DRC_PTR_SIZE_IM proc_addr=gen_call_function_R3(dynrec_dshr_dword,FC_OP3);
		InvalidateFlagsPartially(dynrec_dshr_dword_simple,proc_addr,t_DSHRd);
	}
}



static uint32_t DRC_CALL_CONV dynrec_get_of(void)		DRC_FC;
static uint32_t DRC_CALL_CONV dynrec_get_of(void)		{ return TFLG_O; }
static uint32_t DRC_CALL_CONV dynrec_get_nof(void)	DRC_FC;
static uint32_t DRC_CALL_CONV dynrec_get_nof(void)	{ return TFLG_NO; }
static uint32_t DRC_CALL_CONV dynrec_get_cf(void)		DRC_FC;
static uint32_t DRC_CALL_CONV dynrec_get_cf(void)		{ return TFLG_B; }
static uint32_t DRC_CALL_CONV dynrec_get_ncf(void)	DRC_FC;
static uint32_t DRC_CALL_CONV dynrec_get_ncf(void)	{ return TFLG_NB; }
static uint32_t DRC_CALL_CONV dynrec_get_zf(void)		DRC_FC;
static uint32_t DRC_CALL_CONV dynrec_get_zf(void)		{ return TFLG_Z; }
static uint32_t DRC_CALL_CONV dynrec_get_nzf(void)	DRC_FC;
static uint32_t DRC_CALL_CONV dynrec_get_nzf(void)	{ return TFLG_NZ; }
static uint32_t DRC_CALL_CONV dynrec_get_sf(void)		DRC_FC;
static uint32_t DRC_CALL_CONV dynrec_get_sf(void)		{ return TFLG_S; }
static uint32_t DRC_CALL_CONV dynrec_get_nsf(void)	DRC_FC;
static uint32_t DRC_CALL_CONV dynrec_get_nsf(void)	{ return TFLG_NS; }
static uint32_t DRC_CALL_CONV dynrec_get_pf(void)		DRC_FC;
static uint32_t DRC_CALL_CONV dynrec_get_pf(void)		{ return TFLG_P; }
static uint32_t DRC_CALL_CONV dynrec_get_npf(void)	DRC_FC;
static uint32_t DRC_CALL_CONV dynrec_get_npf(void)	{ return TFLG_NP; }

static uint32_t DRC_CALL_CONV dynrec_get_cf_or_zf(void)			DRC_FC;
static uint32_t DRC_CALL_CONV dynrec_get_cf_or_zf(void)			{ return TFLG_BE; }
static uint32_t DRC_CALL_CONV dynrec_get_ncf_and_nzf(void)		DRC_FC;
static uint32_t DRC_CALL_CONV dynrec_get_ncf_and_nzf(void)		{ return TFLG_NBE; }
static uint32_t DRC_CALL_CONV dynrec_get_sf_neq_of(void)			DRC_FC;
static uint32_t DRC_CALL_CONV dynrec_get_sf_neq_of(void)			{ return TFLG_L; }
static uint32_t DRC_CALL_CONV dynrec_get_sf_eq_of(void)			DRC_FC;
static uint32_t DRC_CALL_CONV dynrec_get_sf_eq_of(void)			{ return TFLG_NL; }
static uint32_t DRC_CALL_CONV dynrec_get_zf_or_sf_neq_of(void)	DRC_FC;
static uint32_t DRC_CALL_CONV dynrec_get_zf_or_sf_neq_of(void)	{ return TFLG_LE; }
static uint32_t DRC_CALL_CONV dynrec_get_nzf_and_sf_eq_of(void)	DRC_FC;
static uint32_t DRC_CALL_CONV dynrec_get_nzf_and_sf_eq_of(void)	{ return TFLG_NLE; }


// Size of the lazy flags result ZF and SF are read from, or 0. Shifts are
// left out: a zero count leaves the previous flags.
static Bitu FlagsResultSize(Bitu flags_type) {
	switch (flags_type) {
		case t_ADDb: case t_ADCb: case t_SUBb: case t_SBBb: case t_CMPb:
		case t_ANDb: case t_ORb: case t_XORb: case t_TESTb:
		case t_INCb: case t_DECb: case t_NEGb:
			return 1;
		case t_ADDw: case t_ADCw: case t_SUBw: case t_SBBw: case t_CMPw:
		case t_ANDw: case t_ORw: case t_XORw: case t_TESTw:
		case t_INCw: case t_DECw: case t_NEGw:
			return 2;
		case t_ADDd: case t_ADCd: case t_SUBd: case t_SBBd: case t_CMPd:
		case t_ANDd: case t_ORd: case t_XORd: case t_TESTd:
		case t_INCd: case t_DECd: case t_NEGd:
			return 4;
		default:
			return 0;
	}
}

// arm64 condition codes
enum { ARM_EQ=0, ARM_NE=1, ARM_HS=2, ARM_LO=3, ARM_VS=6, ARM_VC=7, ARM_HI=8, ARM_LS=9,
       ARM_GE=10, ARM_LT=11, ARM_GT=12, ARM_LE=13 };

// FC_RETOP nonzero if the branch is taken, for the conditions that need
// more than the result: CMP/SUB compare their operands again, logic ops
// have CF and OF clear and compare the result with 0. As 86Box does.
static bool dyn_branchflag_compare(BranchTypes btype,Bitu size) {
#if defined(DRC_USE_INLINE_FLAGS_OPS)
	uint32_t var1,var2,res;
	if (!gen_flags_field_offset(&lflags.var1,size,var1) || !gen_flags_field_offset(&lflags.var2,size,var2) ||
	    !gen_flags_field_offset(&lflags.res,size,res)) return false;
	bool sign=false;
	uint32_t cond;
	switch (decode.flags_type) {
		case t_CMPb: case t_CMPw: case t_CMPd: case t_SUBb: case t_SUBw: case t_SUBd:
			switch (btype) {
				case BR_O: if (size!=4) return false; cond=ARM_VS; sign=true; break;
				case BR_NO: if (size!=4) return false; cond=ARM_VC; sign=true; break;
				case BR_B: cond=ARM_LO; break;
				case BR_NB: cond=ARM_HS; break;
				case BR_BE: cond=ARM_LS; break;
				case BR_NBE: cond=ARM_HI; break;
				case BR_L: cond=ARM_LT; sign=true; break;
				case BR_NL: cond=ARM_GE; sign=true; break;
				case BR_LE: cond=ARM_LE; sign=true; break;
				case BR_NLE: cond=ARM_GT; sign=true; break;
				default: return false;
			}
			gen_flags_compare(var1,var2,true,size,sign,cond);
			return true;
		case t_ANDb: case t_ANDw: case t_ANDd: case t_ORb: case t_ORw: case t_ORd:
		case t_XORb: case t_XORw: case t_XORd: case t_TESTb: case t_TESTw: case t_TESTd:
			switch (btype) {
				case BR_O: case BR_B: gen_mov_dword_to_reg_imm(FC_RETOP,0); return true;
				case BR_NO: case BR_NB: gen_mov_dword_to_reg_imm(FC_RETOP,1); return true;
				case BR_BE: cond=ARM_EQ; break;
				case BR_NBE: cond=ARM_NE; break;
				case BR_L: cond=ARM_LT; sign=true; break;
				case BR_NL: cond=ARM_GE; sign=true; break;
				case BR_LE: cond=ARM_LE; sign=true; break;
				case BR_NLE: cond=ARM_GT; sign=true; break;
				default: return false;
			}
			gen_flags_compare(res,0,false,size,sign,cond);
			return true;
		default:
			return false;
	}
#else
	(void)btype; (void)size;
	return false;
#endif
}

// Tests ZF or SF from the result the previous instruction left, when its
// flags type is known here. FC_RETOP is zero when the branch is taken if
// taken_if_zero, else nonzero.
static bool dyn_branchflag_from_result(BranchTypes btype,bool &taken_if_zero) {
	if (decode.flags_type==t_UNKNOWN || decode.flags_op_start!=decode.prev_op_start) return false;
	const Bitu size=FlagsResultSize(decode.flags_type);
	if (!size) return false;
	const uint32_t sign=1u<<(size*8-1);
	switch (btype) {
		case BR_Z: case BR_NZ:
			taken_if_zero=(btype==BR_Z);
			break;
		case BR_S: case BR_NS:
			taken_if_zero=(btype==BR_NS);
			break;
		default:
			taken_if_zero=false;
			return dyn_branchflag_compare(btype,size);
	}
	if (size==4) gen_mov_word_to_reg(FC_RETOP,&lf_resd,true);
	else if (size==2) gen_mov_word_to_reg(FC_RETOP,&lf_resw,false);
	else gen_mov_byte_to_reg_low(FC_RETOP,&lf_resb);
	if (btype==BR_S || btype==BR_NS) gen_and_imm(FC_RETOP,sign);
	else if (size<4) gen_and_imm(FC_RETOP,(sign<<1)-1);
	return true;
}

static void dyn_branchflag_to_reg(BranchTypes btype) {
	DYN_CALLS_PURE;
	switch (btype) {
		case BR_O:gen_call_function_raw(dynrec_get_of);break;
		case BR_NO:gen_call_function_raw(dynrec_get_nof);break;
		case BR_B:gen_call_function_raw(dynrec_get_cf);break;
		case BR_NB:gen_call_function_raw(dynrec_get_ncf);break;
		case BR_Z:gen_call_function_raw(dynrec_get_zf);break;
		case BR_NZ:gen_call_function_raw(dynrec_get_nzf);break;
		case BR_BE:gen_call_function_raw(dynrec_get_cf_or_zf);break;
		case BR_NBE:gen_call_function_raw(dynrec_get_ncf_and_nzf);break;

		case BR_S:gen_call_function_raw(dynrec_get_sf);break;
		case BR_NS:gen_call_function_raw(dynrec_get_nsf);break;
		case BR_P:gen_call_function_raw(dynrec_get_pf);break;
		case BR_NP:gen_call_function_raw(dynrec_get_npf);break;
		case BR_L:gen_call_function_raw(dynrec_get_sf_neq_of);break;
		case BR_NL:gen_call_function_raw(dynrec_get_sf_eq_of);break;
		case BR_LE:gen_call_function_raw(dynrec_get_zf_or_sf_neq_of);break;
		case BR_NLE:gen_call_function_raw(dynrec_get_nzf_and_sf_eq_of);break;
	}
}


static void DRC_CALL_CONV dynrec_mul_byte(uint8_t op) DRC_FC;
static void DRC_CALL_CONV dynrec_mul_byte(uint8_t op) {
	FillFlagsNoCFOF();
	reg_ax=reg_al*op;
	SETFLAGBIT(ZF,reg_al == 0);
	if (reg_ax & 0xff00) {
		SETFLAGBIT(CF,true);
		SETFLAGBIT(OF,true);
	} else {
		SETFLAGBIT(CF,false);
		SETFLAGBIT(OF,false);
	}
}

static void DRC_CALL_CONV dynrec_imul_byte(uint8_t op) DRC_FC;
static void DRC_CALL_CONV dynrec_imul_byte(uint8_t op) {
	FillFlagsNoCFOF();
	reg_ax=((int8_t)reg_al) * ((int8_t)op);
	if ((reg_ax & 0xff80)==0xff80 || (reg_ax & 0xff80)==0x0000) {
		SETFLAGBIT(CF,false);
		SETFLAGBIT(OF,false);
	} else {
		SETFLAGBIT(CF,true);
		SETFLAGBIT(OF,true);
	}
}

static void DRC_CALL_CONV dynrec_mul_word(uint16_t op) DRC_FC;
static void DRC_CALL_CONV dynrec_mul_word(uint16_t op) {
	FillFlagsNoCFOF();
	Bitu tempu=(Bitu)reg_ax*(Bitu)op;
	reg_ax=(uint16_t)(tempu);
	reg_dx=(uint16_t)(tempu >> 16);
	SETFLAGBIT(ZF,reg_ax == 0);
	if (reg_dx) {
		SETFLAGBIT(CF,true);
		SETFLAGBIT(OF,true);
	} else {
		SETFLAGBIT(CF,false);
		SETFLAGBIT(OF,false);
	}
}

static void DRC_CALL_CONV dynrec_imul_word(uint16_t op) DRC_FC;
static void DRC_CALL_CONV dynrec_imul_word(uint16_t op) {
	FillFlagsNoCFOF();
	Bits temps=Bits((int16_t)reg_ax)*Bits((int16_t)op);
	reg_ax=(int16_t)(temps);
	reg_dx=(int16_t)(temps >> 16);
	if (((temps & 0xffff8000)==0xffff8000 || (temps & 0xffff8000)==0x0000)) {
		SETFLAGBIT(CF,false);
		SETFLAGBIT(OF,false);
	} else {
		SETFLAGBIT(CF,true);
		SETFLAGBIT(OF,true);
	}
}

static void DRC_CALL_CONV dynrec_mul_dword(uint32_t op) DRC_FC;
static void DRC_CALL_CONV dynrec_mul_dword(uint32_t op) {
	FillFlagsNoCFOF();
	uint64_t tempu=(uint64_t)reg_eax*(uint64_t)op;
	reg_eax=(uint32_t)(tempu);
	reg_edx=(uint32_t)(tempu >> 32);
	SETFLAGBIT(ZF,reg_eax == 0);
	if (reg_edx) {
		SETFLAGBIT(CF,true);
		SETFLAGBIT(OF,true);
	} else {
		SETFLAGBIT(CF,false);
		SETFLAGBIT(OF,false);
	}
}

static void DRC_CALL_CONV dynrec_imul_dword(uint32_t op) DRC_FC;
static void DRC_CALL_CONV dynrec_imul_dword(uint32_t op) {
	FillFlagsNoCFOF();
	int64_t temps=((int64_t)((int32_t)reg_eax))*((int64_t)((int32_t)op));
	reg_eax=(uint32_t)(temps);
	reg_edx=(uint32_t)(temps >> 32);
	if ((reg_edx==0xffffffff) && (reg_eax & 0x80000000) ) {
		SETFLAGBIT(CF,false);
		SETFLAGBIT(OF,false);
	} else if ( (reg_edx==0x00000000) && (reg_eax< 0x80000000) ) {
		SETFLAGBIT(CF,false);
		SETFLAGBIT(OF,false);
	} else {
		SETFLAGBIT(CF,true);
		SETFLAGBIT(OF,true);
	}
}


static bool DRC_CALL_CONV dynrec_div_byte(uint8_t op) DRC_FC;
static bool DRC_CALL_CONV dynrec_div_byte(uint8_t op) {
	Bitu val=op;
	if (val==0) return CPU_PrepareException(0,0);
	Bitu quo=reg_ax / val;
	uint8_t rem=(uint8_t)(reg_ax % val);
	uint8_t quo8=(uint8_t)(quo&0xff);
	if (quo>0xff) return CPU_PrepareException(0,0);
	reg_ah=rem;
	reg_al=quo8;
	return false;
}

static bool DRC_CALL_CONV dynrec_idiv_byte(uint8_t op) DRC_FC;
static bool DRC_CALL_CONV dynrec_idiv_byte(uint8_t op) {
	Bits val=(int8_t)op;
	if (val==0) return CPU_PrepareException(0,0);
	Bits quo=((int16_t)reg_ax) / val;
	int8_t rem=(int8_t)((int16_t)reg_ax % val);
	int8_t quo8s=(int8_t)(quo&0xff);
	if (quo!=(int16_t)quo8s) return CPU_PrepareException(0,0);
	reg_ah=rem;
	reg_al=quo8s;
	return false;
}

static bool DRC_CALL_CONV dynrec_div_word(uint16_t op) DRC_FC;
static bool DRC_CALL_CONV dynrec_div_word(uint16_t op) {
	Bitu val=op;
	if (val==0)	return CPU_PrepareException(0,0);
	Bitu num=((uint32_t)reg_dx<<16)|reg_ax;
	Bitu quo=num/val;
	uint16_t rem=(uint16_t)(num % val);
	uint16_t quo16=(uint16_t)(quo&0xffff);
	if (quo!=(uint32_t)quo16) return CPU_PrepareException(0,0);
	reg_dx=rem;
	reg_ax=quo16;
	return false;
}

static bool DRC_CALL_CONV dynrec_idiv_word(uint16_t op) DRC_FC;
static bool DRC_CALL_CONV dynrec_idiv_word(uint16_t op) {
	Bits val=(int16_t)op;
	if (val==0) return CPU_PrepareException(0,0);
	Bits num=(int32_t)((reg_dx<<16)|reg_ax);
	Bits quo=num/val;
	int16_t rem=(int16_t)(num % val);
	int16_t quo16s=(int16_t)quo;
	if (quo!=(int32_t)quo16s) return CPU_PrepareException(0,0);
	reg_dx=rem;
	reg_ax=quo16s;
	return false;
}

static bool DRC_CALL_CONV dynrec_div_dword(uint32_t op) DRC_FC;
static bool DRC_CALL_CONV dynrec_div_dword(uint32_t op) {
	Bitu val=op;
	if (val==0) return CPU_PrepareException(0,0);
	uint64_t num=(((uint64_t)reg_edx)<<32)|reg_eax;
	uint64_t quo=num/val;
	uint32_t rem=(uint32_t)(num % val);
	uint32_t quo32=(uint32_t)(quo&0xffffffff);
	if (quo!=(uint64_t)quo32) return CPU_PrepareException(0,0);
	reg_edx=rem;
	reg_eax=quo32;
	return false;
}

static bool DRC_CALL_CONV dynrec_idiv_dword(uint32_t op) DRC_FC;
static bool DRC_CALL_CONV dynrec_idiv_dword(uint32_t op) {
	Bits val=(int32_t)op;
	if (val==0) return CPU_PrepareException(0,0);
	int64_t num=(((uint64_t)reg_edx)<<32)|reg_eax;	
	int64_t quo=num/val;
	int32_t rem=(int32_t)(num % val);
	int32_t quo32s=(int32_t)(quo&0xffffffff);
	if (quo!=(int64_t)quo32s) return CPU_PrepareException(0,0);
	reg_edx=rem;
	reg_eax=quo32s;
	return false;
}


static uint16_t DRC_CALL_CONV dynrec_dimul_word(uint16_t op1,uint16_t op2) DRC_FC;
static uint16_t DRC_CALL_CONV dynrec_dimul_word(uint16_t op1,uint16_t op2) {
	FillFlagsNoCFOF();
	Bits res=Bits((int16_t)op1) * Bits((int16_t)op2);
	if ((res>-32768)  && (res<32767)) {
		SETFLAGBIT(CF,false);
		SETFLAGBIT(OF,false);
	} else {
		SETFLAGBIT(CF,true);
		SETFLAGBIT(OF,true);
	}
	return (uint16_t)(res & 0xffff);
}

#ifdef DRC_INLINE_IMUL
// The flags of imul from its 64-bit product; generated code multiplies and
// calls these only while the flags are needed (see dyn_imul_flags_call).
// The two-operand form keeps dynrec_dimul_dword's bounds.
static uint32_t DRC_CALL_CONV dynrec_dimul_dword_flags(int64_t res) DRC_FC;
static uint32_t DRC_CALL_CONV dynrec_dimul_dword_flags(int64_t res) {
	FillFlagsNoCFOF();
	const bool overflow=!((res>-((int64_t)(2147483647)+1)) && (res<(int64_t)2147483647));
	SETFLAGBIT(CF,overflow);
	SETFLAGBIT(OF,overflow);
	return (uint32_t)res;
}

static uint32_t DRC_CALL_CONV dynrec_imul_dword_flags(int64_t res) DRC_FC;
static uint32_t DRC_CALL_CONV dynrec_imul_dword_flags(int64_t res) {
	FillFlagsNoCFOF();
	const bool overflow=res!=(int64_t)(int32_t)res;
	SETFLAGBIT(CF,overflow);
	SETFLAGBIT(OF,overflow);
	return (uint32_t)res;
}
#endif

#ifndef DRC_INLINE_IMUL
static uint32_t DRC_CALL_CONV dynrec_dimul_dword(uint32_t op1,uint32_t op2) DRC_FC;
static uint32_t DRC_CALL_CONV dynrec_dimul_dword(uint32_t op1,uint32_t op2) {
	FillFlagsNoCFOF();
	int64_t res=((int64_t)((int32_t)op1))*((int64_t)((int32_t)op2));
	if ((res>-((int64_t)(2147483647)+1)) && (res<(int64_t)2147483647)) {
		SETFLAGBIT(CF,false);
		SETFLAGBIT(OF,false);
	} else {
		SETFLAGBIT(CF,true);
		SETFLAGBIT(OF,true);
	}
	return (int32_t)res;
}
#endif



static uint16_t DRC_CALL_CONV dynrec_cbw(uint8_t op) DRC_FC;
static uint16_t DRC_CALL_CONV dynrec_cbw(uint8_t op) {
	return (int8_t)op;
}

static uint32_t DRC_CALL_CONV dynrec_cwde(uint16_t op) DRC_FC;
static uint32_t DRC_CALL_CONV dynrec_cwde(uint16_t op) {
	return (int16_t)op;
}

static uint16_t DRC_CALL_CONV dynrec_cwd(uint16_t op) DRC_FC;
static uint16_t DRC_CALL_CONV dynrec_cwd(uint16_t op) {
	if (op & 0x8000) return 0xffff;
	else return 0;
}

static uint32_t DRC_CALL_CONV dynrec_cdq(uint32_t op) DRC_FC;
static uint32_t DRC_CALL_CONV dynrec_cdq(uint32_t op) {
	if (op & 0x80000000) return 0xffffffff;
	else return 0;
}


static void DRC_CALL_CONV dynrec_sahf(uint16_t op) DRC_FC;
static void DRC_CALL_CONV dynrec_sahf(uint16_t op) {
	SETFLAGBIT(OF,get_OF());
	lflags.type=t_UNKNOWN;
	CPU_SetFlags(op>>8,FMASK_NORMAL & 0xff);
}


static void DRC_CALL_CONV dynrec_cmc(void) DRC_FC;
static void DRC_CALL_CONV dynrec_cmc(void) {
	FillFlags();
	SETFLAGBIT(CF,!(reg_flags & FLAG_CF));
}
static void DRC_CALL_CONV dynrec_clc(void) DRC_FC;
static void DRC_CALL_CONV dynrec_clc(void) {
	FillFlags();
	SETFLAGBIT(CF,false);
}
static void DRC_CALL_CONV dynrec_stc(void) DRC_FC;
static void DRC_CALL_CONV dynrec_stc(void) {
	FillFlags();
	SETFLAGBIT(CF,true);
}
static void DRC_CALL_CONV dynrec_cld(void) DRC_FC;
static void DRC_CALL_CONV dynrec_cld(void) {
	SETFLAGBIT(DF,false);
	cpu.direction=1;
}
static void DRC_CALL_CONV dynrec_std(void) DRC_FC;
static void DRC_CALL_CONV dynrec_std(void) {
	SETFLAGBIT(DF,true);
	cpu.direction=-1;
}


static uint16_t DRC_CALL_CONV dynrec_movsb_word(uint16_t count,int16_t add_index,PhysPt si_base,PhysPt di_base) DRC_FC;
static uint16_t DRC_CALL_CONV dynrec_movsb_word(uint16_t count,int16_t add_index,PhysPt si_base,PhysPt di_base) {
	uint16_t count_left;
	if (count<(Bitu)CPU_Cycles) {
		count_left=0;
	} else {
		count_left=(uint16_t)(count-CPU_Cycles);
		count=(uint16_t)CPU_Cycles;
		CPU_Cycles=0;
	}
	const auto started=count;
	try {
		for (;count>0;count--) {
			mem_writeb(di_base+reg_di,mem_readb(si_base+reg_si));
			reg_si+=add_index;
			reg_di+=add_index;
		}
	} catch (const GuestPageFaultException&) {
		if (count!=started) reg_cx=count+count_left; // a rep resumes where the fault stopped
		throw;
	}
	return count_left;
}

static uint32_t DRC_CALL_CONV dynrec_movsb_dword(uint32_t count,int32_t add_index,PhysPt si_base,PhysPt di_base) DRC_FC;
static uint32_t DRC_CALL_CONV dynrec_movsb_dword(uint32_t count,int32_t add_index,PhysPt si_base,PhysPt di_base) {
	uint32_t count_left;
	if (count<(Bitu)CPU_Cycles) {
		count_left=0;
	} else {
		count_left= (uint32_t)(count-CPU_Cycles);
		count= (uint32_t)CPU_Cycles;
		CPU_Cycles=0;
	}
	const auto started=count;
	try {
		for (;count>0;count--) {
			mem_writeb(di_base+reg_edi,mem_readb(si_base+reg_esi));
			reg_esi+=add_index;
			reg_edi+=add_index;
		}
	} catch (const GuestPageFaultException&) {
		if (count!=started) reg_ecx=count+count_left; // a rep resumes where the fault stopped
		throw;
	}
	return count_left;
}

static uint16_t DRC_CALL_CONV dynrec_movsw_word(uint16_t count,int16_t add_index,PhysPt si_base,PhysPt di_base) DRC_FC;
static uint16_t DRC_CALL_CONV dynrec_movsw_word(uint16_t count,int16_t add_index,PhysPt si_base,PhysPt di_base) {
	uint16_t count_left;
	if (count<(Bitu)CPU_Cycles) {
		count_left=0;
	} else {
		count_left=(uint16_t)(count-CPU_Cycles);
		count=(uint16_t)CPU_Cycles;
		CPU_Cycles=0;
	}
	add_index<<=1;
	const auto started=count;
	try {
		for (;count>0;count--) {
			mem_writew(di_base+reg_di,mem_readw(si_base+reg_si));
			reg_si+=add_index;
			reg_di+=add_index;
		}
	} catch (const GuestPageFaultException&) {
		if (count!=started) reg_cx=count+count_left; // a rep resumes where the fault stopped
		throw;
	}
	return count_left;
}

static uint32_t DRC_CALL_CONV dynrec_movsw_dword(uint32_t count,int32_t add_index,PhysPt si_base,PhysPt di_base) DRC_FC;
static uint32_t DRC_CALL_CONV dynrec_movsw_dword(uint32_t count,int32_t add_index,PhysPt si_base,PhysPt di_base) {
	uint32_t count_left;
	if (count<(Bitu)CPU_Cycles) {
		count_left=0;
	} else {
		count_left= (uint32_t)(count-CPU_Cycles);
		count= (uint32_t)CPU_Cycles;
		CPU_Cycles=0;
	}
	add_index<<=1;
	const auto started=count;
	try {
		for (;count>0;count--) {
			mem_writew(di_base+reg_edi,mem_readw(si_base+reg_esi));
			reg_esi+=add_index;
			reg_edi+=add_index;
		}
	} catch (const GuestPageFaultException&) {
		if (count!=started) reg_ecx=count+count_left; // a rep resumes where the fault stopped
		throw;
	}
	return count_left;
}

static uint16_t DRC_CALL_CONV dynrec_movsd_word(uint16_t count,int16_t add_index,PhysPt si_base,PhysPt di_base) DRC_FC;
static uint16_t DRC_CALL_CONV dynrec_movsd_word(uint16_t count,int16_t add_index,PhysPt si_base,PhysPt di_base) {
	uint16_t count_left;
	if (count<(Bitu)CPU_Cycles) {
		count_left=0;
	} else {
		count_left=(uint16_t)(count-CPU_Cycles);
		count=(uint16_t)CPU_Cycles;
		CPU_Cycles=0;
	}
	add_index<<=2;
	const auto started=count;
	try {
		for (;count>0;count--) {
			mem_writed(di_base+reg_di,mem_readd(si_base+reg_si));
			reg_si+=add_index;
			reg_di+=add_index;
		}
	} catch (const GuestPageFaultException&) {
		if (count!=started) reg_cx=count+count_left; // a rep resumes where the fault stopped
		throw;
	}
	return count_left;
}

static uint32_t DRC_CALL_CONV dynrec_movsd_dword(uint32_t count,int32_t add_index,PhysPt si_base,PhysPt di_base) DRC_FC;
static uint32_t DRC_CALL_CONV dynrec_movsd_dword(uint32_t count,int32_t add_index,PhysPt si_base,PhysPt di_base) {
	uint32_t count_left;
	if (count<(Bitu)CPU_Cycles) {
		count_left=0;
	} else {
		count_left= (uint32_t)(count - CPU_Cycles);
		count= (uint32_t)CPU_Cycles;
		CPU_Cycles=0;
	}
	add_index<<=2;
	const auto started=count;
	try {
		for (;count>0;count--) {
			mem_writed(di_base+reg_edi,mem_readd(si_base+reg_esi));
			reg_esi+=add_index;
			reg_edi+=add_index;
		}
	} catch (const GuestPageFaultException&) {
		if (count!=started) reg_ecx=count+count_left; // a rep resumes where the fault stopped
		throw;
	}
	return count_left;
}


static uint16_t DRC_CALL_CONV dynrec_lodsb_word(uint16_t count,int16_t add_index,PhysPt si_base) DRC_FC;
static uint16_t DRC_CALL_CONV dynrec_lodsb_word(uint16_t count,int16_t add_index,PhysPt si_base) {
	uint16_t count_left;
	if (count<(Bitu)CPU_Cycles) {
		count_left=0;
	} else {
		count_left=(uint16_t)(count-CPU_Cycles);
		count=(uint16_t)CPU_Cycles;
		CPU_Cycles=0;
	}
	const auto started=count;
	try {
		for (;count>0;count--) {
			reg_al=mem_readb(si_base+reg_si);
			reg_si+=add_index;
		}
	} catch (const GuestPageFaultException&) {
		if (count!=started) reg_cx=count+count_left; // a rep resumes where the fault stopped
		throw;
	}
	return count_left;
}

static uint32_t DRC_CALL_CONV dynrec_lodsb_dword(uint32_t count,int32_t add_index,PhysPt si_base) DRC_FC;
static uint32_t DRC_CALL_CONV dynrec_lodsb_dword(uint32_t count,int32_t add_index,PhysPt si_base) {
	uint32_t count_left;
	if (count<(Bitu)CPU_Cycles) {
		count_left=0;
	} else {
		count_left= (uint32_t)(count - CPU_Cycles);
		count= (uint32_t)CPU_Cycles;
		CPU_Cycles=0;
	}
	const auto started=count;
	try {
		for (;count>0;count--) {
			reg_al=mem_readb(si_base+reg_esi);
			reg_esi+=add_index;
		}
	} catch (const GuestPageFaultException&) {
		if (count!=started) reg_ecx=count+count_left; // a rep resumes where the fault stopped
		throw;
	}
	return count_left;
}

static uint16_t DRC_CALL_CONV dynrec_lodsw_word(uint16_t count,int16_t add_index,PhysPt si_base) DRC_FC;
static uint16_t DRC_CALL_CONV dynrec_lodsw_word(uint16_t count,int16_t add_index,PhysPt si_base) {
	uint16_t count_left;
	if (count<(Bitu)CPU_Cycles) {
		count_left=0;
	} else {
		count_left=(uint16_t)(count-CPU_Cycles);
		count=(uint16_t)CPU_Cycles;
		CPU_Cycles=0;
	}
	add_index<<=1;
	const auto started=count;
	try {
		for (;count>0;count--) {
			reg_ax=mem_readw(si_base+reg_si);
			reg_si+=add_index;
		}
	} catch (const GuestPageFaultException&) {
		if (count!=started) reg_cx=count+count_left; // a rep resumes where the fault stopped
		throw;
	}
	return count_left;
}

static uint32_t DRC_CALL_CONV dynrec_lodsw_dword(uint32_t count,int32_t add_index,PhysPt si_base) DRC_FC;
static uint32_t DRC_CALL_CONV dynrec_lodsw_dword(uint32_t count,int32_t add_index,PhysPt si_base) {
	uint32_t count_left;
	if (count<(Bitu)CPU_Cycles) {
		count_left=0;
	} else {
		count_left= (uint32_t)(count - CPU_Cycles);
		count= (uint32_t)CPU_Cycles;
		CPU_Cycles=0;
	}
	add_index<<=1;
	const auto started=count;
	try {
		for (;count>0;count--) {
			reg_ax=mem_readw(si_base+reg_esi);
			reg_esi+=add_index;
		}
	} catch (const GuestPageFaultException&) {
		if (count!=started) reg_ecx=count+count_left; // a rep resumes where the fault stopped
		throw;
	}
	return count_left;
}

static uint16_t DRC_CALL_CONV dynrec_lodsd_word(uint16_t count,int16_t add_index,PhysPt si_base) DRC_FC;
static uint16_t DRC_CALL_CONV dynrec_lodsd_word(uint16_t count,int16_t add_index,PhysPt si_base) {
	uint16_t count_left;
	if (count<(Bitu)CPU_Cycles) {
		count_left=0;
	} else {
		count_left=(uint16_t)(count-CPU_Cycles);
		count=(uint16_t)CPU_Cycles;
		CPU_Cycles=0;
	}
	add_index<<=2;
	const auto started=count;
	try {
		for (;count>0;count--) {
			reg_eax=mem_readd(si_base+reg_si);
			reg_si+=add_index;
		}
	} catch (const GuestPageFaultException&) {
		if (count!=started) reg_cx=count+count_left; // a rep resumes where the fault stopped
		throw;
	}
	return count_left;
}

static uint32_t DRC_CALL_CONV dynrec_lodsd_dword(uint32_t count,int32_t add_index,PhysPt si_base) DRC_FC;
static uint32_t DRC_CALL_CONV dynrec_lodsd_dword(uint32_t count,int32_t add_index,PhysPt si_base) {
	uint32_t count_left;
	if (count<(Bitu)CPU_Cycles) {
		count_left=0;
	} else {
		count_left= (uint32_t)(count - CPU_Cycles);
		count= (uint32_t)CPU_Cycles;
		CPU_Cycles=0;
	}
	add_index<<=2;
	const auto started=count;
	try {
		for (;count>0;count--) {
			reg_eax=mem_readd(si_base+reg_esi);
			reg_esi+=add_index;
		}
	} catch (const GuestPageFaultException&) {
		if (count!=started) reg_ecx=count+count_left; // a rep resumes where the fault stopped
		throw;
	}
	return count_left;
}


static uint16_t DRC_CALL_CONV dynrec_stosb_word(uint16_t count,int16_t add_index,PhysPt di_base) DRC_FC;
static uint16_t DRC_CALL_CONV dynrec_stosb_word(uint16_t count,int16_t add_index,PhysPt di_base) {
	uint16_t count_left;
	if (count<(Bitu)CPU_Cycles) {
		count_left=0;
	} else {
		count_left=(uint16_t)(count-CPU_Cycles);
		count=(uint16_t)CPU_Cycles;
		CPU_Cycles=0;
	}
	const auto started=count;
	try {
		for (;count>0;count--) {
			mem_writeb(di_base+reg_di,reg_al);
			reg_di+=add_index;
		}
	} catch (const GuestPageFaultException&) {
		if (count!=started) reg_cx=count+count_left; // a rep resumes where the fault stopped
		throw;
	}
	return count_left;
}

static uint32_t DRC_CALL_CONV dynrec_stosb_dword(uint32_t count,int32_t add_index,PhysPt di_base) DRC_FC;
static uint32_t DRC_CALL_CONV dynrec_stosb_dword(uint32_t count,int32_t add_index,PhysPt di_base) {
	uint32_t count_left;
	if (count<(Bitu)CPU_Cycles) {
		count_left=0;
	} else {
		count_left= (uint32_t)(count - CPU_Cycles);
		count= (uint32_t)CPU_Cycles;
		CPU_Cycles=0;
	}
	const auto started=count;
	try {
		for (;count>0;count--) {
			mem_writeb(di_base+reg_edi,reg_al);
			reg_edi+=add_index;
		}
	} catch (const GuestPageFaultException&) {
		if (count!=started) reg_ecx=count+count_left; // a rep resumes where the fault stopped
		throw;
	}
	return count_left;
}

static uint16_t DRC_CALL_CONV dynrec_stosw_word(uint16_t count,int16_t add_index,PhysPt di_base) DRC_FC;
static uint16_t DRC_CALL_CONV dynrec_stosw_word(uint16_t count,int16_t add_index,PhysPt di_base) {
	uint16_t count_left;
	if (count<(Bitu)CPU_Cycles) {
		count_left=0;
	} else {
		count_left=(uint16_t)(count-CPU_Cycles);
		count=(uint16_t)CPU_Cycles;
		CPU_Cycles=0;
	}
	add_index<<=1;
	const auto started=count;
	try {
		for (;count>0;count--) {
			mem_writew(di_base+reg_di,reg_ax);
			reg_di+=add_index;
		}
	} catch (const GuestPageFaultException&) {
		if (count!=started) reg_cx=count+count_left; // a rep resumes where the fault stopped
		throw;
	}
	return count_left;
}

static uint32_t DRC_CALL_CONV dynrec_stosw_dword(uint32_t count,int32_t add_index,PhysPt di_base) DRC_FC;
static uint32_t DRC_CALL_CONV dynrec_stosw_dword(uint32_t count,int32_t add_index,PhysPt di_base) {
	uint32_t count_left;
	if (count<(Bitu)CPU_Cycles) {
		count_left=0;
	} else {
		count_left= (uint32_t)(count - CPU_Cycles);
		count=(uint32_t) CPU_Cycles;
		CPU_Cycles=0;
	}
	add_index<<=1;
	const auto started=count;
	try {
		for (;count>0;count--) {
			mem_writew(di_base+reg_edi,reg_ax);
			reg_edi+=add_index;
		}
	} catch (const GuestPageFaultException&) {
		if (count!=started) reg_ecx=count+count_left; // a rep resumes where the fault stopped
		throw;
	}
	return count_left;
}

static uint16_t DRC_CALL_CONV dynrec_stosd_word(uint16_t count,int16_t add_index,PhysPt di_base) DRC_FC;
static uint16_t DRC_CALL_CONV dynrec_stosd_word(uint16_t count,int16_t add_index,PhysPt di_base) {
	uint16_t count_left;
	if (count<(Bitu)CPU_Cycles) {
		count_left=0;
	} else {
		count_left=(uint16_t)(count-CPU_Cycles);
		count=(uint16_t)CPU_Cycles;
		CPU_Cycles=0;
	}
	add_index<<=2;
	const auto started=count;
	try {
		for (;count>0;count--) {
			mem_writed(di_base+reg_di,reg_eax);
			reg_di+=add_index;
		}
	} catch (const GuestPageFaultException&) {
		if (count!=started) reg_cx=count+count_left; // a rep resumes where the fault stopped
		throw;
	}
	return count_left;
}

static uint32_t DRC_CALL_CONV dynrec_stosd_dword(uint32_t count,int32_t add_index,PhysPt di_base) DRC_FC;
static uint32_t DRC_CALL_CONV dynrec_stosd_dword(uint32_t count,int32_t add_index,PhysPt di_base) {
	uint32_t count_left;
	if (count<(Bitu)CPU_Cycles) {
		count_left=0;
	} else {
		count_left= (uint32_t)(count - CPU_Cycles);
		count=(uint32_t) CPU_Cycles;
		CPU_Cycles=0;
	}
	add_index<<=2;
	const auto started=count;
	try {
		for (;count>0;count--) {
			mem_writed(di_base+reg_edi,reg_eax);
			reg_edi+=add_index;
		}
	} catch (const GuestPageFaultException&) {
		if (count!=started) reg_ecx=count+count_left; // a rep resumes where the fault stopped
		throw;
	}
	return count_left;
}


static void DRC_CALL_CONV dynrec_push_word(uint16_t value) DRC_FC;
static void DRC_CALL_CONV dynrec_push_word(uint16_t value) {
	uint32_t new_esp=(reg_esp&cpu.stack.notmask)|((reg_esp-2)&cpu.stack.mask);
	mem_writew(SegPhys(ss) + (new_esp & cpu.stack.mask),value);
	reg_esp=new_esp;
}

static void DRC_CALL_CONV dynrec_push_dword(uint32_t value) DRC_FC;
static void DRC_CALL_CONV dynrec_push_dword(uint32_t value) {
	uint32_t new_esp=(reg_esp&cpu.stack.notmask)|((reg_esp-4)&cpu.stack.mask);
	mem_writed(SegPhys(ss) + (new_esp & cpu.stack.mask) ,value);
	reg_esp=new_esp;
}

static uint16_t DRC_CALL_CONV dynrec_pop_word(void) DRC_FC;
static uint16_t DRC_CALL_CONV dynrec_pop_word(void) {
	uint16_t val=mem_readw(SegPhys(ss) + (reg_esp & cpu.stack.mask));
	reg_esp=(reg_esp&cpu.stack.notmask)|((reg_esp+2)&cpu.stack.mask);
	return val;
}

static uint32_t DRC_CALL_CONV dynrec_pop_dword(void) DRC_FC;
static uint32_t DRC_CALL_CONV dynrec_pop_dword(void) {
	uint32_t val=mem_readd(SegPhys(ss) + (reg_esp & cpu.stack.mask));
	reg_esp=(reg_esp&cpu.stack.notmask)|((reg_esp+4)&cpu.stack.mask);
	return val;
}

#ifdef DRC_USE_INLINE_STACK
static void dyn_push_word_call(void)	{ gen_stack_op(true,2,dynrec_push_word); }
static void dyn_push_dword_call(void)	{ gen_stack_op(true,4,dynrec_push_dword); }
static void dyn_pop_word_call(void)		{ gen_stack_op(false,2,dynrec_pop_word); }
static void dyn_pop_dword_call(void)	{ gen_stack_op(false,4,dynrec_pop_dword); }
#else
static void dyn_push_word_call(void)	{ gen_call_function_raw(dynrec_push_word); }
static void dyn_push_dword_call(void)	{ gen_call_function_raw(dynrec_push_dword); }
static void dyn_pop_word_call(void)		{ gen_call_function_raw(dynrec_pop_word); }
static void dyn_pop_dword_call(void)	{ gen_call_function_raw(dynrec_pop_dword); }
#endif

template <class Operation>
static bool dynrec_io(const Bitu port, const Bitu width, const Operation perform)
{
	try {
		if (CPU_IO_Exception(port, width))
			return true;
		perform();
		return false;
	} catch (...) {
		// Device handlers can signal a reset. Generated frames have no unwind
		// metadata, so leave the block before rethrowing in the dispatcher.
		dynrec_io_exception = std::current_exception();
		return true;
	}
}

static bool DRC_CALL_CONV dynrec_io_writeB(Bitu port) DRC_FC;
static bool DRC_CALL_CONV dynrec_io_writeB(Bitu port)
{
	return dynrec_io(port, 1, [port] { IO_WriteB(port, reg_al); });
}

static bool DRC_CALL_CONV dynrec_io_writeW(Bitu port) DRC_FC;
static bool DRC_CALL_CONV dynrec_io_writeW(Bitu port)
{
	return dynrec_io(port, 2, [port] { IO_WriteW(port, reg_ax); });
}

static bool DRC_CALL_CONV dynrec_io_writeD(Bitu port) DRC_FC;
static bool DRC_CALL_CONV dynrec_io_writeD(Bitu port)
{
	return dynrec_io(port, 4, [port] { IO_WriteD(port, reg_eax); });
}

static bool DRC_CALL_CONV dynrec_io_readB(Bitu port) DRC_FC;
static bool DRC_CALL_CONV dynrec_io_readB(Bitu port)
{
	return dynrec_io(port, 1, [port] { reg_al = IO_ReadB(port); });
}

static bool DRC_CALL_CONV dynrec_io_readW(Bitu port) DRC_FC;
static bool DRC_CALL_CONV dynrec_io_readW(Bitu port)
{
	return dynrec_io(port, 2, [port] { reg_ax = IO_ReadW(port); });
}

static bool DRC_CALL_CONV dynrec_io_readD(Bitu port) DRC_FC;
static bool DRC_CALL_CONV dynrec_io_readD(Bitu port)
{
	return dynrec_io(port, 4, [port] { reg_eax = IO_ReadD(port); });
}
