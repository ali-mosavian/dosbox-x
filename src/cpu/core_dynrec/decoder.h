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



#include "ir.h"
#include "ir_flags.h"
#include "decoder_basic.h"
#include "operators.h"
#include "decoder_opcodes.h"

#include "dyn_fpu.h"
#include "dyn_fpu_stack.h"
#include "dyn_region.h"

#ifdef DRC_GUARDED_CALLS
// Leaves the block like an exception check if dyn_call_guarded caught a fault.
static void dyn_check_guarded_fault(void) {
	gen_mov_byte_to_reg_low(FC_OP2,&dyn_guarded_fault);
	dyn_check_exception(FC_OP2);
	// reg_eip already holds the instruction's start, not the block's
	if (decode.eip_op_start==decode.op_start) save_info_dynrec[used_save_info_dynrec-1].eip_change=0;
}

// see dyn_call_guarded
static bool dyn_call_may_fault(const void * func) {
	static const void * const helpers[]={
		(void*)dynrec_push_word,(void*)dynrec_push_dword,(void*)dynrec_pop_word,(void*)dynrec_pop_dword,
		(void*)dynrec_pusha_word,(void*)dynrec_pusha_dword,(void*)dynrec_popa_word,(void*)dynrec_popa_dword,
		(void*)dynrec_leave_word,(void*)dynrec_leave_dword,
		(void*)dynrec_movsb_word,(void*)dynrec_movsw_word,(void*)dynrec_movsd_word,
		(void*)dynrec_movsb_dword,(void*)dynrec_movsw_dword,(void*)dynrec_movsd_dword,
		(void*)dynrec_stosb_word,(void*)dynrec_stosw_word,(void*)dynrec_stosd_word,
		(void*)dynrec_stosb_dword,(void*)dynrec_stosw_dword,(void*)dynrec_stosd_dword,
		(void*)dynrec_lodsb_word,(void*)dynrec_lodsw_word,(void*)dynrec_lodsd_word,
		(void*)dynrec_lodsb_dword,(void*)dynrec_lodsw_dword,(void*)dynrec_lodsd_dword,
		(void*)CPU_CALL,(void*)CPU_JMP,(void*)CPU_RET,(void*)CPU_IRET,(void*)CPU_Interrupt,
		(void*)CPU_ENTER,(void*)CPU_PUSHF,(void*)CPU_POPF,(void*)CPU_PopSeg,(void*)CPU_SetSegGeneral,
		(void*)CPU_LGDT,(void*)CPU_LIDT,(void*)CPU_LLDT,(void*)CPU_LTR,(void*)CPU_VERR,(void*)CPU_VERW,
		(void*)FPU_FLD_F32,(void*)FPU_FLD_F64,(void*)FPU_FLD_F80,(void*)FPU_FLD_I16,(void*)FPU_FLD_I32,(void*)FPU_FLD_I64,
		(void*)FPU_FLD_F32_EA,(void*)FPU_FLD_F64_EA,(void*)FPU_FLD_I16_EA,(void*)FPU_FLD_I32_EA,
		(void*)FPU_FST_F32,(void*)FPU_FST_F64,(void*)FPU_FST_F80,(void*)FPU_FST_I16,(void*)FPU_FST_I32,(void*)FPU_FST_I64,
		(void*)FPU_FISTTP_I16,(void*)FPU_FISTTP_I32,(void*)FPU_FISTTP_I64,(void*)FPU_FBLD,(void*)FPU_FBST,
		(void*)FPU_FLDCW,(void*)FPU_FNSTCW,(void*)FPU_FNSTSW,
		(void*)FPU_FSAVE,(void*)FPU_FRSTOR,(void*)FPU_FSTENV,(void*)FPU_FLDENV,
	};
	for (const void * helper : helpers) if (helper==func) return true;
	return false;
}
#endif
#include <stddef.h>

static void dyn_fpu_check_irqrequest()
{
	gen_mov_word_to_reg(FC_RETOP,&PIC_IRQCheck,true);
	const Bitu i=dyn_add_save_info(normal,gen_create_branch_long_nonzero(FC_RETOP,true));
	if (!decode.cycles) decode.cycles++;
	save_info_dynrec[i].cycles=decode.cycles;
	save_info_dynrec[i].eip_change=dyn_eip_change(decode.code);
}

// Whether op loads the x87 control word: fldenv, fldcw, frstor, fnsave, fninit.
static bool dyn_fpu_loads_cw(const DynIrOp &op) {
	const Bitu which=(op.modrm>>3)&7;
	if (op.modrm>=0xc0) return op.opcode==0xdb && op.modrm==0xe3;
	return (op.opcode==0xd9 && (which==4 || which==5)) || (op.opcode==0xdd && (which==4 || which==6));
}

// FC_OP1 = nonzero unless the exception masks are those the block is
// translated for.
static void dyn_fpu_masks_differ(void)
{
	gen_mov_word_to_reg(FC_OP1,&fpu.cw.reg,false);
	gen_and_imm(FC_OP1,FPUStatusWord::exceptionMask);
	if (decode.fpu_masked) gen_add_imm(FC_OP1,(uint32_t)-FPUStatusWord::exceptionMask);
	else {
		// all masked carries into bit 6
		gen_add_imm(FC_OP1,1);
		gen_and_imm(FC_OP1,FPUStatusWord::exceptionMask+1);
	}
}

// Leaves the block where the x87 op at op_start would run, unless the
// exception masks are those the block is translated for, and, where the
// block keeps the x87 stack in host registers and has not loaded the control
// word, TOP and the rounding control too. A block that changed them itself
// goes on in one translated from there; any other is retranslated.
static void dyn_fpu_check_masks(void)
{
	if (!dyn_fpu_stack_state_differs()) dyn_fpu_masks_differ();
	const Bitu i=dyn_add_save_info(decode.fpu_masks_loaded ? fpu_resume : retranslate,
	                               gen_create_branch_long_nonzero(FC_OP1,true));
	save_info_dynrec[i].cycles=decode.cycles-1;
	save_info_dynrec[i].eip_change=dyn_eip_change(decode.op_start);
	decode.fpu_masks_checked=true;
}

static void dyn_fpu_post_instruction(uint16_t opcode)
{
	if (dyn_fpu_loads_cw(decode.head)) {
		decode.fpu_masks_loaded=true;
		decode.fpu_masks_checked=false;
	} else if (decode.fpu_masked) return;	// no exception is pending while all are masked
	DYN_CALLS_NO_REG_WRITES;
#ifdef DRC_FPU_HOST_DOUBLES
	gen_fpu_unmasked_pending(FC_OP1);
#else
	// no exception is pending while all of them are masked
	gen_mov_word_to_reg(FC_OP1,&fpu.cw.reg,false);
	gen_and_imm(FC_OP1,FPUStatusWord::exceptionMask);
	gen_add_imm(FC_OP1,(uint32_t)-FPUStatusWord::exceptionMask);
#endif
	const DRC_PTR_SIZE_IM none = gen_create_branch_on_zero(FC_OP1,true);
	gen_call_function_II(FPU_NumericExceptionWithContext,
	                     decode.op_start - decode.code_start, opcode);
	dyn_check_exception(FC_RETOP);
	// IRQ13 when CR0.NE is clear
	dyn_fpu_check_irqrequest();
	gen_fill_branch(none);
}

static void dyn_fpu_post_wait()
{
	gen_call_function_raw(FPU_NumericException);
	dyn_check_exception(FC_RETOP);
	dyn_fpu_check_irqrequest();
}

static void dyn_check_coprocessor(const bool mmx)
{
	if (!decode.fpu_cr0_checked) {
		decode.fpu_cr0_checked = true;
		DYN_CALLS_NO_REG_WRITES;
		gen_mov_word_to_reg(FC_OP1, &cpu.cr0, true);
		gen_and_imm(FC_OP1, CR0_FPUEMULATION | CR0_TASKSWITCH);
		const DRC_PTR_SIZE_IM available = gen_create_branch_on_zero(FC_OP1, true);
		gen_call_function_raw(mmx ? MMX_CoprocessorException : FPU_CoprocessorException);
		dyn_check_exception(FC_RETOP);
		gen_fill_branch(available);
	}
}

static void dyn_fpu_pre_instruction()
{
	dyn_check_coprocessor(false);
	if (!decode.fpu_masks_checked)
		dyn_fpu_check_masks();
}

#include "lock.h"
static INLINE uint8_t LockPrefixRead(PhysPt address)
{
	return mem_readb(address);
}

/*
	The function CreateCacheBlock translates the instruction stream
	until either an unhandled instruction is found, the maximum
	number of translated instructions is reached or some critical
	instruction is encountered.
*/

// Whether op leaves the lazy flags alone, so a later instruction still knows
// their type: moves, lea, movzx/movsx, push, pop, xchg, not, nop and the x87
// ops that leave EFLAGS alone.
static bool dyn_keeps_flags(const DynIrOp &op)
{
	const Bitu opcode = op.opcode;
	if ((opcode >= 0x88 && opcode <= 0x8b) || opcode == 0x8d ||
	    (opcode >= 0x50 && opcode <= 0x5f) || (opcode >= 0x90 && opcode <= 0x97) ||
	    (opcode >= 0xa0 && opcode <= 0xa3) || (opcode >= 0xb0 && opcode <= 0xbf) ||
	    opcode == 0xc6 || opcode == 0xc7 || opcode == 0xd8 || opcode == 0xd9 || opcode == 0xda ||
	    opcode == 0xdc || opcode == 0xdd || opcode == 0xde || opcode == 0x0fb6 ||
	    opcode == 0x0fb7 || opcode == 0x0fbe || opcode == 0x0fbf)
		return true;
	switch (opcode) {
		case 0xdb:
		case 0xdf:
			return op.modrm < 0xe8 || op.modrm > 0xf7; // not fucomi/fcomi
		case 0xf6:
		case 0xf7:
			return ((op.modrm >> 3) & 7) == 2; // not
	}
	return false;
}

static CacheBlockDynRec *CreateCacheBlock(CodePageHandlerDynRec *const codepage, const PhysPt start,
                                          Bitu max_opcodes)
{
	cache_remap_rw();

	// initialize a load of variables
	decode.code_start = start;
	decode.code = start;
	decode.eip_op_start = (PhysPt) -1;
	decode.page.code = codepage;
	decode.page.index = start & 4095;
	decode.page.wmap = codepage->write_map;
	decode.page.invmap = codepage->invalidation_map;
	decode.page.first = start >> 12;
	decode.active_block = decode.block = cache_openblock();
	decode.block->page.start = (uint16_t) decode.page.index;
	decode.block->page.paged = paging.enabled;
	codepage->AddCacheBlock(decode.block);

	if (GETFLAG(TF))
		ir_clear(start & 4095); // a #DB after each instruction shows all flags
	else {
		ir_build(start, static_cast<uint32_t>(start - SegPhys(cs)), codepage->invalidation_map,
		         cpu.code.big, max_opcodes);
		ir_flags_analyse();
	}

	InitFlagsOptimization();
	decode.block->link[0].site = nullptr;
	decode.block->link[1].site = nullptr;
	decode.block->link[0].unlinked = nullptr;
	decode.block->link[1].unlinked = nullptr;
#ifdef DRC_PINNED_GUEST_REGS
	gen_pinned_dirty = 0;
	gen_pinned_unsaved = 0;
	gen_pinned_out_of_line = false;
#endif

#ifndef DRC_USE_PATCHED_LINKS
	// every codeblock that is run sets cache.block.running to itself
	// so the block linking knows the last executed block
	gen_mov_direct_ptr(&cache.block.running, (DRC_PTR_SIZE_IM) decode.block);
#endif

	// start with the cycles check
	dyn_fpu_stack_reset();
	dyn_fpu_stack_unchecked();
#ifdef DRC_LINK_BUDGET
	decode.block->page.carries_budget = false;
	decode.block->link_registers = 0;
	decode.block->link_store_bytes = 0;
	gen_mov_word_to_reg(DRC_LINK_BUDGET, &CPU_Cycles, true);
	dyn_add_save_info(cycle_check, gen_create_branch_long_leqzero(DRC_LINK_BUDGET));
#else
	gen_mov_word_to_reg(FC_RETOP, &CPU_Cycles, true);
	dyn_add_save_info(cycle_check, gen_create_branch_long_leqzero(FC_RETOP));
#endif

	decode.cycles = 0;
	decode.fpu_cr0_checked = false;
	decode.fpu_masked = (fpu.cw.reg & FPUStatusWord::exceptionMask) == FPUStatusWord::exceptionMask;
	decode.fpu_masks_checked = false;
	decode.fpu_masks_loaded = false;
	decode.entry_assumed = dyn_block_may_assume(decode.page.code, decode.page.index);
	decode.stack_flat = decode.entry_assumed && cpu.stack.big;
	decode.stack_checked = false;
	const uint8_t *const code_start = cache.pos;
#ifdef DRC_LINK_BUDGET
	decode.body_start = code_start;
#endif
	while (max_opcodes--) {
		// Flush the pending region before trusting its conservative size bound.
		// Reserve space for the next instruction and all out-of-line exits.
		const auto full = [&]() {
			return (Bitu) (cache.pos - code_start) + dyn_tail_size() + region_size_bound() >
			       CACHE_MAXSIZE - 4096;
		};
		if (full())
			region_flush();
		if (full())
			break;

		decode.seg_prefix = 0;
		decode.seg_prefix_used = false;
		decode.rep = REP_NONE;
		decode.cycles++;
		if (decode.keeps_flags && decode.flags_op_start == decode.prev_op_start)
			decode.flags_op_start = decode.op_start;
		decode.keeps_flags = false;
		RetireDeadFlags();
		decode.prev_op_start = decode.op_start;
		decode.op_start = decode.code;
		decode.op_host_start = cache.pos;
		decode.ir_op =
		    ((decode.op_start ^ decode.code_start) >> 12) ? nullptr : ir_at(decode.op_start & 4095);
		decode.flags_live = decode.ir_op ? decode.ir_op->live_out : (uint8_t) FLG_ALL;

		DynHeadFetch fetch;
		if (ir_decode_head(fetch, cpu.code.big, decode.head) == IMM_BAD)
			goto illegalopcode;
		decode.big_op = decode.head.big_op;
		decode.big_addr = decode.head.big_addr;
		if (decode.head.seg != IR_NO_SEG)
			dyn_segprefix(decode.head.seg);
		if (decode.head.rep)
			decode.rep = decode.head.rep == 0xf2 ? REP_NZ : REP_Z;
		if (decode.head.lock_next && CPU_ArchitectureType >= CPU_ARCHTYPE_80186 &&
		    !CPU_LockPrefixValid(decode.op_start + decode.head.lock_next, LockPrefixRead))
			goto illegalopcode;
		decode.keeps_flags = dyn_keeps_flags(decode.head);
		// A later overwrite must not patch out flags saved by a page fault.
		if (ir_may_page_fault(decode.head))
			AcquireFlags(FMASK_TEST);

		if (region_take())
			continue;
		if (!dyn_fpu_stack_keeps(decode.head))
			region_fpu_flush();
		const Bitu opcode = decode.head.opcode > 0xff ? 0x0f : decode.head.opcode;

		switch (opcode) {
		// instructions 'op reg8,reg8' and 'op [],reg8'
		case 0x00:dyn_dop_ebgb(DOP_ADD);break;
		case 0x08:dyn_dop_ebgb(DOP_OR);break;
		case 0x10:dyn_dop_ebgb(DOP_ADC);break;
		case 0x18:dyn_dop_ebgb(DOP_SBB);break;
		case 0x20:dyn_dop_ebgb(DOP_AND);break;
		case 0x28:dyn_dop_ebgb(DOP_SUB);break;
		case 0x30:dyn_dop_ebgb(DOP_XOR);break;
		case 0x38:dyn_dop_ebgb(DOP_CMP);break;

		// instructions 'op reg8,reg8' and 'op reg8,[]'
		case 0x02:dyn_dop_gbeb(DOP_ADD);break;
		case 0x0a:dyn_dop_gbeb(DOP_OR);break;
		case 0x12:dyn_dop_gbeb(DOP_ADC);break;
		case 0x1a:dyn_dop_gbeb(DOP_SBB);break;
		case 0x22:dyn_dop_gbeb(DOP_AND);break;
		case 0x2a:dyn_dop_gbeb(DOP_SUB);break;
		case 0x32:dyn_dop_gbeb(DOP_XOR);break;
		case 0x3a:dyn_dop_gbeb(DOP_CMP);break;

		// instructions 'op reg16/32,reg16/32' and 'op [],reg16/32'
		case 0x01:dyn_dop_evgv(DOP_ADD);break;
		case 0x09:dyn_dop_evgv(DOP_OR);break;
		case 0x11:dyn_dop_evgv(DOP_ADC);break;
		case 0x19:dyn_dop_evgv(DOP_SBB);break;
		case 0x21:dyn_dop_evgv(DOP_AND);break;
		case 0x29:dyn_dop_evgv(DOP_SUB);break;
		case 0x31:dyn_dop_evgv(DOP_XOR);break;
		case 0x39:dyn_dop_evgv(DOP_CMP);break;

		// instructions 'op reg16/32,reg16/32' and 'op reg16/32,[]'
		case 0x03:dyn_dop_gvev(DOP_ADD);break;
		case 0x0b:dyn_dop_gvev(DOP_OR);break;
		case 0x13:dyn_dop_gvev(DOP_ADC);break;
		case 0x1b:dyn_dop_gvev(DOP_SBB);break;
		case 0x23:dyn_dop_gvev(DOP_AND);break;
		case 0x2b:dyn_dop_gvev(DOP_SUB);break;
		case 0x33:dyn_dop_gvev(DOP_XOR);break;
		case 0x3b:dyn_dop_gvev(DOP_CMP);break;

		// instructions 'op reg8,imm8'
		case 0x04:dyn_dop_byte_imm(DOP_ADD,DRC_REG_EAX,0);break;
		case 0x0c:dyn_dop_byte_imm(DOP_OR,DRC_REG_EAX,0);break;
		case 0x14:dyn_dop_byte_imm(DOP_ADC,DRC_REG_EAX,0);break;
		case 0x1c:dyn_dop_byte_imm(DOP_SBB,DRC_REG_EAX,0);break;
		case 0x24:dyn_dop_byte_imm(DOP_AND,DRC_REG_EAX,0);break;
		case 0x2c:dyn_dop_byte_imm(DOP_SUB,DRC_REG_EAX,0);break;
		case 0x34:dyn_dop_byte_imm(DOP_XOR,DRC_REG_EAX,0);break;
		case 0x3c:dyn_dop_byte_imm(DOP_CMP,DRC_REG_EAX,0);break;

		// instructions 'op reg16/32,imm16/32'
		case 0x05:dyn_dop_word_imm(DOP_ADD,DRC_REG_EAX);break;
		case 0x0d:dyn_dop_word_imm_old(DOP_OR,DRC_REG_EAX,decode.big_op ? decode_fetchd() :  decode_fetchw());break;
		case 0x15:dyn_dop_word_imm_old(DOP_ADC,DRC_REG_EAX,decode.big_op ? decode_fetchd() :  decode_fetchw());break;
		case 0x1d:dyn_dop_word_imm_old(DOP_SBB,DRC_REG_EAX,decode.big_op ? decode_fetchd() :  decode_fetchw());break;
		case 0x25:dyn_dop_word_imm(DOP_AND,DRC_REG_EAX);break;
		case 0x2d:dyn_dop_word_imm_old(DOP_SUB,DRC_REG_EAX,decode.big_op ? decode_fetchd() :  decode_fetchw());break;
		case 0x35:dyn_dop_word_imm_old(DOP_XOR,DRC_REG_EAX,decode.big_op ? decode_fetchd() :  decode_fetchw());break;
		case 0x3d:dyn_dop_word_imm_old(DOP_CMP,DRC_REG_EAX,decode.big_op ? decode_fetchd() :  decode_fetchw());break;

		// push segment register onto stack
		case 0x06:dyn_push_seg(DRC_SEG_ES);break;
		case 0x0e:dyn_push_seg(DRC_SEG_CS);break;
		case 0x16:dyn_push_seg(DRC_SEG_SS);break;
		case 0x1e:dyn_push_seg(DRC_SEG_DS);break;

		// pop segment register from stack
		case 0x07:dyn_pop_seg(DRC_SEG_ES);break;
		case 0x17:dyn_pop_seg(DRC_SEG_SS);break;
		case 0x1f:dyn_pop_seg(DRC_SEG_DS);break;

		// segment prefixes
//		case 0x27: DAA missing
//		case 0x2f: DAS missing
//		case 0x37: AAA missing
//		case 0x3f: AAS missing

		// dual opcodes
		case 0x0f:
		{
			const Bitu dual_code=decode.head.opcode&0xff;
			switch (dual_code) {
				case 0x00:
					if ((reg_flags & FLAG_VM) || (!cpu.pmode)) goto illegalopcode;
					dyn_grp6();
					break;
				case 0x01:
					if (dyn_grp7()) goto finish_block;
					break;
/*				case 0x02:
					if ((reg_flags & FLAG_VM) || (!cpu.pmode)) goto illegalopcode;
					dyn_larlsl(true);
					break;
				case 0x03:
					if ((reg_flags & FLAG_VM) || (!cpu.pmode)) goto illegalopcode;
					dyn_larlsl(false);
					break; */

				// hinting NOPs
				case 0x19:case 0x1a:case 0x1b:case 0x1c:case 0x1d:case 0x1e:case 0x1f:
					dyn_get_modrm();
					dyn_skip_ea();
					break;

				case 0x20:dyn_mov_from_crx();break;
				case 0x22:dyn_mov_to_crx();goto finish_block;

				// short conditional jumps
				case 0x80:case 0x81:case 0x82:case 0x83:case 0x84:case 0x85:case 0x86:case 0x87:	
				case 0x88:case 0x89:case 0x8a:case 0x8b:case 0x8c:case 0x8d:case 0x8e:case 0x8f:	
					dyn_branched_exit((BranchTypes)(dual_code&0xf),
						decode.big_op ? (int32_t)decode_fetchd() : (int16_t)decode_fetchw());
					goto finish_block;

				// conditional byte set instructions
/*				case 0x90:case 0x91:case 0x92:case 0x93:case 0x94:case 0x95:case 0x96:case 0x97:	
				case 0x98:case 0x99:case 0x9a:case 0x9b:case 0x9c:case 0x9d:case 0x9e:case 0x9f:	
					dyn_set_byte_on_condition((BranchTypes)(dual_code&0xf));
					AcquireFlags(FMASK_TEST);
					break; */

				// push/pop segment registers
				case 0xa0:dyn_push_seg(DRC_SEG_FS);break;
				case 0xa1:dyn_pop_seg(DRC_SEG_FS);break;
				case 0xa8:dyn_push_seg(DRC_SEG_GS);break;
				case 0xa9:dyn_pop_seg(DRC_SEG_GS);break;

				// double shift instructions
				case 0xa4:dyn_dshift_ev_gv(true,true);break;
				case 0xa5:dyn_dshift_ev_gv(true,false);break;
				case 0xac:dyn_dshift_ev_gv(false,true);break;
				case 0xad:dyn_dshift_ev_gv(false,false);break;

				case 0xaf:dyn_imul_gvev(0);break;

				// lfs
				case 0xb4:
					dyn_get_modrm();
					if (GCC_UNLIKELY(decode.modrm.mod==3)) goto illegalopcode;
					dyn_load_seg_off_ea(DRC_SEG_FS);
					break;
				// lgs
				case 0xb5:
					dyn_get_modrm();
					if (GCC_UNLIKELY(decode.modrm.mod==3)) goto illegalopcode;
					dyn_load_seg_off_ea(DRC_SEG_GS);
					break;

				// zero-extending moves
				case 0xb6:dyn_movx_ev_gb(false);break;
				case 0xb7:dyn_movx_ev_gw(false);break;

				// sign-extending moves
				case 0xbe:dyn_movx_ev_gb(true);break;
				case 0xbf:dyn_movx_ev_gw(true);break;

				default:
#if DYN_LOG
//					LOG_MSG("Unhandled dual opcode 0F%02X",dual_code);
#endif
					goto illegalopcode;
			}
			break;
		}

		// 'inc/dec reg16/32'
		case 0x40:case 0x41:case 0x42:case 0x43:case 0x44:case 0x45:case 0x46:case 0x47:	
			dyn_sop_word(SOP_INC,opcode&7);
			break;
		case 0x48:case 0x49:case 0x4a:case 0x4b:case 0x4c:case 0x4d:case 0x4e:case 0x4f:	
			dyn_sop_word(SOP_DEC,opcode&7);
			break;

		// 'push/pop reg16/32'
		case 0x50:case 0x51:case 0x52:case 0x53:case 0x54:case 0x55:case 0x56:case 0x57:	
			dyn_push_reg(opcode&7);
			break;
		case 0x58:case 0x59:case 0x5a:case 0x5b:case 0x5c:case 0x5d:case 0x5e:case 0x5f:	
			dyn_pop_reg(opcode&7);
			break;

		case 0x60:
			if (decode.big_op) gen_call_function_raw(dynrec_pusha_dword);
			else gen_call_function_raw(dynrec_pusha_word);
			break;
		case 0x61:
			if (decode.big_op) gen_call_function_raw(dynrec_popa_dword);
			else gen_call_function_raw(dynrec_popa_word);
			break;

//		case 0x62: BOUND missing
//		case 0x61: ARPL missing

		// 'push imm8/16/32'
		case 0x68:
			dyn_push_word_imm(decode.big_op ? decode_fetchd() :  decode_fetchw());
			break;
		case 0x6a:
			dyn_push_byte_imm((int8_t)decode_fetchb());
			break;

		// signed multiplication
		case 0x69:dyn_imul_gvev(decode.big_op ? 4 : 2);break;
		case 0x6b:dyn_imul_gvev(1);break;

//		case 0x6c to 0x6f missing (ins/outs)

		// short conditional jumps
		case 0x70:case 0x71:case 0x72:case 0x73:case 0x74:case 0x75:case 0x76:case 0x77:	
		case 0x78:case 0x79:case 0x7a:case 0x7b:case 0x7c:case 0x7d:case 0x7e:case 0x7f:	
			dyn_branched_exit((BranchTypes)(opcode&0xf),(int8_t)decode_fetchb());	
			goto finish_block;

		// 'op []/reg8,imm8'
		case 0x80:
		case 0x82:dyn_grp1_eb_ib();break;

		// 'op []/reg16/32,imm16/32'
		case 0x81:dyn_grp1_ev_iv(false);break;
		case 0x83:dyn_grp1_ev_iv(true);break;

		// 'test []/reg8/16/32,reg8/16/32'
		case 0x84:dyn_dop_gbeb(DOP_TEST);break;
		case 0x85:dyn_dop_gvev(DOP_TEST);break;

		// 'xchg reg8/16/32,[]/reg8/16/32'
		case 0x86:dyn_dop_ebgb_xchg();break;
		case 0x87:dyn_dop_evgv_xchg();break;

		// 'mov []/reg8/16/32,reg8/16/32'
		case 0x88:dyn_dop_ebgb_mov();break;
		case 0x89:dyn_dop_evgv_mov();break;
		// 'mov reg8/16/32,[]/reg8/16/32'
		case 0x8a:dyn_dop_gbeb_mov();break;
		case 0x8b:dyn_dop_gvev_mov();break;

		// move segment register into memory or a 16bit register
		case 0x8c:dyn_mov_ev_seg();break;

		// load effective address
		case 0x8d:
			dyn_get_modrm();
			if (GCC_UNLIKELY(decode.modrm.mod==3)) goto illegalopcode;  // Direct register causes #UD exception
			dyn_lea();
			break;

		// move a value from memory or a 16bit register into a segment register
		case 0x8e:dyn_mov_seg_ev();break;

		// 'pop []'
		case 0x8f:dyn_pop_ev();break;

		case 0x90:	// nop
			break;

		case 0x91:case 0x92:case 0x93:case 0x94:case 0x95:case 0x96:case 0x97:
			dyn_xchg_ax(opcode&7);
			break;

		// sign-extend al into ax/sign-extend ax into eax
		case 0x98:dyn_cbw();break;
		// sign-extend ax into dx:ax/sign-extend eax into edx:eax
		case 0x99:dyn_cwd();break;

		case 0x9a:dyn_call_far_imm();goto finish_block;

		case 0x9b:	// wait
			gen_call_function_raw(FPU_WaitException);
			dyn_check_exception(FC_RETOP);
#ifdef CPU_FPU
			dyn_fpu_post_wait();
#endif
			break;

		case 0x9c:	// pushf
			AcquireFlags(FMASK_TEST);
			gen_call_function_I(CPU_PUSHF,decode.big_op);
			dyn_check_exception(FC_RETOP);
			break;
		case 0x9d:	// popf
			gen_call_function_I(CPU_POPF,decode.big_op);
			dyn_check_exception(FC_RETOP);
			dyn_check_trapflag();
			InvalidateFlags();
			break;

		case 0x9e:dyn_sahf();break;
//		case 0x9f: LAHF missing

		// 'mov al/ax,[]'
		case 0xa0:
			dyn_mov_byte_al_direct(decode.big_addr ? decode_fetchd() : decode_fetchw());
			break;
		case 0xa1:
			dyn_mov_byte_ax_direct(decode.big_addr ? decode_fetchd() : decode_fetchw());
			break;
		// 'mov [],al/ax'
		case 0xa2:
			dyn_mov_byte_direct_al();
			break;
		case 0xa3:
			dyn_mov_byte_direct_ax(decode.big_addr ? decode_fetchd() : decode_fetchw());
			break;


//		case 0xa6 to 0xaf string operations, some missing

		// movsb/w/d
		case 0xa4:dyn_string(STR_MOVSB);break;
		case 0xa5:dyn_string(decode.big_op ? STR_MOVSD : STR_MOVSW);break;

		// stosb/w/d
		case 0xaa:dyn_string(STR_STOSB);break;
		case 0xab:dyn_string(decode.big_op ? STR_STOSD : STR_STOSW);break;

		// lodsb/w/d
		case 0xac:dyn_string(STR_LODSB);break;
		case 0xad:dyn_string(decode.big_op ? STR_LODSD : STR_LODSW);break;


		// 'test reg8/16/32,imm8/16/32'
		case 0xa8:dyn_dop_byte_imm(DOP_TEST,DRC_REG_EAX,0);break;
		case 0xa9:dyn_dop_word_imm_old(DOP_TEST,DRC_REG_EAX,decode.big_op ? decode_fetchd() :  decode_fetchw());break;

		// 'mov reg8/16/32,imm8/16/32'
		case 0xb0:case 0xb1:case 0xb2:case 0xb3:case 0xb4:case 0xb5:case 0xb6:case 0xb7:	
			dyn_mov_byte_imm(opcode&3,(opcode>>2)&1,decode_fetchb());
			break;
		case 0xb8:case 0xb9:case 0xba:case 0xbb:case 0xbc:case 0xbd:case 0xbe:case 0xbf:	
			dyn_mov_word_imm(opcode&7);
			break;

		// 'shiftop []/reg8,imm8/1/cl'
		case 0xc0:dyn_grp2_eb(grp2_imm);break;
		case 0xd0:dyn_grp2_eb(grp2_1);break;
		case 0xd2:dyn_grp2_eb(grp2_cl);break;

		// 'shiftop []/reg16/32,imm8/1/cl'
		case 0xc1:dyn_grp2_ev(grp2_imm);break;
		case 0xd1:dyn_grp2_ev(grp2_1);break;
		case 0xd3:dyn_grp2_ev(grp2_cl);break;

		// retn [param]
		case 0xc2:dyn_ret_near(decode_fetchw());goto finish_block;
		case 0xc3:dyn_ret_near(0);goto finish_block;

		// les
		case 0xc4:
			dyn_get_modrm();
			if (GCC_UNLIKELY(decode.modrm.mod==3)) goto illegalopcode;
			dyn_load_seg_off_ea(DRC_SEG_ES);
			break;
		// lds
		case 0xc5:
			dyn_get_modrm();
			if (GCC_UNLIKELY(decode.modrm.mod==3)) goto illegalopcode;
			dyn_load_seg_off_ea(DRC_SEG_DS);break;

		// 'mov []/reg8/16/32,imm8/16/32'
		case 0xc6:dyn_dop_ebib_mov();break;
		case 0xc7:dyn_dop_eviv_mov();break;

		case 0xc8:dyn_enter();break;
		case 0xc9:dyn_leave();break;

		// retf [param]
		case 0xca:dyn_ret_far(decode_fetchw());goto finish_block;
		case 0xcb:dyn_ret_far(0);goto finish_block;

		// int/iret
#if !(C_DEBUG)
		case 0xcd:dyn_interrupt(decode_fetchb());goto finish_block;
#endif
		case 0xcf:dyn_iret();goto finish_block;

//		case 0xd4: AAM missing
//		case 0xd5: AAD missing

//		case 0xd6: SALC missing
//		case 0xd7: XLAT missing


#ifdef CPU_FPU
		// floating point instructions
		case 0xd8: case 0xd9: case 0xda: case 0xdb: case 0xdc: case 0xdd: case 0xde: case 0xdf: {
			if (!enable_fpu) goto let_normal_core_handle_it;
			static void (*const escape[8])(void)={dyn_fpu_esc0,dyn_fpu_esc1,dyn_fpu_esc2,dyn_fpu_esc3,
			                                      dyn_fpu_esc4,dyn_fpu_esc5,dyn_fpu_esc6,dyn_fpu_esc7};
			dyn_fpu_pre_instruction();
			if (dyn_fpu_stack_keeps(decode.head)) dyn_fpu_stack_translate();
			else {
				escape[opcode-0xd8]();
				dyn_fpu_stack_unchecked();
			}
			dyn_fpu_post_instruction((uint16_t)(((opcode-0xd8) << 8) | (decode.modrm.mod << 6) |
			                                    (decode.modrm.reg << 3) | decode.modrm.rm));
			break;
		}
#endif


		// loop instructions
		case 0xe0:dyn_loop(LOOP_NE);goto finish_block;
		case 0xe1:dyn_loop(LOOP_E);goto finish_block;
		case 0xe2:dyn_loop(LOOP_NONE);goto finish_block;
		case 0xe3:dyn_loop(LOOP_JCXZ);goto finish_block;


		// 'in al/ax/eax,port_imm'
		case 0xe4:dyn_read_port_byte_direct(decode_fetchb());break;
		case 0xe5:dyn_read_port_word_direct(decode_fetchb());break;
		// 'out port_imm,al/ax/eax'
		case 0xe6:dyn_write_port_byte_direct(decode_fetchb());break;
		case 0xe7:dyn_write_port_word_direct(decode_fetchb());break;

		// 'in al/ax/eax,port_dx'
		case 0xec:dyn_read_port_byte();break;
		case 0xed:dyn_read_port_word();break;
		// 'out port_dx,al/ax/eax'
		case 0xee:dyn_write_port_byte();break;
		case 0xef:dyn_write_port_word();break;


		// 'call near imm16/32'
		case 0xe8:
			dyn_call_near_imm();
			goto finish_block;
		// 'jmp near imm16/32'
		case 0xe9:
			dyn_exit_link(decode.big_op ? (int32_t)decode_fetchd() : (int16_t)decode_fetchw());
			goto finish_block;
		// 'jmp far'
		case 0xea:
			dyn_jmp_far_imm();
			goto finish_block;
		// 'jmp short imm8'
		case 0xeb:
			dyn_exit_link((int8_t)decode_fetchb());
			goto finish_block;


		// repeat prefixes
		case 0xf5:		//CMC
			gen_call_function_raw(dynrec_cmc);
			break;
		case 0xf8:		//CLC
			gen_call_function_raw(dynrec_clc);
			break;
		case 0xf9:		//STC
			gen_call_function_raw(dynrec_stc);
			break;

		case 0xf6:dyn_grp3_eb();break;
		case 0xf7:dyn_grp3_ev();break;

		case 0xfa:		//CLI
			gen_call_function_raw(CPU_CLI);
			dyn_check_exception(FC_RETOP);
			break;
		case 0xfb:		//STI
			gen_call_function_raw(CPU_STI);
			dyn_check_exception(FC_RETOP);
			max_opcodes=1;		//Allow 1 extra opcode
			break;

		case 0xfc:		//CLD
			gen_call_function_raw(dynrec_cld);
			break;
		case 0xfd:		//STD
			gen_call_function_raw(dynrec_std);
			break;

		case 0xfe:
			if (dyn_grp4_eb()) goto finish_block;
			break;
		case 0xff:
			switch (dyn_grp4_ev()) {
			case 0:
				break;
			case 1:
				goto core_close_block;
			case 2:
				goto illegalopcode;
			default:
				break;
			}
			break;

		let_normal_core_handle_it:
		default:
#if DYN_LOG
//			LOG_MSG("Dynrec unhandled opcode %X",opcode);
#endif
			goto illegalopcode;
		}
	}
	// link to next block because the maximum number of opcodes has been reached
	region_flush();
	RetireDeadFlags();
	dyn_fpu_stack_flush();
	dyn_set_eip_end();
	dyn_reduce_cycles();
	dyn_jmp_link(0,(uint32_t)(decode.code-decode.code_start));
	dyn_closeblock();
    goto finish_block;
core_close_block:
	region_flush();
	dyn_fpu_stack_flush();
	dyn_reduce_cycles();
	dyn_return_via_lookup();
	dyn_closeblock();
	goto finish_block;
illegalopcode:
	ir.expect=4096;	// it may have stopped inside the instruction
	// some unhandled opcode has been encountered
	region_flush();
	dyn_fpu_stack_flush();
	dyn_set_eip_last();
	dyn_reduce_cycles();
	dyn_return(BR_Opcode);	// tell the core what happened
	dyn_closeblock();
	goto finish_block;
finish_block:
	if (!((decode.code^decode.code_start)>>12)) ir_check(decode.code&4095);

	// setup the correct end-address
	decode.page.index--;
	decode.active_block->page.end=(uint16_t)decode.page.index;
	// the bytes the instruction list read past the block, so that a store to them retranslates it
	if (decode.active_block==decode.block) {
		for (Bitu i=decode.page.index+1;i<ir.end;i++) decode.page.wmap[i]++;
		if (ir.end>decode.page.index+1) decode.block->page.end=(uint16_t)(ir.end-1);
	}
//	LOG_MSG("Created block size %d start %d end %d",decode.block->cache.size,decode.block->page.start,decode.block->page.end);

	cache_remap_rx();

	return decode.block;
}
