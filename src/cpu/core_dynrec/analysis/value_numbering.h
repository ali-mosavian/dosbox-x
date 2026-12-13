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

// A digital search tree per bucket. Each collision consumes one more
// key bit, so even a single bucket needs at most 128 steps per lookup.
// Links are node indices plus one, zero for an empty subtree.
struct RegionValues {
	struct Entry {
		uint64_t lo,hi;
		int16_t child[2];
	} entries[REGION_MAX_NODES];
	int16_t root[64]={};

	int16_t intern(int16_t i,const RegionNode &n) {
		const uint64_t lo=(uint16_t)n.a | ((uint64_t)(uint16_t)n.b<<16) | ((uint64_t)n.imm<<32);
		const uint64_t hi=n.kind | ((uint64_t)n.op<<8) | ((uint64_t)n.size<<16) |
		                  ((uint64_t)n.g<<24) | ((uint64_t)n.scale<<32) | ((uint64_t)(uint16_t)n.c<<40);
		int16_t *link=&root[((lo^hi)*0x9e3779b97f4a7c15ULL)>>58];
		for (unsigned bit=0;*link;bit++) {
			Entry &e=entries[*link-1];
			if (e.lo==lo && e.hi==hi) return *link-1;
			link=&e.child[((bit<64 ? lo : hi)>>(bit&63))&1];
		}
		entries[i]={lo,hi,{0,0}};
		*link=i+1;
		return i;
	}
};

// Merges each segment base, and each guest register read no write separates,
// into its first instance; with values, each pure computation as well.
static inline void region_cse(DynRegion &ir,bool values) {
	int16_t seg[REGION_VARS], guest[8];
	RegionValues pure;
	for (Bitu i=0;i<REGION_VARS;i++) seg[i]=REGION_NONE;
	for (Bitu i=0;i<8;i++) guest[i]=REGION_NONE;
	int16_t map[REGION_MAX_NODES];
	for (Bitu i=0;i<ir.nodes;i++) {
		RegionNode &n=ir.node[i];
		map[i]=(int16_t)i;
		const auto remap=[&](int16_t &x) { if (x!=REGION_NONE) x=map[x]; };
		remap(n.a); remap(n.b); remap(n.c); remap(n.oldcf);
		// The segment was selected before any exchange of base and index.
		if (n.kind==RK_LEA && !n.scale && n.b!=REGION_NONE && n.a>n.b)
			std::swap(n.a,n.b);
		if (n.kind==RK_SEGBASE) {
			if (seg[n.g]!=REGION_NONE) map[i]=seg[n.g];
			else seg[n.g]=(int16_t)i;
		} else if (n.kind==RK_GUEST) {
			if (guest[n.g]!=REGION_NONE) map[i]=guest[n.g];
			else guest[n.g]=(int16_t)i;
		} else if (n.kind==RK_PUT) guest[n.g]=REGION_NONE;
		else if (values && region_is_pure(n.kind)) map[i]=pure.intern((int16_t)i,n);
	}
}
