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

#include "liveness.h"

#include <algorithm>

// A later consumer (including a fault stub) may still use the value
// in its guest register up to that register's next write.
template <typename Reg>
static void region_coalesce(const DynRegion &ir,const RegionLiveness &life,
                            const Reg (&pinned)[8],Reg unassigned,Reg *home) {
	std::fill_n(home,ir.nodes,unassigned);
	int16_t next_write[8],next_put[REGION_MAX_NODES];
	std::fill_n(next_write,8,(int16_t)ir.nodes);
	for (Bitu i=ir.nodes;i-->0;) {
		const RegionNode &n=ir.node[i];
		if (n.kind!=RK_PUT) continue;
		next_put[i]=next_write[n.g];
		next_write[n.g]=(int16_t)i;
	}

	int16_t available[8]={};
	int16_t fault=REGION_NONE;
	int8_t writes[REGION_MAX_NODES];
	for (int16_t i=0;i<(int16_t)ir.nodes;i++) {
		const RegionNode &n=ir.node[i];
		writes[i]=-1;
		if (n.kind==RK_GUEST && life.live[i])
			available[n.g]=std::max(available[n.g],i);
		if (n.is_memory()) fault=i;
		if (n.kind!=RK_PUT) continue;

		// Moving a write past a fault would expose the wrong register
		// on restart. A fault at the defining load itself is safe.
		const int16_t v=n.a;
		const RegionKind kind=ir.node[v].kind;
		int16_t at=i;
		if (n.size==4 && kind!=RK_CONST && kind!=RK_GUEST && kind!=RK_SEGBASE &&
		    home[v]==unassigned && life.last_use[v]<next_put[i] &&
		    available[n.g]<=v && fault<=v) {
			home[v]=pinned[n.g];
			at=v;
			available[n.g]=life.last_use[v];
		} else {
			available[n.g]=i;
		}
		writes[at]=(int8_t)n.g;
	}

	// Reads can stay pinned unless the next write precedes their final use.
	std::fill_n(next_write,8,(int16_t)ir.nodes);
	for (Bitu i=ir.nodes;i-->0;) {
		const RegionNode &n=ir.node[i];
		if (writes[i]>=0) next_write[writes[i]]=(int16_t)i;
		if (n.kind==RK_GUEST && life.live[i] && next_write[n.g]>=life.last_use[i])
			home[i]=pinned[n.g];
	}
}
