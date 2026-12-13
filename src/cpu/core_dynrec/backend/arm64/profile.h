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

#ifdef DRC_REGION_PROFILE
#include <deque>

// Count entries, then weight the emitted fast path by its execution count.
// Keep records alive across cache invalidation for short profiling runs.
struct RegionProfile {
	uint64_t entries = 0;
	PhysPt start = 0;
	uint32_t guest = 0, tlb = 0;
	bool trace = false;
	uint32_t words[RK_NOP + 1] = {};
};

static RegionProfile &region_profile_start(const bool trace = false)
{
	struct Profiles {
		std::deque<RegionProfile> records;
		~Profiles()
		{
			uint64_t guest = 0, tlb = 0, hottest = 0, words[RK_NOP + 1] = {};
			uint64_t iterations = 0, trace_guest = 0, trace_host = 0;
			PhysPt start = 0;
			for (const auto &r : records) {
				guest += r.entries * r.guest;
				tlb += r.entries * r.tlb;
				uint64_t cost = 0;
				for (int k = 0; k <= RK_NOP; k++) {
					words[k] += r.entries * r.words[k];
					cost += r.entries * r.words[k];
				}
				if (r.trace) {
					if (r.guest)
						iterations += r.entries;
					trace_guest += r.entries * r.guest;
					trace_host += cost;
				}
				if (cost > hottest) {
					hottest = cost;
					start = r.start;
				}
			}
			static const char *const names[] = {"const",  "code",  "guest", "segbase", "alu",
			                                    "alui",   "shift", "extr",  "lea",     "ext",
			                                    "load",   "store", "put",   "setvar",  "flags",
			                                    "branch", "guard", "x87",   "nop"};
			static_assert(sizeof(names) / sizeof(*names) == RK_NOP + 1, "region profile labels");
			fprintf(stderr,
			        "Call traces %llu iterations, %llu guest instructions, %llu fast-path "
			        "instructions\n",
			        (unsigned long long) iterations, (unsigned long long) trace_guest,
			        (unsigned long long) trace_host);
			fprintf(stderr, "Hottest region at %08x, %llu fast-path instructions\n",
			        (unsigned) start, (unsigned long long) hottest);
			fprintf(stderr, "TLB instructions within loads and stores %llu\n",
			        (unsigned long long) tlb);
			fprintf(stderr, "Region guest instructions %llu\n", (unsigned long long) guest);
			for (int k = 0; k <= RK_NOP; k++)
				fprintf(stderr, "Region %-8s %llu\n", names[k], (unsigned long long) words[k]);
		}
	};
	static Profiles profiles;
	profiles.records.emplace_back();
	auto &r = profiles.records.back();
	r.trace = trace;
	r.start = trace ? decode.op_start : region.insn[0].op_start;
	gen_mov_qword_to_reg_imm(temp1, (uint64_t) &r.entries);
	cache_addd(LDR64_IMM(temp2, temp1, 0));
	cache_addd(0x91000400 + temp2 + (temp2 << 5)); // add x11, x11, #1
	cache_addd(STR64_IMM(temp2, temp1, 0));
	return r;
}
#endif
