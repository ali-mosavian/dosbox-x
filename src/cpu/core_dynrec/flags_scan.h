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

// Flag liveness ahead of a block. Before a block is translated, the code from
// its start is decoded in a straight line, through the block and past its end,
// up to an instruction nothing falls through from, one not understood, or the
// page's end. A backward pass then gives each instruction the arithmetic flags
// code after it may read; an instruction "kills" a flag when it replaces the
// lazy flags record the flag comes from.
//
// As with the existing invalidation of dead flags, a fault or interrupt between
// a dropped record and the instruction that kills it sees stale flags.
//
// Scanned bytes past the block's end join its range in the code page's write
// map, so that a store to them retranslates the block.

enum {
	FLG_CF=0x01,FLG_PF=0x02,FLG_AF=0x04,FLG_ZF=0x08,FLG_SF=0x10,FLG_OF=0x20,
	FLG_ALL=0x3f
};

static const uint8_t flg_condition[8]={
	FLG_OF, FLG_CF, FLG_ZF, FLG_CF|FLG_ZF, FLG_SF, FLG_PF, FLG_SF|FLG_OF, FLG_ZF|FLG_SF|FLG_OF
};

struct FlagsScanOp {
	uint16_t off;           // page offset of the first byte
	uint8_t len;
	uint8_t reads,kills;
	bool falls_through;
	int32_t target;         // page offset of a relative branch target; -1 none, -2 off the page
	uint8_t live_out;
};

enum { FLAGS_SCAN_MAX=64 };

static struct {
	FlagsScanOp op[FLAGS_SCAN_MAX];
	Bitu count;
	Bitu end;               // page offset one past the last scanned byte
	Bitu next;              // index the next lookup starts at
	Bitu expect;            // page offset the next instruction decoded starts at, by the scan
	Bitu mismatches;        // instructions the scan and the translator split differently
} flags_scan;

static void flags_scan_clear(Bitu off) {
	flags_scan.count=0;
	flags_scan.next=0;
	flags_scan.expect=off;
	flags_scan.end=off;
}

// Bytes [pos,4096) of the code page at linear address page, none of them
// modified since the page was first translated.
class FlagsScanBytes {
public:
	FlagsScanBytes(PhysPt page,const uint8_t* invmap,Bitu pos) : page(page),invmap(invmap),pos(pos),ok(true) {}
	uint8_t b(void) {
		if (pos>=4096 || (invmap && invmap[pos])) { ok=false; return 0; }
		return mem_readb(page+(PhysPt)pos++);
	}
	uint32_t imm(Bitu size) {
		uint32_t v=0;
		for (Bitu i=0;i<size;i++) v|=(uint32_t)b() << (8*i);
		return v;
	}
	void skip(Bitu n) { while (n--) b(); }
	PhysPt page;
	const uint8_t* invmap;
	Bitu pos;
	bool ok;
};

// Reads the SIB byte and displacement that follow modrm from in, any source
// with b() and skip(n).
template <typename Bytes> static void flags_scan_skip_ea(Bytes &in,uint8_t modrm,bool big_addr) {
	const Bitu mod=modrm>>6, rm=modrm&7;
	if (mod==3) return;
	if (big_addr) {
		Bitu base=rm;
		if (rm==4) base=in.b()&7;
		if (mod==1) in.skip(1);
		else if (mod==2 || (mod==0 && base==5)) in.skip(4);
	} else {
		if (mod==1) in.skip(1);
		else if (mod==2 || (mod==0 && rm==6)) in.skip(2);
	}
}

// Decodes one instruction at in.pos into op. False when it is not understood.
// ip is the instruction's EIP; a branch's target wraps as the CPU wraps it.
static bool flags_scan_decode(FlagsScanBytes &in,bool big,uint32_t ip,FlagsScanOp &op) {
	bool big_op=big, big_addr=big, rep=false;
	const Bitu start=in.pos;
	op.off=(uint16_t)start;
	op.reads=FLG_ALL; op.kills=0;  // what anything not listed below does
	op.falls_through=true; op.target=-1;
	uint8_t opc;
	for (;;) {
		opc=in.b();
		if (!in.ok || in.pos-start>14) return false;
		if (opc==0x66) big_op=!big;
		else if (opc==0x67) big_addr=!big;
		else if (opc==0xf2 || opc==0xf3) rep=true;
		else if (opc==0x26 || opc==0x2e || opc==0x36 || opc==0x3e || opc==0x64 || opc==0x65 || opc==0xf0) {}
		else break;
	}
	const Bitu osz=big_op ? 4 : 2;
	const auto branch=[&](int32_t rel) {
		const uint32_t next=ip+(uint32_t)(in.pos-start);
		uint32_t to=next+(uint32_t)rel;
		if (!big_op) to&=0xffff;
		const int64_t t=(int64_t)in.pos+((int64_t)to-(int64_t)next);
		op.target=(t>=0 && t<4096) ? (int32_t)t : -2;
	};
	uint8_t modrm=0;
	const auto rm=[&]() { modrm=in.b(); flags_scan_skip_ea(in,modrm,big_addr); };
	if (opc<0x40 && (opc&7)<6) {
		// add or adc sbb and sub xor cmp
		const Bitu alu=opc>>3;
		switch (opc&7) {
			case 0: case 1: case 2: case 3: rm(); break;
			case 4: in.skip(1); break;
			case 5: in.skip(osz); break;
		}
		op.kills=FLG_ALL;
		op.reads=(alu==2 || alu==3) ? FLG_CF : 0;
	} else if (opc==0x0f) {
		const uint8_t o2=in.b();
		if (o2>=0x80 && o2<=0x8f) {
			const int32_t rel=big_op ? (int32_t)in.imm(4) : (int16_t)in.imm(2);
			op.reads=flg_condition[(o2>>1)&7];
			branch(rel);
		} else if (o2>=0x90 && o2<=0x9f) {
			rm(); op.reads=flg_condition[(o2>>1)&7];
		} else if (o2>=0x40 && o2<=0x4f) {
			rm(); op.reads=flg_condition[(o2>>1)&7];
		} else if (o2==0xb6 || o2==0xb7 || o2==0xbe || o2==0xbf) {
			rm(); op.reads=0;
		} else if (o2==0xa4 || o2==0xac) {
			rm();
			const uint8_t count=in.b();
			op.reads=0;
			if (count&0x1f) op.kills=FLG_ALL;
		} else if (o2==0xa5 || o2==0xad) {
			rm(); op.reads=0;   // a zero CL leaves the flags alone
		} else if (o2==0xaf || o2==0xa3 || o2==0xab || o2==0xb3 || o2==0xbb ||
		           o2==0xbc || o2==0xbd || o2==0xb0 || o2==0xb1 || o2==0xc0 || o2==0xc1) {
			rm();
		} else if (o2==0xba) {
			rm(); in.skip(1);
		} else if (o2>=0xc8 && o2<=0xcf) {
			op.reads=0;
		} else if (o2==0xa0 || o2==0xa1 || o2==0xa8 || o2==0xa9 || o2==0xa2 || o2==0x31) {
			op.reads=0;
		} else return false;
	} else if (opc>=0x40 && opc<=0x4f) {
		op.reads=0; op.kills=FLG_ALL & ~FLG_CF;       // inc, dec
	} else if ((opc>=0x50 && opc<=0x61) || (opc>=0x90 && opc<=0x99) || opc==0x9b ||
	           (opc>=0x06 && opc<=0x07) || opc==0x0e || (opc>=0x16 && opc<=0x17) || (opc>=0x1e && opc<=0x1f) ||
	           (opc>=0xa4 && opc<=0xa5) || (opc>=0xaa && opc<=0xad) || opc==0xc9 || opc==0xd7 ||
	           (opc>=0xec && opc<=0xef) || (opc>=0x6c && opc<=0x6f) || (opc>=0xfa && opc<=0xfd)) {
		op.reads=0;
	} else if (opc==0x68) {
		in.skip(osz); op.reads=0;
	} else if (opc==0x6a) {
		in.skip(1); op.reads=0;
	} else if (opc==0x69) {
		rm(); in.skip(osz);
	} else if (opc==0x6b) {
		rm(); in.skip(1);
	} else if (opc>=0x70 && opc<=0x7f) {
		const int32_t rel=(int8_t)in.b();
		op.reads=flg_condition[(opc>>1)&7];
		branch(rel);
	} else if (opc>=0x80 && opc<=0x83) {
		rm();
		in.skip(opc==0x81 ? osz : 1);
		const Bitu alu=(modrm>>3)&7;
		op.kills=FLG_ALL;
		op.reads=(alu==2 || alu==3) ? FLG_CF : 0;
	} else if (opc==0x84 || opc==0x85) {
		rm(); op.reads=0; op.kills=FLG_ALL;
	} else if ((opc>=0x86 && opc<=0x8e) || opc==0x8f) {
		rm(); op.reads=0;
	} else if (opc>=0xa0 && opc<=0xa3) {
		in.skip(big_addr ? 4 : 2); op.reads=0;
	} else if (opc==0xa6 || opc==0xa7 || opc==0xae || opc==0xaf) {
		op.reads=0; if (!rep) op.kills=FLG_ALL;     // a rep with ECX 0 leaves them
	} else if (opc==0xa8) {
		in.skip(1); op.reads=0; op.kills=FLG_ALL;
	} else if (opc==0xa9) {
		in.skip(osz); op.reads=0; op.kills=FLG_ALL;
	} else if (opc>=0xb0 && opc<=0xb7) {
		in.skip(1); op.reads=0;
	} else if (opc>=0xb8 && opc<=0xbf) {
		in.skip(osz); op.reads=0;
	} else if (opc==0xc0 || opc==0xc1 || opc==0xd0 || opc==0xd1 || opc==0xd2 || opc==0xd3) {
		rm();
		const Bitu which=(modrm>>3)&7;
		Bitu count=1;
		if (opc<=0xc1) count=in.b()&0x1f;
		else if (opc>=0xd2) count=0;                 // CL may be zero
		if (which>=4) {                              // shl shr sal sar
			op.reads=0;
			if (count) op.kills=FLG_ALL;
		}
	} else if (opc==0xc4 || opc==0xc5) {
		rm(); op.reads=0;
	} else if (opc==0xc6) {
		rm(); in.skip(1); op.reads=0;
	} else if (opc==0xc7) {
		rm(); in.skip(osz); op.reads=0;
	} else if (opc==0xc8) {
		in.skip(3); op.reads=0;
	} else if (opc>=0xd8 && opc<=0xdf) {
		rm();
		// reserved memory forms, which the translator decodes without their displacement
		const Bitu which=(modrm>>3)&7;
		if (modrm<0xc0 && ((which==1 && opc!=0xd8 && opc!=0xda && opc!=0xdc && opc!=0xde) ||
		                   (opc==0xdb && (which==4 || which==6)) || (opc==0xdd && which==5))) return false;
		// fcmov and fcomi read or set EFLAGS; the rest leave them
		const bool flags=(modrm>=0xc0) && (opc==0xda || opc==0xdb || opc==0xdf);
		op.reads=flags ? FLG_ALL : 0;
	} else if (opc==0xe0 || opc==0xe1 || opc==0xe2 || opc==0xe3) {
		const int32_t rel=(int8_t)in.b();
		op.reads=opc<=0xe1 ? FLG_ZF : 0;
		branch(rel);
	} else if (opc==0xe8 || opc==0xe9) {
		const int32_t rel=big_op ? (int32_t)in.imm(4) : (int16_t)in.imm(2);
		op.reads=0;
		op.falls_through=false;
		branch(rel);
	} else if (opc==0xeb) {
		const int32_t rel=(int8_t)in.b();
		op.reads=0;
		op.falls_through=false;
		branch(rel);
	} else if (opc==0xe4 || opc==0xe5 || opc==0xe6 || opc==0xe7) {
		in.skip(1); op.reads=0;
	} else if (opc==0xf6 || opc==0xf7) {
		rm();
		const Bitu which=(modrm>>3)&7;
		if (which==1) return false;   // the TEST alias, which the translator decodes without its immediate
		if (which==0) { in.skip(opc==0xf6 ? 1 : osz); op.reads=0; op.kills=FLG_ALL; }
		else if (which==2) op.reads=0;
		else if (which==3) { op.reads=0; op.kills=FLG_ALL; }
	} else if (opc==0xfe || opc==0xff) {
		rm();
		const Bitu which=(modrm>>3)&7;
		if (which<=1) { op.reads=0; op.kills=FLG_ALL & ~FLG_CF; }
		else if (which==6 && opc==0xff) op.reads=0;
		else return false;
	} else return false;
	if (!in.ok) return false;
	op.len=(uint8_t)(in.pos-start);
	return true;
}

static Bitu flags_scan_find(Bitu off) {
	for (Bitu i=0;i<flags_scan.count;i++) if (flags_scan.op[i].off==off) return i;
	return FLAGS_SCAN_MAX;
}

// Scans from lin_start, at EIP ip, in a code page whose invalidation map is invmap.
static void flags_scan_run(PhysPt lin_start,uint32_t ip,const uint8_t* invmap,bool big) {
	flags_scan_clear(lin_start&4095);
	FlagsScanBytes in(lin_start & ~(PhysPt)4095,invmap,lin_start&4095);
	while (flags_scan.count<FLAGS_SCAN_MAX) {
		FlagsScanOp &op=flags_scan.op[flags_scan.count];
		if (!flags_scan_decode(in,big,ip,op)) break;
		flags_scan.count++;
		ip+=op.len;
		if (!op.falls_through || (!big && ip>0xffff)) break;
	}
	if (flags_scan.count) flags_scan.end=flags_scan.op[flags_scan.count-1].off+flags_scan.op[flags_scan.count-1].len;
	// live_out from successors, iterated for loops within the scan
	for (Bitu i=0;i<flags_scan.count;i++) flags_scan.op[i].live_out=0;
	const auto live_in=[](Bitu off) -> uint8_t {
		const Bitu i=flags_scan_find(off);
		if (i==FLAGS_SCAN_MAX) return FLG_ALL;
		const FlagsScanOp &s=flags_scan.op[i];
		return (uint8_t)(s.reads | (s.live_out & ~s.kills));
	};
	for (bool changed=true;changed;) {
		changed=false;
		for (Bitu i=flags_scan.count;i-->0;) {
			FlagsScanOp &op=flags_scan.op[i];
			uint8_t out=0;
			if (op.falls_through) out|=live_in(op.off+op.len);
			if (op.target>=0) out|=live_in((Bitu)op.target);
			else if (op.target==-2) out=FLG_ALL;
			if (out!=op.live_out) { op.live_out=out; changed=true; }
		}
	}
}

// Counts a mismatch when the translator's next instruction does not start at
// page offset off, where the scan put it.
static void flags_scan_check(Bitu off) {
	if (off!=flags_scan.expect && flags_scan.expect<flags_scan.end) flags_scan.mismatches++;
	flags_scan.expect=4096;
}

// The flags code after the instruction at page offset off may read.
static uint8_t flags_live_after(Bitu off) {
	flags_scan_check(off);
	for (Bitu i=flags_scan.next;i<flags_scan.count;i++) {
		const FlagsScanOp &op=flags_scan.op[i];
		if (op.off==off) {
			flags_scan.next=i;
			flags_scan.expect=op.off+op.len;
			return op.live_out;
		}
	}
	return FLG_ALL;
}
