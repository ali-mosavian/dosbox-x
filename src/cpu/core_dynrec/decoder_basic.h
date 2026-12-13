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



/*
	This file provides some definitions and basic level functions
	that use code generating functions from risc_?.h
	Important is the function call generation including parameter
	loading, the effective address calculation and the memory
	access functions.
*/


// instructions that use one operand
enum SingleOps {
	SOP_INC,SOP_DEC,
	SOP_NOT,SOP_NEG
};

// instructions that use two operand
enum DualOps {
	DOP_ADD,DOP_ADC,
	DOP_SUB,DOP_SBB,
	DOP_CMP,DOP_XOR,
	DOP_AND,DOP_OR,
	DOP_TEST,
	DOP_MOV,
	DOP_XCHG
};

// shift and rotate functions
enum ShiftOps {
	SHIFT_ROL,SHIFT_ROR,
	SHIFT_RCL,SHIFT_RCR,
	SHIFT_SHL,SHIFT_SHR,
	SHIFT_SAL,SHIFT_SAR
};

// branch conditions
enum BranchTypes {
	BR_O,BR_NO,BR_B,BR_NB,
	BR_Z,BR_NZ,BR_BE,BR_NBE,
	BR_S,BR_NS,BR_P,BR_NP,
	BR_L,BR_NL,BR_LE,BR_NLE
};

// string instructions
enum StringOps {
	STR_OUTSB=0,STR_OUTSW,STR_OUTSD,
	STR_INSB=4,STR_INSW,STR_INSD,
	STR_MOVSB=8,STR_MOVSW,STR_MOVSD,
	STR_LODSB=12,STR_LODSW,STR_LODSD,
	STR_STOSB=16,STR_STOSW,STR_STOSD,
	STR_SCASB=20,STR_SCASW,STR_SCASD,
	STR_CMPSB=24,STR_CMPSW,STR_CMPSD
};

// repeat prefix type (for string operations)
enum REP_Type {
	REP_NONE=0,REP_NZ,REP_Z
};

// loop type
enum LoopTypes {
	LOOP_NONE,LOOP_NE,LOOP_E,LOOP_JCXZ
};

// rotate operand type
enum grp2_types {
	grp2_1,grp2_imm,grp2_cl
};

// opcode mapping for group1 instructions
static DualOps grp1_table[8]={
	DOP_ADD,DOP_OR,DOP_ADC,DOP_SBB,DOP_AND,DOP_SUB,DOP_XOR,DOP_CMP
};


// The x87 stack as the code translated so far leaves it, relative to the
// stack at block entry: ST(i) is slot (top+i)&7, in d-register reg[slot] once
// loaded. See dyn_fpu_stack.h.
struct DynFpuStack {
	uint8_t top;
	uint8_t loaded;		// slots in their d-register
	uint8_t written;	// loaded slots whose value memory does not have yet
	uint8_t freed;		// slots popped and not written since
	uint8_t reg[8];
	int8_t mem_top;		// TOP in memory where generated code checked it, -1 if unknown
	int8_t rc;			// the rounding control likewise
};

// decoding information used during translation of a code block
static struct DynDecodeDynRec {
	PhysPt code;			// pointer to next byte in the instruction stream
	PhysPt code_start;		// pointer to the start of the current code block
	PhysPt op_start;		// pointer to the start of the current instruction
	PhysPt prev_op_start;	// pointer to the start of the previous instruction
	PhysPt eip_op_start;	// the instruction whose start generated code stored in reg_eip
	Bitu flags_type;		// lazy flags type the instruction at flags_op_start sets
	PhysPt flags_op_start;
	bool keeps_flags;		// the instruction at op_start leaves the lazy flags alone
	const DynIrOp* ir_op;	// the instruction at op_start in the instruction list, if there
	DynIrOp head;			// prefixes, opcode and modrm of the instruction at op_start
	uint8_t flags_live;		// FLG_ flags code after the instruction at op_start may read
	const uint8_t* op_host_start;	// cache.pos when the instruction at op_start began
#ifdef DRC_LINK_BUDGET
	const uint8_t *body_start;
#endif
	bool fpu_cr0_checked;	// an x87 op of this block checked CR0, which no later one in it can change
	bool fpu_masked;		// the block is translated for all x87 exceptions masked
	bool fpu_masks_checked;	// generated code checked the masks agree with fpu_masked since they last changed
	bool fpu_masks_loaded;	// an x87 op of this block loaded the control word
	bool entry_assumed;		// the block may be translated for state at its entry that code checks
	bool stack_flat;		// translated for a 32-bit stack, once a guard has checked it
	bool stack_checked;		// stack assumptions checked in this region
	DynFpuStack fpu_stack;
	bool big_op;			// operand modifier
	bool big_addr;			// address modifier
	REP_Type rep;			// current repeat prefix
	Bitu cycles;			// number cycles used by currently translated code
	bool seg_prefix_used;	// segment overridden
	uint8_t seg_prefix;		// segment prefix (if seg_prefix_used==true)

	// block that contains the first instruction translated
	CacheBlockDynRec * block;
	// block that contains the current byte of the instruction stream
	CacheBlockDynRec * active_block;

	// the active page (containing the current byte of the instruction stream)
	struct {
		CodePageHandlerDynRec * code;
		Bitu index;		// index to the current byte of the instruction stream
		uint8_t * wmap;	// write map that indicates code presence for every byte of this page
		uint8_t * invmap;	// invalidation map
		Bitu first;		// page number 
	} page;

	// modrm state of the current instruction (if used)
	struct {
//		Bitu val;
		Bitu mod;
		uint8_t rm;
		Bitu reg;
	} modrm;
} decode;


static bool MakeCodePage(Bitu lin_addr,CodePageHandlerDynRec * &cph) {
	uint8_t rdval;
	//Ensure page contains memory:
	if (GCC_UNLIKELY(mem_readb_checked((PhysPt)lin_addr,&rdval))) return true;

	PageHandler * handler=get_tlb_readhandler((PhysPt)lin_addr);
	if (handler->flags & PFLAG_HASCODE) {
		// this is a codepage handler, and the one that we're looking for
		cph=(CodePageHandlerDynRec *)handler;
		return false;
	}
	if (handler->flags & PFLAG_NOCODE) {
		if (false) { // PAGING_ForcePageInit(lin_addr)) {
			handler=get_tlb_readhandler((PhysPt)lin_addr);
			if (handler->flags & PFLAG_HASCODE) {
				cph=(CodePageHandlerDynRec *)handler;
				return false;
			}
		}
		if (handler->flags & PFLAG_NOCODE) {
			LOG_MSG("DYNREC:Can't run code in this page");
			cph=nullptr;
			return false;
		}
	} 
	const PageNum lin_page = PageNum(lin_addr >> 12u);
	PageNum phys_page = lin_page;
	// find the physical page that the linear page is mapped to
	if (!PAGING_MakePhysPage(phys_page)) {
		LOG_MSG("DYNREC:Can't find physpage");
		cph=nullptr;
		return false;
	}
	// find a free CodePage
	if (!cache.free_pages) {
		if (cache.used_pages!=decode.page.code) cache.used_pages->ClearRelease();
		else {
			// try another page to avoid clearing our source-crosspage
			if ((cache.used_pages->next) && (cache.used_pages->next!=decode.page.code))
				cache.used_pages->next->ClearRelease();
			else {
				LOG_MSG("DYNREC:Invalid cache links");
				cache.used_pages->ClearRelease();
			}
		}
	}
	CodePageHandlerDynRec * cpagehandler=cache.free_pages;
    if (cache.free_pages != NULL) {
        cache.free_pages = cache.free_pages->next;
        // adjust previous and next page pointer
        cpagehandler->prev = cache.last_page;
        cpagehandler->next = nullptr;
        if (cache.last_page) cache.last_page->next = cpagehandler;
        cache.last_page = cpagehandler;
        if (!cache.used_pages) cache.used_pages = cpagehandler;
    }
    else {
        E_Exit("NULL cache.free_pages in MakeCodePage");
    }

	// initialize the code page handler and add the handler to the memory page
	cpagehandler->SetupAt(phys_page,handler);
	MEM_SetPageHandler(phys_page,1,cpagehandler);
	PAGING_UnlinkPages(lin_page,1);
	cph=cpagehandler;
	return false;
}

static void decode_advancepage(void) {
	// Advance to the next page
	decode.active_block->page.end=4095;
	// trigger possible page fault here
	decode.page.first++;
	Bitu faddr=decode.page.first << 12;
	mem_readb((PhysPt)faddr);
	MakeCodePage(faddr,decode.page.code);
	CacheBlockDynRec * newblock=cache_getblock();
	decode.active_block->crossblock=newblock;
	newblock->crossblock=decode.active_block;
	decode.active_block=newblock;
	decode.active_block->page.start=0;
	decode.page.code->AddCrossBlock(decode.active_block);
	decode.page.wmap=decode.page.code->write_map;
	decode.page.invmap=decode.page.code->invalidation_map;
	decode.page.index=0;
}

// fetch the next byte of the instruction stream
static uint8_t decode_fetchb(void) {
	if (GCC_UNLIKELY(decode.page.index>=4096)) {
		decode_advancepage();
	}
	decode.page.wmap[decode.page.index]+=0x01;
	decode.page.index++;
	decode.code+=1;
	return mem_readb(decode.code-1);
}
// fetch the next word of the instruction stream
static uint16_t decode_fetchw(void) {
	if (GCC_UNLIKELY(decode.page.index>=4095)) {
   		uint16_t val=decode_fetchb();
		val|=decode_fetchb() << 8;
		return val;
	}
	*(uint16_t *)&decode.page.wmap[decode.page.index]+=0x0101;
	decode.code+=2;decode.page.index+=2;
	return mem_readw(decode.code-2);
}
// fetch the next dword of the instruction stream
static uint32_t decode_fetchd(void) {
	if (GCC_UNLIKELY(decode.page.index>=4093)) {
   		uint32_t val=decode_fetchb();
		val|=decode_fetchb() << 8;
		val|=decode_fetchb() << 16;
		val|=decode_fetchb() << 24;
		return val;
        /* Advance to the next page */
	}
	*(uint32_t *)&decode.page.wmap[decode.page.index]+=0x01010101;
	decode.code+=4;decode.page.index+=4;
	return mem_readd(decode.code-4);
}

#define START_WMMEM 64

// adjust writemap mask to care for map holes due to special
// codefetch functions
static void INLINE decode_increase_wmapmask(Bitu size) {
	Bitu mapidx;
	CacheBlockDynRec* activecb=decode.active_block; 
	if (GCC_UNLIKELY(!activecb->cache.wmapmask)) {
		// no mask memory yet allocated, start with a small buffer
		activecb->cache.wmapmask=(uint8_t*)malloc(START_WMMEM);
        if (activecb->cache.wmapmask != NULL)
            memset(activecb->cache.wmapmask, 0, START_WMMEM);
        else
            E_Exit("Memory allocation failed in decode_increase_wmapmask");
		activecb->cache.maskstart=(uint16_t)decode.page.index;	// start of buffer is current code position
		activecb->cache.masklen=START_WMMEM;
		mapidx=0;
	} else {
		mapidx=decode.page.index-activecb->cache.maskstart;
		if (GCC_UNLIKELY(mapidx+size>=activecb->cache.masklen)) {
			// mask buffer too small, increase
			Bitu newmasklen=activecb->cache.masklen*(Bitu)4;
			if (newmasklen<mapidx+size) newmasklen=((mapidx+size)&~3)*2;
			uint8_t* tempmem=(uint8_t*)malloc(newmasklen);
            if (tempmem != NULL) {
                memset(tempmem, 0, newmasklen);
                memcpy(tempmem, activecb->cache.wmapmask, activecb->cache.masklen);
                free(activecb->cache.wmapmask);
                activecb->cache.wmapmask = tempmem;
                activecb->cache.masklen = (uint16_t)newmasklen;
            }
            else
                E_Exit("Memory allocation failed in decode_increase_wmapmask");
        }
    }
    // update mask entries
    if (activecb->cache.wmapmask != NULL) {
        switch (size) {
        case 1: activecb->cache.wmapmask[mapidx] += 0x01; break;
        case 2: (*(uint16_t*)& activecb->cache.wmapmask[mapidx]) += 0x0101; break;
        case 4: (*(uint32_t*)& activecb->cache.wmapmask[mapidx]) += 0x01010101; break;
        }
    }
}

// fetch a byte, val points to the code location if possible,
// otherwise val contains the current value read from the position
static bool decode_fetchb_imm(Bitu & val) {
	if (GCC_UNLIKELY(decode.page.index>=4096)) {
		decode_advancepage();
	}
	// see if position is directly accessible
	if (decode.page.invmap != NULL) {
		if (decode.page.invmap[decode.page.index] == 0) {
			// position not yet modified
			val=(uint32_t)decode_fetchb();
			return false;
		}

		HostPt tlb_addr=get_tlb_read(decode.code);
		if (tlb_addr) {
			val=(Bitu)(tlb_addr+decode.code);
			decode_increase_wmapmask(1);
			decode.code++;
			decode.page.index++;
			return true;
		}
	}
	// first time decoding or not directly accessible, just fetch the value
	val=(uint32_t)decode_fetchb();
	return false;
}

// fetch a word, val points to the code location if possible,
// otherwise val contains the current value read from the position
static bool decode_fetchw_imm(Bitu & val) {
	if (decode.page.index<4095) {
		if (decode.page.invmap != NULL) {
			if ((decode.page.invmap[decode.page.index] == 0) &&
				(decode.page.invmap[decode.page.index + 1] == 0)) {
				// position not yet modified
				val=decode_fetchw();
				return false;
			}

			HostPt tlb_addr=get_tlb_read(decode.code);
			// see if position is directly accessible
			if (tlb_addr) {
				val=(Bitu)(tlb_addr+decode.code);
				decode_increase_wmapmask(2);
				decode.code+=2;
				decode.page.index+=2;
				return true;
			}
		}
	}
	// first time decoding or not directly accessible, just fetch the value
	val=decode_fetchw();
	return false;
}

// fetch a dword, val points to the code location if possible,
// otherwise val contains the current value read from the position
static bool decode_fetchd_imm(Bitu & val) {
	if (decode.page.index<4093) {
		if (decode.page.invmap != NULL) {
			if ((decode.page.invmap[decode.page.index] == 0) &&
				(decode.page.invmap[decode.page.index + 1] == 0) &&
				(decode.page.invmap[decode.page.index + 2] == 0) &&
				(decode.page.invmap[decode.page.index + 3] == 0)) {
				// position not yet modified
				val=decode_fetchd();
				return false;
			}

			HostPt tlb_addr=get_tlb_read(decode.code);
			// see if position is directly accessible
			if (tlb_addr) {
				val=(Bitu)(tlb_addr+decode.code);
				decode_increase_wmapmask(4);
				decode.code+=4;
				decode.page.index+=4;
				return true;
			}
		}
	}
	// first time decoding or not directly accessible, just fetch the value
	val=decode_fetchd();
	return false;
}


// Fetches the next byte for ir_decode_head, which fails on one that is known
// to be modified a lot.
class DynHeadFetch {
public:
	DynHeadFetch() : ok(true) {}
	uint8_t b(void) {
		if (decode.page.invmap && decode.page.index<4096 && decode.page.invmap[decode.page.index]>=4) {
			ok=false;
			return 0;
		}
		const uint8_t val=decode_fetchb();
		if (decode.page.invmap && decode.page.invmap[decode.page.index-1]>=4) ok=false;
		return val;
	}
	bool ok;
};

// modrm decoding helper: ir_decode_head fetched it, for opcodes it knows to have one
static void INLINE dyn_get_modrm(void) {
	const Bitu val=decode.head.has_modrm ? decode.head.modrm : decode_fetchb();
	decode.modrm.mod=(val >> 6) & 3;
	decode.modrm.reg=(val >> 3) & 7;
	decode.modrm.rm=(val & 7);
}

// Fetches the SIB byte and displacement of the current modrm, for an
// instruction that does not access its operand.
static void dyn_skip_ea(void) {
	struct {
		uint8_t b(void) { return decode_fetchb(); }
		void skip(Bitu n) { while (n--) decode_fetchb(); }
	} fetch;
	ir_skip_ea(fetch,(uint8_t)((decode.modrm.mod << 6) | (decode.modrm.reg << 3) | decode.modrm.rm),decode.big_addr);
}


#ifdef DRC_USE_SEGS_ADDR

#define MOV_SEG_VAL_TO_HOST_REG(host_reg, seg_index) gen_mov_seg16_to_reg(host_reg,(DRC_PTR_SIZE_IM)(DRCD_SEG_VAL(seg_index)) - (DRC_PTR_SIZE_IM)(&Segs))

#define MOV_SEG_PHYS_TO_HOST_REG(host_reg, seg_index) gen_mov_seg32_to_reg(host_reg,(DRC_PTR_SIZE_IM)(DRCD_SEG_PHYS(seg_index)) - (DRC_PTR_SIZE_IM)(&Segs))
#define ADD_SEG_PHYS_TO_HOST_REG(host_reg, seg_index) gen_add_seg32_to_reg(host_reg,(DRC_PTR_SIZE_IM)(DRCD_SEG_PHYS(seg_index)) - (DRC_PTR_SIZE_IM)(&Segs))

#else

#define MOV_SEG_VAL_TO_HOST_REG(host_reg, seg_index) gen_mov_word_to_reg(host_reg,DRCD_SEG_VAL(seg_index),false)

#define MOV_SEG_PHYS_TO_HOST_REG(host_reg, seg_index) gen_mov_word_to_reg(host_reg,DRCD_SEG_PHYS(seg_index),true)
#define ADD_SEG_PHYS_TO_HOST_REG(host_reg, seg_index) gen_add(host_reg,DRCD_SEG_PHYS(seg_index))

#endif


#ifdef DRC_USE_REGS_ADDR

#define MOV_REG_VAL_TO_HOST_REG(host_reg, reg_index) gen_mov_regval32_to_reg(host_reg,(DRC_PTR_SIZE_IM)(DRCD_REG_VAL(reg_index)) - (DRC_PTR_SIZE_IM)(&cpu_regs))
#define ADD_REG_VAL_TO_HOST_REG(host_reg, reg_index) gen_add_regval32_to_reg(host_reg,(DRC_PTR_SIZE_IM)(DRCD_REG_VAL(reg_index)) - (DRC_PTR_SIZE_IM)(&cpu_regs))

#define MOV_REG_WORD16_TO_HOST_REG(host_reg, reg_index) gen_mov_regval16_to_reg(host_reg,(DRC_PTR_SIZE_IM)(DRCD_REG_WORD(reg_index,false)) - (DRC_PTR_SIZE_IM)(&cpu_regs))
#define MOV_REG_WORD32_TO_HOST_REG(host_reg, reg_index) gen_mov_regval32_to_reg(host_reg,(DRC_PTR_SIZE_IM)(DRCD_REG_WORD(reg_index,true)) - (DRC_PTR_SIZE_IM)(&cpu_regs))
#define MOV_REG_WORD_TO_HOST_REG(host_reg, reg_index, dword) gen_mov_regword_to_reg(host_reg,(DRC_PTR_SIZE_IM)(DRCD_REG_WORD(reg_index,dword)) - (DRC_PTR_SIZE_IM)(&cpu_regs), dword)

#define MOV_REG_WORD16_FROM_HOST_REG(host_reg, reg_index) gen_mov_regval16_from_reg(host_reg,(DRC_PTR_SIZE_IM)(DRCD_REG_WORD(reg_index,false)) - (DRC_PTR_SIZE_IM)(&cpu_regs))
#define MOV_REG_WORD32_FROM_HOST_REG(host_reg, reg_index) gen_mov_regval32_from_reg(host_reg,(DRC_PTR_SIZE_IM)(DRCD_REG_WORD(reg_index,true)) - (DRC_PTR_SIZE_IM)(&cpu_regs))
#define MOV_REG_WORD_FROM_HOST_REG(host_reg, reg_index, dword) gen_mov_regword_from_reg(host_reg,(DRC_PTR_SIZE_IM)(DRCD_REG_WORD(reg_index,dword)) - (DRC_PTR_SIZE_IM)(&cpu_regs), dword)

#define MOV_REG_BYTE_TO_HOST_REG_LOW(host_reg, reg_index, high_byte) gen_mov_regbyte_to_reg_low(host_reg,(DRC_PTR_SIZE_IM)(DRCD_REG_BYTE(reg_index,high_byte)) - (DRC_PTR_SIZE_IM)(&cpu_regs))
#define MOV_REG_BYTE_TO_HOST_REG_LOW_CANUSEWORD(host_reg, reg_index, high_byte) gen_mov_regbyte_to_reg_low_canuseword(host_reg,(DRC_PTR_SIZE_IM)(DRCD_REG_BYTE(reg_index,high_byte)) - (DRC_PTR_SIZE_IM)(&cpu_regs))
#define MOV_REG_BYTE_FROM_HOST_REG_LOW(host_reg, reg_index, high_byte) gen_mov_regbyte_from_reg_low(host_reg,(DRC_PTR_SIZE_IM)(DRCD_REG_BYTE(reg_index,high_byte)) - (DRC_PTR_SIZE_IM)(&cpu_regs))

#define MOV_FLAGS_TO_HOST_REG(host_reg) gen_mov_regval32_to_reg(host_reg,(DRC_PTR_SIZE_IM)(DRCD_REG_FLAGS) - (DRC_PTR_SIZE_IM)(&cpu_regs))

#else

#define MOV_REG_VAL_TO_HOST_REG(host_reg, reg_index) gen_mov_word_to_reg(host_reg,DRCD_REG_VAL(reg_index),true)
#define ADD_REG_VAL_TO_HOST_REG(host_reg, reg_index) gen_add(host_reg,DRCD_REG_VAL(reg_index))

#define MOV_REG_WORD16_TO_HOST_REG(host_reg, reg_index) gen_mov_word_to_reg(host_reg,DRCD_REG_WORD(reg_index,false),false)
#define MOV_REG_WORD32_TO_HOST_REG(host_reg, reg_index) gen_mov_word_to_reg(host_reg,DRCD_REG_WORD(reg_index,true),true)
#define MOV_REG_WORD_TO_HOST_REG(host_reg, reg_index, dword) gen_mov_word_to_reg(host_reg,DRCD_REG_WORD(reg_index,dword),dword)

#define MOV_REG_WORD16_FROM_HOST_REG(host_reg, reg_index) gen_mov_word_from_reg(host_reg,DRCD_REG_WORD(reg_index,false),false)
#define MOV_REG_WORD32_FROM_HOST_REG(host_reg, reg_index) gen_mov_word_from_reg(host_reg,DRCD_REG_WORD(reg_index,true),true)
#define MOV_REG_WORD_FROM_HOST_REG(host_reg, reg_index, dword) gen_mov_word_from_reg(host_reg,DRCD_REG_WORD(reg_index,dword),dword)

#define MOV_REG_BYTE_TO_HOST_REG_LOW(host_reg, reg_index, high_byte) gen_mov_byte_to_reg_low(host_reg,DRCD_REG_BYTE(reg_index,high_byte))
#define MOV_REG_BYTE_TO_HOST_REG_LOW_CANUSEWORD(host_reg, reg_index, high_byte) gen_mov_byte_to_reg_low_canuseword(host_reg,DRCD_REG_BYTE(reg_index,high_byte))
#define MOV_REG_BYTE_FROM_HOST_REG_LOW(host_reg, reg_index, high_byte) gen_mov_byte_from_reg_low(host_reg,DRCD_REG_BYTE(reg_index,high_byte))

#define MOV_FLAGS_TO_HOST_REG(host_reg) gen_mov_word_to_reg(host_reg,DRCD_REG_FLAGS,true)

#endif


#define DYN_LEA_MEM_MEM(ea_reg, op1, op2, scale, imm) dyn_lea_mem_mem(ea_reg,op1,op2,scale,imm)

#if defined(DRC_USE_REGS_ADDR) && defined(DRC_USE_SEGS_ADDR)

#define DYN_LEA_SEG_PHYS_REG_VAL(ea_reg, op1_index, op2_index, scale, imm) dyn_lea_segphys_regval(ea_reg,op1_index,op2_index,scale,imm)
#define DYN_LEA_REG_VAL_REG_VAL(ea_reg, op1_index, op2_index, scale, imm) dyn_lea_regval_regval(ea_reg,op1_index,op2_index,scale,imm)
#define DYN_LEA_MEM_REG_VAL(ea_reg, op1, op2_index, scale, imm) dyn_lea_mem_regval(ea_reg,op1,op2_index,scale,imm)

#elif defined(DRC_USE_REGS_ADDR)

#define DYN_LEA_SEG_PHYS_REG_VAL(ea_reg, op1_index, op2_index, scale, imm) dyn_lea_mem_regval(ea_reg,DRCD_SEG_PHYS(op1_index),op2_index,scale,imm)
#define DYN_LEA_REG_VAL_REG_VAL(ea_reg, op1_index, op2_index, scale, imm) dyn_lea_regval_regval(ea_reg,op1_index,op2_index,scale,imm)
#define DYN_LEA_MEM_REG_VAL(ea_reg, op1, op2_index, scale, imm) dyn_lea_mem_regval(ea_reg,op1,op2_index,scale,imm)

#elif defined(DRC_USE_SEGS_ADDR)

#define DYN_LEA_SEG_PHYS_REG_VAL(ea_reg, op1_index, op2_index, scale, imm) dyn_lea_segphys_mem(ea_reg,op1_index,DRCD_REG_VAL(op2_index),scale,imm)
#define DYN_LEA_REG_VAL_REG_VAL(ea_reg, op1_index, op2_index, scale, imm) dyn_lea_mem_mem(ea_reg,DRCD_REG_VAL(op1_index),DRCD_REG_VAL(op2_index),scale,imm)
#define DYN_LEA_MEM_REG_VAL(ea_reg, op1, op2_index, scale, imm) dyn_lea_mem_mem(ea_reg,op1,DRCD_REG_VAL(op2_index),scale,imm)

#else

#define DYN_LEA_SEG_PHYS_REG_VAL(ea_reg, op1_index, op2_index, scale, imm) dyn_lea_mem_mem(ea_reg,DRCD_SEG_PHYS(op1_index),DRCD_REG_VAL(op2_index),scale,imm)
#define DYN_LEA_REG_VAL_REG_VAL(ea_reg, op1_index, op2_index, scale, imm) dyn_lea_mem_mem(ea_reg,DRCD_REG_VAL(op1_index),DRCD_REG_VAL(op2_index),scale,imm)
#define DYN_LEA_MEM_REG_VAL(ea_reg, op1, op2_index, scale, imm) dyn_lea_mem_mem(ea_reg,op1,DRCD_REG_VAL(op2_index),scale,imm)

#endif



// adjust CPU_Cycles value
static void dyn_reduce_cycles(void) {
	if (!decode.cycles) decode.cycles++;
	gen_sub_direct_word(&CPU_Cycles,(uint32_t)decode.cycles,true);
}


// set reg to the start of the next instruction
// set reg_eip to the start of the current instruction
static INLINE void dyn_set_eip_last_end(HostReg reg) {
	gen_mov_word_to_reg(reg,&reg_eip,true);
	gen_add_imm(reg,(uint32_t)(decode.code-decode.code_start));
	gen_add_direct_word(&reg_eip,decode.op_start-decode.code_start,decode.big_op);
	decode.eip_op_start=decode.op_start;
}

// set reg_eip to the start of the current instruction
static INLINE void dyn_set_eip_last(void) {
	gen_add_direct_word(&reg_eip,decode.op_start-decode.code_start,cpu.code.big);
	decode.eip_op_start=decode.op_start;
}

// set reg_eip to the start of the next instruction
static INLINE void dyn_set_eip_end(void) {
	gen_add_direct_word(&reg_eip,decode.code-decode.code_start,cpu.code.big);
}

// set reg_eip to the start of the next instruction plus an offset (imm)
static INLINE void dyn_set_eip_end(HostReg reg,uint32_t imm=0) {
	gen_mov_word_to_reg(reg,&reg_eip,true); //get_extend_word will mask off the upper bits
	//gen_mov_word_to_reg(reg,&reg_eip,decode.big_op);
	gen_add_imm(reg,(uint32_t)(decode.code-decode.code_start+imm));
	if (!decode.big_op) gen_extend_word(false,reg);
}



#ifdef DRC_PINNED_GUEST_REGS
// Calls emitted while one lives skip the pinned register sync they do not need:
// pure calls touch no guest register and cannot fault out of generated code,
// calls with no register writes may read them or fault.
// Unconditional calls also let later ones skip storing what they stored.
struct DynCallSync {
	DynCallSync(GenCallSync sync, bool unconditional)
	        : saved(gen_call_sync), saved_unconditional(gen_call_unconditional) {
		gen_call_sync = sync;
		gen_call_unconditional = unconditional;
	}
	~DynCallSync() {
		gen_call_sync = saved;
		gen_call_unconditional = saved_unconditional;
	}
	GenCallSync saved;
	bool saved_unconditional;
};
#define DYN_CALLS_PURE DynCallSync dyn_call_sync(CALL_SYNC_NONE, false)
#define DYN_CALLS_NO_REG_WRITES DynCallSync dyn_call_sync(CALL_SYNC_STORE, false)
#define DYN_UNCONDITIONAL_CALLS_NO_REG_WRITES DynCallSync dyn_call_sync(CALL_SYNC_STORE, true)
#else
#define DYN_CALLS_PURE
#define DYN_CALLS_NO_REG_WRITES
#define DYN_UNCONDITIONAL_CALLS_NO_REG_WRITES
#endif

// the following functions generate function calls
// parameters are loaded by generating code using gen_load_param_ which
// is architecture dependent
// R=host register; I=32bit immediate value; A=address value; m=memory

template <typename T> static DRC_PTR_SIZE_IM INLINE gen_call_function_R(const T func,Bitu op) {
    gen_load_param_reg(op,0);
    return gen_call_function_setup(func, 1);
}

template <typename T> static DRC_PTR_SIZE_IM INLINE gen_call_function_R3(const T func,Bitu op) {
    gen_load_param_reg(op,2);
    return gen_call_function_setup(func, 3, true);
}

template <typename T> static DRC_PTR_SIZE_IM INLINE gen_call_function_RI(const T func,Bitu op1,Bitu op2) {
    gen_load_param_imm(op2,1);
    gen_load_param_reg(op1,0);
    return gen_call_function_setup(func, 2);
}

template <typename T> static DRC_PTR_SIZE_IM INLINE gen_call_function_RA(const T func,Bitu op1,DRC_PTR_SIZE_IM op2) {
    gen_load_param_addr(op2,1);
    gen_load_param_reg(op1,0);
    return gen_call_function_setup(func, 2);
}

template <typename T> static DRC_PTR_SIZE_IM INLINE gen_call_function_RR(const T func,Bitu op1,Bitu op2) {
    gen_load_param_reg(op2,1);
    gen_load_param_reg(op1,0);
    return gen_call_function_setup(func, 2);
}

template <typename T> static DRC_PTR_SIZE_IM INLINE gen_call_function_IR(const T func,Bitu op1,Bitu op2) {
    gen_load_param_reg(op2,1);
    gen_load_param_imm(op1,0);
    return gen_call_function_setup(func, 2);
}

template <typename T> static DRC_PTR_SIZE_IM INLINE gen_call_function_I(const T func,Bitu op) {
    gen_load_param_imm(op,0);
    return gen_call_function_setup(func, 1);
}

template <typename T> static DRC_PTR_SIZE_IM INLINE gen_call_function_II(const T func,Bitu op1,Bitu op2) {
    gen_load_param_imm(op2,1);
    gen_load_param_imm(op1,0);
    return gen_call_function_setup(func, 2);
}

template <typename T> static DRC_PTR_SIZE_IM INLINE gen_call_function_III(const T func,Bitu op1,Bitu op2,Bitu op3) {
    gen_load_param_imm(op3,2);
    gen_load_param_imm(op2,1);
    gen_load_param_imm(op1,0);
    return gen_call_function_setup(func, 3);
}

template <typename T> static DRC_PTR_SIZE_IM INLINE gen_call_function_IA(const T func,Bitu op1,DRC_PTR_SIZE_IM op2) {
    gen_load_param_addr(op2,1);
    gen_load_param_imm(op1,0);
    return gen_call_function_setup(func, 2);
}

template <typename T> static DRC_PTR_SIZE_IM INLINE gen_call_function_IIR(const T func,Bitu op1,Bitu op2,Bitu op3) {
    gen_load_param_reg(op3,2);
    gen_load_param_imm(op2,1);
    gen_load_param_imm(op1,0);
    return gen_call_function_setup(func, 3);
}

template <typename T> static DRC_PTR_SIZE_IM INLINE gen_call_function_IIIR(const T func,Bitu op1,Bitu op2,Bitu op3,Bitu op4) {
    gen_load_param_reg(op4,3);
    gen_load_param_imm(op3,2);
    gen_load_param_imm(op2,1);
    gen_load_param_imm(op1,0);
    return gen_call_function_setup(func, 4);
}

template <typename T> static DRC_PTR_SIZE_IM INLINE gen_call_function_IRRR(const T func,Bitu op1,Bitu op2,Bitu op3,Bitu op4) {
    gen_load_param_reg(op4,3);
    gen_load_param_reg(op3,2);
    gen_load_param_reg(op2,1);
    gen_load_param_imm(op1,0);
    return gen_call_function_setup(func, 4);
}

template <typename T> static DRC_PTR_SIZE_IM INLINE gen_call_function_m(const T func,Bitu op) {
    gen_load_param_mem(op,2);
    return gen_call_function_setup(func, 3, true);
}

template <typename T> static DRC_PTR_SIZE_IM INLINE gen_call_function_mm(const T func,Bitu op1,Bitu op2) {
    gen_load_param_mem(op2,3);
	gen_load_param_mem(op1,2);
	return gen_call_function_setup(func, 4, true);
}



enum save_info_type_dynrec {db_exception, cycle_check, string_break, trap, normal, fpu_resume, retranslate};


#ifdef DRC_GUARDED_CALLS
// Helpers that touch guest memory without the _checked accessors. Under paging
// generated code calls them through dyn_call_guarded, so a page fault leaves
// the block at the faulting instruction instead of being handled inside them.
static Bitu dyn_call_guarded(Bitu a,Bitu b,Bitu c,Bitu d) {
	const bool saved=dosbox_allow_nonrecursive_page_fault;
	dosbox_allow_nonrecursive_page_fault=true;
	// the instruction restarts, so undo the pushes or pops made before the fault
	const uint32_t old_esp=reg_esp;
	Bitu ret=0;
	try {
		ret=((Bitu (*)(Bitu,Bitu,Bitu,Bitu))dyn_guarded_func)(a,b,c,d);
	} catch (const GuestPageFaultException& pf) {
		reg_esp=old_esp;
		PAGING_ClearTLB(); // the guest is likely to change its page tables
		paging.cr2=pf.lin_addr;
		cpu.exception.which=EXCEPTION_PF;
		cpu.exception.error=pf.faultcode;
		dyn_guarded_fault=true;
	}
	dosbox_allow_nonrecursive_page_fault=saved;
	return ret;
}
#endif



// function that is called on exceptions
static BlockReturnDynRec DynRunException(uint32_t eip_add,uint32_t cycle_sub) {
	dyn_guarded_fault=false;
	// A reset handler may already have replaced EIP and the cycle budget.
	if (dynrec_io_exception) return BR_IOException;
	reg_eip+=eip_add;
	CPU_Cycles-=cycle_sub;
	if (cpu.exception.which==SMC_CURRENT_BLOCK) return BR_SMCBlock;
	CPU_Exception(cpu.exception.which,cpu.exception.error);
	return BR_Normal;
}


// array with information about code that is generated at the
// end of a cache block because it is rarely reached (like exceptions)
static struct {
	save_info_type_dynrec type;
	DRC_PTR_SIZE_IM branch_pos;
	uint32_t eip_change;
	Bitu cycles;
	DynFpuStack fpu;		// the x87 stack where the branch leaves
} save_info_dynrec[512];

Bitu used_save_info_dynrec=0;

// Blocks, by the physical address they start at, retranslated because state
// they were translated for at entry did not hold: physical address + 1, a
// collision forgetting the older. They are translated for none from then.
static uint32_t dyn_block_varies[1024];

static uint32_t &dyn_block_varies_at(uint32_t phys) {
	return dyn_block_varies[(phys^(phys>>10))&1023];
}

static uint32_t dyn_block_phys(const CodePageHandlerDynRec *page,Bitu index) {
	return (uint32_t)((page->GetPhysPage()<<12)|index);
}

static void dyn_block_mark_varies(const CacheBlockDynRec &block) {
	const uint32_t phys=dyn_block_phys(block.page.handler,block.page.start);
	dyn_block_varies_at(phys)=phys+1;
}

static void dyn_block_forget_varies(void) {
	std::fill(std::begin(dyn_block_varies),std::end(dyn_block_varies),0);
}

// Whether the block starting at index of page may be translated for state
// at its entry.
static bool dyn_block_may_assume(const CodePageHandlerDynRec *page,Bitu index) {
	const uint32_t phys=dyn_block_phys(page,index);
	return dyn_block_varies_at(phys)!=phys+1;
}

// Bytes one entry of save_info_dynrec may emit at the block's end besides
// writing back its x87 stack; the decoder keeps room for them (see dyn_tail_size).
static const Bitu DYN_SAVE_INFO_MAX=128;
static Bitu dyn_save_info_largest=0;
static Bitu dyn_tail_reserved=0;

static Bitu dyn_tail_size(void) {
	return dyn_tail_reserved;
}

static Bitu dyn_fpu_stack_writeback_size(const DynFpuStack &stack);

// Adds out-of-line code that the branch at branch_pos reaches; the caller
// fills in what the type needs.
static Bitu dyn_add_save_info(save_info_type_dynrec type,DRC_PTR_SIZE_IM branch_pos) {
	save_info_dynrec[used_save_info_dynrec].type=type;
	save_info_dynrec[used_save_info_dynrec].branch_pos=branch_pos;
	save_info_dynrec[used_save_info_dynrec].fpu=decode.fpu_stack;
	dyn_tail_reserved+=DYN_SAVE_INFO_MAX+dyn_fpu_stack_writeback_size(decode.fpu_stack);
	return used_save_info_dynrec++;
}

// The EIP change from the block's start to the instruction at at.
static uint32_t dyn_eip_change(PhysPt at) {
	const uint32_t change=(uint32_t)(at-decode.code_start);
	return cpu.code.big ? change : change&0xffff;
}

static void dyn_fpu_stack_writeback(const DynFpuStack &stack);


// return from current block, with returncode
static void dyn_return(BlockReturnDynRec retcode,bool ret_exception=false) {
	if (!ret_exception) {
		gen_mov_dword_to_reg_imm(FC_RETOP,retcode);
	}
#ifdef DRC_PINNED_GUEST_REGS
	if (ret_exception) {
		gen_return_function_after_call();
		return;
	}
#endif
	gen_return_function();
}

// Points the link's jump straight at the code of the block it links to.
void CacheBlockDynRec::PatchLink(Bitu index) {
#ifdef DRC_USE_PATCHED_LINKS
	if (!link[index].site) return;
	const bool was_rx=!cache_rw_mapped;
	if (was_rx) cache_remap_rw();
	const bool linked=link[index].to!=&link_blocks[index];
	auto target=linked || !link[index].unlinked ? link[index].to->cache.xstart : link[index].unlinked;
#ifdef DRC_LINK_BUDGET
	if (linked && page.carries_budget) {
		const auto &dest=link[index].to->page;
		target+=dest.budget_entry;
		// Skip B.LE only if the source performed the same check.
		if (dest.carries_budget && (page.checked_links & (1u<<index))) target+=4;
	}
#endif
	gen_patch_jmp(link[index].site,target);
	if (was_rx) cache_remap_rx();
#else
	(void)index;
#endif
}

// Bytes the code an unlinked jump goes to takes, see dyn_fill_link_stubs.
static const Bitu DYN_LINK_STUB_MAX=32;

static void dyn_return_via_lookup(void);
#ifdef DRC_LINK_BUDGET
static void region_charge_link(Bitu index);
#endif

// A relative jump within a page follows the source mapping. A different
// page can be remapped independently, and a 16-bit IP can wrap within a page.
static void dyn_jmp_link(Bitu index,uint32_t delta) {
#ifdef DRC_LINK_BUDGET
	const bool budget=decode.block->page.carries_budget;
	if (budget) region_charge_link(index);
#endif
#ifdef DRC_USE_BLOCK_LOOKUP
	if (delta && (!cpu.code.big || !decode.big_op || (decode.code_start>>12)!=((uint32_t)(decode.code_start+delta)>>12))) {
#ifdef DRC_LINK_BUDGET
		if (budget) gen_mov_word_from_reg(DRC_LINK_BUDGET,&CPU_Cycles,true);
#endif
		dyn_return_via_lookup();
		return;
	}
#else
	(void)delta;
#endif
#ifdef DRC_USE_PATCHED_LINKS
	decode.block->link[index].site=gen_jmp_patchable(link_blocks[index].cache.xstart);
	dyn_tail_reserved+=DYN_LINK_STUB_MAX;
#ifdef DRC_LINK_BUDGET
	if (budget) dyn_tail_reserved+=4;
#endif
#else
	gen_jmp_ptr(&decode.block->link[index].to,offsetof(CacheBlockDynRec,cache.xstart));
#endif
}

// Returns BR_Normal to the dispatcher unless generated code finds the next block itself.
static void dyn_return_via_lookup(void) {
#ifdef DRC_USE_BLOCK_LOOKUP
	gen_block_lookup(decode.op_start);
#endif
	dyn_return(BR_Normal);
}

static void dyn_run_code(void) {
	gen_run_code();
	gen_return_function();
}

// fill in code at the end of the block that contains rarely-executed code
// which is executed conditionally (like exceptions)

static void dyn_fill_blocks(void) {
#ifdef DRC_PINNED_GUEST_REGS
	gen_pinned_out_of_line=true;
#endif
	for (Bitu sct=0; sct<used_save_info_dynrec; sct++) {
		gen_fill_branch_long(save_info_dynrec[sct].branch_pos);
		dyn_fpu_stack_writeback(save_info_dynrec[sct].fpu);
		const uint8_t* const entry_start=cache.pos;
		switch (save_info_dynrec[sct].type) {
			case db_exception: {
				// code for exception handling, load cycles and call DynRunException
				DYN_CALLS_NO_REG_WRITES;  // dyn_return leaves cpu_regs as the call left it
				decode.cycles=save_info_dynrec[sct].cycles;
				if (cpu.code.big) gen_call_function_II(DynRunException,save_info_dynrec[sct].eip_change,save_info_dynrec[sct].cycles);
				else gen_call_function_II(DynRunException,save_info_dynrec[sct].eip_change&0xffff,save_info_dynrec[sct].cycles);
				dyn_return(BR_Normal,true);
				break;
			}
			case cycle_check:
				// cycles are <=0 so exit the core
#ifdef DRC_LINK_BUDGET
				if (decode.block->page.carries_budget) gen_mov_word_from_reg(DRC_LINK_BUDGET,&CPU_Cycles,true);
#endif
				dyn_return(BR_Cycles);
#ifdef DRC_LINK_BUDGET
				// Include the alternate entry in the cycle exit's size bound.
				gen_budget_entry(decode.block,save_info_dynrec[sct].branch_pos);
#endif
				break;
			case string_break:
				// interrupt looped string instruction, can be continued later
				gen_add_direct_word(&reg_eip,save_info_dynrec[sct].eip_change,decode.big_op);
				dyn_return(BR_Cycles);
				break;
			case trap:
				// trapflag is set, switch to trap-aware decoder
				decode.cycles=save_info_dynrec[sct].cycles;
				dyn_reduce_cycles();
				gen_add_direct_word(&reg_eip,save_info_dynrec[sct].eip_change,decode.big_op);
				dyn_return(BR_Trap);
				break;
			case normal:
			case fpu_resume:
			case retranslate: {
				const bool retry=save_info_dynrec[sct].type==retranslate;
#ifdef DRC_USE_PATCHED_LINKS
				if (retry)	// the core clears it
					gen_mov_direct_ptr(&cache.block.running,(DRC_PTR_SIZE_IM)decode.block);
#endif
				decode.cycles=save_info_dynrec[sct].cycles;
				// Retranslating at entry has executed no guest instructions.
				if (decode.cycles || !retry) dyn_reduce_cycles();
				// Retry at the guarded instruction, independent of the last
				// instruction's operand-size prefix.
				gen_add_direct_word(&reg_eip,save_info_dynrec[sct].eip_change,retry ? cpu.code.big : decode.big_op);
				dyn_return(retry ? BR_Retranslate :
				           save_info_dynrec[sct].type==fpu_resume ? BR_Normal : BR_Cycles);
				break;
			}
		}
		const Bitu entry_size=(Bitu)(cache.pos-entry_start);
		if (entry_size>dyn_save_info_largest) dyn_save_info_largest=entry_size;
	}
	used_save_info_dynrec=0;
	dyn_tail_reserved=0;
}


// Code an unlinked jump of the block goes to: it tells the dispatcher's link
// code which block it came from, which blocks only store on their way out.
static void dyn_fill_link_stubs(void) {
#ifdef DRC_USE_PATCHED_LINKS
	for (Bitu index=0;index<2;index++) {
		auto &link=decode.block->link[index];
		if (!link.site) continue;
		link.unlinked=(uint8_t*)cache_rwtox(cache.pos);
#ifdef DRC_LINK_BUDGET
		if (decode.block->page.carries_budget) gen_mov_word_from_reg(DRC_LINK_BUDGET,&CPU_Cycles,true);
#endif
		gen_mov_direct_ptr(&cache.block.running,(DRC_PTR_SIZE_IM)decode.block);
		gen_branch_to(link_blocks[index].cache.start);
		gen_patch_jmp(link.site,link.unlinked);
	}
#endif
}

static void region_emit_stubs(void);
static bool region_branch(BranchTypes btype,DRC_PTR_SIZE_IM &site,bool self);
static void region_loop_backedge(void);
static bool region_call_near(uint32_t end,uint32_t imm);
static bool region_ret_near(Bitu bytes);

static void dyn_closeblock(void) {
	dyn_fill_link_stubs();
	region_emit_stubs();
	//Shouldn't create empty block normally but let's do it like this
	dyn_fill_blocks();
	cache_block_before_close();
	cache_closeblock();
	cache_block_closing(decode.block->cache.start,decode.block->cache.size);
}


// add a check that can branch to the exception handling
static void dyn_check_exception(HostReg reg) {
	const Bitu i=dyn_add_save_info(db_exception,gen_create_branch_long_nonzero(reg,false));
	if (!decode.cycles) decode.cycles++;
	save_info_dynrec[i].cycles=decode.cycles;
	// in case of an exception eip will point to the start of the current instruction
	save_info_dynrec[i].eip_change=dyn_eip_change(decode.op_start);
}


// check and branch if the trap flag is turned on
static void dyn_check_trapflag(void) {
	MOV_FLAGS_TO_HOST_REG(FC_OP1);
	gen_and_imm(FC_OP1, FLAG_TF);
	const Bitu i=dyn_add_save_info(trap,gen_create_branch_long_nonzero(FC_OP1,true));
	save_info_dynrec[i].cycles=decode.cycles;
	save_info_dynrec[i].eip_change=dyn_eip_change(decode.code);
}



bool DRC_CALL_CONV mem_readb_checked_drc(PhysPt address) DRC_FC;
bool DRC_CALL_CONV mem_readb_checked_drc(PhysPt address) {
	HostPt tlb_addr=get_tlb_read(address);
	if (tlb_addr) {
		*((uint8_t*)(&core_dynrec.readdata))=host_readb(tlb_addr+address);
		return false;
	} else {
		return get_tlb_readhandler(address)->readb_checked(address, (uint8_t*)(&core_dynrec.readdata));
	}
}

// Generated code passes a full register. Some ABIs assume callers have
// already cleared the high bits of narrow arguments.
bool DRC_CALL_CONV mem_writeb_checked_drc(PhysPt address,uint32_t reg) DRC_FC;
bool DRC_CALL_CONV mem_writeb_checked_drc(PhysPt address,uint32_t reg) {
	const uint8_t val=(uint8_t)reg;
	HostPt tlb_addr=get_tlb_write(address);
	if (tlb_addr) {
		host_writeb(tlb_addr+address,val);
		return false;
	} else return get_tlb_writehandler(address)->writeb_checked(address,val);
}

bool DRC_CALL_CONV mem_readw_checked_drc(PhysPt address) DRC_FC;
bool DRC_CALL_CONV mem_readw_checked_drc(PhysPt address) {
	if ((address & 0xfff)<0xfff) {
		HostPt tlb_addr=get_tlb_read(address);
		if (tlb_addr) {
			*((uint16_t*)(&core_dynrec.readdata))=host_readw(tlb_addr+address);
			return false;
		} else return get_tlb_readhandler(address)->readw_checked(address, (uint16_t*)(&core_dynrec.readdata));
	} else return mem_unalignedreadw_checked(address, ((uint16_t*)(&core_dynrec.readdata)));
}

bool DRC_CALL_CONV mem_readd_checked_drc(PhysPt address) DRC_FC;
bool DRC_CALL_CONV mem_readd_checked_drc(PhysPt address) {
	if ((address & 0xfff)<0xffd) {
		HostPt tlb_addr=get_tlb_read(address);
		if (tlb_addr) {
			*((uint32_t*)(&core_dynrec.readdata))=host_readd(tlb_addr+address);
			return false;
		} else return get_tlb_readhandler(address)->readd_checked(address, (uint32_t*)(&core_dynrec.readdata));
	} else return mem_unalignedreadd_checked(address, ((uint32_t*)(&core_dynrec.readdata)));
}

bool DRC_CALL_CONV mem_writew_checked_drc(PhysPt address,uint32_t reg) DRC_FC;
bool DRC_CALL_CONV mem_writew_checked_drc(PhysPt address,uint32_t reg) {
	const uint16_t val=(uint16_t)reg;
	if ((address & 0xfff)<0xfff) {
		HostPt tlb_addr=get_tlb_write(address);
		if (tlb_addr) {
			host_writew(tlb_addr+address,val);
			return false;
		} else return get_tlb_writehandler(address)->writew_checked(address,val);
	} else return mem_unalignedwritew_checked(address,val);
}

bool DRC_CALL_CONV mem_writed_checked_drc(PhysPt address,uint32_t val) DRC_FC;
bool DRC_CALL_CONV mem_writed_checked_drc(PhysPt address,uint32_t val) {
	if ((address & 0xfff)<0xffd) {
		HostPt tlb_addr=get_tlb_write(address);
		if (tlb_addr) {
			host_writed(tlb_addr+address,val);
			return false;
		} else return get_tlb_writehandler(address)->writed_checked(address,val);
	} else return mem_unalignedwrited_checked(address,val);
}


// functions that enable access to the memory

#ifdef DRC_USE_INLINE_TLB
// jump over the memory handler call that follows, which the TLB fast path branches to when it fails
static DRC_PTR_SIZE_IM dyn_tlb_slow_path(DRC_PTR_SIZE_IM slow) {
	const DRC_PTR_SIZE_IM done=gen_create_jump();
	gen_fill_branch(slow);
	return done;
}
#endif

// read a byte from a given address and store it in reg_dst
static void dyn_read_byte(HostReg reg_addr,HostReg reg_dst) {
	DYN_CALLS_PURE;
#ifdef DRC_USE_INLINE_TLB
	const DRC_PTR_SIZE_IM done=dyn_tlb_slow_path(gen_tlb_read(reg_addr,reg_dst,1));
#endif
	gen_mov_regs(FC_OP1,reg_addr);
	gen_call_function_raw(mem_readb_checked_drc);
	dyn_check_exception(FC_RETOP);
	gen_mov_byte_to_reg_low(reg_dst,&core_dynrec.readdata);
#ifdef DRC_USE_INLINE_TLB
	gen_fill_jump(done);
#endif
}
static void dyn_read_byte_canuseword(HostReg reg_addr,HostReg reg_dst) {
	DYN_CALLS_PURE;
#ifdef DRC_USE_INLINE_TLB
	const DRC_PTR_SIZE_IM done=dyn_tlb_slow_path(gen_tlb_read(reg_addr,reg_dst,1));
#endif
	gen_mov_regs(FC_OP1,reg_addr);
	gen_call_function_raw(mem_readb_checked_drc);
	dyn_check_exception(FC_RETOP);
	gen_mov_byte_to_reg_low_canuseword(reg_dst,&core_dynrec.readdata);
#ifdef DRC_USE_INLINE_TLB
	gen_fill_jump(done);
#endif
}

// write a byte from reg_val into the memory given by the address
static void dyn_write_byte(HostReg reg_addr,HostReg reg_val) {
	DYN_CALLS_PURE;
#ifdef DRC_USE_INLINE_TLB
	const DRC_PTR_SIZE_IM done=dyn_tlb_slow_path(gen_tlb_write(reg_addr,reg_val,1));
#endif
	gen_mov_regs(FC_OP2,reg_val);
	gen_mov_regs(FC_OP1,reg_addr);
	gen_call_function_raw(mem_writeb_checked_drc);
	dyn_check_exception(FC_RETOP);
#ifdef DRC_USE_INLINE_TLB
	gen_fill_jump(done);
#endif
}

// read a 32bit (dword=true) or 16bit (dword=false) value
// from a given address and store it in reg_dst
static void dyn_read_word(HostReg reg_addr,HostReg reg_dst,bool dword) {
	DYN_CALLS_PURE;
#ifdef DRC_USE_INLINE_TLB
	const DRC_PTR_SIZE_IM done=dyn_tlb_slow_path(gen_tlb_read(reg_addr,reg_dst,dword?4:2));
#endif
	gen_mov_regs(FC_OP1,reg_addr);
	if (dword) gen_call_function_raw(mem_readd_checked_drc);
	else gen_call_function_raw(mem_readw_checked_drc);
	dyn_check_exception(FC_RETOP);
	gen_mov_word_to_reg(reg_dst,&core_dynrec.readdata,dword);
#ifdef DRC_USE_INLINE_TLB
	gen_fill_jump(done);
#endif
}

// write a 32bit (dword=true) or 16bit (dword=false) value
// from reg_val into the memory given by the address
static void dyn_write_word(HostReg reg_addr,HostReg reg_val,bool dword) {
	DYN_CALLS_PURE;
#ifdef DRC_USE_INLINE_TLB
	const DRC_PTR_SIZE_IM done=dyn_tlb_slow_path(gen_tlb_write(reg_addr,reg_val,dword?4:2));
#endif
//	if (!dword) gen_extend_word(false,reg_val);
	gen_mov_regs(FC_OP2,reg_val);
	gen_mov_regs(FC_OP1,reg_addr);
	if (dword) gen_call_function_raw(mem_writed_checked_drc);
	else gen_call_function_raw(mem_writew_checked_drc);
	dyn_check_exception(FC_RETOP);
#ifdef DRC_USE_INLINE_TLB
	gen_fill_jump(done);
#endif
}



// effective address calculation helper, op2 has to be present!
// loads op1 into ea_reg and adds the scaled op2 and the immediate to it
static void dyn_lea_mem_mem(HostReg ea_reg,void* op1,void* op2,Bitu scale,Bits imm) {
	if (scale || imm) {
		if (op1!=NULL) {
			gen_mov_word_to_reg(ea_reg,op1,true);
			gen_mov_word_to_reg(TEMP_REG_DRC,op2,true);

			gen_lea(ea_reg,TEMP_REG_DRC,scale,imm);
		} else {
			gen_mov_word_to_reg(ea_reg,op2,true);
			gen_lea(ea_reg,scale,imm);
		}
	} else {
		gen_mov_word_to_reg(ea_reg,op2,true);
		if (op1!=NULL) gen_add(ea_reg,op1);
	}
}

#ifdef DRC_USE_REGS_ADDR
// effective address calculation helper
// loads op1 into ea_reg and adds the scaled op2 and the immediate to it
// op1 is cpu_regs[op1_index], op2 is cpu_regs[op2_index] 
static void dyn_lea_regval_regval(HostReg ea_reg,Bitu op1_index,Bitu op2_index,Bitu scale,Bits imm) {
	if (scale || imm) {
		MOV_REG_VAL_TO_HOST_REG(ea_reg,op1_index);
		MOV_REG_VAL_TO_HOST_REG(TEMP_REG_DRC,op2_index);

		gen_lea(ea_reg,TEMP_REG_DRC,scale,imm);
	} else {
		MOV_REG_VAL_TO_HOST_REG(ea_reg,op2_index);
		ADD_REG_VAL_TO_HOST_REG(ea_reg,op1_index);
	}
}

// effective address calculation helper
// loads op1 into ea_reg and adds the scaled op2 and the immediate to it
// op2 is cpu_regs[op2_index] 
static void dyn_lea_mem_regval(HostReg ea_reg,void* op1,Bitu op2_index,Bitu scale,Bits imm) {
	if (scale || imm) {
		if (op1!=NULL) {
			gen_mov_word_to_reg(ea_reg,op1,true);
			MOV_REG_VAL_TO_HOST_REG(TEMP_REG_DRC,op2_index);

			gen_lea(ea_reg,TEMP_REG_DRC,scale,imm);
		} else {
			MOV_REG_VAL_TO_HOST_REG(ea_reg,op2_index);
			gen_lea(ea_reg,scale,imm);
		}
	} else {
		MOV_REG_VAL_TO_HOST_REG(ea_reg,op2_index);
		if (op1!=NULL) gen_add(ea_reg,op1);
	}
}
#endif

#ifdef DRC_USE_SEGS_ADDR
#ifdef DRC_USE_REGS_ADDR
// effective address calculation helper
// loads op1 into ea_reg and adds the scaled op2 and the immediate to it
// op1 is Segs[op1_index], op2 is cpu_regs[op2_index] 
static void dyn_lea_segphys_regval(HostReg ea_reg,Bitu op1_index,Bitu op2_index,Bitu scale,Bits imm) {
	if (scale || imm) {
		MOV_SEG_PHYS_TO_HOST_REG(ea_reg,op1_index);
		MOV_REG_VAL_TO_HOST_REG(TEMP_REG_DRC,op2_index);

		gen_lea(ea_reg,TEMP_REG_DRC,scale,imm);
	} else {
		MOV_REG_VAL_TO_HOST_REG(ea_reg,op2_index);
		ADD_SEG_PHYS_TO_HOST_REG(ea_reg,op1_index);
	}
}

#else

// effective address calculation helper, op2 has to be present!
// loads op1 into ea_reg and adds the scaled op2 and the immediate to it
// op1 is Segs[op1_index] 
static void dyn_lea_segphys_mem(HostReg ea_reg,Bitu op1_index,void* op2,Bitu scale,Bits imm) {
	if (scale || imm) {
		MOV_SEG_PHYS_TO_HOST_REG(ea_reg,op1_index);
		gen_mov_word_to_reg(TEMP_REG_DRC,op2,true);

		gen_lea(ea_reg,TEMP_REG_DRC,scale,imm);
	} else {
		gen_mov_word_to_reg(ea_reg,op2,true);
		ADD_SEG_PHYS_TO_HOST_REG(ea_reg,op1_index);
	}
}
#endif
#endif

// calculate the effective address and store it in ea_reg
static void dyn_fill_ea(HostReg ea_reg,bool addseg=true) {
	uint8_t seg_base=DRC_SEG_DS;
	if (!decode.big_addr) {
		Bits imm=0;
		switch (decode.modrm.mod) {
		case 0:imm=0;break;
		case 1:imm=(int8_t)decode_fetchb();break;
		case 2:imm=(int16_t)decode_fetchw();break;
		}
		switch (decode.modrm.rm) {
		case 0:// BX+SI
			DYN_LEA_REG_VAL_REG_VAL(ea_reg,DRC_REG_EBX,DRC_REG_ESI,0,imm);
			break;
		case 1:// BX+DI
			DYN_LEA_REG_VAL_REG_VAL(ea_reg,DRC_REG_EBX,DRC_REG_EDI,0,imm);
			break;
		case 2:// BP+SI
			DYN_LEA_REG_VAL_REG_VAL(ea_reg,DRC_REG_EBP,DRC_REG_ESI,0,imm);
			seg_base=DRC_SEG_SS;
			break;
		case 3:// BP+DI
			DYN_LEA_REG_VAL_REG_VAL(ea_reg,DRC_REG_EBP,DRC_REG_EDI,0,imm);
			seg_base=DRC_SEG_SS;
			break;
		case 4:// SI
			MOV_REG_VAL_TO_HOST_REG(ea_reg,DRC_REG_ESI);
			if (imm) gen_add_imm(ea_reg,(uint32_t)imm);
			break;
		case 5:// DI
			MOV_REG_VAL_TO_HOST_REG(ea_reg,DRC_REG_EDI);
			if (imm) gen_add_imm(ea_reg,(uint32_t)imm);
			break;
		case 6:// imm/BP
			if (!decode.modrm.mod) {
				imm=decode_fetchw();
				gen_mov_dword_to_reg_imm(ea_reg,(uint32_t)imm);
				goto skip_extend_word;
			} else {
				MOV_REG_VAL_TO_HOST_REG(ea_reg,DRC_REG_EBP);
				gen_add_imm(ea_reg,(uint32_t)imm);
				seg_base=DRC_SEG_SS;
			}
			break;
		case 7: // BX
			MOV_REG_VAL_TO_HOST_REG(ea_reg,DRC_REG_EBX);
			if (imm) gen_add_imm(ea_reg,(uint32_t)imm);
			break;
		}
		// zero out the high 16bit so ea_reg can be used as full register
		gen_extend_word(false,ea_reg);
skip_extend_word:
		if (addseg) {
			// add the physical segment value if requested
			ADD_SEG_PHYS_TO_HOST_REG(ea_reg,(decode.seg_prefix_used ? decode.seg_prefix : seg_base));
		}
	} else {
		Bits imm=0;
		uint8_t base_reg=0;
		switch (decode.modrm.rm) {
		case 0:base_reg=DRC_REG_EAX;break;
		case 1:base_reg=DRC_REG_ECX;break;
		case 2:base_reg=DRC_REG_EDX;break;
		case 3:base_reg=DRC_REG_EBX;break;
		case 4:	// SIB
			{
				Bitu sib=decode_fetchb();
				bool scaled_reg_used=false;
				static uint8_t scaledtable[8]={
					DRC_REG_EAX,DRC_REG_ECX,DRC_REG_EDX,DRC_REG_EBX,
							0,DRC_REG_EBP,DRC_REG_ESI,DRC_REG_EDI
				};
				// see if scaling should be used and which register is to be scaled in this case
				if (((sib >> 3) &7)!=4) scaled_reg_used=true;
				uint8_t scaled_reg=scaledtable[(sib >> 3) &7];
				Bitu scale=(sib >> 6);

				switch (sib & 7) {
				case 0:base_reg=DRC_REG_EAX;break;
				case 1:base_reg=DRC_REG_ECX;break;
				case 2:base_reg=DRC_REG_EDX;break;
				case 3:base_reg=DRC_REG_EBX;break;
				case 4:base_reg=DRC_REG_ESP;seg_base=DRC_SEG_SS;break;
				case 5:
					if (decode.modrm.mod) {
						base_reg=DRC_REG_EBP;seg_base=DRC_SEG_SS;
					} else {
						// no basereg, maybe scalereg
						Bitu val;
						// try to get a pointer to the next dword code position
						if (decode_fetchd_imm(val)) {
							// succeeded, use the pointer to avoid code invalidation
							if (!addseg) {
								if (!scaled_reg_used) {
									gen_mov_word_to_reg(ea_reg,(void*)val,true);
								} else {
									DYN_LEA_MEM_REG_VAL(ea_reg,NULL,scaled_reg,scale,0);
									gen_add(ea_reg,(void*)val);
								}
							} else {
								if (!scaled_reg_used) {
									MOV_SEG_PHYS_TO_HOST_REG(ea_reg,(decode.seg_prefix_used ? decode.seg_prefix : seg_base));
								} else {
									DYN_LEA_SEG_PHYS_REG_VAL(ea_reg,(decode.seg_prefix_used ? decode.seg_prefix : seg_base),scaled_reg,scale,0);
								}
								gen_add(ea_reg,(void*)val);
							}
							return;
						}
						// couldn't get a pointer, use the current value
						imm=(int32_t)val;

						if (!addseg) {
							if (!scaled_reg_used) {
								gen_mov_dword_to_reg_imm(ea_reg,(uint32_t)imm);
							} else {
								DYN_LEA_MEM_REG_VAL(ea_reg,NULL,scaled_reg,scale,imm);
							}
						} else {
							if (!scaled_reg_used) {
								MOV_SEG_PHYS_TO_HOST_REG(ea_reg,(decode.seg_prefix_used ? decode.seg_prefix : seg_base));
								if (imm) gen_add_imm(ea_reg,(uint32_t)imm);
							} else {
								DYN_LEA_SEG_PHYS_REG_VAL(ea_reg,(decode.seg_prefix_used ? decode.seg_prefix : seg_base),scaled_reg,scale,imm);
							}
						}

						return;
					}
					break;
				case 6:base_reg=DRC_REG_ESI;break;
				case 7:base_reg=DRC_REG_EDI;break;
				}
				// basereg, maybe scalereg
				switch (decode.modrm.mod) {
				case 1:
					imm=(int8_t)decode_fetchb();
					break;
				case 2: {
					Bitu val;
					// try to get a pointer to the next dword code position
					if (decode_fetchd_imm(val)) {
						// succeeded, use the pointer to avoid code invalidation
						if (!addseg) {
							if (!scaled_reg_used) {
								MOV_REG_VAL_TO_HOST_REG(ea_reg,base_reg);
								gen_add(ea_reg,(void*)val);
							} else {
								DYN_LEA_REG_VAL_REG_VAL(ea_reg,base_reg,scaled_reg,scale,0);
								gen_add(ea_reg,(void*)val);
							}
						} else {
							if (!scaled_reg_used) {
								MOV_SEG_PHYS_TO_HOST_REG(ea_reg,(decode.seg_prefix_used ? decode.seg_prefix : seg_base));
							} else {
								DYN_LEA_SEG_PHYS_REG_VAL(ea_reg,(decode.seg_prefix_used ? decode.seg_prefix : seg_base),scaled_reg,scale,0);
							}
							ADD_REG_VAL_TO_HOST_REG(ea_reg,base_reg);
							gen_add(ea_reg,(void*)val);
						}
						return;
					}
					// couldn't get a pointer, use the current value
					imm=(int32_t)val;
					break;
					}
				}

				if (!addseg) {
					if (!scaled_reg_used) {
						MOV_REG_VAL_TO_HOST_REG(ea_reg,base_reg);
						gen_add_imm(ea_reg,(uint32_t)imm);
					} else {
						DYN_LEA_REG_VAL_REG_VAL(ea_reg,base_reg,scaled_reg,scale,imm);
					}
				} else {
					if (!scaled_reg_used) {
						MOV_SEG_PHYS_TO_HOST_REG(ea_reg,(decode.seg_prefix_used ? decode.seg_prefix : seg_base));
						ADD_REG_VAL_TO_HOST_REG(ea_reg,base_reg);
						if (imm) gen_add_imm(ea_reg,(uint32_t)imm);
					} else {
						DYN_LEA_SEG_PHYS_REG_VAL(ea_reg,(decode.seg_prefix_used ? decode.seg_prefix : seg_base),scaled_reg,scale,imm);
						ADD_REG_VAL_TO_HOST_REG(ea_reg,base_reg);
					}
				}

				return;
			}	
			break;	// SIB Break
		case 5:
			if (decode.modrm.mod) {
				base_reg=DRC_REG_EBP;seg_base=DRC_SEG_SS;
			} else {
				// no base, no scalereg

				imm=(int32_t)decode_fetchd();
				if (!addseg) {
					gen_mov_dword_to_reg_imm(ea_reg,(uint32_t)imm);
				} else {
					MOV_SEG_PHYS_TO_HOST_REG(ea_reg,(decode.seg_prefix_used ? decode.seg_prefix : seg_base));
					if (imm) gen_add_imm(ea_reg,(uint32_t)imm);
				}

				return;
			}
			break;
		case 6:base_reg=DRC_REG_ESI;break;
		case 7:base_reg=DRC_REG_EDI;break;
		}

		// no scalereg, but basereg

		switch (decode.modrm.mod) {
		case 1:
			imm=(int8_t)decode_fetchb();
			break;
		case 2: {
			Bitu val;
			// try to get a pointer to the next dword code position
			if (decode_fetchd_imm(val)) {
				// succeeded, use the pointer to avoid code invalidation
				if (!addseg) {
					MOV_REG_VAL_TO_HOST_REG(ea_reg,base_reg);
					gen_add(ea_reg,(void*)val);
				} else {
					MOV_SEG_PHYS_TO_HOST_REG(ea_reg,(decode.seg_prefix_used ? decode.seg_prefix : seg_base));
					ADD_REG_VAL_TO_HOST_REG(ea_reg,base_reg);
					gen_add(ea_reg,(void*)val);
				}
				return;
			}
			// couldn't get a pointer, use the current value
			imm=(int32_t)val;
			break;
			}
		}

		if (!addseg) {
			MOV_REG_VAL_TO_HOST_REG(ea_reg,base_reg);
			if (imm) gen_add_imm(ea_reg,(uint32_t)imm);
		} else {
			MOV_SEG_PHYS_TO_HOST_REG(ea_reg,(decode.seg_prefix_used ? decode.seg_prefix : seg_base));
			ADD_REG_VAL_TO_HOST_REG(ea_reg,base_reg);
			if (imm) gen_add_imm(ea_reg,(uint32_t)imm);
		}
	}
}

// save back the address register
static void gen_protect_addr_reg(void) {
#ifdef DRC_PROTECT_ADDR_REG
	gen_mov_word_from_reg(FC_ADDR,&core_dynrec.protected_regs[FC_ADDR],true);
#endif
}

// restore the address register
static void gen_restore_addr_reg(void) {
#ifdef DRC_PROTECT_ADDR_REG
	gen_mov_word_to_reg(FC_ADDR,&core_dynrec.protected_regs[FC_ADDR],true);
#endif
}

// save back an arbitrary register
static void gen_protect_reg(HostReg reg) {
	gen_mov_word_from_reg(reg,&core_dynrec.protected_regs[reg],true);
}

// restore an arbitrary register
static void gen_restore_reg(HostReg reg) {
	gen_mov_word_to_reg(reg,&core_dynrec.protected_regs[reg],true);
}

// restore an arbitrary register into a different register
static void gen_restore_reg(HostReg reg,HostReg dest_reg) {
	gen_mov_word_to_reg(dest_reg,&core_dynrec.protected_regs[reg],true);
}



// flags optimization functions
// they try to find out if a function can be replaced by another
// one that does not generate any flags at all

static Bitu mf_functions_num=0;
static struct {
	uint8_t* pos;
	void* fct_ptr;
	Bitu ftype;
} mf_functions[64];

static void InitFlagsOptimization(void) {
	mf_functions_num=0;
	decode.flags_type=t_UNKNOWN;
	decode.keeps_flags=false;
	decode.flags_live=FLG_ALL;
}

static void RecordFlagsType(Bitu flags_type) {
	decode.flags_type=flags_type;
	decode.flags_op_start=decode.op_start;
}

// replace all queued functions with their simpler variants
// because the current instruction destroys all condition flags and
// the flags are not required before
static void InvalidateFlags(void) {
	decode.flags_type=t_UNKNOWN;
#ifdef DRC_FLAGS_INVALIDATION
	for (Bitu ct=0; ct<mf_functions_num; ct++) {
		gen_fill_function_ptr(mf_functions[ct].pos,mf_functions[ct].fct_ptr,mf_functions[ct].ftype);
	}
	mf_functions_num=0;
#endif
}

// replace all queued functions with their simpler variants
// because the current instruction destroys all condition flags and
// the flags are not required before
template <typename T> static void InvalidateFlags(const T current_simple_function,Bitu flags_type) {
	RecordFlagsType(flags_type);
#ifdef DRC_FLAGS_INVALIDATION
	for (Bitu ct=0; ct<mf_functions_num; ct++) {
		gen_fill_function_ptr(mf_functions[ct].pos,mf_functions[ct].fct_ptr,mf_functions[ct].ftype);
	}
	mf_functions_num=1;
	mf_functions[0].pos=cache.pos;
	mf_functions[0].fct_ptr=reinterpret_cast<void*>((uintptr_t)current_simple_function);
	mf_functions[0].ftype=flags_type;
#endif
}

// enqueue this instruction, if later an instruction is encountered that
// destroys all condition flags and the flags weren't needed in-between
// this function can be replaced by a simpler one as well
template <typename T> static void InvalidateFlagsPartially(const T current_simple_function,Bitu flags_type) {
	RecordFlagsType(flags_type);
#ifdef DRC_FLAGS_INVALIDATION
	mf_functions[mf_functions_num].pos=cache.pos;
	mf_functions[mf_functions_num].fct_ptr=reinterpret_cast<void*>((uintptr_t)current_simple_function);
	mf_functions[mf_functions_num].ftype=flags_type;
	mf_functions_num++;
#endif
}

// enqueue this instruction, if later an instruction is encountered that
// destroys all condition flags and the flags weren't needed in-between
// this function can be replaced by a simpler one as well
template <typename T> static void InvalidateFlagsPartially(const T current_simple_function,DRC_PTR_SIZE_IM cpos,Bitu flags_type) {
	RecordFlagsType(flags_type);
#ifdef DRC_FLAGS_INVALIDATION
	mf_functions[mf_functions_num].pos=(uint8_t*)cpos;
	mf_functions[mf_functions_num].fct_ptr=reinterpret_cast<void*>((uintptr_t)current_simple_function);
	mf_functions[mf_functions_num].ftype=flags_type;
	mf_functions_num++;
#endif
}

// Drops the lazy flags records the instruction at op_start queued when code
// after it reads none of the flags they set.
static void RetireDeadFlags(void) {
#ifdef DRC_FLAGS_INVALIDATION
	if (decode.flags_live==FLG_ALL) return;
	Bitu kept=mf_functions_num;
	while (kept>0 && mf_functions[kept-1].pos>=decode.op_host_start) kept--;
	Bitu n=kept;
	for (Bitu ct=kept;ct<mf_functions_num;ct++) {
		const Bitu t=mf_functions[ct].ftype;
		const uint8_t sets=(t>=t_INCb && t<=t_DECd) ? (uint8_t)(FLG_ALL & ~FLG_CF) : (uint8_t)FLG_ALL;
		if (decode.flags_live & sets) mf_functions[n++]=mf_functions[ct];
		else gen_fill_function_ptr(mf_functions[ct].pos,mf_functions[ct].fct_ptr,t);
	}
	if (n!=mf_functions_num && decode.flags_op_start==decode.op_start) decode.flags_type=t_UNKNOWN;
	mf_functions_num=n;
#endif
}

// the current function needs the condition flags thus reset the queue
static void AcquireFlags(Bitu flags_mask) {
	(void)flags_mask;

#ifdef DRC_FLAGS_INVALIDATION
	mf_functions_num=0;
#endif
}
