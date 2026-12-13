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

#include "config.h"
#include <cstdint>
#include "branch.h"

enum RegionKind : uint8_t {
	RK_CONST,		// imm
	RK_CODE,		// size bytes at host address region.code_ptr[imm], zero- or sign-extended: a patched immediate
	RK_GUEST,		// guest register g at this point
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
					// branches on guest condition imm (BranchTypes); only the fall-through's flags follow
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

	bool is_memory() const { return kind==RK_LOAD || kind==RK_STORE; }
};

// What an exit from inside a guest instruction needs.
struct RegionInsn {
	uint32_t op_start;
	Bitu cycles;
};

enum { REGION_MAX_NODES=256, REGION_MAX_INSNS=32, REGION_NONE=-1 };
enum { REGION_STACK_MASK=6, REGION_STACK_NOTMASK=7, REGION_EIP=8, REGION_VARS=9 };

struct DynRegion {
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
	Bitu code_ptr[REGION_MAX_INSNS];	// see RK_CODE
	Bitu code_ptrs;

	int16_t add(RegionKind kind,int16_t a=REGION_NONE,int16_t b=REGION_NONE,uint32_t imm=0) {
		RegionNode &n=node[nodes];
		if (kind==RK_GUEST || kind==RK_CONST) inputs++;
		n.kind=kind; n.op=0; n.size=4; n.g=0; n.scale=0;
		n.insn=(uint8_t)(insns-1);
		n.a=a; n.b=b; n.c=n.oldcf=REGION_NONE; n.imm=imm;
		return (int16_t)nodes++;
	}

	bool is_const(int16_t i) const {
		return i!=REGION_NONE && node[i].kind==RK_CONST;
	}
};

template <typename F> static INLINE void region_inputs(const RegionNode &n,F f) {
	if (n.a!=REGION_NONE) f(n.a);
	if (n.b!=REGION_NONE) f(n.b);
	if (n.c!=REGION_NONE) f(n.c);
	if (n.oldcf!=REGION_NONE) f(n.oldcf);
}

// On a miss the stub needs the flag operands before calling the helper.
template <typename F> static INLINE void region_operands(const DynRegion &ir,const RegionNode &n,F f) {
	if (n.is_memory() && n.c!=REGION_NONE) {
		f(n.a);
		if (n.b!=REGION_NONE) f(n.b);
		region_inputs(ir.node[n.c],f);
	} else region_inputs(n,f);
}

static inline bool region_has_effect(RegionKind k) {
	return k==RK_STORE || k==RK_PUT || k==RK_SETVAR || k==RK_FLAGS || k==RK_BRANCH || k==RK_X87 || k==RK_GUARD ||
	       k==RK_LOAD;	// a load may fault
}

static inline bool region_is_pure(RegionKind k) {
	return k==RK_LEA || k==RK_ALU || k==RK_ALUI || k==RK_SHIFTI || k==RK_EXT || k==RK_EXTR;
}
