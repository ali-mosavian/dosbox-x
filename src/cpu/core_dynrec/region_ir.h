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
	RK_CONST,   // imm
	RK_CODE,    // Read a patched immediate at code_ptr[imm] with sign or zero extension.
	RK_GUEST,   // Guest register g at this point.
	RK_SEGBASE, // Segs.phys[g] or a CPU variable for g >= REGION_STACK_MASK.
	RK_ALU,     // a op b
	RK_ALUI,    // a op imm
	RK_SHIFTI,  // Shift a by imm (1-31).
	RK_EXTR,    // Low half of a:b shifted right by imm for rotates, SHLD and SHRD.
	RK_LEA,     // a + (b << scale) + imm, with optional a and b.
	RK_EXT,     // Extend size bytes of a starting at bit scale.
	RK_LOAD,    // Read size bytes at a, with flags record c on a miss.
	RK_STORE,   // Write size bytes of b at a, with flags record c on a miss.
	RK_PUT,     // Write size bytes of a to guest register g starting at bit scale.
	RK_SETVAR,  // Write a to CPU variable g. Setting REGION_EIP ends the region.
	RK_FLAGS,   // Lazy flags use operands a and b, result c and type imm. INC/DEC keep CF in b.
	RK_BRANCH, // Compare a with b (default zero) and branch on condition imm after charging cycles.
	RK_GUARD,  // Require a 32-bit stack mask and, when present, a zero SS base.
	RK_X87,    // Escape g, ModR/M reg scale and rm imm. Operand b:a or high output for imm == 1.
	RK_NOP     // Removed node.
};

enum RegionAlu : uint8_t {
	RA_ADD,
	RA_SUB,
	RA_AND,
	RA_OR,
	RA_XOR,
	RA_BELOW // Unsigned a < b, yielding 0 or 1.
};

enum RegionShift : uint8_t { RS_SHL, RS_SHR, RS_SAR };
enum RegionMemory : uint8_t { RM_PLAIN, RM_SIGNED, RM_SINGLE, RM_MMX };
// x87 steps: an operand in, a value out to store, a pop after the stores, a
// register form, the status word out, the stack written back to memory
enum RegionX87 : uint8_t { RX_IN, RX_OUT, RX_POP, RX_REG, RX_STSW, RX_FLUSH };

struct RegionNode {
	RegionKind kind;
	uint8_t op;   // RegionAlu, RegionShift, RegionMemory, RegionX87, or signed for RK_EXT
	uint8_t size; // bytes
	uint8_t g;    // guest register or segment
	uint8_t scale;
	uint8_t insn;    // the guest instruction it belongs to, see region.insn
	int16_t a, b, c; // operand nodes, or -1
	int16_t oldcf;   // incoming carry for an ADC or SBB flags record
	uint32_t imm;

	bool is_memory() const { return kind == RK_LOAD || kind == RK_STORE; }
};

// What an exit from inside a guest instruction needs.
struct RegionInsn {
	uint32_t op_start;
	Bitu cycles;
};

enum { REGION_MAX_NODES = 256, REGION_MAX_INSNS = 32, REGION_NONE = -1 };
enum { REGION_STACK_MASK = 6, REGION_STACK_NOTMASK = 7, REGION_EIP = 8, REGION_VARS = 9 };
enum RegionEdge : uint8_t { RE_FALLTHROUGH = 1, RE_TAKEN = 2 };

struct DynRegion {
	RegionNode node[REGION_MAX_NODES];
	Bitu nodes;
	Bitu inputs; // RK_GUEST and RK_CONST
	RegionInsn insn[REGION_MAX_INSNS];
	Bitu insns;
	Bitu accesses; // loads and stores, each with a slow path
	bool mmx;      // a run of MOVQ memory transfers
	Bitu x87;      // RK_X87 nodes
	struct {
		int16_t a, b, res; // operands and result of the last op that set the flags
		Bitu type;
		Bitu after;             // region.insns right after it, 0 for none
		int16_t before, behind; // its flags nodes, ahead of and behind its ALU node
	} flags;
	Bitu exit_flags;             // Deferred flags node at a cycle exit, zero if none.
	uint8_t deferred_flag_edges; // Publish on cycle exhaustion only for these edges.
	Bitu loop_cmp_end;               // accesses before this node may need the last iteration's CMP
	bool self;                       // this region is the entire body of a self-loop
	Bitu code_ptr[REGION_MAX_INSNS]; // see RK_CODE
	Bitu code_ptrs;

	int16_t add(const RegionKind kind, const int16_t a = REGION_NONE, const int16_t b = REGION_NONE,
	            const uint32_t imm = 0)
	{
		RegionNode &new_node = node[nodes];
		if (kind == RK_GUEST || kind == RK_CONST)
			inputs++;

		new_node.kind = kind;
		new_node.op = 0;
		new_node.size = 4;
		new_node.g = 0;
		new_node.scale = 0;
		new_node.insn = (uint8_t) (insns - 1);
		new_node.a = a;
		new_node.b = b;
		new_node.c = new_node.oldcf = REGION_NONE;
		new_node.imm = imm;
		return (int16_t) nodes++;
	}

	bool is_const(const int16_t i) const { return i != REGION_NONE && node[i].kind == RK_CONST; }
};

template <typename F>
static INLINE void region_inputs(const RegionNode &node, const F visit)
{
	if (node.a != REGION_NONE)
		visit(node.a);
	if (node.b != REGION_NONE)
		visit(node.b);
	if (node.c != REGION_NONE)
		visit(node.c);
	if (node.oldcf != REGION_NONE)
		visit(node.oldcf);
}

// On a miss the stub needs the flag operands before calling the helper.
template <typename F>
static INLINE void region_operands(const DynRegion &ir, const RegionNode &node, const F visit)
{
	if (node.is_memory() && node.c != REGION_NONE) {
		visit(node.a);
		if (node.b != REGION_NONE)
			visit(node.b);
		region_inputs(ir.node[node.c], visit);
	} else
		region_inputs(node, visit);
}

static inline bool region_has_effect(const RegionKind kind)
{
	return kind == RK_STORE || kind == RK_PUT || kind == RK_SETVAR || kind == RK_FLAGS ||
	       kind == RK_BRANCH || kind == RK_X87 || kind == RK_GUARD ||
	       kind == RK_LOAD; // a load may fault
}

static inline bool region_is_pure(const RegionKind kind)
{
	return kind == RK_LEA || kind == RK_ALU || kind == RK_ALUI || kind == RK_SHIFTI ||
	       kind == RK_EXT || kind == RK_EXTR;
}
