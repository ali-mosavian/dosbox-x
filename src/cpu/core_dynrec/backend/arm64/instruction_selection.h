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

static void *region_var(const Bitu g)
{
	switch (g) {
		case REGION_STACK_MASK:
			return &cpu.stack.mask;
		case REGION_STACK_NOTMASK:
			return &cpu.stack.notmask;
		case REGION_EIP:
			return &reg_eip;
		default:
			return &Segs.phys[g];
	}
}

static uint32_t region_host_cond(const BranchTypes btype)
{
	static const uint32_t cond[16] = {ARM_VS, ARM_VC, ARM_LO,   ARM_HS,   ARM_EQ, ARM_NE,
	                                  ARM_LS, ARM_HI, 4 /*mi*/, 5 /*pl*/, 0,      0,
	                                  ARM_LT, ARM_GE, ARM_LE,   ARM_GT};
	return cond[btype];
}

// The register holding node n's value; a constant is put in scratch.
static HostReg region_reg(const int16_t index, const HostReg scratch)
{
	const RegionNode &node = region.node[index];
	if (node.kind != RK_CONST)
		return region_alloc.home[index];
	if (!node.imm)
		return HOST_wzr;
	gen_mov_dword_to_reg_imm(scratch, node.imm);
	return scratch;
}

// dst = src + imm, by the shortest form.
static void region_add_imm(const HostReg dst, const HostReg src, const uint32_t imm)
{
	const uint32_t neg = (uint32_t) -imm;
	if (imm < 4096)
		cache_addd(ADD_IMM(dst, src, imm, 0));
	else if (!(imm & 0xfff) && imm < (1u << 24))
		cache_addd(ADD_IMM(dst, src, imm >> 12, 1));
	else if (neg < 4096)
		cache_addd(SUB_IMM(dst, src, neg, 0));
	else if (!(neg & 0xfff) && neg < (1u << 24))
		cache_addd(SUB_IMM(dst, src, neg >> 12, 1));
	else {
		gen_mov_dword_to_reg_imm(temp3, imm);
		cache_addd(ADD_REG_LSL_IMM(dst, src, temp3, 0));
	}
}

static uint32_t region_alu_code(const uint8_t alu, const HostReg dest, const HostReg a,
                                const HostReg b, const Bitu shift = 0)
{
	switch (alu) {
		case RA_ADD:
			return ADD_REG_LSL_IMM(dest, a, b, shift);
		case RA_SUB:
			return SUB_REG_LSL_IMM(dest, a, b, shift);
		case RA_AND:
			return AND_REG_LSL_IMM(dest, a, b, shift);
		case RA_OR:
			return ORR_REG_LSL_IMM(dest, a, b, shift);
		default:
			return EOR_REG_LSL_IMM(dest, a, b, shift);
	}
}

static bool region_x87_compares(const RegionNode &node)
{
	return node.kind == RK_X87 && (node.op == RX_IN || node.op == RX_REG) && !(node.g & 1) &&
	       (node.scale == 2 || node.scale == 3);
}

// x87 steps call the emitters of dyn_fpu_stack.h, which use only scratch
// registers outside region_pool.
static void region_x87_emit(const Bitu index, const HostReg dest)
{
	const RegionNode &node = region.node[index];
	switch (node.op) {
		case RX_IN: {
			HostReg src = region_alloc.home[node.a];
			if (node.b != REGION_NONE) {
				gen_fpu_raw64(temp3, src, region_alloc.home[node.b]);
				src = temp3;
			}
			dyn_fpu_stack_in(node.g, node.scale, src);
			break;
		}
		case RX_OUT:
			dyn_fpu_stack_out(node.g, dest, node.imm != 0);
			break;
		case RX_POP:
			dyn_fpu_popst();
			break;
		case RX_REG:
			dyn_fpu_stack_reg(node.g, node.scale, node.imm);
			break;
		case RX_STSW: {
			// FCOM and FCOMP leave the updated status in w16. A stack
			// pop only changes the compile-time TOP until writeback.
			const bool compared = index && region_x87_compares(region.node[index - 1]);
			gen_fpu_status(dest, decode.fpu_stack.top, decode.fpu_stack.mem_top, compared);
			break;
		}
		default:
			dyn_fpu_stack_flush();
			break;
	}
}

static void region_extend(const HostReg dest, const HostReg a, const Bitu size, const bool sign,
                          const Bitu lsb = 0)
{
	if (size == 4) {
		if (dest != a)
			cache_addd(MOV_REG_LSL_IMM(dest, a, 0));
		return;
	}
	const Bitu msb = lsb + size * 8 - 1;
	cache_addd(sign ? SBFM(dest, a, lsb, msb) : UBFM(dest, a, lsb, msb));
}

static void region_mmx_regs(void)
{
	gen_mov_qword_to_reg_imm(mmx_base, (uint64_t) &fpu);
	cache_addd(MOVZ(mmx_exponent, 0xffff, 0));
}

// EnterMMX once per run. Each tag occupies one byte, including use80
// for the temporary ninth register.
static void region_mmx_enter(void)
{
	static_assert(sizeof(fpu.regvalid[0]) == 1 && sizeof(fpu.use80[0]) == 1 &&
	                  offsetof(FPU, regvalid) < 256 && offsetof(FPU, use80) < 256,
	              "MMX tag layout");
	region_mmx_regs();
	const uint32_t sw = gen_fpu_offset(&fpu.sw.reg);
	cache_addd(LDRH_IMM(temp1, mmx_base, sw));
	cache_addd(BFI(temp1, HOST_zr, 11, 3));
	cache_addd(STRH_IMM(temp1, mmx_base, sw));
	cache_addd(0xb200c3e0 + temp1); // mov x10, #0x0101010101010101
	cache_addd(STUR64_IMM(temp1, mmx_base, gen_fpu_offset(&fpu.regvalid[0])));
	cache_addd(STUR64_IMM(temp1, mmx_base, gen_fpu_offset(&fpu.use80[0])));
	cache_addd(STRB_IMM(temp1, mmx_base, gen_fpu_offset(&fpu.use80[8])));
}

inline void Arm64Emitter::emit_alu(const RegionNode &node, const HostReg dest)
{
	if (node.op == RA_BELOW) {
		cache_addd(0x6b00001f + (region_reg(node.b, temp3) << 16) +
		           (region_reg(node.a, temp2) << 5)); // cmp a, b
		cache_addd(0x1a9f27e0 + dest);                // cset d, lo
	} else if (region.is_const(node.b) && !region.is_const(node.a) &&
	           (node.op == RA_ADD || node.op == RA_SUB))
		region_add_imm(dest, region_alloc.home[node.a],
		               node.op == RA_ADD ? region.node[node.b].imm
		                                 : (uint32_t) -region.node[node.b].imm);
	else {
		const uint32_t op =
		    region_alu_code(node.op, dest, region_reg(node.a, temp2), region_reg(node.b, temp3));
		if (node.op == RA_SUB) {
			cache_addd(op | 0x20000000); // subs
			sub = &node;
			after_sub = cache.pos;
		} else
			cache_addd(op);
	}
}

static void region_emit_address(const RegionNode &node, const HostReg dest)
{
	const bool has_base = node.a != REGION_NONE;
	const bool has_index = node.b != REGION_NONE;
	if (!has_index) {
		if (has_base)
			region_add_imm(dest, region_alloc.home[node.a], node.imm);
		else
			gen_mov_dword_to_reg_imm(dest, node.imm);
		return;
	}

	const HostReg index = region_alloc.home[node.b];
	if (has_base)
		cache_addd(ADD_REG_LSL_IMM(dest, region_alloc.home[node.a], index, node.scale));
	else
		cache_addd(UBFM(dest, index, (32 - node.scale) & 31, 31 - node.scale));

	if (node.imm)
		region_add_imm(dest, dest, node.imm);
}
