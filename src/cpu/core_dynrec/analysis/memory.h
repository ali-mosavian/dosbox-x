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

#include "../region_ir.h"

#include <algorithm>

// Zero displacement limits disable grouping. A target without persistent
// mapping registers can leave reuse off and use checked accesses throughout.
struct RegionMemoryLimits {
	bool reuse;
	int16_t min_offset,max_offset;
	unsigned streams;
};

// Specialize one segment per ir. Its base is checked before any guest
// effects. Only the linear address is constant, never the TLB contents.
static inline int16_t region_fold_segment(DynRegion &ir,const uint32_t *segments) {
	if (!segments || !ir.accesses) return REGION_NONE;
	unsigned uses[REGION_STACK_MASK]={};
	unsigned best=0;
	int16_t seg=REGION_NONE;
	for (Bitu i=0;i<ir.nodes;i++) {
		const RegionNode &n=ir.node[i];
		if (!n.is_memory() || n.size==1) continue;
		const RegionNode &addr=ir.node[n.a];
		if (addr.kind!=RK_LEA || addr.b!=REGION_NONE || addr.a==REGION_NONE) continue;
		const RegionNode &base=ir.node[addr.a];
		if (base.kind!=RK_SEGBASE || base.g>=REGION_STACK_MASK) continue;
		if ((segments[base.g]+addr.imm) & (n.size-1)) continue;
		if (++uses[base.g]>best) {
			best=uses[base.g];
			seg=base.g;
		}
	}
	if (seg==REGION_NONE) return seg;
	for (Bitu i=0;i<ir.nodes;i++) {
		RegionNode &n=ir.node[i];
		if (n.kind!=RK_LEA || n.b!=REGION_NONE || n.a==REGION_NONE) continue;
		const RegionNode &base=ir.node[n.a];
		if (base.kind!=RK_SEGBASE || base.g!=seg) continue;
		n.imm+=segments[seg];
		n.a=REGION_NONE;
	}
	return seg;
}

static inline bool region_absolute(const RegionNode &addr) {
	return addr.kind==RK_LEA && addr.a==REGION_NONE && addr.b==REGION_NONE;
}

// One host pointer covers accesses with the same base and alignment.
struct RegionRange {
	int16_t first=REGION_NONE;
	int16_t low=0,high=0;
	int count=0;

	bool match(const DynRegion &ir,const RegionNode &n,const RegionMemoryLimits &limits,int32_t &delta) const {
		const RegionNode &start=ir.node[first];
		const RegionNode &base=ir.node[start.a], &addr=ir.node[n.a];
		delta=(int32_t)(addr.imm-base.imm);
		return addr.kind==RK_LEA && addr.a==base.a && addr.b==base.b && addr.scale==base.scale &&
		       n.size==start.size && delta>=limits.min_offset && delta<=limits.max_offset && !(delta & (n.size-1));
	}

	bool within_page(const DynRegion &ir) const {
		const auto &access=ir.node[first];
		const auto &addr=ir.node[access.a];
		const int offset=addr.imm&4095;
		return region_absolute(addr) && offset+low>=0 && offset+high+access.size<=4096;
	}
};

struct RegionMappings {
	RegionRange range[2];
	int16_t repeat=REGION_NONE;	// range to check again at the top of the loop
	int16_t offset[REGION_MAX_NODES]={};
	int16_t first=REGION_NONE;	// loop's first access
	int16_t fixed[2]={REGION_NONE,REGION_NONE};
	bool reuse[REGION_MAX_NODES]={};
	uint8_t invalidate=0;	// bit 0 for reads, bit 1 for writes

	bool shared(Bitu i,bool write) const {
		// An unrelated access must leave a loop or range mapping intact.
		return reuse[i] || (range[write].first==REGION_NONE && fixed[write]==REGION_NONE &&
		                    (invalidate & (1u<<write)));
	}

	bool loop() const { return first!=REGION_NONE || repeat!=REGION_NONE; }
};

// Fold a small positive displacement into the signed offsets of the
// accesses. Guard from the unadjusted base, so a group beyond the end of
// its page still runs through the individual checked accesses.
static inline void region_fold_range_base(DynRegion &ir,RegionMappings &m,bool write,int16_t max_offset) {
	auto &r=m.range[write];
	const int16_t base=ir.node[r.first].a;
	auto &addr=ir.node[base];
	if (max_offset<=0 || !addr.imm || addr.imm>(uint32_t)max_offset || region_absolute(addr)) return;
	const int16_t bias=(int16_t)addr.imm;
	if (bias+r.low<0 || bias+r.high>max_offset || bias+r.high+ir.node[r.first].size>4096) return;
	const RegionKind kind=write ? RK_STORE : RK_LOAD;
	// CSE may have shared the address with other operations.
	for (Bitu i=base+1;i<ir.nodes;i++) {
		const auto &n=ir.node[i];
		if (n.b==base || n.c==base || (n.a==base && (n.kind!=kind || !m.reuse[i]))) return;
	}
	addr.imm=0;
	r.low=0;
	r.high+=bias;
	for (Bitu i=r.first;i<ir.nodes;i++)
		if (ir.node[i].kind==kind && m.reuse[i]) m.offset[i]+=bias;
}

// Limit the number of candidates independently of region length. Rewrite
// addresses before liveness so unused LEAs disappear.
static inline void region_plan_ranges(DynRegion &ir,RegionMappings &m,const RegionMemoryLimits &limits) {
	if (ir.accesses<2 || limits.min_offset==limits.max_offset) return;
	RegionRange candidates[2][8];
	for (int16_t i=0;i<(int16_t)ir.nodes;i++) {
		const RegionNode &n=ir.node[i];
		if (n.kind==RK_X87 && n.op==RX_FLUSH) break;
		if (!n.is_memory() || ir.node[n.a].kind!=RK_LEA) continue;
		for (auto &r:candidates[n.kind==RK_STORE]) {
			int32_t delta=0;
			if (r.first==REGION_NONE) r.first=i;
			else if (!r.match(ir,n,limits,delta)) continue;
			r.low=std::min(r.low,(int16_t)delta);
			r.high=std::max(r.high,(int16_t)delta);
			r.count++;
			break;
		}
	}
	for (unsigned j=0;j<2;j++) {
		for (const auto &r:candidates[j]) {
			if (r.low==r.high || r.count<=m.range[j].count) continue;
			// A single translation can cover at most one guest page.
			if (r.high-r.low+ir.node[r.first].size>4096) continue;
			// A word or dword pair already saves two alignment checks.
			if (ir.node[r.first].size==1 && r.count<4 && !r.within_page(ir)) continue;
			m.range[j]=r;
		}
		const auto &r=m.range[j];
		if (r.first==REGION_NONE) continue;
		m.invalidate|=1u<<j;
		for (Bitu i=r.first;i<ir.nodes;i++) {
			RegionNode &n=ir.node[i];
			int32_t delta;
			if (n.kind==RK_X87 && n.op==RX_FLUSH) break;
			if (n.kind!=(j ? RK_STORE : RK_LOAD) || !r.match(ir,n,limits,delta)) continue;
			if (delta<r.low || delta>r.high) continue;
			m.reuse[i]=true;
			m.offset[i]=(int16_t)delta;
			n.a=ir.node[r.first].a;
		}
		region_fold_range_base(ir,m,j!=0,limits.max_offset);
	}
}

static inline bool region_same_access(const DynRegion &ir,const RegionNode &n,int16_t prev) {
	if (prev==REGION_NONE) return false;
	const auto &p=ir.node[prev];
	if (n.a==p.a && n.size==p.size) return true;
	const auto &a=ir.node[n.a], &b=ir.node[p.a];
	return region_absolute(a) && region_absolute(b) && (a.imm>>12)==(b.imm>>12) &&
	       !(a.imm & (n.size-1)) && !(b.imm & (p.size-1));
}

// A loop mapping owns its register throughout the body. Elsewhere reuse
// the previous access of the same kind until an x87 stack writeback.
static inline void region_plan_mappings(const DynRegion &ir,RegionMappings &m) {
	if (ir.accesses<2 && m.first==REGION_NONE) return;
	int16_t prev[2]={REGION_NONE,REGION_NONE};
	for (Bitu i=0;i<ir.nodes;i++) {
		const RegionNode &n=ir.node[i];
		if (n.kind==RK_X87 && n.op==RX_FLUSH) prev[0]=prev[1]=REGION_NONE;
		if (!n.is_memory()) continue;
		const bool write=n.kind==RK_STORE;
		if (m.range[write].first!=REGION_NONE) continue;
		if (m.fixed[write]!=REGION_NONE) m.reuse[i]=region_same_access(ir,n,m.fixed[write]);
		else {
			m.reuse[i]=region_same_access(ir,n,prev[write]);
			prev[write]=(int16_t)i;
		}
		if (m.reuse[i]) m.invalidate|=1u<<write;
	}
}
