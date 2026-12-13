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
	FLG_CF=0x01,FLG_PF=0x02,FLG_AF=0x04,FLG_ZF=0x08,FLG_SF=0x10,FLG_OF=0x20,
	FLG_ALL=0x3f
};

// The flags condition code cc (the low nibble of jcc, setcc, cmovcc) reads.
static uint8_t ir_flags_condition(Bitu cc) {
	static const uint8_t reads[8]={
		FLG_OF, FLG_CF, FLG_ZF, FLG_CF|FLG_ZF, FLG_SF, FLG_PF, FLG_SF|FLG_OF, FLG_ZF|FLG_SF|FLG_OF
	};
	return reads[(cc>>1)&7];
}

// Instructions that leave the lazy flags alone.
static bool ir_flags_neutral(Bitu o) {
	if ((o>=0x50 && o<=0x61) || (o>=0x86 && o<=0x8f) || (o>=0x90 && o<=0x99) || (o>=0xa0 && o<=0xa5) ||
	    (o>=0xaa && o<=0xad) || (o>=0xb0 && o<=0xbf) || (o>=0xe4 && o<=0xe9) || (o>=0xeb && o<=0xef) ||
	    (o>=0x6c && o<=0x6f) || (o>=0xfa && o<=0xfd)) return true;
	switch (o) {
		case 0x06: case 0x07: case 0x0e: case 0x16: case 0x17: case 0x1e: case 0x1f:
		case 0x68: case 0x6a: case 0x9b: case 0xc4: case 0xc5: case 0xc6: case 0xc7: case 0xc8: case 0xc9:
		case 0xd7: case 0xe2: case 0xe3:
		case 0x0fa0: case 0x0fa1: case 0x0fa2: case 0x0fa8: case 0x0fa9: case 0x0f31:
		case 0x0fb6: case 0x0fb7: case 0x0fbe: case 0x0fbf:
			return true;
	}
	return o>=0x0fc8 && o<=0x0fcf;
}

static void ir_flags_alu(Bitu which,uint8_t &reads,uint8_t &kills) {
	kills=FLG_ALL;
	reads=(which==2 || which==3) ? FLG_CF : 0;      // adc, sbb
}

// A page fault saves the flags from before the memory instruction, even
// when the instruction would replace them on success. LEA never accesses RAM.
static bool ir_may_page_fault(const DynIrOp &op) {
	if (!paging.enabled) return false;
	const Bitu o=op.opcode;
	if (op.has_modrm && op.modrm<0xc0 && o!=0x8d) return true;
	if ((o>=0x50 && o<=0x61) || (o>=0x6c && o<=0x6f) ||
	    (o>=0xa0 && o<=0xaf && o!=0xa8 && o!=0xa9)) return true;
	switch (o) {
		case 0x06: case 0x07: case 0x0e: case 0x16: case 0x17: case 0x1e: case 0x1f:
		case 0x68: case 0x6a: case 0x8f: case 0xc8: case 0xc9: case 0xd7: case 0xe8:
		case 0x0fa0: case 0x0fa1: case 0x0fa8: case 0x0fa9: return true;
		case 0xff: return ((op.modrm>>3)&7)==6;
		default: return false;
	}
}

// What op reads and kills; anything not known reads all and kills none.
static void ir_flags_effect(const DynIrOp &op,uint8_t &reads,uint8_t &kills) {
	const Bitu o=op.opcode, which=(op.modrm>>3)&7;
	reads=FLG_ALL; kills=0;
	if (ir_flags_neutral(o)) reads=0;
	else if (o<0x40 && (o&7)<6) ir_flags_alu(o>>3,reads,kills);
	else if (o>=0x80 && o<=0x83) ir_flags_alu(which,reads,kills);
	else if (o==0x84 || o==0x85 || o==0xa8 || o==0xa9) { reads=0; kills=FLG_ALL; }
	else if (o>=0x40 && o<=0x4f) { reads=0; kills=FLG_ALL & ~FLG_CF; }
	else if ((o>=0x70 && o<=0x7f) || (o>=0x0f80 && o<=0x0f8f) || (o>=0x0f90 && o<=0x0f9f) || (o>=0x0f40 && o<=0x0f4f))
		reads=ir_flags_condition(o&0xf);
	else if (o==0xe0 || o==0xe1) reads=FLG_ZF;
	else if (o==0xa6 || o==0xa7 || o==0xae || o==0xaf) {
		reads=0;
		if (!op.rep) kills=FLG_ALL;                 // a rep with ECX 0 leaves them
	} else if (o==0xc0 || o==0xc1 || (o>=0xd0 && o<=0xd3)) {
		if (which>=4) {                             // shl shr sal sar
			reads=0;
			const Bitu count=o<=0xc1 ? (op.imm&0x1f) : o<=0xd1 ? 1 : 0;     // CL may be zero
			if (count) kills=FLG_ALL;
		}
	} else if (o==0x0fa4 || o==0x0fac) {
		reads=0;
		if (op.imm&0x1f) kills=FLG_ALL;
	} else if (o==0x0fa5 || o==0x0fad) reads=0;
	else if (o==0xf6 || o==0xf7) {
		if (which==0 || which==3) { reads=0; kills=FLG_ALL; }     // test, neg
		else if (which==2) reads=0;                                // not
	} else if (o==0xfe || o==0xff) {
		if (which<=1) { reads=0; kills=FLG_ALL & ~FLG_CF; }
		else if (which==6 && o==0xff) reads=0;
	} else if (o>=0xd8 && o<=0xdf) {
		// fcmov and fcomi read or set EFLAGS; the rest leave them
		reads=(op.modrm>=0xc0 && (o==0xda || o==0xdb || o==0xdf)) ? FLG_ALL : 0;
	}
	if (ir_may_page_fault(op)) reads=FLG_ALL;
}

static inline uint8_t ir_flags_live_in(Bitu off) {
	const DynIrOp* s=ir_find(off);
	if (!s) return FLG_ALL;
	uint8_t reads,kills;
	ir_flags_effect(*s,reads,kills);
	return (uint8_t)(reads | (s->live_out & ~kills));
}

// Each instruction has at most two successors. Propagate live flags only
// to predecessors, visiting each edge at most once per newly live flag.
static void ir_flags_analyse(void) {
	struct State {
		int16_t head;
		uint8_t in,pass;
		bool queued;
	} state[IR_MAX_OPS];
	struct Edge { int16_t from,next; } edge[2*IR_MAX_OPS];
	int16_t work[IR_MAX_OPS];
	Bitu pending=0,edges=0;
	for (Bitu i=0;i<ir.count;i++) state[i].head=-1;
	for (Bitu i=0;i<ir.count;i++) {
		DynIrOp &op=ir.op[i];
		op.live_out=0;
		const auto link=[&](Bitu off) {
			const DynIrOp *to=ir_find(off);
			if (!to) {
				op.live_out=FLG_ALL;
				return;
			}
			int16_t &head=state[to-ir.op].head;
			edge[edges]={(int16_t)i,head};
			head=(int16_t)edges++;
		};
		if (op.flow==IR_LEAVE) op.live_out=FLG_ALL;
		else {
			if (op.flow!=IR_JUMP) link(op.off+op.len);
			if (op.flow!=IR_NEXT) link((Bitu)op.target);
		}
		State &s=state[i];
		uint8_t reads,kills;
		ir_flags_effect(op,reads,kills);
		s.pass=(uint8_t)(FLG_ALL & ~kills);
		s.in=reads | (op.live_out & s.pass);
		s.queued=s.in!=0;
		if (s.queued) work[pending++]=(int16_t)i;
	}
	while (pending) {
		State &s=state[work[--pending]];
		s.queued=false;
		for (int16_t e=s.head;e>=0;e=edge[e].next) {
			const int16_t i=edge[e].from;
			ir.op[i].live_out|=s.in;
			State &pred=state[i];
			const uint8_t added=s.in & pred.pass & ~pred.in;
			if (!added) continue;
			pred.in|=added;
			if (!pred.queued) work[pending++]=i;
			pred.queued=true;
		}
	}
}
