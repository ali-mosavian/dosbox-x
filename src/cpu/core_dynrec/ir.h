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

// The instruction list of a block. Before a block is translated, the code
// from its start is decoded in a straight line, through the block and past
// its end, up to an instruction nothing falls through from, one that is not
// a valid encoding, or the end of the page. Analyses run over the list; the
// translator then takes its instructions from it.
//
// Decoded bytes past the block's end join its range in the code page's write
// map, so that a store to them retranslates the block.

enum IrFlow {
	IR_NEXT,   // falls through
	IR_BRANCH, // falls through or goes to target
	IR_JUMP,   // goes to target only
	IR_LEAVE   // goes where the list does not know
};

struct DynIrOp {
	uint16_t off; // page offset of the first byte, prefixes included
	uint8_t len;
	uint8_t opcode_off; // bytes before the opcode
	uint16_t opcode;    // 0x0fxx for two-byte opcodes
	bool big_op, big_addr;
	uint8_t seg;       // segment override 0-5 (ES CS SS DS FS GS, as DRC_SEG_), or IR_NO_SEG
	uint8_t rep;       // 0, 0xf2 or 0xf3
	uint8_t lock_next; // bytes up to the end of a lock prefix, or 0
	bool has_modrm;
	uint8_t modrm;
	uint8_t imm_size;
	uint32_t imm; // the first immediate; ib of enter is the second
	IrFlow flow;
	int32_t target;   // page offset of a relative branch's target, or IR_OFF_PAGE
	uint8_t live_out; // set by the flags analysis
};

enum { IR_NO_SEG = 0xff, IR_OFF_PAGE = -1, IR_MAX_OPS = 64 };

static struct {
	DynIrOp op[IR_MAX_OPS];
	uint16_t index[4096]; // instruction index by offset in the code page
	Bitu count;
	Bitu end;        // page offset one past the last decoded byte
	Bitu next;       // index the next lookup starts at
	Bitu expect;     // page offset the next instruction translated starts at, by the list
	Bitu mismatches; // instructions the list and the translator split differently
} ir;

// Bytes [pos,4096) of the code page at linear address page, none of them
// modified since the page was first translated, except immediates: the
// translator reads a rewritten one where it lives, or translates again when
// it is rewritten.
class IrBytes {
public:
	IrBytes(const PhysPt page, const uint8_t *const invmap, const Bitu pos)
	    : page(page), invmap(invmap), pos(pos), ok(true)
	{}

	uint8_t b(void)
	{
		if (pos >= 4096 || (invmap && invmap[pos])) {
			ok = false;
			return 0;
		}
		return mem_readb(page + (PhysPt) pos++);
	}

	uint32_t imm(const Bitu size)
	{
		uint32_t value = 0;
		for (Bitu i = 0; i < size; i++, pos++) {
			if (pos >= 4096) {
				ok = false;
				return 0;
			}
			value |= (uint32_t) mem_readb(page + (PhysPt) pos) << (8 * i);
		}
		return value;
	}

	void skip(const Bitu count)
	{
		for (Bitu i = 0; i < count; ++i)
			b();
	}

	const PhysPt page;
	const uint8_t *const invmap;
	Bitu pos;
	bool ok;
};

// Reads the SIB byte and displacement that follow modrm from in, any source
// with b() and skip(n).
template <typename Bytes>
static void ir_skip_ea(Bytes &in, const uint8_t modrm, const bool big_addr)
{
	const Bitu mod = modrm >> 6, rm = modrm & 7;
	if (mod == 3)
		return;
	if (big_addr) {
		Bitu base = rm;
		if (rm == 4)
			base = in.b() & 7;
		if (mod == 1)
			in.skip(1);
		else if (mod == 2 || (mod == 0 && base == 5))
			in.skip(4);
	} else {
		if (mod == 1)
			in.skip(1);
		else if (mod == 2 || (mod == 0 && rm == 6))
			in.skip(2);
	}
}

// Immediate operand sizes, by opcode.
enum IrImm { IMM_NONE, IMM_B, IMM_W, IMM_V, IMM_ADDR, IMM_FAR, IMM_ENTER, IMM_GRP3, IMM_BAD };

static bool ir_one_byte_modrm(const Bitu opcode)
{
	return (opcode < 0x40 && (opcode & 7) < 4) || opcode == 0x62 || opcode == 0x63 ||
	       opcode == 0x69 || opcode == 0x6b || (opcode >= 0x80 && opcode <= 0x8f) ||
	       opcode == 0xc0 || opcode == 0xc1 || opcode == 0xc4 || opcode == 0xc5 || opcode == 0xc6 ||
	       opcode == 0xc7 || (opcode >= 0xd0 && opcode <= 0xd3) ||
	       (opcode >= 0xd8 && opcode <= 0xdf) || opcode == 0xf6 || opcode == 0xf7 ||
	       opcode == 0xfe || opcode == 0xff;
}

static IrImm ir_one_byte_imm(const Bitu opcode)
{
	if (opcode < 0x40)
		return (opcode & 7) == 4 ? IMM_B : (opcode & 7) == 5 ? IMM_V : IMM_NONE;
	switch (opcode) {
		case 0x6a:
		case 0x6b:
		case 0x80:
		case 0x82:
		case 0x83:
		case 0xa8:
		case 0xc0:
		case 0xc1:
		case 0xc6:
		case 0xcd:
		case 0xd4:
		case 0xd5:
		case 0xeb:
			return IMM_B;
		case 0x68:
		case 0x69:
		case 0x81:
		case 0xa9:
		case 0xc7:
		case 0xe8:
		case 0xe9:
			return IMM_V;
		case 0xc2:
		case 0xca:
			return IMM_W;
		case 0xc8:
			return IMM_ENTER;
		case 0x9a:
		case 0xea:
			return IMM_FAR;
		case 0xf6:
		case 0xf7:
			return IMM_GRP3;
		case 0xa0:
		case 0xa1:
		case 0xa2:
		case 0xa3:
			return IMM_ADDR;
		case 0x0f:
		case 0xf1:
			return IMM_BAD;
	}
	if ((opcode >= 0x70 && opcode <= 0x7f) || (opcode >= 0xb0 && opcode <= 0xb7) ||
	    (opcode >= 0xe0 && opcode <= 0xe7))
		return IMM_B;
	if (opcode >= 0xb8 && opcode <= 0xbf)
		return IMM_V;
	return IMM_NONE;
}

// Two-byte opcodes of the 486 and Pentium: whether one has a modrm byte, and
// its immediate; IMM_BAD for those that do not exist.
static IrImm ir_two_byte(const Bitu opcode, bool &modrm)
{
	modrm = false;
	switch (opcode) {
		case 0x06:
		case 0x08:
		case 0x09:
		case 0x0b:
		case 0x30:
		case 0x31:
		case 0x32:
		case 0x33:
		case 0xa0:
		case 0xa1:
		case 0xa2:
		case 0xa8:
		case 0xa9:
		case 0xaa:
			return IMM_NONE;
		case 0x00:
		case 0x01:
		case 0x02:
		case 0x03:
		case 0x20:
		case 0x21:
		case 0x22:
		case 0x23:
		case 0x24:
		case 0x26:
		case 0xa3:
		case 0xa5:
		case 0xab:
		case 0xad:
		case 0xaf:
		case 0xb0:
		case 0xb1:
		case 0xb2:
		case 0xb3:
		case 0xb4:
		case 0xb5:
		case 0xb6:
		case 0xb7:
		case 0xbb:
		case 0xbc:
		case 0xbd:
		case 0xbe:
		case 0xbf:
		case 0xc0:
		case 0xc1:
		case 0xc7:
			modrm = true;
			return IMM_NONE;
		case 0xa4:
		case 0xac:
		case 0xba:
			modrm = true;
			return IMM_B;
	}
	if ((opcode >= 0x19 && opcode <= 0x1f) || (opcode >= 0x40 && opcode <= 0x4f) ||
	    (opcode >= 0x90 && opcode <= 0x9f)) {
		modrm = true;
		return IMM_NONE;
	}
	if (opcode >= 0x80 && opcode <= 0x8f)
		return IMM_V;
	if (opcode >= 0xc8 && opcode <= 0xcf)
		return IMM_NONE;
	return IMM_BAD;
}

static bool ir_is_prefix(const uint8_t b)
{
	switch (b) {
		case 0x26:
		case 0x2e:
		case 0x36:
		case 0x3e:
		case 0x64:
		case 0x65:
		case 0x66:
		case 0x67:
		case 0xf0:
		case 0xf2:
		case 0xf3:
			return true;
	}
	return false;
}

static IrFlow ir_one_byte_flow(const Bitu opcode, const uint8_t modrm)
{
	if ((opcode >= 0x70 && opcode <= 0x7f) || (opcode >= 0xe0 && opcode <= 0xe3))
		return IR_BRANCH;
	if (opcode == 0xe8 || opcode == 0xe9 || opcode == 0xeb)
		return IR_JUMP;
	switch (opcode) {
		case 0x9a:
		case 0xc2:
		case 0xc3:
		case 0xca:
		case 0xcb:
		case 0xcc:
		case 0xcd:
		case 0xce:
		case 0xcf:
		case 0xea:
		case 0xf4:
			return IR_LEAVE;
		case 0xff: {
			const Bitu which = (modrm >> 3) & 7;
			return which >= 2 && which <= 5 ? IR_LEAVE : IR_NEXT;
		}
	}
	return IR_NEXT;
}

// Decodes the prefixes, opcode and modrm byte of an instruction from in, any
// source with b() and ok. Returns the kind of the opcode's immediate; IMM_BAD
// for an opcode that does not exist or a byte that could not be read.
template <typename Bytes>
static IrImm ir_decode_head(Bytes &in, const bool big, DynIrOp &op)
{
	op.big_op = big;
	op.big_addr = big;
	op.seg = IR_NO_SEG;
	op.rep = 0;
	op.lock_next = 0;
	Bitu length = 0;
	uint8_t b;
	for (;;) {
		b = in.b();
		if (!in.ok || ++length > 14)
			return IMM_BAD;
		if (!ir_is_prefix(b))
			break;
		switch (b) {
			case 0x66:
				op.big_op = !big;
				break;
			case 0x67:
				op.big_addr = !big;
				break;
			case 0xf2:
			case 0xf3:
				op.rep = b;
				break;
			case 0xf0:
				op.lock_next = (uint8_t) length;
				break;
			case 0x64:
				op.seg = 4;
				break;
			case 0x65:
				op.seg = 5;
				break;
			default:
				op.seg = (uint8_t) ((b >> 3) & 3);
				break;
		}
	}
	op.opcode_off = (uint8_t) (length - 1);
	op.opcode = b;
	op.has_modrm = false;
	op.modrm = 0;
	IrImm imm;
	if (b == 0x0f) {
		const uint8_t second_byte = in.b();
		op.opcode = (uint16_t) (0x0f00 | second_byte);
#ifdef DRC_REGION_IR
		// Reject unsupported MOVQ forms before fetching a ModR/M off the page.
		if ((second_byte == 0x6f || second_byte == 0x7f) && big && !op.opcode_off &&
		    CPU_ArchitectureType >= CPU_ARCHTYPE_PMMXSLOW) {
			op.has_modrm = true;
			imm = IMM_NONE;
		} else
#endif
			imm = ir_two_byte(second_byte, op.has_modrm);
	} else {
		op.has_modrm = ir_one_byte_modrm(b);
		imm = ir_one_byte_imm(b);
	}
	if (imm != IMM_BAD && op.has_modrm)
		op.modrm = in.b();
	return in.ok ? imm : IMM_BAD;
}

// Decodes one instruction at in.pos, at EIP ip, into op. False when the
// bytes are not a valid encoding or not all readable.
static bool ir_decode(IrBytes &in, const bool big, const uint32_t ip, DynIrOp &op)
{
	const Bitu start = in.pos;
	op.off = (uint16_t) start;
	const IrImm imm = ir_decode_head(in, big, op);
	if (imm == IMM_BAD)
		return false;
	if (op.has_modrm) {
		// mov to and from control, debug and test registers ignore mod
		if (!(op.opcode >= 0x0f20 && op.opcode <= 0x0f26))
			ir_skip_ea(in, op.modrm, op.big_addr);
	}

	const Bitu operand_size = op.big_op ? 4 : 2;
	Bitu size = 0;
	switch (imm) {
		case IMM_B:
			size = 1;
			break;
		case IMM_W:
			size = 2;
			break;
		case IMM_V:
			size = operand_size;
			break;
		case IMM_ADDR:
			size = op.big_addr ? 4 : 2;
			break;
		case IMM_FAR:
			size = operand_size + 2;
			break;
		case IMM_ENTER:
			size = 3;
			break;
		case IMM_GRP3:
			if (((op.modrm >> 3) & 7) <= 1)
				size = op.opcode == 0xf6 ? 1 : operand_size;
			break;
		default:
			break;
	}

	op.imm_size = (uint8_t) size;
	op.imm = in.imm(size > 4 ? 4 : size);
	if (size > 4)
		in.skip(size - 4);
	if (!in.ok)
		return false;
	op.len = (uint8_t) (in.pos - start);

	op.flow = op.opcode >= 0x0f80 && op.opcode <= 0x0f8f ? IR_BRANCH
	          : op.opcode > 0xff                         ? IR_NEXT
	                                                     : ir_one_byte_flow(op.opcode, op.modrm);
	op.target = IR_OFF_PAGE;
	if (op.flow == IR_BRANCH || op.flow == IR_JUMP) {
		const int32_t relative = size == 1   ? (int8_t) op.imm
		                         : size == 2 ? (int16_t) op.imm
		                                     : (int32_t) op.imm;
		const uint32_t next = ip + op.len;
		uint32_t target_ip = next + (uint32_t) relative;
		if (!op.big_op)
			target_ip &= 0xffff;
		const int64_t target_offset = (int64_t) in.pos + ((int64_t) target_ip - (int64_t) next);
		if (target_offset >= 0 && target_offset < 4096)
			op.target = (int32_t) target_offset;
	}
	return true;
}

static void ir_clear(const Bitu off)
{
	ir.count = 0;
	ir.next = 0;
	ir.expect = off;
	ir.end = off;
}

// Decodes from lin_start, at EIP ip, in a code page whose invalidation map is invmap.
static void ir_build(const PhysPt lin_start, uint32_t ip, const uint8_t *const invmap,
                     const bool big, const Bitu max_opcodes)
{
	const Bitu off = lin_start & 4095;
	ir_clear(off);
	IrBytes in(lin_start & ~(PhysPt) 4095, invmap, off);
	// A cycle exit at the block limit exposes the flags before the next opcode.
	while (ir.count < IR_MAX_OPS && ir.count < max_opcodes) {
		DynIrOp &op = ir.op[ir.count];
		if (!ir_decode(in, big, ip, op))
			break;
		ir.index[op.off] = (uint16_t) ir.count++;
		ir.end = op.off + op.len;
		ip += op.len;
		if (op.flow == IR_JUMP || op.flow == IR_LEAVE || (!big && ip > 0xffff))
			break;
	}
}

static const DynIrOp *ir_find(const Bitu off)
{
	// Validate against this list so stale entries need no page-wide clear.
	if (off >= 4096)
		return nullptr;
	const Bitu i = ir.index[off];
	return i < ir.count && ir.op[i].off == off ? &ir.op[i] : nullptr;
}

// Counts a mismatch when the translator's next instruction does not start at
// page offset off, where the list put it.
static void ir_check(const Bitu off)
{
	if (off != ir.expect && ir.expect < ir.end)
		ir.mismatches++;
	ir.expect = 4096;
}

// The list's instruction at page offset off, the translator's next one.
static const DynIrOp *ir_at(const Bitu off)
{
	ir_check(off);
	const DynIrOp *const op = ir_find(off);
	if (!op || ir.index[off] < ir.next)
		return nullptr;
	ir.next = ir.index[off];
	ir.expect = op->off + op->len;
	return op;
}
