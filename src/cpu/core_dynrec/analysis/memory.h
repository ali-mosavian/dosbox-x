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
	int16_t min_offset, max_offset;
	unsigned streams;
};

// Specialize one segment per region. Its base is checked before any guest
// effects. Only the linear address is constant, never the TLB contents.
static inline int16_t region_fold_segment(DynRegion &ir, const uint32_t *const segments)
{
	if (!segments || !ir.accesses)
		return REGION_NONE;
	unsigned uses[REGION_STACK_MASK] = {};
	unsigned most_uses = 0;
	int16_t segment = REGION_NONE;
	for (Bitu i = 0; i < ir.nodes; i++) {
		const RegionNode &node = ir.node[i];
		if (!node.is_memory() || node.size == 1)
			continue;
		const RegionNode &addr = ir.node[node.a];
		if (addr.kind != RK_LEA || addr.b != REGION_NONE || addr.a == REGION_NONE)
			continue;
		const RegionNode &base = ir.node[addr.a];
		if (base.kind != RK_SEGBASE || base.g >= REGION_STACK_MASK)
			continue;
		if ((segments[base.g] + addr.imm) & (node.size - 1))
			continue;
		if (++uses[base.g] > most_uses) {
			most_uses = uses[base.g];
			segment = base.g;
		}
	}

	if (segment == REGION_NONE)
		return segment;

	for (Bitu i = 0; i < ir.nodes; i++) {
		RegionNode &node = ir.node[i];
		if (node.kind != RK_LEA || node.b != REGION_NONE || node.a == REGION_NONE)
			continue;
		const RegionNode &base = ir.node[node.a];
		if (base.kind != RK_SEGBASE || base.g != segment)
			continue;
		node.imm += segments[segment];
		node.a = REGION_NONE;
	}
	return segment;
}

static inline bool region_absolute(const RegionNode &addr)
{
	return addr.kind == RK_LEA && addr.a == REGION_NONE && addr.b == REGION_NONE;
}

// One host pointer covers accesses with the same base and alignment.
struct RegionRange {
	int16_t first = REGION_NONE;
	int16_t low = 0, high = 0;
	int count = 0;

	bool match(const DynRegion &ir, const RegionNode &node, const RegionMemoryLimits &limits,
	           int32_t &delta) const
	{
		const RegionNode &start = ir.node[first];
		const auto &base = ir.node[start.a];
		const auto &addr = ir.node[node.a];
		delta = (int32_t) (addr.imm - base.imm);
		return addr.kind == RK_LEA && addr.a == base.a && addr.b == base.b &&
		       addr.scale == base.scale && node.size == start.size && delta >= limits.min_offset &&
		       delta <= limits.max_offset && !(delta & (node.size - 1));
	}

	bool within_page(const DynRegion &ir) const
	{
		const auto &access = ir.node[first];
		const auto &addr = ir.node[access.a];
		const int offset = addr.imm & 4095;
		return region_absolute(addr) && offset + low >= 0 && offset + high + access.size <= 4096;
	}
};

struct RegionMappings {
	static constexpr unsigned access_kinds = 2; // Loads and stores have separate permissions.

	RegionRange range[access_kinds];
	int16_t repeat = REGION_NONE; // range to check again at the top of the loop
	int16_t offset[REGION_MAX_NODES] = {};
	int16_t first = REGION_NONE; // loop's first access
	int16_t fixed[access_kinds] = {REGION_NONE, REGION_NONE};
	bool reuse[REGION_MAX_NODES] = {};
	uint8_t invalidate = 0; // bit 0 for reads, bit 1 for writes

	bool grouped(const Bitu i, const bool write) const
	{
		return range[write].first != REGION_NONE && reuse[i];
	}

	bool shared(const Bitu i, const bool write) const
	{
		// An unrelated access must leave a loop or range mapping intact.
		return reuse[i] || (range[write].first == REGION_NONE && fixed[write] == REGION_NONE &&
		                    (invalidate & (1u << write)));
	}

	bool loop() const { return first != REGION_NONE || repeat != REGION_NONE; }
};

// Fold a small positive displacement into the signed offsets of the
// accesses. Guard from the unadjusted base, so a group beyond the end of
// its page still runs through the individual checked accesses.
static inline void region_fold_range_base(DynRegion &ir, RegionMappings &mappings, const bool write,
                                          const int16_t max_offset)
{
	auto &range = mappings.range[write];
	const int16_t base = ir.node[range.first].a;
	auto &addr = ir.node[base];
	if (max_offset <= 0 || !addr.imm || addr.imm > (uint32_t) max_offset || region_absolute(addr))
		return;
	const int16_t bias = (int16_t) addr.imm;
	if (bias + range.low < 0 || bias + range.high > max_offset ||
	    bias + range.high + ir.node[range.first].size > 4096)
		return;
	const RegionKind kind = write ? RK_STORE : RK_LOAD;
	// CSE may have shared the address with other operations.
	for (Bitu i = base + 1; i < ir.nodes; i++) {
		const auto &node = ir.node[i];
		if (node.b == base || node.c == base ||
		    (node.a == base && (node.kind != kind || !mappings.reuse[i])))
			return;
	}

	addr.imm = 0;
	range.low = 0;
	range.high += bias;
	for (Bitu i = range.first; i < ir.nodes; i++)
		if (ir.node[i].kind == kind && mappings.reuse[i])
			mappings.offset[i] += bias;
}

static inline void region_apply_range(DynRegion &ir, RegionMappings &mappings, const bool write,
                                      const RegionMemoryLimits &limits)
{
	const auto &range = mappings.range[write];
	if (range.first == REGION_NONE)
		return;
	mappings.invalidate |= 1u << write;
	for (Bitu i = range.first; i < ir.nodes; i++) {
		RegionNode &node = ir.node[i];
		int32_t delta;
		if (node.kind == RK_X87 && node.op == RX_FLUSH)
			break;
		if (node.kind != (write ? RK_STORE : RK_LOAD) || !range.match(ir, node, limits, delta))
			continue;
		if (delta < range.low || delta > range.high)
			continue;
		mappings.reuse[i] = true;
		mappings.offset[i] = (int16_t) delta;
		node.a = ir.node[range.first].a;
	}
	region_fold_range_base(ir, mappings, write, limits.max_offset);
}

// Limit the number of candidates independently of region length. Rewrite
// addresses before liveness so unused LEAs disappear.
static inline void region_plan_ranges(DynRegion &ir, RegionMappings &mappings,
                                      const RegionMemoryLimits &limits)
{
	if (ir.accesses < 2 || limits.min_offset == limits.max_offset)
		return;
	RegionRange candidates[RegionMappings::access_kinds][8];
	for (int16_t i = 0; i < (int16_t) ir.nodes; i++) {
		const RegionNode &node = ir.node[i];
		if (node.kind == RK_X87 && node.op == RX_FLUSH)
			break;
		if (!node.is_memory() || ir.node[node.a].kind != RK_LEA)
			continue;
		for (auto &range : candidates[node.kind == RK_STORE]) {
			int32_t delta = 0;
			if (range.first == REGION_NONE)
				range.first = i;
			else if (!range.match(ir, node, limits, delta))
				continue;
			range.low = std::min(range.low, (int16_t) delta);
			range.high = std::max(range.high, (int16_t) delta);
			range.count++;
			break;
		}
	}

	for (unsigned slot = 0; slot < RegionMappings::access_kinds; slot++) {
		for (const auto &range : candidates[slot]) {
			if (range.low == range.high || range.count <= mappings.range[slot].count)
				continue;
			// A single translation can cover at most one guest page.
			if (range.high - range.low + ir.node[range.first].size > 4096)
				continue;
			// A word or dword pair already saves two alignment checks.
			if (ir.node[range.first].size == 1 && range.count < 4 && !range.within_page(ir))
				continue;
			mappings.range[slot] = range;
		}
		region_apply_range(ir, mappings, slot != 0, limits);
	}
}

static inline bool region_same_access(const DynRegion &ir, const RegionNode &node,
                                      const int16_t previous_access)
{
	if (previous_access == REGION_NONE)
		return false;
	const auto &previous = ir.node[previous_access];
	if (node.a == previous.a && node.size == previous.size)
		return true;
	const auto &a = ir.node[node.a];
	const auto &b = ir.node[previous.a];
	return region_absolute(a) && region_absolute(b) && (a.imm >> 12) == (b.imm >> 12) &&
	       !(a.imm & (node.size - 1)) && !(b.imm & (previous.size - 1));
}

// A loop mapping owns its register throughout the body. Elsewhere reuse
// the previous access of the same kind until an x87 stack writeback.
static inline void region_plan_mappings(const DynRegion &ir, RegionMappings &mappings)
{
	if (ir.accesses < 2 && mappings.first == REGION_NONE)
		return;
	int16_t previous_access[RegionMappings::access_kinds] = {REGION_NONE, REGION_NONE};
	for (Bitu i = 0; i < ir.nodes; i++) {
		const RegionNode &node = ir.node[i];
		if (node.kind == RK_X87 && node.op == RX_FLUSH)
			previous_access[0] = previous_access[1] = REGION_NONE;
		if (!node.is_memory())
			continue;
		const bool write = node.kind == RK_STORE;
		if (mappings.range[write].first != REGION_NONE)
			continue;
		if (mappings.fixed[write] != REGION_NONE)
			mappings.reuse[i] = region_same_access(ir, node, mappings.fixed[write]);
		else {
			mappings.reuse[i] = region_same_access(ir, node, previous_access[write]);
			previous_access[write] = (int16_t) i;
		}
		if (mappings.reuse[i])
			mappings.invalidate |= 1u << write;
	}
}
