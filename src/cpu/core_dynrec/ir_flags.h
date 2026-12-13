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

// Flag liveness over the instruction list: for each instruction, the
// arithmetic flags code after it may read. An instruction "kills" a flag when
// it replaces the lazy flags record the flag comes from.

enum {
	FLG_CF = 0x01,
	FLG_PF = 0x02,
	FLG_AF = 0x04,
	FLG_ZF = 0x08,
	FLG_SF = 0x10,
	FLG_OF = 0x20,
	FLG_ALL = 0x3f
};

// The flags condition code cc (the low nibble of jcc, setcc, cmovcc) reads.
static uint8_t ir_flags_condition(const Bitu cc)
{
	static const uint8_t reads[8] = {FLG_OF, FLG_CF, FLG_ZF,          FLG_CF | FLG_ZF,
	                                 FLG_SF, FLG_PF, FLG_SF | FLG_OF, FLG_ZF | FLG_SF | FLG_OF};
	return reads[(cc >> 1) & 7];
}

// CLI and STI can fault on privilege checks. STI also shortens the block
// to check for interrupts after the following instruction.
static bool ir_flags_neutral(const Bitu opcode)
{
	if ((opcode >= 0x50 && opcode <= 0x61) || (opcode >= 0x86 && opcode <= 0x8f) ||
	    (opcode >= 0x90 && opcode <= 0x99) || (opcode >= 0xa0 && opcode <= 0xa5) ||
	    (opcode >= 0xaa && opcode <= 0xad) || (opcode >= 0xb0 && opcode <= 0xbf) ||
	    (opcode >= 0xe4 && opcode <= 0xe9) || (opcode >= 0xeb && opcode <= 0xef) ||
	    (opcode >= 0x6c && opcode <= 0x6f) || opcode == 0xfc || opcode == 0xfd)
		return true;
	switch (opcode) {
		case 0x06:
		case 0x07:
		case 0x0e:
		case 0x16:
		case 0x17:
		case 0x1e:
		case 0x1f:
		case 0x68:
		case 0x6a:
		case 0x9b:
		case 0xc4:
		case 0xc5:
		case 0xc6:
		case 0xc7:
		case 0xc8:
		case 0xc9:
		case 0xd7:
		case 0xe2:
		case 0xe3:
		case 0x0fa0:
		case 0x0fa1:
		case 0x0fa2:
		case 0x0fa8:
		case 0x0fa9:
		case 0x0f31:
		case 0x0fb6:
		case 0x0fb7:
		case 0x0fbe:
		case 0x0fbf:
			return true;
	}
	return opcode >= 0x0fc8 && opcode <= 0x0fcf;
}

static void ir_flags_alu(const Bitu which, uint8_t &reads, uint8_t &kills)
{
	kills = FLG_ALL;
	reads = (which == 2 || which == 3) ? FLG_CF : 0; // adc, sbb
}

// A page fault saves the flags from before the memory instruction, even
// when the instruction would replace them on success. LEA never accesses RAM.
static bool ir_may_page_fault(const DynIrOp &op)
{
	if (!paging.enabled)
		return false;
	const Bitu opcode = op.opcode;
	if (op.has_modrm && op.modrm < 0xc0 && opcode != 0x8d)
		return true;
	if ((opcode >= 0x50 && opcode <= 0x61) || (opcode >= 0x6c && opcode <= 0x6f) ||
	    (opcode >= 0xa0 && opcode <= 0xaf && opcode != 0xa8 && opcode != 0xa9))
		return true;
	switch (opcode) {
		case 0x06:
		case 0x07:
		case 0x0e:
		case 0x16:
		case 0x17:
		case 0x1e:
		case 0x1f:
		case 0x68:
		case 0x6a:
		case 0x8f:
		case 0xc8:
		case 0xc9:
		case 0xd7:
		case 0xe8:
		case 0x0fa0:
		case 0x0fa1:
		case 0x0fa8:
		case 0x0fa9:
			return true;
		case 0xff:
			return ((op.modrm >> 3) & 7) == 6;
		default:
			return false;
	}
}

// What op reads and kills; anything not known reads all and kills none.
static void ir_flags_effect(const DynIrOp &op, uint8_t &reads, uint8_t &kills)
{
	const Bitu opcode = op.opcode, which = (op.modrm >> 3) & 7;
	reads = FLG_ALL;
	kills = 0;
	if (ir_flags_neutral(opcode))
		reads = 0;
	else if (opcode < 0x40 && (opcode & 7) < 6)
		ir_flags_alu(opcode >> 3, reads, kills);
	else if (opcode >= 0x80 && opcode <= 0x83)
		ir_flags_alu(which, reads, kills);
	else if (opcode == 0x84 || opcode == 0x85 || opcode == 0xa8 || opcode == 0xa9) {
		reads = 0;
		kills = FLG_ALL;
	} else if (opcode >= 0x40 && opcode <= 0x4f) {
		reads = 0;
		kills = FLG_ALL & ~FLG_CF;
	} else if ((opcode >= 0x70 && opcode <= 0x7f) || (opcode >= 0x0f80 && opcode <= 0x0f8f) ||
	           (opcode >= 0x0f90 && opcode <= 0x0f9f) || (opcode >= 0x0f40 && opcode <= 0x0f4f))
		reads = ir_flags_condition(opcode & 0xf);
	else if (opcode == 0xe0 || opcode == 0xe1)
		reads = FLG_ZF;
	else if (opcode == 0xa6 || opcode == 0xa7 || opcode == 0xae || opcode == 0xaf) {
		reads = 0;
		if (!op.rep)
			kills = FLG_ALL; // a rep with ECX 0 leaves them
	} else if (opcode == 0xc0 || opcode == 0xc1 || (opcode >= 0xd0 && opcode <= 0xd3)) {
		if (which >= 4) { // shl shr sal sar
			reads = 0;
			const Bitu count = opcode <= 0xc1   ? (op.imm & 0x1f)
			                   : opcode <= 0xd1 ? 1
			                                    : 0; // CL may be zero
			if (count)
				kills = FLG_ALL;
		}
	} else if (opcode == 0x0fa4 || opcode == 0x0fac) {
		reads = 0;
		if (op.imm & 0x1f)
			kills = FLG_ALL;
	} else if (opcode == 0x0fa5 || opcode == 0x0fad)
		reads = 0;
	else if (opcode == 0xf6 || opcode == 0xf7) {
		if (which == 0 || which == 3) {
			reads = 0;
			kills = FLG_ALL;
		} // test, neg
		else if (which == 2)
			reads = 0; // not
	} else if (opcode == 0xfe || opcode == 0xff) {
		if (which <= 1) {
			reads = 0;
			kills = FLG_ALL & ~FLG_CF;
		} else if (which == 6 && opcode == 0xff)
			reads = 0;
	} else if (opcode >= 0xd8 && opcode <= 0xdf) {
		// fcmov and fcomi read or set EFLAGS; the rest leave them
		reads = (op.modrm >= 0xc0 && (opcode == 0xda || opcode == 0xdb || opcode == 0xdf)) ? FLG_ALL
		                                                                                   : 0;
	}
	if (ir_may_page_fault(op))
		reads = FLG_ALL;
}

// A successor can end earlier than the decoded list. Only its first
// instruction is guaranteed to run before another cycle check.
static inline bool ir_overwrites_flags_at(const Bitu off)
{
	const DynIrOp *const op = ir_find(off);
	if (!op)
		return false;
	uint8_t reads, kills;
	ir_flags_effect(*op, reads, kills);
	return !reads && kills == FLG_ALL;
}

// Each instruction has at most two successors. Propagate live flags only
// to predecessors, visiting each edge at most once per newly live flag.
static void ir_flags_analyse(void)
{
	struct State {
		int16_t head;
		uint8_t in, pass;
		bool queued;
	} state[IR_MAX_OPS];

	struct Edge {
		int16_t from, next;
	} edge[2 * IR_MAX_OPS];

	int16_t worklist[IR_MAX_OPS];
	Bitu pending = 0, edges = 0;
	for (Bitu i = 0; i < ir.count; i++)
		state[i].head = -1;

	for (Bitu i = 0; i < ir.count; i++) {
		DynIrOp &op = ir.op[i];
		op.live_out = 0;

		const auto link = [&](const Bitu off) {
			const DynIrOp *const to = ir_find(off);
			if (!to) {
				op.live_out = FLG_ALL;
				return;
			}
			int16_t &head = state[to - ir.op].head;
			edge[edges] = {(int16_t) i, head};
			head = (int16_t) edges++;
		};

		if (op.flow == IR_LEAVE)
			op.live_out = FLG_ALL;
		else {
			if (op.flow != IR_JUMP)
				link(op.off + op.len);
			if (op.flow != IR_NEXT)
				link((Bitu) op.target);
		}

		State &current = state[i];
		uint8_t reads, kills;
		ir_flags_effect(op, reads, kills);
		current.pass = (uint8_t) (FLG_ALL & ~kills);
		current.in = reads | (op.live_out & current.pass);
		current.queued = current.in != 0;
		if (current.queued)
			worklist[pending++] = (int16_t) i;
	}

	while (pending) {
		State &current = state[worklist[--pending]];
		current.queued = false;
		for (int16_t link_index = current.head; link_index >= 0;
		     link_index = edge[link_index].next) {
			const int16_t i = edge[link_index].from;
			ir.op[i].live_out |= current.in;
			State &predecessor = state[i];
			const uint8_t added = current.in & predecessor.pass & ~predecessor.in;
			if (!added)
				continue;
			predecessor.in |= added;
			if (!predecessor.queued)
				worklist[pending++] = i;
			predecessor.queued = true;
		}
	}
}
