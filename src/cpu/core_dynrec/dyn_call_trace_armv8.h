// A direct call, a read-only leaf and a register-only conditional backedge.
// The normal call follows the trace and handles every failed entry guard.
struct DynCallTrace {
	uint32_t target,offset;
	uint64_t code;
	uint8_t dest,base,seg;
	struct Move { uint8_t dst,src; } moves[8];
	unsigned count=0;
	uint8_t left,right;
	bool subtract;
	uint32_t cond,fallthrough;
};

// Inspect direct code mappings only. Never fault in a page to build a
// trace. A cold leaf still has to enter through the dispatcher first.
static bool dyn_trace_leaf(DynCallTrace &t) {
	const uint32_t pc=t.target;
	const auto mem=get_tlb_read(pc);
	if (!mem || (pc&4095)>4096-8 || !(get_tlb_readhandler(pc)->flags & PFLAG_HASCODE)) return false;
	IrBytes in(pc&~4095u,nullptr,pc&4095);
	DynIrOp load,ret;
	if (!ir_decode(in,true,pc,load) || load.opcode_off ||
	    !ir_decode(in,true,pc+load.len,ret) || ret.opcode!=0xc3 || ret.opcode_off ||
	    load.len+ret.len>8) return false;
	t.base=8;
	t.seg=DRC_SEG_DS;
	if (load.opcode==0xa1) {
		t.dest=DRC_REG_EAX;
		t.offset=load.imm;
	} else if (load.opcode==0x8b) {
		const unsigned mod=load.modrm>>6, rm=load.modrm&7;
		if (mod==3 || rm==4) return false;
		t.dest=(load.modrm>>3)&7;
		if (mod || rm!=5) {
			t.base=(uint8_t)rm;
			if (rm==DRC_REG_EBP) t.seg=DRC_SEG_SS;
		}
		t.offset=0;
		if (load.len==6) memcpy(&t.offset,mem+pc+2,4);
		else if (mod==1) t.offset=(uint32_t)(int32_t)(int8_t)mem[pc+2];
	} else return false;
	memcpy(&t.code,mem+pc,8);
	return t.dest!=DRC_REG_ESP;
}

static bool dyn_trace_analyse(DynCallTrace &t,uint32_t end,uint32_t imm) {
	const uint32_t start=decode.code_start;
	if (decode.cycles!=1 || region.insns || !decode.stack_flat || end!=5 ||
	    !decode.ir_op || decode.ir_op->opcode!=0xe8 || !get_tlb_read(start) ||
	    (start&4095)+end>=4096) return false;
	t.target=start+end+imm;
	if (!dyn_trace_leaf(t)) return false;

	IrBytes in(start&~4095u,decode.page.invmap,(start&4095)+end);
	uint32_t ip=start-SegPhys(cs)+end;
	uint32_t written=1u<<t.dest;
	for (;;) {
		DynIrOp op;
		if (!ir_decode(in,true,ip,op) || op.opcode_off || op.modrm<0xc0) return false;
		ip+=op.len;
		const uint8_t reg=(op.modrm>>3)&7, rm=op.modrm&7;
		const uint8_t dst=(op.opcode&2) ? reg : rm, src=(op.opcode&2) ? rm : reg;
		if (op.opcode==0x89 || op.opcode==0x8b) {
			if (t.count==sizeof(t.moves)/sizeof(t.moves[0])) return false;
			t.moves[t.count++]={dst,src};
			written|=1u<<dst;
			continue;
		}
		t.subtract=op.opcode==0x29 || op.opcode==0x2b;
		if (!t.subtract && op.opcode!=0x39 && op.opcode!=0x3b) return false;
		t.left=dst;
		t.right=src;
		if (t.subtract) written|=1u<<dst;
		break;
	}
	if (written & ((1u<<DRC_REG_ESP)|(1u<<t.base))) return false;
	DynIrOp branch;
	if (!ir_decode(in,true,ip,branch) || branch.opcode_off || !region_is_jcc(branch) ||
	    branch.target!=(int32_t)(start&4095)) return false;
	const auto type=(BranchTypes)(branch.opcode&15);
	if (type==BR_P || type==BR_NP) return false;
	t.cond=region_host_cond(type);
	t.fallthrough=(uint32_t)in.pos-(start&4095);
	// The caller's write map must also cover the continuation and the Jcc.
	ir.end=std::max(ir.end,in.pos);
	return true;
}

struct DynTraceEmitter {
	static constexpr HostReg budget=HOST_x0,sp=HOST_x1,stack=HOST_x2,addr=HOST_x3,data=HOST_x4;
	static constexpr HostReg ret=HOST_x5,actual=HOST_x6,left=HOST_x7,right=HOST_x8,result=HOST_x9;
	static constexpr uint32_t ne=0x54000001u;
	DRC_PTR_SIZE_IM miss[16];
	unsigned exits=0;

	void guard(uint32_t branch) {
		assert(exits<sizeof(miss)/sizeof(miss[0]));
		miss[exits++]=(DRC_PTR_SIZE_IM)cache.pos;
		cache_addd(branch);
	}
	void enter(const DynCallTrace &t,uint32_t end,uint32_t imm);
	DRC_PTR_SIZE_IM repeat(const DynCallTrace &t);
	void finish(const DynCallTrace &t,DRC_PTR_SIZE_IM changed);
};

void DynTraceEmitter::enter(const DynCallTrace &t,uint32_t end,uint32_t imm) {
	const auto equal64=[&](HostReg a,HostReg b) {
		cache_addd( 0xeb00001f + (a << 5) + (b << 16) );
		guard(ne);
	};
#ifdef DRC_REGION_PROFILE
	auto &header=region_profile_start(true);
	const auto start=cache.pos;
#endif
	// The call costs one cycle and the leaf two. The continuation must
	// start with a positive budget, even on the last iteration.
	gen_mov_word_to_reg(budget,&CPU_Cycles,true);
	cache_addd( SUB_IMM(budget,budget,3,0) | 0x20000000 ); // subs
	guard(0x5400000d); // b.le
	gen_mov_word_to_reg(temp1,&cpu.stack.mask,true);
	cache_addd( ORN_REG_LSL_IMM(temp1,HOST_zr,temp1,0) );
	guard(CBNZ_FWD(temp1,0));
	gen_mov_word_to_reg(ret,&reg_eip,true);
	cache_addd( ADD_IMM(ret,ret,end,0) );

	// Check the actual linear callee and its generation. A slot can be
	// refilled after a code write, so also check the live instruction bytes.
	gen_mov_word_to_reg(addr,&Segs.phys[cs],true);
	cache_addd( ADD_REG_LSL_IMM(addr,addr,ret,0) );
	region_add_imm(addr,addr,imm);
	gen_mov_dword_to_reg_imm(temp2,t.target);
	cache_addd( 0x6b00001f + (addr << 5) + (temp2 << 16) );
	guard(ne);
	gen_mov_word_to_reg(temp2,&dyn_lookup.generation,true);
	cache_addd( 0xaa000000 + temp2 + (addr << 5) + (temp2 << 16) + (32 << 10) );
	gen_mov_qword_to_reg_imm(temp1,(uint64_t)&dyn_block_lookup[DynBlockLookupSlot(t.target)]);
	cache_addd( LDR64_IMM(temp1,temp1,0) );
	equal64(temp1,temp2);

	gen_mov_word_to_reg(sp,&Segs.phys[ss],true);
	cache_addd( ADD_REG_LSL_IMM(sp,sp,pinned_guest_reg[DRC_REG_ESP],0) );
	cache_addd( SUB_IMM(sp,sp,4,0) );
	gen_tlb_entry(true,sp,4,stack);
	guard(CBZ64_FWD(stack,0));
	gen_tlb_entry(false,sp,1,tlb_entry);
	equal64(stack,tlb_entry);
	cache_addd( 0x8b204000 + stack + (stack << 5) + (sp << 16) ); // add stack, stack, sp, uxtw

	// Reject writable aliases of either code range. A stack alias of the
	// data is safe because the load follows the push on every iteration.
	const auto code_address=[&](uint32_t length) {
		gen_tlb_entry(false,addr,1,tlb_entry);
		guard(CBZ64_FWD(tlb_entry,0));
		cache_addd( 0x8b204000 + tlb_entry + (tlb_entry << 5) + (addr << 16) );
		// Unsigned stack - code + 3 < length + 3 iff the dword overlaps.
		cache_addd( 0xcb000000 + temp1 + (stack << 5) + (tlb_entry << 16) ); // sub
		cache_addd( 0x91000c00 + temp1 + (temp1 << 5) ); // add x10,x10,#3
		cache_addd( 0xf100001f + (temp1 << 5) + ((length+3) << 10) ); // cmp
		guard(0x54000003); // b.lo
	};
	code_address(8);
	cache_addd( LDR64_IMM(temp1,tlb_entry,0) );
	gen_mov_qword_to_reg_imm(temp2,t.code);
	equal64(temp1,temp2);
	gen_mov_dword_to_reg_imm(addr,(uint32_t)decode.code_start);
	code_address(t.fallthrough);

	gen_mov_word_to_reg(addr,&Segs.phys[t.seg],true);
	if (t.base<8) cache_addd( ADD_REG_LSL_IMM(addr,addr,pinned_guest_reg[t.base],0) );
	if (t.offset) region_add_imm(addr,addr,t.offset);
	gen_tlb_entry(false,addr,4,data);
	guard(CBZ64_FWD(data,0));
#ifdef DRC_REGION_PROFILE
	header.words[RK_GUARD]=(uint32_t)(cache.pos-start)/4;
#endif
}

DRC_PTR_SIZE_IM DynTraceEmitter::repeat(const DynCallTrace &t) {
	const HostReg value=pinned_guest_reg[t.dest];
	const uint32_t cycles=5+t.count;
	// Forward a final copy overwritten by SUB directly to its operands.
	const bool forward=t.subtract && t.count && t.moves[t.count-1].dst==t.left;
	const unsigned copies=t.count-forward;
	const uint8_t lhs=forward ? t.moves[copies].src : t.left;
	const uint8_t rhs=t.right==t.left ? lhs : t.right;
	const auto loop=cache.pos;
#ifdef DRC_REGION_PROFILE
	auto &body=region_profile_start(true);
	body.guest=cycles;
#endif
	cache_addd( STR_IMM(ret,stack,0) );
	cache_addd( LDR_REG_UXTW(value,data,addr) );
	cache_addd( LDR_IMM(actual,stack,0) );
	cache_addd( 0x6b00001f + (actual << 5) + (ret << 16) );
	const auto changed=(DRC_PTR_SIZE_IM)cache.pos;
	cache_addd( ne );
#ifdef DRC_REGION_PROFILE
	const auto moves=cache.pos;
#endif
	for (unsigned i=0;i<copies;i++)
		gen_mov_regs(pinned_guest_reg[t.moves[i].dst],pinned_guest_reg[t.moves[i].src]);
	gen_mov_regs(left,pinned_guest_reg[lhs]);
	gen_mov_regs(right,pinned_guest_reg[rhs]);
	if (t.subtract) cache_addd( SUB_REG_LSL_IMM(pinned_guest_reg[t.left],left,right,0) );

	// The budget is biased by the three cycles before the continuation.
	// Force the backedge false when the next trip cannot reach it.
	static const uint8_t stop_nzcv[]={0,4,0,2,0,8,0,1,0,2,1,0,4,0};
	cache_addd( SUB_IMM(budget,budget,cycles,0) | 0x20000000 ); // subs
	cache_addd( 0x7a400000 + (right << 16) + (ARM_GT << 12) + (left << 5) + stop_nzcv[t.cond] );
	cache_addd( 0x54000000 + (((uint32_t)(loop-cache.pos)&0x1ffffc)<<3) + t.cond );
#ifdef DRC_REGION_PROFILE
	body.words[RK_STORE]=1;
	body.words[RK_LOAD]=2;
	body.words[RK_PUT]=(uint32_t)(cache.pos-moves)/4-3-t.subtract;
	body.words[RK_ALU]=t.subtract;
	body.words[RK_BRANCH]=5;
#endif
	return changed;
}

void DynTraceEmitter::finish(const DynCallTrace &t,DRC_PTR_SIZE_IM changed) {
#ifdef DRC_REGION_PROFILE
	auto &exit=region_profile_start(true);
	const auto exit_start=cache.pos;
#endif
	cache_addd( ADD_IMM(budget,budget,3,0) );
	cache_addd( 0x6b00001f + (left << 5) + (right << 16) );
	const auto taken=(DRC_PTR_SIZE_IM)cache.pos;
	cache_addd( 0x54000000 + t.cond );
	gen_add_direct_word(&reg_eip,t.fallthrough,true);
	gen_fill_branch(taken);
	const auto publish=cache.pos;
	cache_addd( SUB_REG_LSL_IMM(result,left,right,0) );
	gen_mov_word_from_reg(left,&lflags.var1,true);
	gen_mov_word_from_reg(right,&lflags.var2,true);
	gen_mov_word_from_reg(result,&lflags.res,true);
	gen_mov_direct_ptr(&lflags.type,t.subtract ? t_SUBd : t_CMPd);
	const auto leave=cache.pos;
	gen_mov_word_from_reg(budget,&CPU_Cycles,true);
	dyn_return(BR_Normal);
#ifdef DRC_REGION_PROFILE
	exit.words[RK_BRANCH]=(uint32_t)(cache.pos-exit_start)/4;
#endif

	// RET changed course. Only completed trips produced comparison flags.
	gen_fill_branch(changed);
	gen_mov_word_from_reg(actual,&reg_eip,true);
	gen_mov_word_to_reg(temp2,&CPU_Cycles,true);
	cache_addd( SUB_IMM(temp2,temp2,3,0) );
	cache_addd( 0x6b00001f + (budget << 5) + (temp2 << 16) );
	cache_addd( 0x54000000 + (((uint32_t)(leave-cache.pos)&0x1ffffc)<<3) ); // b.eq
	gen_branch_to(publish);
	for (unsigned i=0;i<exits;i++) gen_fill_branch(miss[i]);
}

static void dyn_trace_call(uint32_t end,uint32_t imm) {
	DynCallTrace trace;
	if (!dyn_trace_analyse(trace,end,imm)) return;
	DynTraceEmitter emitter;
	emitter.enter(trace,end,imm);
	const auto changed=emitter.repeat(trace);
	emitter.finish(trace,changed);
}
