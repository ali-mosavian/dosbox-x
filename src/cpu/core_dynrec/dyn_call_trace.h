// A direct call, a read-only leaf and a register-only conditional backedge.
// The normal call follows the trace and handles every failed entry guard.
struct DynCallTrace {
	uint32_t target, offset;
	uint64_t code;
	uint8_t dest, base, seg;
	struct Move {
		uint8_t dst, src;
	} moves[8];
	unsigned count = 0;
	uint8_t left, right;
	bool subtract;
	BranchTypes condition;
	uint32_t fallthrough;
};

// Inspect direct code mappings only. Never fault in a page to build a
// trace. A cold leaf still has to enter through the dispatcher first.
static bool dyn_trace_leaf(DynCallTrace &trace)
{
	const uint32_t pc = trace.target;
	const auto mem = get_tlb_read(pc);
	if (!mem || (pc & 4095) > 4096 - 8 || !(get_tlb_readhandler(pc)->flags & PFLAG_HASCODE))
		return false;
	IrBytes in(pc & ~4095u, nullptr, pc & 4095);
	DynIrOp load, ret;
	if (!ir_decode(in, true, pc, load) || load.opcode_off ||
	    !ir_decode(in, true, pc + load.len, ret) || ret.opcode != 0xc3 || ret.opcode_off ||
	    load.len + ret.len > 8)
		return false;
	trace.base = 8;
	trace.seg = DRC_SEG_DS;
	if (load.opcode == 0xa1) {
		trace.dest = DRC_REG_EAX;
		trace.offset = load.imm;
	} else if (load.opcode == 0x8b) {
		const unsigned mod = load.modrm >> 6, rm = load.modrm & 7;
		if (mod == 3 || rm == 4)
			return false;
		trace.dest = (load.modrm >> 3) & 7;
		if (mod || rm != 5) {
			trace.base = (uint8_t) rm;
			if (rm == DRC_REG_EBP)
				trace.seg = DRC_SEG_SS;
		}
		trace.offset = 0;
		if (load.len == 6)
			memcpy(&trace.offset, mem + pc + 2, 4);
		else if (mod == 1)
			trace.offset = (uint32_t) (int32_t) (int8_t) mem[pc + 2];
	} else
		return false;
	memcpy(&trace.code, mem + pc, 8);
	return trace.dest != DRC_REG_ESP;
}

static bool dyn_trace_analyse(DynCallTrace &trace, const uint32_t end, const uint32_t imm)
{
	const uint32_t start = decode.code_start;
	if (decode.cycles != 1 || region.insns || !decode.stack_flat || end != 5 || !decode.ir_op ||
	    decode.ir_op->opcode != 0xe8 || !get_tlb_read(start) || (start & 4095) + end >= 4096)
		return false;
	trace.target = start + end + imm;
	if (!dyn_trace_leaf(trace))
		return false;

	IrBytes in(start & ~4095u, decode.page.invmap, (start & 4095) + end);
	uint32_t ip = start - SegPhys(cs) + end;
	uint32_t written = 1u << trace.dest;
	for (;;) {
		DynIrOp op;
		if (!ir_decode(in, true, ip, op) || op.opcode_off || op.modrm < 0xc0)
			return false;
		ip += op.len;
		const uint8_t reg = (op.modrm >> 3) & 7, rm = op.modrm & 7;
		const uint8_t dst = (op.opcode & 2) ? reg : rm, src = (op.opcode & 2) ? rm : reg;
		if (op.opcode == 0x89 || op.opcode == 0x8b) {
			if (trace.count == sizeof(trace.moves) / sizeof(trace.moves[0]))
				return false;
			trace.moves[trace.count++] = {dst, src};
			written |= 1u << dst;
			continue;
		}
		trace.subtract = op.opcode == 0x29 || op.opcode == 0x2b;
		if (!trace.subtract && op.opcode != 0x39 && op.opcode != 0x3b)
			return false;
		trace.left = dst;
		trace.right = src;
		if (trace.subtract)
			written |= 1u << dst;
		break;
	}
	if (written & ((1u << DRC_REG_ESP) | (1u << trace.base)))
		return false;
	DynIrOp branch;
	if (!ir_decode(in, true, ip, branch) || branch.opcode_off || !region_is_jcc(branch) ||
	    branch.target != (int32_t) (start & 4095))
		return false;
	const auto type = (BranchTypes) (branch.opcode & 15);
	if (type == BR_P || type == BR_NP)
		return false;
	trace.condition = type;
	trace.fallthrough = (uint32_t) in.pos - (start & 4095);
	// The caller's write map must also cover the continuation and the Jcc.
	ir.end = std::max(ir.end, in.pos);
	return true;
}
