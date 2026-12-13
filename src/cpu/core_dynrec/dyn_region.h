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

// Lift consecutive guest instructions into a region. When an instruction
// cannot be lifted, emit the pending region before translating it normally.
// Only guest state crosses the boundary. Memory slow paths save the live
// temporaries they clobber, so direct RAM accesses need no spills.

#ifdef DRC_REGION_IR

#include "pipeline.h"

static DynRegion region;

static int16_t region_const(const uint32_t imm)
{
	return region.add(RK_CONST, REGION_NONE, REGION_NONE, imm);
}

// The next size-byte immediate of the instruction, sign-extended if sign. One
// the guest has rewritten is read where it lives each time, so rewriting it
// again keeps the translation.
static int16_t region_imm(const Bitu size, const bool sign = false)
{
	Bitu value;
	const bool patched = size == 1   ? decode_fetchb_imm(value)
	                     : size == 2 ? decode_fetchw_imm(value)
	                                 : decode_fetchd_imm(value);
	if (!patched) {
		const uint32_t immediate = static_cast<uint32_t>(value);
		if (!sign || size == 4)
			return region_const(immediate);
		if (size == 1)
			return region_const(static_cast<int8_t>(immediate));
		return region_const(static_cast<int16_t>(immediate));
	}

	if (region.code_ptrs == REGION_MAX_INSNS)
		IllegalOptionDynrec("region_imm");
	region.code_ptr[region.code_ptrs] = value;
	const int16_t index =
	    region.add(RK_CODE, REGION_NONE, REGION_NONE, (uint32_t) region.code_ptrs++);
	region.node[index].size = (uint8_t) size;
	region.node[index].op = sign;
	return index;
}

static int16_t region_guest(const Bitu g)
{
	const int16_t index = region.add(RK_GUEST);
	region.node[index].g = (uint8_t) g;
	return index;
}

static int16_t region_reg_operand(const Bitu r, const Bitu size, const bool sign = false)
{
	if (size == 4)
		return region_guest(r);
	const int16_t index = region.add(RK_EXT, region_guest(size == 1 ? r & 3 : r));
	region.node[index].size = (uint8_t) size;
	region.node[index].op = sign;
	region.node[index].scale = (uint8_t) (size == 1 && r >= 4 ? 8 : 0);
	return index;
}

static void region_put(const Bitu g, const int16_t value)
{
	const int16_t index = region.add(RK_PUT, value);
	region.node[index].g = (uint8_t) g;
}

// Extract the low byte of AL through BH.
static int16_t region_byte_reg(const Bitu r)
{
	return r < 4 ? region_guest(r) : region_reg_operand(r, 1);
}

// Write part of a guest register, starting at bit offset at.
static void region_put_part(const Bitu g, const int16_t value, const Bitu size, const Bitu at)
{
	const int16_t index = region.add(RK_PUT, value);
	region.node[index].g = (uint8_t) g;
	region.node[index].size = (uint8_t) size;
	region.node[index].scale = (uint8_t) at;
}

static void region_put_byte(const Bitu r, const int16_t value)
{
	region_put_part(r & 3, value, 1, r & 4 ? 8 : 0);
}

static int16_t region_alu(const RegionAlu alu, const int16_t a, const int16_t b)
{
	const int16_t index = region.add(RK_ALU, a, b);
	region.node[index].op = alu;
	return index;
}

static int16_t region_load(const int16_t addr, const Bitu size, const RegionMemory type = RM_PLAIN)
{
	region.accesses++;
	const int16_t index = region.add(RK_LOAD, addr);
	region.node[index].size = (uint8_t) size;
	region.node[index].op = type;
	return index;
}

static void region_store(const int16_t addr, const int16_t value, const Bitu size,
                         const RegionMemory type = RM_PLAIN)
{
	region.accesses++;
	const int16_t index = region.add(RK_STORE, addr, value);
	region.node[index].size = (uint8_t) size;
	region.node[index].op = type;
}

static int16_t region_segbase(const Bitu seg)
{
	const int16_t index = region.add(RK_SEGBASE);
	region.node[index].g = (uint8_t) seg;
	return index;
}

static void region_setvar(const Bitu g, const int16_t value)
{
	const int16_t index = region.add(RK_SETVAR, value);
	region.node[index].g = (uint8_t) g;
}

// The linear address of the current modrm's memory operand, for 32-bit
// addressing; without the segment base for lea.
static int16_t region_ea(bool addseg = true)
{
	uint8_t seg = DRC_SEG_DS;
	int16_t base = REGION_NONE, index = REGION_NONE;
	Bitu scale = 0;
	uint32_t disp = 0;
	Bitu base_reg = decode.modrm.rm;
	if (base_reg == 4) {
		const Bitu sib = decode_fetchb();
		base_reg = sib & 7;
		if (((sib >> 3) & 7) != 4) {
			index = region_guest((sib >> 3) & 7);
			scale = sib >> 6;
		}
		if (base_reg == 5 && !decode.modrm.mod)
			base_reg = 8; // disp32 instead of a base
	} else if (base_reg == 5 && !decode.modrm.mod)
		base_reg = 8;

	if (base_reg < 8) {
		base = region_guest(base_reg);
		if (base_reg == DRC_REG_ESP || base_reg == DRC_REG_EBP)
			seg = DRC_SEG_SS;
	}

	switch (decode.modrm.mod) {
		case 1:
			disp = (uint32_t) (int32_t) (int8_t) decode_fetchb();
			break;
		case 2:
			disp = decode_fetchd();
			break;
		default:
			if (base_reg == 8)
				disp = decode_fetchd();
			break;
	}

	// A segment base can fill either unused input of the shifted add.
	// Keep the default segment selected by the original ModR/M base.
	if (addseg && (base == REGION_NONE || index == REGION_NONE)) {
		int16_t segment = region_segbase(decode.seg_prefix_used ? decode.seg_prefix : seg);
		// Share the upper displacement across indices. Both parts fit
		// ADD/SUB immediates and the final address still gets a page check.
		const uint32_t high = disp & ~4095u;
		if ((base != REGION_NONE || index != REGION_NONE) && high && high != ~4095u &&
		    (disp & 4095) && (high < (1u << 24) || -high < (1u << 24))) {
			segment = region.add(RK_ALUI, segment, REGION_NONE, high);
			region.node[segment].op = RA_ADD;
			disp -= high;
		}
		if (base == REGION_NONE)
			base = segment;
		else {
			index = segment;
			scale = 0;
		}
		addseg = false;
	}

	// Keep the displacement on the outer address so different fields
	// of one indexed element can share the scaled sum and page guard.
	const int16_t off = region.add(RK_LEA, base, index, addseg ? 0 : disp);
	region.node[off].scale = (uint8_t) scale;
	if (!addseg)
		return off;
	return region.add(RK_LEA, region_segbase(decode.seg_prefix_used ? decode.seg_prefix : seg), off,
	                  disp);
}

static void region_finish_flags(const Bitu flags_type, const int16_t before, const int16_t a,
                                const int16_t b, const int16_t res)
{
	if (decode.flags_live & FLG_ALL) {
		const bool logic = before == REGION_NONE; // only the result is needed
		region.flags.behind =
		    region.add(RK_FLAGS, REGION_NONE, REGION_NONE, logic ? (uint32_t) flags_type : 0);
		region.flags.before = logic ? region.flags.behind : before;
		region.node[region.flags.behind].c = res;
		RecordFlagsType(flags_type);
		region.flags.a = a;
		region.flags.b = b;
		region.flags.res = res;
		region.flags.type = flags_type;
		region.flags.after = region.insns;
	} else
		region.flags.after = 0;
}

// res = a alu b with the lazy flags of flags_type, stored only when code after
// it reads them. The operands are stored before the result is computed, so
// the result can go straight to a guest register an operand came from.
static int16_t region_flags_op(const RegionAlu alu, const Bitu flags_type, const int16_t a,
                               const int16_t b, const int16_t cf = REGION_NONE)
{
	InvalidateFlags();
	const bool live = (decode.flags_live & FLG_ALL) != 0;
	const bool logic = alu == RA_AND || alu == RA_OR || alu == RA_XOR;
	const int16_t before =
	    live && !logic ? region.add(RK_FLAGS, a, b, (uint32_t) flags_type) : REGION_NONE;
	if (before != REGION_NONE)
		region.node[before].oldcf = cf;
	// SBB of a register from itself computes -CF. Keep the original
	// operands in the lazy record for the arithmetic flags.
	const bool cancel = alu == RA_SUB && cf != REGION_NONE && region.node[a].kind == RK_GUEST &&
	                    region.node[b].kind == RK_GUEST && region.node[a].g == region.node[b].g;
	int16_t res = cancel ? region_const(0) : region_alu(alu, a, b);
	if (cf != REGION_NONE)
		res = region_alu(alu, res, cf);
	region_finish_flags(flags_type, before, a, b, res);
	return res;
}

static const Bitu region_alu_flags[8] = {t_ADDd, t_ORd,  t_ADCd, t_SBBd,
                                         t_ANDd, t_SUBd, t_XORd, t_CMPd};
static const RegionAlu region_alu_op[8] = {RA_ADD, RA_OR,  RA_ADD, RA_SUB,
                                           RA_AND, RA_SUB, RA_XOR, RA_SUB};

// CF as the region's last flags op left it, when its type gives it.
static bool region_carry_known(void)
{
	if (!region.flags.after)
		return false;
	switch (region.flags.type) {
		case t_ADDd:
		case t_SUBd:
		case t_CMPd:
		case t_ANDd:
		case t_ORd:
		case t_XORd:
		case t_TESTd:
			return true;
		default:
			return false;
	}
}

static int16_t region_carry(void)
{
	switch (region.flags.type) {
		case t_ADDd:
			return region_alu(RA_BELOW, region.flags.res, region.flags.a);
		case t_SUBd:
		case t_CMPd:
			return region_alu(RA_BELOW, region.flags.a, region.flags.b);
		default:
			return region_const(0);
	}
}

// INC and DEC keep CF. When both CF and the result flags are live,
// replace the producer's record only across a fault-free boundary.
static bool region_inc_dec_lifts(const bool reg)
{
	const uint8_t live = decode.flags_live & FLG_ALL;
	if (!(live & FLG_CF) || !(live & ~FLG_CF))
		return true;
	return reg && region_carry_known() && region.flags.after == region.insns &&
	       region.node[region.nodes - 1].kind != RK_STORE;
}

static int16_t region_inc_dec(const int16_t a, const bool dec)
{
	const RegionAlu op = dec ? RA_SUB : RA_ADD;
	const bool sets = decode.flags_live & (FLG_ALL & ~FLG_CF);
	if (sets && !(decode.flags_live & FLG_CF))
		return region_flags_op(op, dec ? t_SUBd : t_ADDd, a, region_const(1));
	const int16_t index = region.add(RK_ALUI, a, REGION_NONE, 1);
	region.node[index].op = op;
	if (sets) {
		const int16_t cf = region_carry();
		region.node[region.flags.before].kind = region.node[region.flags.behind].kind = RK_NOP;
		// INC/DEC derive all other flags from the result alone.
		const Bitu type = dec ? t_DECd : t_INCd;
		const int16_t record = region.add(RK_FLAGS, REGION_NONE, cf, (uint32_t) type);
		region.node[record].c = index;
		region.flags.before = region.flags.behind = record;
		region.flags.type = type;
		region.flags.res = index;
		region.flags.after = region.insns;
		RecordFlagsType(type);
	}
	return index;
}

// A read-modify-write must not publish the new flags before the write succeeds.
static bool region_adc_lifts(const bool memory_dst)
{
	return region_carry_known() && (!memory_dst || !(decode.flags_live & FLG_ALL));
}

// a = a alu b for ALU instruction which (0-7), writing back through put
// unless it is cmp.
template <typename Put>
static void region_alu_insn(const Bitu which, const int16_t a, const int16_t b, const Put put)
{
	const int16_t cf = which == 2 || which == 3 ? region_carry() : REGION_NONE;
	const int16_t res = region_flags_op(region_alu_op[which], region_alu_flags[which], a, b, cf);
	if (which != 7)
		put(res);
}

// The r/m operand of the current modrm: its value, and where it lives.
struct RegionRm {
	int16_t addr; // REGION_NONE for a register
	int16_t value;
};

static RegionRm region_rm(const Bitu size = 4, const bool sign = false)
{
	RegionRm rm;
	if (decode.modrm.mod == 3) {
		rm.addr = REGION_NONE;
		rm.value = region_reg_operand(decode.modrm.rm, size, sign);
	} else {
		rm.addr = region_ea();
		rm.value = region_load(rm.addr, size, sign ? RM_SIGNED : RM_PLAIN);
	}
	return rm;
}

// The linear address of a moffs operand.
static int16_t region_moffs(void)
{
	const int16_t seg = region_segbase(decode.seg_prefix_used ? decode.seg_prefix : DRC_SEG_DS);
	const int16_t off = region_imm(4);
	// Give constant moffs and ModR/M displacements the same value for CSE.
	if (region.node[off].kind == RK_CONST)
		return region.add(RK_LEA, seg, REGION_NONE, region.node[off].imm);
	return region_alu(RA_ADD, seg, off);
}

// ESP moved by delta within the stack's size, and the linear address of the
// stack top: the moved one for a push, the old one for a pop.
struct RegionStack {
	int16_t esp;
	int16_t addr;
};

static RegionStack region_stack_move(const int32_t delta)
{
	RegionStack s;
	if (decode.stack_flat) {
		const int16_t ss_base = region_segbase(DRC_SEG_SS);
		const bool zero_base = SegPhys(ss) == 0;
		if (!decode.stack_checked) {
			region.accesses++;
			region.add(RK_GUARD, region_segbase(REGION_STACK_MASK),
			           zero_base ? ss_base : REGION_NONE);
			decode.stack_checked = true;
		}
		const int16_t esp = region_guest(DRC_REG_ESP);
		s.esp = region_alu(RA_ADD, esp, region_const((uint32_t) delta));
		s.addr = delta < 0 ? s.esp : esp;
		if (!zero_base)
			s.addr = region_alu(RA_ADD, ss_base, s.addr);
		return s;
	}
	const int16_t esp = region_guest(DRC_REG_ESP), mask = region_segbase(REGION_STACK_MASK);
	const int16_t moved =
	    region_alu(RA_AND, region_alu(RA_ADD, esp, region_const((uint32_t) delta)), mask);
	s.esp = region_alu(RA_OR, region_alu(RA_AND, esp, region_segbase(REGION_STACK_NOTMASK)), moved);
	s.addr = region_alu(RA_ADD, region_segbase(DRC_SEG_SS),
	                    delta < 0 ? moved : region_alu(RA_AND, esp, mask));
	return s;
}

static void region_push(const int16_t value)
{
	const RegionStack s = region_stack_move(-4);
	region_store(s.addr, value, 4);
	region_put(DRC_REG_ESP, s.esp);
}

static void region_rm_write(const RegionRm &rm, const int16_t value)
{
	if (rm.addr == REGION_NONE)
		region_put(decode.modrm.rm, value);
	else
		region_store(rm.addr, value, 4);
}

static bool dyn_fpu_loads_cw(const DynIrOp &op);

// x87 ops once the block has checked CR0 and the exception masks for them,
// see dyn_fpu_pre_instruction, but not those loading the control word.
static bool region_x87_lifts(const DynIrOp &head)
{
	return decode.fpu_cr0_checked && decode.fpu_masks_checked && !dyn_fpu_loads_cw(head);
}

// Regions require 32-bit addressing and exclude REP and LOCK.
static bool region_can_lift(bool &partial)
{
	const DynIrOp &head = decode.head;
	if (!decode.ir_op)
		return false; // liveness unknown: trap flag, or off the page
	if (!head.big_addr || head.rep || head.lock_next)
		return false;
	if (!dyn_fpu_stack_keeps(head))
		return false;
	const Bitu opcode = head.opcode, mod = head.modrm >> 6, which = (head.modrm >> 3) & 7;
	switch (opcode) {
		case 0x38:
		case 0x3a:
		case 0x3c:
			return true;
		case 0x80:
			return which == 7;
		case 0x84:
		case 0x85:
		case 0xa8:
		case 0xa9:
			return true;
		case 0xf6:
		case 0xf7:
			return which == 0;
		case 0x88:
		case 0x8a:
		case 0x8b:
		case 0xa0:
		case 0xa2:
			return true;
		case 0xc6:
			return which == 0;
	}
	if (opcode >= 0xb0 && opcode <= 0xb7)
		return true;
	if (opcode >= 0xd8 && opcode <= 0xdf)
		return region_x87_lifts(head);
	if (!head.big_op)
		return false;
	const bool incdec =
	    (opcode >= 0x40 && opcode <= 0x4f) || (opcode == 0xff && which <= 1 && mod == 3);
	const bool rotate = (opcode == 0xc1 || opcode == 0xd1) && which <= 1 && mod == 3;
	if ((incdec && !region_inc_dec_lifts(true)) || (rotate && (decode.flags_live & FLG_ALL))) {
		partial = true;
		return true;
	}
	if (opcode < 0x40 && (opcode & 7) < 6)
		return (opcode & 1) && (((opcode >> 3) != 2 && (opcode >> 3) != 3) ||
		                        region_adc_lifts((opcode & 7) == 1 && mod != 3));
	switch (opcode) {
		case 0x81:
		case 0x83:
			return (which != 2 && which != 3) || region_adc_lifts(mod != 3);
		case 0x89:
		case 0x90:
		case 0xa1:
		case 0xa3:
			return true;
		case 0x68:
		case 0x6a:
			return true;
		case 0x8d:
			return mod != 3;
		case 0xc7:
			return which == 0;
		case 0xc1:
		case 0xd1:
			return mod == 3 && (which == 4 || which == 5 || which == 7 ||
			                    (which <= 1 && !(decode.flags_live & FLG_ALL)));
		case 0x0fa4:
		case 0x0fac:
			return mod == 3 && !(decode.flags_live & FLG_ALL); // shld, shrd
		case 0x0fb6:
		case 0x0fb7:
		case 0x0fbe:
		case 0x0fbf:
			return true;
		case 0xff:
			return which <= 1 && region_inc_dec_lifts(mod == 3);
	}
	if (opcode >= 0xb8 && opcode <= 0xbf)
		return true;
	if (opcode >= 0x50 && opcode <= 0x5f)
		return true; // push, pop
	if (opcode >= 0x40 && opcode <= 0x4f)
		return region_inc_dec_lifts(true);
	return false;
}

static void region_begin_insn(void)
{
	if (region.insns == REGION_MAX_INSNS)
		IllegalOptionDynrec("region_begin_insn");
	region.insn[region.insns].op_start = decode.op_start;
	region.insn[region.insns].cycles = decode.cycles;
	region.insns++;
}

static int16_t region_x87_step(const RegionX87 op, const int16_t a = REGION_NONE,
                               const int16_t b = REGION_NONE, const uint32_t imm = 0)
{
	region.x87++;
	const int16_t index = region.add(RK_X87, a, b, imm);
	region.node[index].op = op;
	region.node[index].g = (uint8_t) (decode.head.opcode - 0xd8);
	region.node[index].scale = (uint8_t) decode.modrm.reg;
	return index;
}

// The x87 instruction in decode.head as steps on the stack of host registers
// dyn_fpu_stack.h keeps, its memory operand through the region's accesses.
static void region_x87(void)
{
	const Bitu esc = decode.head.opcode - 0xd8, reg = decode.modrm.reg;
	if (decode.modrm.mod == 3) {
		if (esc == 7)
			region_put_part(DRC_REG_EAX, region_x87_step(RX_STSW), 2, 0); // fnstsw ax
		else
			region_x87_step(RX_REG, REGION_NONE, REGION_NONE, decode.modrm.rm);
		return;
	}
	const FpuMemType type = dyn_fpu_mem_type(esc);
	const Bitu size = dyn_fpu_mem_size(type);
	// A single goes straight between memory and the adjacent x87 step.
	const RegionMemory transfer = type == FPU_MEM_F32 ? RM_SINGLE : RM_PLAIN;
	const int16_t addr = region_ea();
	const auto high = [&]() { return region_alu(RA_ADD, addr, region_const(4)); };
	if (dyn_fpu_mem_reads(esc, reg)) {
		const int16_t lo = region_load(addr, size == 8 ? 4 : size, transfer);
		region_x87_step(RX_IN, lo, size == 8 ? region_load(high(), 4) : REGION_NONE);
		return;
	}
	region_store(addr, region_x87_step(RX_OUT), size == 8 ? 4 : size, transfer);
	if (size == 8)
		region_store(high(), region_x87_step(RX_OUT, REGION_NONE, REGION_NONE, 1), 4);
	if (reg == 3)
		region_x87_step(RX_POP);
}

// A partial update needs the incoming lazy flags. Start a region so
// its helper, if still needed inline, has no live temporaries to save.
static void region_lift_partial(void)
{
	const Bitu opcode = decode.head.opcode;
	region_begin_insn();
	if (decode.head.has_modrm)
		dyn_get_modrm();
	const Bitu dst = decode.head.has_modrm ? decode.modrm.rm : opcode & 7;
	const bool rotate = opcode == 0xc1 || opcode == 0xd1;
	const uint8_t count = opcode == 0xc1 ? decode_fetchb() & 31 : 1;
	if (!count)
		return;
	AcquireFlags(FMASK_TEST);
	decode.flags_type = t_UNKNOWN;
	const int16_t a = region_guest(dst);
	const bool right = decode.head.has_modrm ? decode.modrm.reg != 0 : opcode >= 0x48;
	const Bitu type = rotate ? (right ? t_RORd : t_ROLd) : (right ? t_DECd : t_INCd);
	const int16_t result = rotate ? region.add(RK_EXTR, a, a, right ? count : 32 - count)
	                              : region.add(RK_ALUI, a, REGION_NONE, 1);
	if (!rotate)
		region.node[result].op = right ? RA_SUB : RA_ADD;
	region_put(dst, result);
	const int16_t record = region.add(RK_FLAGS, REGION_NONE, REGION_NONE, (uint32_t) type);
	region.node[record].c = result;
	region.node[record].op = 1; // merge with incoming flags
	if (!rotate) {
		// Read the committed register after any helper clobbers.
		region.flags.res = region_guest(dst);
		region.flags.before = region.flags.behind = record;
		region.flags.type = type;
		region.flags.after = region.insns;
		RecordFlagsType(type);
	}
}

// Lifts the instruction region_can_lift accepted.
static void region_lift(void)
{
	region_begin_insn();
	const Bitu opcode = decode.head.opcode;
	if (decode.head.has_modrm)
		dyn_get_modrm();
	if (opcode >= 0xd8 && opcode <= 0xdf) {
		region_x87();
		return;
	}
	const Bitu reg = decode.modrm.reg;
	if (opcode == 0x38 || opcode == 0x3a || opcode == 0x3c || opcode == 0x80) {
		const int16_t a = opcode == 0x3c ? region_reg_operand(DRC_REG_EAX, 1) : region_rm(1).value;
		const int16_t b =
		    opcode == 0x3c || opcode == 0x80 ? region_imm(1) : region_reg_operand(reg, 1);
		region_flags_op(RA_SUB, t_CMPb, opcode == 0x3a ? b : a, opcode == 0x3a ? a : b);
		return;
	}
	if (opcode < 0x40) {
		const Bitu which = opcode >> 3;
		switch (opcode & 7) {
			case 1: { // op r/m32,r32
				const RegionRm rm = region_rm();
				region_alu_insn(which, rm.value, region_guest(reg),
				                [&](const int16_t value) { region_rm_write(rm, value); });
				return;
			}
			case 3: { // op r32,r/m32
				const int16_t a = region_guest(reg);
				region_alu_insn(which, a, region_rm().value,
				                [&](const int16_t value) { region_put(reg, value); });
				return;
			}
			default: // op eax,imm32
				region_alu_insn(which, region_guest(DRC_REG_EAX), region_imm(4),
				                [](const int16_t value) { region_put(DRC_REG_EAX, value); });
				return;
		}
	}
	if (opcode >= 0x40 && opcode <= 0x4f) {
		region_put(opcode & 7, region_inc_dec(region_guest(opcode & 7), opcode >= 0x48));
		return;
	}
	if (opcode >= 0xb8 && opcode <= 0xbf) {
		region_put(opcode & 7, region_imm(4));
		return;
	}
	if (opcode >= 0xb0 && opcode <= 0xb7) {
		region_put_byte(opcode & 7, region_imm(1));
		return;
	}
	if (opcode >= 0x50 && opcode <= 0x57) {
		region_push(region_guest(opcode & 7));
		return;
	}
	if (opcode >= 0x58 && opcode <= 0x5f) {
		const RegionStack s = region_stack_move(4);
		const int16_t value = region_load(s.addr, 4);
		region_put(DRC_REG_ESP, s.esp);
		region_put(opcode & 7, value); // pop esp keeps the value popped
		return;
	}
	switch (opcode) {
		case 0x81:
		case 0x83: {
			const RegionRm rm = region_rm();
			const int16_t imm = region_imm(opcode == 0x81 ? 4 : 1, true);
			region_alu_insn(reg, rm.value, imm,
			                [&](const int16_t value) { region_rm_write(rm, value); });
			return;
		}
		case 0x84:
		case 0x85:
		case 0xa8:
		case 0xa9:
		case 0xf6:
		case 0xf7: {
			const Bitu size = !(opcode & 1) ? 1 : decode.big_op ? 4 : 2;
			const int16_t a = decode.head.has_modrm ? region_rm(size).value
			                                        : region_reg_operand(DRC_REG_EAX, size);
			const int16_t b =
			    opcode == 0x84 || opcode == 0x85 ? region_reg_operand(reg, size) : region_imm(size);
			region_flags_op(RA_AND, size == 1 ? t_TESTb : size == 2 ? t_TESTw : t_TESTd, a, b);
			return;
		}
		case 0x89: {
			if (decode.modrm.mod == 3)
				region_put(decode.modrm.rm, region_guest(reg));
			else {
				const int16_t addr = region_ea();
				region_store(addr, region_guest(reg), 4);
			}
			return;
		}
		case 0x8b:
			if (decode.big_op)
				region_put(reg, region_rm().value);
			else
				region_put_part(reg, region_rm(2).value, 2, 0);
			return;
		case 0x68:
			region_push(region_imm(4));
			return;
		case 0xff: {
			const RegionRm rm = region_rm();
			region_rm_write(rm, region_inc_dec(rm.value, reg == 1));
			return;
		}
		case 0x6a:
			region_push(region_imm(1, true));
			return;
		case 0x88:
			if (decode.modrm.mod == 3)
				region_put_byte(decode.modrm.rm, region_byte_reg(reg));
			else {
				const int16_t addr = region_ea();
				region_store(addr, region_byte_reg(reg), 1);
			}
			return;
		case 0x8a:
			region_put_byte(reg, decode.modrm.mod == 3 ? region_byte_reg(decode.modrm.rm)
			                                           : region_load(region_ea(), 1));
			return;
		case 0xc6:
			if (decode.modrm.mod == 3)
				region_put_byte(decode.modrm.rm, region_imm(1));
			else {
				const int16_t addr = region_ea();
				region_store(addr, region_imm(1), 1);
			}
			return;
		case 0xa0:
			region_put_byte(0, region_load(region_moffs(), 1));
			return;
		case 0xa1:
			region_put(DRC_REG_EAX, region_load(region_moffs(), 4));
			return;
		case 0xa2: {
			const int16_t addr = region_moffs();
			region_store(addr, region_guest(DRC_REG_EAX), 1);
			return;
		}
		case 0xa3: {
			const int16_t addr = region_moffs();
			region_store(addr, region_guest(DRC_REG_EAX), 4);
			return;
		}
		case 0x8d:
			region_put(reg, region_ea(false));
			return;
		case 0x90:
			return;
		case 0xc7: {
			if (decode.modrm.mod == 3)
				region_put(decode.modrm.rm, region_imm(4));
			else {
				const int16_t addr = region_ea();
				region_store(addr, region_imm(4), 4);
			}
			return;
		}
		case 0xc1:
		case 0xd1: { // rol, ror, shl, shr, sar r32,imm8 or 1
			const uint8_t count = opcode == 0xd1 ? 1 : decode_fetchb() & 0x1f;
			if (!count)
				return;
			InvalidateFlags();
			const int16_t r = region_guest(decode.modrm.rm);
			int16_t index;
			if (reg <= 1) {
				index = region.add(RK_EXTR, r, r, reg ? count : 32 - count);
				region.flags.after = 0;
			} else {
				const Bitu type = reg == 4 ? t_SHLd : reg == 5 ? t_SHRd : t_SARd;
				const int16_t b = (decode.flags_live & FLG_ALL) ? region_const(count) : REGION_NONE;
				const int16_t before =
				    b == REGION_NONE ? REGION_NONE : region.add(RK_FLAGS, r, b, (uint32_t) type);
				index = region.add(RK_SHIFTI, r, REGION_NONE, count);
				region.node[index].op = reg == 4 ? RS_SHL : reg == 5 ? RS_SHR : RS_SAR;
				region_finish_flags(type, before, r, b, index);
			}
			region_put(decode.modrm.rm, index);
			return;
		}
		case 0x0fa4:
		case 0x0fac: { // shld, shrd r32,r32,imm8 with dead flags
			const uint8_t count = decode_fetchb() & 0x1f;
			if (!count)
				return;
			InvalidateFlags();
			const int16_t dst = region_guest(decode.modrm.rm), src = region_guest(reg);
			region_put(decode.modrm.rm, opcode == 0x0fa4 ? region.add(RK_EXTR, dst, src, 32 - count)
			                                             : region.add(RK_EXTR, src, dst, count));
			return;
		}
		case 0x0fb6:
		case 0x0fb7:
		case 0x0fbe:
		case 0x0fbf: {
			const Bitu size = (opcode & 1) ? 2 : 1;
			region_put(reg, region_rm(size, opcode >= 0x0fbe).value);
			return;
		}
	}
	IllegalOptionDynrec("region_lift");
}

static DRC_PTR_SIZE_IM region_emit(void);
static Bitu region_size_bound(void);
static bool region_tail_full(void);

#if C_DEBUG
static Bitu region_bytes = 0;
#endif

// Emits the open region, if any, and starts a new one.
static DRC_PTR_SIZE_IM region_flush(void)
{
	DRC_PTR_SIZE_IM site = 0;
	if (region.nodes) {
#if C_DEBUG
		const auto *const start = cache.pos;
#endif
		site = region_emit();
#if C_DEBUG
		region_bytes += cache.pos - start;
#endif
	}
	decode.stack_checked = false;
	region.nodes = 0;
	region.inputs = 0;
	region.insns = 0;
	region.accesses = 0;
	region.x87 = 0;
	region.mmx = false;
	region.code_ptrs = 0;
	region.flags.after = 0;
	return site;
}

static RegionCompare region_compare(const BranchTypes btype)
{
	const bool forwarded =
	    decode.flags_type == region.flags.type && decode.flags_op_start == decode.prev_op_start;
	return region_branch_compare(region, btype, forwarded);
}

static bool region_is_jcc(const DynIrOp &head)
{
	return (head.opcode >= 0x70 && head.opcode <= 0x7f) ||
	       (head.opcode >= 0x0f80 && head.opcode <= 0x0f8f);
}

// Whether code at page offset off may read the flags.
static bool region_flags_read_at(const Bitu off)
{
	return (ir_flags_live_in(off) & FLG_ALL) != 0;
}

// Emits the open region, and when it ends in a compare the jcc of btype can
// branch on, the cycles and that branch too, returning it in site.
static bool region_branch(const BranchTypes btype, DRC_PTR_SIZE_IM &site, const bool self)
{
	const RegionCompare how = region_compare(btype);
	if (how == RC_NONE) {
		region_flush();
		return false;
	}
	// the flags record moves behind the branch when only the fall-through may read it
	const DynIrOp *const jcc = decode.ir_op;
	// A partial update also publishes the previous instruction's carry.
	region.self =
	    self && cpu.code.big && decode.big_op && region.insn[0].op_start == decode.code_start;
	const bool reads = region.flags.after != region.insns || region.flags.type == t_INCd ||
	                   region.flags.type == t_DECd || !jcc || jcc->target == IR_OFF_PAGE ||
	                   region_flags_read_at((Bitu) jcc->target);
	region.loop_cmp_end = reads ? region_loop_cmp_end(region) : 0;
	const bool taken_reads = reads && !region.loop_cmp_end;

	RegionNode record = region.node[region.flags.before];
	if (!taken_reads) {
		record.c = region.node[region.flags.behind].c;
		region.node[region.flags.before].kind = region.node[region.flags.behind].kind = RK_NOP;
	}

	if (how == RC_OPERANDS)
		region.add(RK_BRANCH, region.flags.a, region.flags.b, btype);
	else
		region.add(RK_BRANCH, region.flags.res, REGION_NONE, btype);

	// Even a successor that overwrites the flags can take an interrupt
	// before its first instruction. Keep the operands live to that exit.
	region.exit_flags = taken_reads ? 0 : region.nodes;
	region.fallthrough_flags = !taken_reads && (self || region_flags_read_at(jcc->off + jcc->len));
	if (!taken_reads)
		region.node[region.nodes++] = record;
	site = region_flush();
	region.self = false;
	return true;
}

static bool region_has_room(void)
{
	return region.nodes + 16 <= REGION_MAX_NODES && region.insns < REGION_MAX_INSNS &&
	       !region_tail_full();
}

// Writes the x87 stack back to memory where the region has reached.
static void region_fpu_flush(void)
{
	if (region.nodes)
		region_x87_step(RX_FLUSH);
	else
		dyn_fpu_stack_flush();
}

// Whether a near call or ret in decode.head can end the region, see
// region_call_near.
static bool region_takes_call(void)
{
	const DynIrOp &head = decode.head;
	return (head.opcode == 0xe8 || head.opcode == 0xc2 || head.opcode == 0xc3) && head.big_op &&
	       cpu.code.big && region_has_room();
}

static void dyn_trace_call(const uint32_t end, const uint32_t imm);

// Emits the open region ending in a near call to eip end+imm, end being the
// offset of the next instruction, or else emits it as it is and returns false.
static bool region_call_near(const uint32_t end, const uint32_t imm)
{
	if (!region_takes_call()) {
		region_flush();
		return false;
	}
	dyn_trace_call(end, imm);
	region_begin_insn();
	const int16_t eip = region_segbase(REGION_EIP);
	region_push(region_alu(RA_ADD, eip, region_const(end)));
	region_setvar(REGION_EIP, region_alu(RA_ADD, eip, region_const(end + imm)));
	region_flush();
	return true;
}

// The same for a near ret that frees bytes of arguments.
static bool region_ret_near(const Bitu bytes)
{
	if (!region_takes_call()) {
		region_flush();
		return false;
	}
	region_begin_insn();
	const RegionStack s = region_stack_move((int32_t) (4 + bytes));
	const int16_t to = region_load(s.addr, 4);
	region_put(DRC_REG_ESP, s.esp);
	region_setvar(REGION_EIP, to);
	region_flush();
	return true;
}

static void dyn_check_coprocessor(const bool mmx);

// Start a region at MOVQ. Entering MMX aliases the entire x87 stack,
// and a later x87 instruction must reload it with TOP reset.
static bool region_take_movq(const DynIrOp &head)
{
	if (!decode.ir_op || head.modrm >= 0xc0)
		return false;
	if (!region.mmx || region.insns != region.accesses || !region_has_room()) {
		region_flush();
		dyn_fpu_stack_flush();
		dyn_fpu_stack_unchecked();
		dyn_check_coprocessor(true);
		region.mmx = true;
	}
	region_begin_insn();
	dyn_get_modrm();
	const int16_t addr = region_ea();
	const int16_t i = region.add(head.opcode == 0x0f6f ? RK_LOAD : RK_STORE, addr);
	region.node[i].size = 8;
	region.node[i].op = RM_MMX;
	region.node[i].g = decode.modrm.reg;
	region.accesses++;
	return true;
}

// Lifts the instruction in decode.head into the open region, or else emits
// the region so the instruction's template code can follow it.
static bool region_take(void)
{
	const DynIrOp &head = decode.head;
	if (head.opcode == 0x0f6f || head.opcode == 0x0f7f) {
		if (region_take_movq(head))
			return true;
	}
	if (region_is_jcc(head) && region.nodes + 2 < REGION_MAX_NODES &&
	    region_compare((BranchTypes) (head.opcode & 0xf)) != RC_NONE)
		return false; // see region_branch
	// A register-only tail may branch back without re-entering MMX.
	// Keep other memory operands and x87 operations in their own region.
	if (region.mmx) {
		const Bitu opcode = head.opcode;
		const bool reg = head.has_modrm ? head.modrm >= 0xc0 && (opcode < 0xd8 || opcode > 0xdf)
		                                : opcode < 0x50 || (opcode >= 0xb0 && opcode <= 0xbf);
		if (!reg)
			region_flush();
	}
	if (region_takes_call())
		return false;
	bool partial = false;
	if (!region_has_room() || !region_can_lift(partial)) {
		region_flush();
		return false;
	}
	if (partial) {
		region_flush();
		region_lift_partial();
	} else
		region_lift();
	return true;
}

#include "dyn_call_trace.h"
#include DRC_REGION_BACKEND

static RegionPlanner region_planner;
static RegionPlan region_plan;

static DRC_PTR_SIZE_IM region_emit(void)
{
	const PhysPt *const segments = decode.entry_assumed ? Segs.phys : nullptr;
	if (!region_planner.build(region, region_plan, region_limits, segments, region_alloc))
		IllegalOptionDynrec("region_allocate");
	return region_emit_plan(region_plan);
}

#else

static void region_flush(void)
{}
static void region_fpu_flush(void)
{
	dyn_fpu_stack_flush();
}
static void region_emit_stubs(void)
{}
static bool region_branch(BranchTypes, DRC_PTR_SIZE_IM &, bool)
{
	return false;
}
static void region_loop_backedge(void)
{}
static bool region_call_near(uint32_t, uint32_t)
{
	return false;
}
static bool region_ret_near(Bitu)
{
	return false;
}
static bool region_take(void)
{
	return false;
}
static Bitu region_size_bound(void)
{
	return 0;
}

#endif
