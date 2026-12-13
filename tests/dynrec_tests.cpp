/*
 *  Copyright (C) 2026  The DOSBox-X Team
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

/* Real mode programs run through the recompiling core. */

#include "config.h"

#if C_DYNREC

#include <cmath>
#include <cstring>
#include <random>
#include <vector>

#include <gtest/gtest.h>

#include "cpu.h"
#include "fpu.h"
#include "inout.h"
#include "mem.h"
#include "paging.h"
#include "regs.h"
#include "../src/cpu/core_dynrec/pipeline.h"

void CPU_Core_Dynrec_Cache_Init(bool enable_cache);
void CPU_Core_Dynrec_Cache_Reset(void);
Bitu CPU_Core_Dynrec_RegionBytesAt(PhysPt lin);
Bitu CPU_Core_Dynrec_BranchWordsAt(PhysPt lin, uint32_t *words, Bitu capacity);
const uint32_t *CPU_Core_Dynrec_LinkedWordsAt(PhysPt lin, Bitu &count);
extern bool use_dynamic_core_with_paging;

void VGAMEM_USEC_write_delay();
extern int vga_memio_delay_ns;

namespace
{

static DynRegion IndexedReads(const uint32_t displacement)
{
    DynRegion body = {};
    body.insns = 1;
    body.accesses = 2;
    body.self = true;
    const auto base = body.add(RK_GUEST);
    const auto first = body.add(RK_LEA, base);
    body.add(RK_LOAD, first);
    ++body.insns;
    const auto second = body.add(RK_LEA, base, REGION_NONE, displacement);
    body.add(RK_LOAD, second);
    return body;
}

TEST(RegionAnalysis, IdenticalLogicInputsKeptRedundantOperations)
{
    for (const auto op : {RA_AND, RA_OR, RA_XOR}) {
        DynRegion body = {};
        body.insns = 1;
        const auto left = body.add(RK_GUEST);
        const auto right = body.add(RK_GUEST);
        const auto result = body.add(RK_ALU, left, right);
        body.node[result].op = op;
        const auto flags = body.add(RK_FLAGS);
        body.node[flags].c = result;

        region_cse(body, true);
        EXPECT_EQ(body.node[flags].c, op == RA_XOR ? result : left);
    }
}

TEST(RegionAnalysis, ReusedPlanRetainedStalePageMappings)
{
    RegionPlanner planner;
    RegionPlan plan;
    const auto accept = [](const DynRegion &, const RegionPlan &) { return true; };
    auto body = IndexedReads(16);
    ASSERT_TRUE(planner.build(body, plan, {true, -32, 31, 1}, nullptr, accept));
    ASSERT_EQ(body.node[2].a, body.node[4].a);
    ASSERT_EQ(16, plan.mappings.offset[4]);
    ASSERT_EQ(1u, plan.streams.count);

    body = IndexedReads(16);
    ASSERT_TRUE(planner.build(body, plan, {}, nullptr, accept));
    EXPECT_NE(body.node[2].a, body.node[4].a);
    EXPECT_TRUE(plan.life.live[3]);
    EXPECT_FALSE(plan.mappings.shared(4, false));
    EXPECT_FALSE(plan.mappings.loop());
    EXPECT_EQ(REGION_NONE, plan.streams.slot(2));
}

TEST(RegionAnalysis, WideDisplacementsGroupedReadsOnDifferentPages)
{
    RegionPlanner planner;
    RegionPlan plan;
    auto body = IndexedReads(4096);
    const auto accept = [](const DynRegion &, const RegionPlan &) { return true; };
    ASSERT_TRUE(planner.build(body, plan, {true, -8192, 8191, 0}, nullptr, accept));
    EXPECT_NE(body.node[2].a, body.node[4].a);
    EXPECT_TRUE(plan.life.live[3]);
}

TEST(RegionAnalysis, RegisterPressureRestoresIndependentCheckedAddresses)
{
    RegionPlanner planner;
    RegionPlan plan;
    auto body = IndexedReads(256);
    bool grouped = false;
    const auto separate = [&](const DynRegion &ir, const RegionPlan &) {
        if (ir.node[2].a != ir.node[4].a)
            return true;
        grouped = true;
        return false;
    };
    ASSERT_TRUE(planner.build(body, plan, {true, -512, 511, 2}, nullptr, separate));
    EXPECT_TRUE(grouped);
    EXPECT_TRUE(plan.life.live[3]);
    EXPECT_EQ(256u, body.node[body.node[4].a].imm);
    EXPECT_FALSE(plan.mappings.shared(4, false));
    EXPECT_EQ(0u, plan.streams.count);
}

const uint16_t CODE_SEG = 0x9000;
const uint16_t CODE_OFF = 0x0100;
const uint16_t DATA_SEG = 0x8000;
const PhysPt DATA = DATA_SEG << 4;

class DynrecTest : public ::testing::Test {
protected:
    void SetUp() override
    {
        saved_regs = cpu_regs;
        saved_segs = Segs;
        saved_cycles = CPU_Cycles;
        saved_cr0 = cpu.cr0;
        saved_stack_mask = cpu.stack.mask;
        saved_stack_notmask = cpu.stack.notmask;
        for (unsigned i = 0; i < 256; i++) saved_ivt[i] = mem_readd(i * 4);
        CPU_Core_Dynrec_Cache_Init(true);
        // code pages count the stores to their code across tests: enough of
        // them hand it to the normal core
        CPU_Core_Dynrec_Cache_Reset();
    }

    void TearDown() override
    {
        cpu_regs = saved_regs;
        Segs = saved_segs;
        CPU_Cycles = saved_cycles;
        cpu.cr0 = saved_cr0;
        cpu.stack.mask = saved_stack_mask;
        cpu.stack.notmask = saved_stack_notmask;
        for (unsigned i = 0; i < 256; i++) mem_writed(i * 4, saved_ivt[i]);
    }

    /* Runs code at CODE_SEG:CODE_OFF, followed by a "jmp $", until it reaches a "jmp $". */
    void Run(std::vector<uint8_t> code, Bits (*core)(void) = CPU_Core_Dynrec_Run)
    {
        code.push_back(0xeb); // jmp $
        code.push_back(0xfe);
        const PhysPt base = (CODE_SEG << 4) + CODE_OFF;
        for (size_t i = 0; i < code.size(); i++) mem_writeb(base + i, code[i]);

        SegSet16(cs, CODE_SEG);
        SegSet16(ds, DATA_SEG);
        reg_eip = CODE_OFF;
        for (int i = 0; i < 1000 && !AtJumpToSelf(); i++) {
            CPU_Cycles = 10;
            core();
        }
        ASSERT_TRUE(AtJumpToSelf());
    }

    /* Offset of the "jmp $" Run puts after code. */
    static uint16_t End(const std::vector<uint8_t>& code)
    {
        return CODE_OFF + code.size();
    }

    /* Points an interrupt vector at a "jmp $" of its own. */
    static uint16_t TrapVector(uint8_t vector)
    {
        const uint16_t trap = 0x0080;
        mem_writew((CODE_SEG << 4) + trap, 0xfeeb);
        mem_writed(vector * 4, (uint32_t(CODE_SEG) << 16) | trap);
        return trap;
    }

    static bool AtJumpToSelf()
    {
        return mem_readw(SegValue(cs) * 16 + reg_eip) == 0xfeeb;
    }

    CPU_Regs saved_regs = {};
    Segments saved_segs = {};
    cpu_cycles_count_t saved_cycles = 0;
    Bitu saved_cr0 = 0;
    uint32_t saved_stack_mask = 0;
    uint32_t saved_stack_notmask = 0;
    uint32_t saved_ivt[256] = {};
};

TEST_F(DynrecTest, AlignedReadsAndWrites)
{
    mem_writed(DATA + 0x100, 0x12345678);
    mem_writeb(DATA + 0x50, 0x9a);

    Run({
        0x66, 0xa1, 0x00, 0x01,     // mov eax, [0x100]
        0x8a, 0x16, 0x50, 0x00,     // mov dl, [0x50]
        0x66, 0xa3, 0x00, 0x02,     // mov [0x200], eax
        0x88, 0x16, 0x04, 0x02,     // mov [0x204], dl
    });

    EXPECT_EQ(reg_eax, 0x12345678u);
    EXPECT_EQ(reg_dl, 0x9a);
    EXPECT_EQ(mem_readd(DATA + 0x200), 0x12345678u);
    EXPECT_EQ(mem_readb(DATA + 0x204), 0x9a);
}

/* Accesses across a page boundary read and write both pages. */
TEST_F(DynrecTest, AccessesAcrossPages)
{
    mem_writed(DATA + 0xffe, 0xa1b2c3d4);

    Run({
        0x66, 0x8b, 0x1e, 0xfe, 0x0f, // mov ebx, [0xffe]
        0x8b, 0x0e, 0xff, 0x0f,       // mov cx, [0xfff]
        0x66, 0x89, 0x1e, 0xfe, 0x1f, // mov [0x1ffe], ebx
    });

    EXPECT_EQ(reg_ebx, 0xa1b2c3d4u);
    EXPECT_EQ(reg_cx, 0xb2c3);
    EXPECT_EQ(mem_readd(DATA + 0x1ffe), 0xa1b2c3d4u);
}

/* A dword across the end of conventional memory takes its upper half through video memory's
   handler: read from the host memory after conventional memory, it was that memory's 0x7777. */
TEST_F(DynrecTest, ReadAcrossIntoAnotherHandler)
{
    const PhysPt end = 0xa0000;
    host_writew(GetMemBase() + end, 0x7777);
    const uint32_t expected = mem_readw(end - 2) | (uint32_t(mem_readw(end)) << 16);

    Run({
        0xb8, 0x00, 0x90,             // mov ax, 0x9000
        0x8e, 0xc0,                   // mov es, ax
        0x26, 0x66, 0x8b, 0x1e, 0xfe, 0xff, // mov ebx, [es:0xfffe]
    });

    EXPECT_EQ(reg_ebx, expected);
}

/* A store into the block being run changes the instruction after it: written straight to the
   page, the block ran its old code and AL stayed 0. */
TEST_F(DynrecTest, StoreIntoRunningCode)
{
    const uint16_t imm = CODE_OFF + 6 + 1;

    Run({
        0x2e, 0xc6, 0x06, uint8_t(imm), uint8_t(imm >> 8), 0x42, // mov byte [cs:imm], 0x42
        0xb0, 0x00,                                               // mov al, 0
    });

    EXPECT_EQ(reg_al, 0x42);
}

/* An x87 instruction with CR0.TS set raises #NM: it ran instead. */
TEST_F(DynrecTest, FpuTaskSwitchedRaisesNM)
{
    const uint16_t trap = TrapVector(7);
    cpu.cr0 |= CR0_TASKSWITCH;

    Run({
        0xd9, 0xe8, // fld1
    });

    EXPECT_EQ(reg_eip, trap);
}

/* An unmasked divide by zero with CR0.NE set raises #MF after the divide: execution ran on. */
TEST_F(DynrecTest, FpuUnmaskedExceptionRaisesMF)
{
    const uint16_t trap = TrapVector(0x10);
    cpu.cr0 |= CR0_NUMERICERROR;
    mem_writew(DATA, 0x037b); // all masked but ZE

    const std::vector<uint8_t> code = {
        0xdb, 0xe3,             // fninit
        0xd9, 0x2e, 0x00, 0x00, // fldcw [0]
        0xd9, 0xe8,             // fld1
        0xd9, 0xee,             // fldz
        0xde, 0xf9,             // fdivp
    };
    Run(code);

    EXPECT_EQ(reg_eip, trap);
    EXPECT_NE(reg_eip, End(code));
}

/* fnstsw ax read the status word through a base register it never loaded,
   so after a push reused that register AX held garbage: Quake quit at
   start-up. */
TEST_F(DynrecTest, FnstswAxAfterPush)
{
    FPU_FINIT();
    const std::vector<uint8_t> code = {
        0xd9, 0xee, // fldz
        0xd9, 0xe8, // fld1
        0xde, 0xd9, // fcompp
        0x53,       // push bx
        0xdf, 0xe0, // fnstsw ax
        0x5b,       // pop bx
    };
    Run(code);

    EXPECT_EQ(reg_eip, End(code));
    EXPECT_EQ(reg_ax, 0x0000); // 1 > 0: C0, C2, C3 clear, stack empty
}

/* A block translated with x87 exceptions masked runs again after code
   outside it unmasked them: it must raise the exception, not keep the
   host-double code it was translated with. */
TEST_F(DynrecTest, FpuBlockFollowsMasksChangedOutsideIt)
{
    const uint16_t trap = TrapVector(0x10);
    cpu.cr0 |= CR0_NUMERICERROR;
    const std::vector<uint8_t> code = {
        0xd9, 0xe8, // fld1
        0xd9, 0xee, // fldz
        0xde, 0xf9, // fdivp
        0xdd, 0xd8, // fstp st0
    };
    FPU_FINIT();
    Run(code);
    ASSERT_EQ(reg_eip, End(code));

    FPU_FINIT();
    fpu.cw.reg = 0x037b; // all masked but ZE
    Run(code);

    EXPECT_EQ(reg_eip, trap);
}

/* With every exception masked, x87 arithmetic is the host-double code alone:
   it was translated with a check of the masks before each op and of pending
   exceptions after it. */
TEST_F(DynrecTest, MaskedFpuBlockChecksMasksOnce)
{
    FPU_FINIT();
    std::vector<uint8_t> code = {0xd9, 0xe8, 0xd9, 0xe8}; // fld1; fld1
    for (int i = 0; i < 20; i++) code.insert(code.end(), {0xd8, 0xc1}); // fadd st,st1
    code.insert(code.end(), {0xdd, 0xd8, 0xdd, 0xd8});                   // fstp st0 twice
    Run(code);

    EXPECT_EQ(reg_eip, End(code));
    EXPECT_LE(CPU_Core_Dynrec_LargestBlock(), Bitu(20 * 4 * 24 + 1024));
}

/* A masked block keeps the x87 stack in host registers: memory must have it
   where the block ends. */
TEST_F(DynrecTest, X87StackReachesMemoryAtBlockEnd)
{
    FPU_FINIT();
    Run({
        0xd9, 0xee, // fldz
        0xd9, 0xe8, // fld1
        0xd9, 0xc9, // fxch    0, 1
        0xd9, 0xe8, // fld1
        0xde, 0xc1, // faddp   1, 1
    });

    ASSERT_EQ(fpu.sw.top, 6u);
    EXPECT_EQ(fpu.regs[6].v, 1.0);
    EXPECT_EQ(fpu.regs[7].v, 1.0);
    EXPECT_TRUE(fpu.regvalid[6] && fpu.regvalid[7]);
    EXPECT_FALSE(fpu.regvalid[5]);
}

/* An x87 op translated to a C helper reads the stack from memory, so memory
   must have it first. */
TEST_F(DynrecTest, X87StackReachesMemoryBeforeHelperOp)
{
    FPU_FINIT();
    Run({
        0xd9, 0xe8,             // fld1
        0xd9, 0xe8,             // fld1
        0xde, 0xc1,             // faddp      2
        0xd9, 0xfa,             // fsqrt      in C
        0xd9, 0xe8,             // fld1
        0xde, 0xc1,             // faddp
        0xd9, 0x1e, 0x00, 0x00, // fstp dword [0]
    });

    uint32_t f = mem_readd(DATA);
    float v;
    memcpy(&v, &f, 4);
    EXPECT_FLOAT_EQ(v, 2.41421356f);
    EXPECT_EQ(fpu.sw.top, 0u);
}

/* A block keeping the x87 stack in host registers is translated for the TOP
   and rounding control it was entered with; entered with others, the same
   fistp must still store ST(0) rounded as the control word says. */
TEST_F(DynrecTest, X87BlockFollowsTopAndRoundingAtEntry)
{
    struct Entry { unsigned top, rc; double v; int32_t want; };
    const struct { Entry first, then; } cases[] = {
        {{7, 0, 2.5, 2}, {2, 0, 6.5, 6}},    // TOP differs
        {{2, 0, 1.5, 2}, {2, 3, 7.75, 7}},   // RC differs
        {{2, 0, 1.5, 2}, {2, 2, 1.25, 2}},
        {{6, 0, 1.5, 2}, {1, 1, -1.5, -2}},  // both
    };
    for (const auto& c : cases) {
        CPU_Core_Dynrec_Cache_Reset();  // translated for the first entry
        for (const Entry& e : {c.first, c.then}) {
            FPU_FINIT();
            fpu.cw.reg = uint16_t(0x37f | e.rc << 10);
            fpu.sw.top = e.top;
            fpu.regs[e.top].v = e.v;
            fpu.use80[e.top] = false;
            fpu.regvalid[e.top] = true;
            Run({0xdb, 0x1e, 0x20, 0x00});  // fistp dword [0x20]
            EXPECT_EQ(int32_t(mem_readd(DATA + 0x20)), e.want) << "TOP " << e.top << " RC " << e.rc;
            EXPECT_EQ(fpu.sw.top, (e.top + 1) & 7u);
        }
    }
}

/* A block entered with TOP alternating was retranslated on every entry,
   costing Quake 4.6% more host instructions; it is retranslated once. */
TEST_F(DynrecTest, X87BlockEnteredWithVaryingTopRetranslatesOnce)
{
    const Bitu before = CPU_Core_Dynrec_Retranslations();
    for (unsigned k = 0; k < 8; k++) {
        FPU_FINIT();
        fpu.sw.top = k & 1 ? 3 : 5;
        fpu.regs[fpu.sw.top].v = 1.0;
        fpu.use80[fpu.sw.top] = false;
        fpu.regvalid[fpu.sw.top] = true;
        Run({0xdb, 0x1e, 0x20, 0x00});
        EXPECT_EQ(mem_readd(DATA + 0x20), 1u);
    }
    EXPECT_EQ(CPU_Core_Dynrec_Retranslations() - before, 1u);
}

/* Register-to-register x87 arithmetic is one host instruction once the
   stack is in host registers. */
TEST_F(DynrecTest, X87StackOpsAreOneInstruction)
{
    FPU_FINIT();
    std::vector<uint8_t> code = {0xd9, 0xe8, 0xd9, 0xe8}; // fld1; fld1
    for (int i = 0; i < 20; i++) code.insert(code.end(), {0xd8, 0xc1}); // fadd st,st1
    Run(code);
    const Bitu twenty = CPU_Core_Dynrec_LargestBlock();
    EXPECT_EQ(fpu.regs[fpu.sw.top].v, 21.0);

    CPU_Core_Dynrec_Cache_Reset();
    code.resize(4 + 2 * 10);
    Run(code);
    const Bitu ten = CPU_Core_Dynrec_LargestBlock();

    EXPECT_LE(twenty - ten, Bitu(10 * 4));
}

// Whether stored slots a and b match, a float or double NaN in either sign.
static bool SameButNanSign(uint64_t a, uint64_t b)
{
    const auto nan32 = [](uint64_t v) { return (v & 0x7f800000) == 0x7f800000 && (v & 0x7fffff); };
    const auto nan64 = [](uint64_t v) { return (v & 0x7ff0000000000000ull) == 0x7ff0000000000000ull && (v & 0xfffffffffffffull); };
    if (a == b) return true;
    if (nan64(a) && nan64(b) && ((a ^ b) & ~(1ull << 63)) == 0) return true;
    return nan32(a) && nan32(b) && ((a ^ b) & ~uint64_t(1u << 31)) == 0;
}

/* Random x87 sequences run alike in both cores. data is the operands' linear
   address, reached with 32-bit addressing when big; run runs code to its end.
   The translated stores neither set C1 when they round up nor store a negative
   default NaN, as the normal core does, so neither is compared. */
template <typename RunCode> static void X87SequencesMatchNormalCore(bool big, PhysPt data, RunCode run)
{
    std::mt19937 rng(87);
    const auto pick = [&rng](unsigned n) { return unsigned(rng() % n); };
    const uint32_t values[] = {0x40400000, 0xbf000000, 0x501502f9, 7, 0xfffffffd, 0x9999999a, 0x3fb99999};
    // m32 float, m32 float, m32 float, m32 int, m32 int, m64 (0.1) at 0x14
    const uint8_t m32f[] = {0x00, 0x04, 0x08}, m32i[] = {0x0c, 0x10};

    for (int round = 0; round < 400; round++) {
        std::vector<uint8_t> code;
        unsigned depth = 0;
        for (int n = 0; n < 24; n++) {
            const uint8_t i = uint8_t(depth ? pick(depth) : 0);
            const auto mem = [&](uint8_t op, uint8_t reg, uint8_t at) {
                code.insert(code.end(), {op, uint8_t((big ? 0x05 : 0x06) | reg << 3)});
                const uint32_t ea = big ? data + at : at;
                for (unsigned k = 0; k < (big ? 4u : 2u); k++) code.push_back(uint8_t(ea >> (8 * k)));
            };
            switch (depth < 2 ? pick(3) : depth == 8 ? 3 + pick(9) : pick(12)) {
            case 0: code.insert(code.end(), {0xd9, uint8_t(pick(2) ? 0xe8 : 0xee)}); depth++; break; // fld1, fldz
            case 1:
                switch (pick(4)) {
                case 0: mem(0xd9, 0, m32f[pick(3)]); break;   // fld m32
                case 1: mem(0xdb, 0, m32i[pick(2)]); break;   // fild m32
                case 2: mem(0xdf, 0, 0x0c); break;            // fild m16
                default: mem(0xdd, 0, 0x14); break;           // fld m64
                }
                depth++;
                break;
            case 2:
                if (!depth) { code.insert(code.end(), {0xd9, 0xe8}); depth++; break; }
                code.insert(code.end(), {0xd9, uint8_t(0xc0 + i)}); depth++; break;  // fld st(i)
            case 3: {  // op st,st(i); fcomp pops
                const uint8_t op = uint8_t(pick(8));
                code.insert(code.end(), {0xd8, uint8_t(0xc0 | (op << 3) | i)});
                depth -= op == 3;
                break;
            }
            case 4: code.insert(code.end(), {0xdc, uint8_t(0xc0 | ((pick(2) ? pick(2) : 4 + pick(4)) << 3) | i)}); break;
            case 5:  // op st(i),st and pop; fcompp
                if (pick(4)) code.insert(code.end(), {0xde, uint8_t(0xc0 | ((pick(2) ? pick(2) : 4 + pick(4)) << 3) | i)});
                else { code.insert(code.end(), {0xde, 0xd9}); depth--; }
                depth--;
                break;
            case 6: code.insert(code.end(), {0xd9, uint8_t(0xc8 + i)}); break;                         // fxch
            case 7: code.insert(code.end(), {0xdd, uint8_t((pick(2) ? 0xd0 : 0xd8) + i)}); depth -= code.back() >= 0xd8; break;
            case 8: {
                const uint8_t reg = uint8_t(pick(8));
                switch (pick(4)) {
                case 0: mem(0xd8, reg, m32f[pick(3)]); break;
                case 1: mem(0xdc, reg, 0x14); break;
                case 2: mem(0xda, reg, m32i[pick(2)]); break;
                default: mem(0xde, reg, 0x0c); break;
                }
                depth -= reg == 3;
                break;
            }
            case 9: {  // stores to 0x20..0x3f
                const uint8_t at = uint8_t(0x20 + 8 * pick(4)), pop = uint8_t(pick(2));
                switch (pick(4)) {
                case 0: mem(0xd9, 2 + pop, at); break;
                case 1: mem(0xdd, 2 + pop, at); break;
                case 2: mem(0xdb, 2 + pop, at); break;
                default: mem(0xdf, 2 + pop, at); break;
                }
                depth -= pop;
                break;
            }
            case 10:
                switch (pick(5)) {
                case 0: code.insert(code.end(), {0xd9, 0xe0}); break;                    // fchs
                case 1: code.insert(code.end(), {0xd9, 0xe1, 0xd9, 0xfa}); break;        // fabs; fsqrt in C
                case 2: code.insert(code.end(), {0xdf, 0xe0}); break;                    // fnstsw ax
                case 3: code.insert(code.end(), {0xd8, uint8_t(0xd0 + i), 0xdf, 0xe0}); break; // fcom; fnstsw ax
                default: code.insert(code.end(), {0xd9, 0xe1}); break;                   // fabs
                }
                break;
            default:
                switch (pick(5)) {
                case 4: code.insert(code.end(), {0xfc}); break;          // cld, which writes the stack back
                case 3: code.insert(code.end(), {0x43, 0x75, 0x00}); break;  // inc bx; jnz $+2
                case 0: code.insert(code.end(), {0x43}); break;          // inc bx
                case 1: code.insert(code.end(), {0xeb, 0x00}); break;    // jmp $+2, a block end
                default: mem(0x8b, 3, 0); break;                          // mov bx,[0]
                }
                break;
            }
        }

        struct State { uint16_t top, sw, ax; double v[8]; bool valid[8]; uint8_t out[32]; } got[2];
        Bits (*const cores[2])(void) = {CPU_Core_Normal_Run, CPU_Core_Dynrec_Run};
        for (int c = 0; c < 2; c++) {
            for (unsigned k = 0; k < 7; k++) mem_writed(data + 4 * k, values[k]);
            for (unsigned k = 0; k < 32; k++) mem_writeb(data + 0x20 + k, 0);
            FPU_FINIT();
            reg_eax = 0;
            reg_ebx = 0;
            run(code, cores[c]);
            State &st = got[c];
            st.top = uint16_t(fpu.sw.top);
            st.sw = uint16_t(fpu.sw.reg & 0x4500);  // C3, C2, C0
            st.ax = reg_ax;
            for (unsigned k = 0; k < 8; k++) {
                st.valid[k] = fpu.regvalid[k];
                st.v[k] = st.valid[k] ? fpu.regs[k].v : 0.0;
            }
            for (unsigned k = 0; k < 32; k++) st.out[k] = mem_readb(data + 0x20 + k);
        }
        SCOPED_TRACE(testing::Message() << "round " << round);
        ASSERT_EQ(got[1].top, got[0].top);
        ASSERT_EQ(got[1].sw, got[0].sw);
        ASSERT_EQ(got[1].ax & 0x4500, got[0].ax & 0x4500);
        for (unsigned k = 0; k < 8; k++) {
            ASSERT_EQ(got[1].valid[k], got[0].valid[k]) << "reg " << k;
            if (!(std::isnan(got[0].v[k]) && std::isnan(got[1].v[k]))) ASSERT_EQ(got[1].v[k], got[0].v[k]) << "reg " << k;
        }
        for (unsigned k = 0; k < 32; k += 8) {
            uint64_t a, b;
            memcpy(&a, got[0].out + k, 8);
            memcpy(&b, got[1].out + k, 8);
            ASSERT_TRUE(SameButNanSign(a, b)) << std::hex << "at 0x" << 0x20 + k << ": " << b << " for " << a;
        }
    }
}

/* The x87 state a random sequence of the ops the dynrec keeps in host
   registers leaves, with integer ops, block ends and C-helper x87 ops
   between them, is the normal core's. */
TEST_F(DynrecTest, X87SequencesMatchNormalCore)
{
    X87SequencesMatchNormalCore(false, DATA, [this](const std::vector<uint8_t>& code, Bits (*core)(void)) { Run(code, core); });
}

/* Jcc on ZF and SF read straight from the previous instruction's result:
   inverted, the wrong branch ran. */
TEST_F(DynrecTest, BranchOnResultFlags)
{
    const struct {
        std::vector<uint8_t> setup;
        uint8_t jcc;
        bool taken;
    } cases[] = {
            {{0x66, 0x31, 0xc0}, 0x74, true},                     // xor eax,eax; jz
            {{0x66, 0x31, 0xc0}, 0x75, false},                    // xor eax,eax; jnz
            {{0xb0, 0x80, 0x04, 0x00}, 0x78, true},               // mov al,80h; add al,0; js
            {{0xb0, 0x7f, 0x3c, 0x7f}, 0x79, true},               // mov al,7fh; cmp al,7fh; jns
            {{0x66, 0xb8, 0, 0, 1, 0, 0x66, 0x48}, 0x74, false},  // mov eax,10000h; dec eax; jz
            {{0xb8, 0, 0, 0x48}, 0x78, true},                     // mov ax,0; dec ax; js
            // a zero shift count keeps ZF from the cmp
            {{0x31, 0xc9, 0xb8, 1, 0, 0x39, 0xc0, 0xd3, 0xe0}, 0x74, true},
    };
    for (const auto& c : cases) {
        std::vector<uint8_t> code = c.setup;
        code.push_back(c.jcc);
        code.push_back(0x02);        // over the next "jmp $"
        code.push_back(0xeb);
        code.push_back(0xfe);
        const uint16_t not_taken = CODE_OFF + code.size() - 2;
        Run(code);
        EXPECT_EQ(reg_eip != not_taken, c.taken) << "jcc " << int(c.jcc);
    }
}

/* ALU ops leave operands and type for the C flag readers, and keep their result
   when a later op makes the flags dead: wrong stores gave a wrong carry. */
TEST_F(DynrecTest, InlineAluFlags)
{
    Run({
        0xb0, 0x05,             // mov al,5
        0x3c, 0x07,             // cmp al,7      CF=1
        0xb3, 0x00,             // mov bl,0
        0x80, 0xd3, 0x00,       // adc bl,0      bl=1
        0x66, 0xb9, 0xff, 0xff, 0xff, 0xff, // mov ecx,-1
        0x66, 0x83, 0xc1, 0x02, // add ecx,2     CF=1, ecx=1
        0xba, 0x00, 0x00,       // mov dx,0
        0x83, 0xd2, 0x00,       // adc dx,0      dx=1
        0xbe, 0x34, 0x12,       // mov si,1234h
        0x81, 0xe6, 0xf0, 0x0f, // and si,0ff0h  flags dead
        0x31, 0xff,             // xor di,di
    });
    EXPECT_EQ(reg_bl, 1);
    EXPECT_EQ(reg_ecx, 1u);
    EXPECT_EQ(reg_dx, 1);
    EXPECT_EQ(reg_si, 0x0230);
    EXPECT_EQ(reg_di, 0);
}

/* Push and pop wrap SP inside the stack mask and keep ESP's upper bits: a wrong
   mask moved ESP out of the segment. */
TEST_F(DynrecTest, PushPopWrapStackMask)
{
    const uint16_t stack_seg = 0x7000;
    SegSet16(ss, stack_seg);
    cpu.stack.mask = 0xffff;
    cpu.stack.notmask = 0xffff0000;
    reg_esp = 0x12340000;

    Run({
        0xb8, 0x34, 0x12,       // mov ax,1234h
        0x50,                   // push ax
        0x66, 0x50,             // push eax
        0x66, 0x5b,             // pop ebx
        0x59,                   // pop cx
    });

    EXPECT_EQ(reg_esp, 0x12340000u);
    EXPECT_EQ(reg_cx, 0x1234);
    EXPECT_EQ(reg_bx, 0x1234);
    EXPECT_EQ(mem_readw((stack_seg << 4) + 0xfffe), 0x1234);
}

/* A jump patched to go straight to another block once went on to that
   block's old code after the block was rewritten. The code sits in pages
   no other test writes, which the core would leave to the normal core. */
TEST_F(DynrecTest, RewrittenBlockUnlinksJumpsToIt)
{
    const PhysPt base = CODE_SEG << 4;
    auto write = [&](uint16_t offset, std::vector<uint8_t> bytes) {
        for (size_t i = 0; i < bytes.size(); i++) mem_writeb(base + offset + i, bytes[i]);
    };
    auto run_from = [&](uint16_t offset) {
        SegSet16(cs, CODE_SEG);
        reg_eip = offset;
        for (int i = 0; i < 1000 && (i == 0 || !AtJumpToSelf()); i++) {
            CPU_Cycles = 100000; // enough for blocks to link
            CPU_Core_Dynrec_Run();
        }
    };
    write(0x3000, {
        0xe9, 0xfd, 0x0f, // 3000: jmp 4000h
        0xe2, 0xfb,       // 3003: loop 3000h
        0xeb, 0xfe,       // 3005: jmp $
    });
    write(0x4000, {0x40, 0xe9, 0xff, 0xef}); // inc ax; jmp 3003h
    reg_eax = 0;
    reg_ebx = 0;
    reg_ecx = 50;
    run_from(0x3000);
    ASSERT_EQ(reg_ax, 50);

    // longer than the old code, so it cannot take its place
    write(0x4000, {0x43, 0x43, 0xe9, 0xfe, 0xef}); // inc bx; inc bx; jmp 3003h
    // a block compiled now may take the old code's place
    write(0x5000, {0xe9, 0xfd, 0xdf}); // jmp 3000h
    reg_ecx = 50;
    run_from(0x5000);

    EXPECT_EQ(reg_ax, 50);
    EXPECT_EQ(reg_bx, 100);
}


/* Resetting the cache emitted the block-link return code again, by then
   branching to the shared return code at its own address: the first block
   to leave through a link afterwards hung. */
TEST_F(DynrecTest, LinksWorkAfterCacheReset)
{
    CPU_Core_Dynrec_Cache_Reset();
    reg_ecx = 3;
    Run({
        0xe2, 0xfe, // loop $
    });
    EXPECT_EQ(reg_cx, 0);
}

/* 32-bit moves and ALU ops, register or immediate, work on the host registers holding guest
   registers. One that did not mark its destination written lost it at the
   next C call, which reloads the guest registers. */
TEST_F(DynrecTest, OpsOnPinnedRegistersSurviveCalls)
{
    mem_writed(DATA + 0x40, 0x00000005);

    Run({
        0x66, 0xb8, 0x10, 0x00, 0x00, 0x00, // mov eax,10h
        0x66, 0x89, 0xc3,                   // mov ebx,eax
        0xfc,                               // cld (a call to C)
        0x66, 0x8b, 0x0e, 0x40, 0x00,       // mov ecx,[40h]
        0xfc,                               // cld
        0x66, 0x01, 0xcb,                   // add ebx,ecx
        0x66, 0x31, 0xd2,                   // xor edx,edx
        0x66, 0x89, 0x1e, 0x44, 0x00,       // mov [44h],ebx
        0xfc,                               // cld (a call to C)
        0x66, 0x81, 0xc3, 0x00, 0x01, 0x00, 0x00, // add ebx,100h
        0xfc,                               // cld
        0x66, 0x39, 0xcb,                   // cmp ebx,ecx
        0x75, 0x02,                         // jnz +2
        0xb2, 0x01,                         // mov dl,1
    });

    EXPECT_EQ(reg_eax, 0x10u);
    EXPECT_EQ(reg_ebx, 0x115u);
    EXPECT_EQ(reg_ecx, 5u);
    EXPECT_EQ(reg_edx, 0u);
    EXPECT_EQ(mem_readd(DATA + 0x44), 0x15u);
}

/* 32-bit shifts by a constant run in generated code and leave the lazy flags
   the C helpers set: the result, the last bit out in CF, SF and ZF. */
TEST_F(DynrecTest, ShiftsByConstantSetResultAndFlags)
{
    mem_writed(DATA + 0x40, 0x80000001);

    Run({
        0x66, 0xb8, 0x03, 0x00, 0x00, 0x80, // mov eax,80000003h
        0x66, 0xc1, 0xe8, 0x01,             // shr eax,1
        0x9c,                               // pushf
        0x66, 0x89, 0xc3,                   // mov ebx,eax
        0x66, 0xd1, 0xe3,                   // shl ebx,1
        0x66, 0xc1, 0xfb, 0x04,             // sar ebx,4
        0x66, 0xc1, 0x26, 0x40, 0x00, 0x1f, // shl dword [40h],31
        0x9c,                               // pushf
        0x59,                               // pop cx
        0x5a,                               // pop dx
    });

    EXPECT_EQ(reg_eax, 0x40000001u);
    EXPECT_EQ(reg_ebx, 0xf8000000u);
    EXPECT_EQ(mem_readd(DATA + 0x40), 0x80000000u);
    EXPECT_EQ(reg_dx & 0x01, 0x01);             // CF of shr eax,1
    EXPECT_EQ(reg_cx & 0xc1, 0x80);             // shl [40h]: SF, not ZF or CF
}

/* Shifts by CL and SHLD/SHRD run in generated code. A count of 0 changes
   neither the operand nor the flags. */
TEST_F(DynrecTest, ShiftsByClAndDoubleShifts)
{
    mem_writed(DATA + 0x40, 0x12345678);

    Run({
        0x66, 0xb8, 0x00, 0x00, 0x00, 0x80, // mov eax,80000000h
        0x66, 0xbb, 0xff, 0xff, 0xff, 0xff, // mov ebx,0ffffffffh
        0xb1, 0x04,                         // mov cl,4
        0x66, 0xd3, 0xf8,                   // sar eax,cl -> f8000000
        0x66, 0x0f, 0xa5, 0xd8,             // shld eax,ebx,cl -> 8000000f
        0x66, 0x0f, 0xac, 0x1e, 0x40, 0x00, 0x08, // shrd [40h],ebx,8 -> ff123456
        0x66, 0x31, 0xd2,                   // xor edx,edx (ZF=1)
        0xb1, 0x20,                         // mov cl,32 (count 0)
        0x66, 0xd3, 0xe0,                   // shl eax,cl
        0x9c,                               // pushf
        0x5a,                               // pop dx
    });

    EXPECT_EQ(reg_eax, 0x8000000fu);
    EXPECT_EQ(mem_readd(DATA + 0x40), 0xff123456u);
    EXPECT_EQ(reg_dx & 0x40, 0x40);             // ZF of the xor survives
}

/* 32-bit inc/dec run in generated code and keep the CF of the instruction
   before them, whichever that was. */
TEST_F(DynrecTest, IncDecKeepCarry)
{
    mem_writed(DATA + 0x40, 0xffffffff);

    Run({
        0x66, 0xb8, 0x01, 0x00, 0x00, 0x00, // mov eax,1
        0x66, 0x83, 0xf8, 0x02,             // cmp eax,2 (CF=1)
        0x66, 0x48,                         // dec eax -> 0
        0x9c,                               // pushf
        0x66, 0x83, 0xc0, 0x01,             // add eax,1 (CF=0)
        0x66, 0xff, 0x06, 0x40, 0x00,       // inc dword [40h] -> 0
        0x9c,                               // pushf
        0x5b,                               // pop bx
        0x5a,                               // pop dx
        0x66, 0xb9, 0x05, 0x00, 0x00, 0x00, // mov ecx,5
        0x66, 0x49,                         // dec ecx, flags dead
        0x66, 0x31, 0xf6,                   // xor esi,esi
    });

    EXPECT_EQ(reg_ecx, 4u);
    EXPECT_EQ(reg_eax, 1u);
    EXPECT_EQ(mem_readd(DATA + 0x40), 0u);
    EXPECT_EQ(reg_dx & 0x41, 0x41);             // dec: ZF, CF of the cmp
    EXPECT_EQ(reg_bx & 0x41, 0x40);             // inc: ZF, CF of the add
}

/* Conditional jumps after cmp and test take their condition from the
   operands in generated code; each not-taken jump shifts in a 1. */
TEST_F(DynrecTest, JumpsAfterCompareAndTest)
{
    std::vector<uint8_t> code = {
        0x66, 0xb8, 0x01, 0x00, 0x00, 0x00, // mov eax,1
        0x66, 0xbb, 0xff, 0xff, 0xff, 0xff, // mov ebx,-1
        0x31, 0xf6,                         // xor si,si
    };
    const std::vector<std::vector<uint8_t>> cases = {
        {0x66, 0x39, 0xd8, 0x7c}, // cmp eax,ebx; jl: not taken
        {0x66, 0x39, 0xd8, 0x72}, // jb: taken
        {0x38, 0xd8, 0x7e},       // cmp al,bl; jle: not taken
        {0x38, 0xd8, 0x76},       // jbe: taken
        {0x66, 0x85, 0xd8, 0x7e}, // test eax,ebx; jle: not taken
        {0x66, 0x85, 0xd8, 0x73}, // jnb: taken
        {0x66, 0x39, 0xd8, 0x70}, // cmp eax,ebx; jo: not taken
    };
    for (const auto &c : cases) {
        code.insert(code.end(), {0xd1, 0xe6});     // shl si,1
        code.insert(code.end(), c.begin(), c.end());
        code.insert(code.end(), {0x01, 0x46});     // j +1; inc si
    }

    Run(code);

    EXPECT_EQ(reg_si, 0x55);
}

/* A jump reads the flags of the last instruction that set them across
   moves, which leave them alone, and not across others such as stc. */
TEST_F(DynrecTest, JumpsSeeFlagsAcrossMoves)
{
    std::vector<uint8_t> code = {
        0x66, 0xb9, 0x02, 0x00, 0x00, 0x00, // mov ecx,2
        0x31, 0xf6,                         // xor si,si
        0x66, 0x49,                         // dec ecx (ZF=0)
        0x66, 0x89, 0xc8,                   // mov eax,ecx
        0x66, 0xbb, 0x05, 0x00, 0x00, 0x00, // mov ebx,5
        0x75, 0x01,                         // jnz +1: taken
        0x46,                               // inc si
        0x66, 0x83, 0xf8, 0x00,             // cmp eax,0 (CF=0)
        0xf9,                               // stc
        0x66, 0x89, 0xcb,                   // mov ebx,ecx
        0x72, 0x01,                         // jb +1: taken
        0x46,                               // inc si
    };

    Run(code);

    EXPECT_EQ(reg_si, 0);
}

/* 32-bit adc/sbb run in generated code with the CF of the instruction
   before them: 64-bit add and subtract, then a carry out. That instruction
   keeps its flags even when a later one makes them dead; dropping them gave
   adc a stale CF and broke Doom's timedemo. */
TEST_F(DynrecTest, AdcSbbUsePreviousCarry)
{
    Run({
        0x66, 0xb8, 0xff, 0xff, 0xff, 0xff, // mov eax,0ffffffffh
        0x66, 0xba, 0x01, 0x00, 0x00, 0x00, // mov edx,1
        0x66, 0xbb, 0x02, 0x00, 0x00, 0x00, // mov ebx,2
        0x66, 0x31, 0xc9,                   // xor ecx,ecx
        0x66, 0x01, 0xd8,                   // add eax,ebx -> 1, CF
        0x66, 0x11, 0xca,                   // adc edx,ecx -> 2
        0x66, 0x83, 0xe8, 0x02,             // sub eax,2 -> ffffffff, CF
        0x66, 0x83, 0xda, 0x00,             // sbb edx,0 -> 1
        0x66, 0x83, 0xfa, 0x05,             // cmp edx,5 (CF)
        0x66, 0x19, 0xdb,                   // sbb ebx,ebx -> ffffffff
        0x9c,                               // pushf
        0x5e,                               // pop si
        0x66, 0x31, 0xc9,                   // xor ecx,ecx
        0x66, 0x83, 0xe8, 0x01,             // sub eax,1 (no CF)
        0x66, 0x83, 0xe8, 0xff,             // sub eax,-1 (CF)
        0x66, 0x83, 0xd1, 0x00,             // adc ecx,0 -> 1
        0x66, 0x83, 0xc7, 0x00,             // add edi,0: flags of the sub dead
    });

    EXPECT_EQ(reg_ecx, 1u);
    EXPECT_EQ(reg_eax, 0xffffffffu);
    EXPECT_EQ(reg_edx, 1u);
    EXPECT_EQ(reg_ebx, 0xffffffffu);
    EXPECT_EQ(reg_si & 0x01, 0x01);             // sbb ebx,ebx borrowed
}

/* With every x87 exception masked, x87 arithmetic, loads, stores, fxch and
   pops run in generated code on host doubles. */
TEST_F(DynrecTest, FpuOpsOnHostDoubles)
{
    mem_writed(DATA + 0x40, 0x40400000);  // 3.0f
    mem_writed(DATA + 0x44, 10);          // int 10
    mem_writed(DATA + 0x48, 0);           // 0.5 as double
    mem_writed(DATA + 0x4c, 0x3fe00000);

    Run({
        0xdb, 0xe3,                   // fninit
        0xd9, 0x06, 0x40, 0x00,       // fld dword [40h]      3
        0xda, 0x06, 0x44, 0x00,       // fiadd dword [44h]    13
        0xdd, 0x06, 0x48, 0x00,       // fld qword [48h]      0.5, 13
        0xd9, 0xc9,                   // fxch                 13, 0.5
        0xd8, 0xe1,                   // fsub st,st1          12.5, 0.5
        0xdc, 0x0e, 0x48, 0x00,       // fmul qword [48h]     6.25, 0.5
        0xde, 0xf1,                   // fdivrp               12.5 (st0/st1)
        0xd9, 0x1e, 0x50, 0x00,       // fstp dword [50h]
        0xd9, 0xe8,                   // fld1
        0xdd, 0x1e, 0x58, 0x00,       // fstp qword [58h]
    });

    uint32_t f = mem_readd(DATA + 0x50);
    float v;
    memcpy(&v, &f, 4);
    EXPECT_FLOAT_EQ(v, 12.5f);
    EXPECT_EQ(mem_readd(DATA + 0x5c), 0x3ff00000u);
    EXPECT_EQ(mem_readd(DATA + 0x58), 0u);
    EXPECT_EQ(fpu.sw.top, 0u);
}

/* A block of many x87 ops outgrew its cache block ("CacheBlock overrun")
   once each op carried its host-double and C paths; blocks now end early. */
TEST_F(DynrecTest, LongX87BlockFitsItsCacheBlock)
{
    std::vector<uint8_t> code = {0xdb, 0xe3, 0xd9, 0xe8};                 // fninit; fld1
    for (int i = 0; i < 31; i++) code.insert(code.end(), {0xdd, 0x16, 0x60, 0x00});  // fst qword [60h]

    Run(code);

    EXPECT_EQ(mem_readd(DATA + 0x64), 0x3ff00000u);  // 1.0
    EXPECT_LE(CPU_Core_Dynrec_LargestBlock(), Bitu(4096 * 3));  // CACHE_MAXSIZE
}

/* An ALU op whose flags the next op overwrites kept its five dead flag
   stores as nops: 24 bytes of host code for one instruction. */
TEST_F(DynrecTest, DeadFlagsLeaveNoPadding)
{
    std::vector<uint8_t> code;
    for (int i = 0; i < 30; i++) code.insert(code.end(), {0x66, 0x01, 0xd8}); // add eax,ebx; a block holds 32
    reg_eax = 0;
    reg_ebx = 3;
    Run(code);

    EXPECT_EQ(reg_eax, 90u);
    EXPECT_LE(CPU_Core_Dynrec_LargestBlock(), Bitu(30 * 8 + 256));
}

/* A loop's add whose flags the following dec and jnz never read compiles to
   the add alone: before the flags scan it stored the add's lazy flags and dec
   rebuilt the add's carry from them, every pass. */
TEST_F(DynrecTest, LoopCounterFlagsLeftDead)
{
    std::vector<uint8_t> code;
    for (int i = 0; i < 10; i++) code.insert(code.end(), {0x66, 0x83, 0xc7, 0x08, 0x66, 0x49}); // add edi,8; dec ecx
    code.insert(code.end(), {0x75, uint8_t(-int(code.size()) - 2)});                        // jnz back
    code.insert(code.end(), {0x66, 0x31, 0xc0});                                             // xor eax,eax
    reg_ecx = 30;
    reg_edi = 0;
    Run(code);

    EXPECT_EQ(reg_ecx, 0u);
    EXPECT_EQ(reg_edi, 240u);
    EXPECT_LE(CPU_Core_Dynrec_LargestBlock(), Bitu(10 * 4 * 8 + 256));
    EXPECT_EQ(CPU_Core_Dynrec_IrMismatches(), 0u);
}

/* A block drops dec's carry because the code after it clears the flags; when
   that code changes to read the carry, the block must be retranslated. Stale,
   sbb read a carry of 0 and left DX 0. */
TEST_F(DynrecTest, StoreAfterBlockRetranslatesItsFlags)
{
    std::vector<uint8_t> code = {
        0x66, 0x01, 0xd8, // add eax,ebx (CF=1)
        0x66, 0x49,       // dec ecx -> 0
        0x75, 0xf9,       // jnz back, not taken: ends the block
        0x31, 0xd2,       // xor dx,dx, later sbb dx,dx
    };
    for (int pass = 0; pass < 2; pass++) {
        if (pass) code[7] = 0x19; // sbb dx,dx
        reg_eax = 0xffffffff;
        reg_ebx = 1;
        reg_ecx = 1;
        reg_edx = 0x1234;
        reg_flags &= ~FLAG_CF;
        Run(code);
    }

    EXPECT_EQ(reg_dx, 0xffff);
    EXPECT_EQ(CPU_Core_Dynrec_IrMismatches(), 0u);
}

/* Code rewritten often runs an instruction at a time on the normal core, and
   the dynrec went on doing so past the end of its cycles: a loop there never
   returned to the scheduler, and "jmp $" hung the emulator. */
TEST_F(DynrecTest, RewrittenCodeReturnsWhenCyclesRunOut)
{
    std::vector<uint8_t> code = {0xe2, 0xfe}; // loop $
    for (int pass = 0; pass < 6; pass++) {
        code[0] = pass & 1 ? 0xe1 : 0xe2;     // loope $, then loop $ again
        reg_ecx = 1;
        Run(code);
    }

    reg_eip = CODE_OFF;
    reg_ecx = 1000;
    CPU_Cycles = 10;
    CPU_Core_Dynrec_Run();

    EXPECT_GT(reg_cx, 900u);
}

/* The instruction list splits random code into the instructions the
   translator decodes, in 16- and 32-bit code: a list that splits it otherwise
   gives liveness to the wrong instructions. */
TEST_F(DynrecTest, InstructionListSplitsCodeAsTranslatorDoes)
{
    const PhysPt base = (CODE_SEG << 4) + CODE_OFF;
    const bool saved_big = cpu.code.big;
    std::mt19937 rng(1);
    SegSet16(cs, CODE_SEG);
    const Bitu before = CPU_Core_Dynrec_IrMismatches();
    for (int i = 0; i < 4000; i++) {
        cpu.code.big = i & 1;
        CPU_Core_Dynrec_Cache_Reset();
        uint8_t prev = 0;
        for (PhysPt a = 0; a < 48; a++) {
            uint8_t v = uint8_t(rng());
            // the translator exits the emulator on grp4 /2-7, mov cs, grp6/7 and db e6/e7
            if (v == 0xfe || v == 0x8e || (prev == 0x0f && v <= 0x01) || (prev == 0xdb && v >= 0xe6 && v <= 0xe7)) v = 0x90;
            mem_writeb(base + a, prev = v);
        }
        CPU_Core_Dynrec_TranslateAt(base);
    }
    cpu.code.big = saved_big;
    CPU_Core_Dynrec_Cache_Reset();
    EXPECT_EQ(CPU_Core_Dynrec_IrMismatches() - before, 0u);
}

/* F6 /1 and F7 /1, undocumented aliases of test, take an immediate. The
   translator skipped it and ran it as code, which swallowed the mov after. */
TEST_F(DynrecTest, TestAliasTakesItsImmediate)
{
    Run({
        0xf6, 0xc8, 0x01,                         // test al,1 (/1)
        0xb4, 0x07,                               // mov ah,7
        0x66, 0xf7, 0xc9, 0x01, 0x00, 0x00, 0x00, // test ecx,1 (/1)
        0xb7, 0x08,                               // mov bh,8
    });

    EXPECT_EQ(reg_ah, 7);
    EXPECT_EQ(reg_bh, 8);
}

/* Reserved x87 memory forms still have an address. The translator skipped
   its displacement and ran "34 12", xor al,12h. */
TEST_F(DynrecTest, ReservedX87MemoryFormsSkipTheirAddress)
{
    reg_al = 0;
    Run({
        0xd9, 0x0e, 0x34, 0x12, // d9 /1 [1234h]
        0xdb, 0x26, 0x34, 0x12, // db /4 [1234h]
        0xdd, 0x0e, 0x34, 0x12, // dd /1 [1234h], fisttp before SSE3
        0xb4, 0x07,             // mov ah,7
    });

    EXPECT_EQ(reg_al, 0);
    EXPECT_EQ(reg_ah, 7);
}

/* The hinting nops 0F 19-1F have a modrm operand, which both cores skipped:
   they ran "06 34 12" as push es and xor al,12h. */
TEST_F(DynrecTest, HintNopsSkipTheirOperand)
{
    const unsigned char saved_arch = CPU_ArchitectureType;
    CPU_ArchitectureType = CPU_ARCHTYPE_PPROSLOW;
    for (auto core : {CPU_Core_Dynrec_Run, CPU_Core_Normal_Run}) {
        reg_al = 0;
        reg_esp = 0x1000;
        Run({
            0x0f, 0x1f, 0x06, 0x34, 0x12, // nop word [1234h]
            0xb4, 0x07,                   // mov ah,7
        }, core);

        EXPECT_EQ(reg_al, 0);
        EXPECT_EQ(reg_esp, 0x1000u);
        EXPECT_EQ(reg_ah, 7);
    }
    CPU_ArchitectureType = saved_arch;
}

/* 32-bit imul multiplies in generated code and calls C only for flags a
   later instruction reads: jo after an overflowing imul, and the one-operand
   form's EDX, which the call's 32-bit return value must not clobber. */
TEST_F(DynrecTest, ImulInGeneratedCode)
{
    Run({
        0x66, 0xbf, 0x05, 0x00, 0x00, 0x00, // mov edi,5
        0x66, 0xb8, 0x00, 0x00, 0x01, 0x00, // mov eax,10000h
        0x66, 0xbb, 0x00, 0x00, 0x01, 0x00, // mov ebx,10000h
        0x66, 0xf7, 0xeb,                   // imul ebx: edx:eax = 1:0
        0x70, 0x00,                         // jo +0: keeps its flags call
        0x66, 0x89, 0xd6,                   // mov esi,edx
        0x66, 0xb9, 0x03, 0x00, 0x00, 0x00, // mov ecx,3
        0x66, 0x6b, 0xc9, 0xfe,             // imul ecx,ecx,-2: -6
        0x66, 0x0f, 0xaf, 0xdb,             // imul ebx,ebx: overflows
        0x70, 0x02,                         // jo +2
        0xeb, 0x03,                         // jmp +3
        0x66, 0x31, 0xff,                   // xor edi,edi (on jo)
        0x66, 0x31, 0xc0,                   // xor eax,eax: flags of the imuls dead after
    });

    EXPECT_EQ(reg_esi, 1u);
    EXPECT_EQ(reg_ecx, 0xfffffffau);
    EXPECT_EQ(reg_ebx, 0u);
    EXPECT_EQ(reg_edi, 0u);
}

/* The flags type of a cmp carries across moves, movzx, not and x87 ops to a
   jcc, but not across fcomi, which writes CF itself. */
TEST_F(DynrecTest, JumpsSeeFlagsAcrossX87AndMovzx)
{
    Run({
        0x66, 0x31, 0xf6,                   // xor esi,esi
        0x66, 0x31, 0xff,                   // xor edi,edi
        0xdb, 0xe3,                         // fninit
        0xd9, 0xe8,                         // fld1
        0xd9, 0xee,                         // fldz
        0xb0, 0x01,                         // mov al,1
        0x3c, 0x02,                         // cmp al,2: CF
        0xd9, 0xc9,                         // fxch
        0x66, 0x0f, 0xb6, 0xd8,             // movzx ebx,al
        0x66, 0xf7, 0xd3,                   // not ebx
        0x73, 0x01,                         // jnc +1
        0x46,                               // inc si (on carry)
        0x3c, 0x02,                         // cmp al,2: CF
        0xdb, 0xf1,                         // fcomi st1: 1 > 0, CF clear
        0x72, 0x01,                         // jc +1
        0x47,                               // inc di (no carry)
    });

    EXPECT_EQ(reg_esi, 1u);
    EXPECT_EQ(reg_edi, 1u);
}

/* fcom, fnstsw ax, fldcw and fist run in generated code on host doubles; fist
   rounds as the control word's RC says. */
TEST_F(DynrecTest, FpuCompareAndIntegerStores)
{
    mem_writed(DATA + 0x40, 0x40200000);  // 2.5f
    mem_writew(DATA + 0x44, 0x077f);      // RC down
    mem_writew(DATA + 0x46, 0x037f);      // RC nearest

    Run({
        0xdb, 0xe3,                   // fninit
        0xd9, 0xe8,                   // fld1
        0xd8, 0x16, 0x40, 0x00,       // fcom dword [40h]: 1 < 2.5
        0xdf, 0xe0,                   // fnstsw ax
        0x89, 0xc3,                   // mov bx,ax
        0xd9, 0x06, 0x40, 0x00,       // fld dword [40h]
        0xdb, 0x16, 0x50, 0x00,       // fist dword [50h]: 2 (to even)
        0xd9, 0x2e, 0x44, 0x00,       // fldcw [44h]
        0xd9, 0xe0,                   // fchs
        0xdb, 0x1e, 0x54, 0x00,       // fistp dword [54h]: -3 (down)
        0xd9, 0x2e, 0x46, 0x00,       // fldcw [46h]
    });

    EXPECT_EQ(reg_bx & 0x4500, 0x0100);   // C0 only
    EXPECT_EQ(mem_readd(DATA + 0x50), 2u);
    EXPECT_EQ(mem_readd(DATA + 0x54), 0xfffffffdu);
}

/* adc/sbb chains and memory operands run in generated code: CF after an
   adc with a carry in and a result equal to its first operand is set. */
TEST_F(DynrecTest, AdcChainsAndMemory)
{
    mem_writed(DATA + 0x40, 0xffffffff);
    mem_writed(DATA + 0x44, 0);

    Run({
        0x66, 0xb8, 0xff, 0xff, 0xff, 0xff, // mov eax,-1
        0x66, 0xbb, 0xff, 0xff, 0xff, 0xff, // mov ebx,-1
        0x66, 0x31, 0xc9,                   // xor ecx,ecx
        0x66, 0x83, 0xc0, 0x01,             // add eax,1 -> 0, CF
        0x66, 0x83, 0xd3, 0xff,             // adc ebx,-1 -> -1, CF (res == var1)
        0x66, 0x83, 0xd1, 0x00,             // adc ecx,0 -> 1
        0x66, 0x83, 0x06, 0x40, 0x00, 0x01, // add dword [40h],1 -> 0, CF
        0x66, 0x83, 0x16, 0x44, 0x00, 0x00, // adc dword [44h],0 -> 1
    });

    EXPECT_EQ(reg_ebx, 0xffffffffu);
    EXPECT_EQ(reg_ecx, 1u);
    EXPECT_EQ(mem_readd(DATA + 0x44), 1u);
}

TEST(MemoryCallout, MovingDeviceOffBiosLeavesResetVectorReadable)
{
    const auto saved_a20 = MEM_A20_Enabled();
    MEM_A20_Enable(true);
    const uint32_t top_page = (1u << (MEM_get_address_bits4GB() - 12)) - 1;
    const uint32_t vector = (top_page << 12) + 0xff0;
    auto *bios = MEM_GetPageHandler(top_page);
    const auto expected = mem_readd(0xffff0);
    EXPECT_NE(expected, 0xffffffffu);
    EXPECT_EQ(mem_readd(vector), expected);

    MEM_CalloutObject device;
    device.Install(top_page, MEMMASK_FULL, nullptr);
    device.Uninstall();
    PAGING_ClearTLB();
    EXPECT_EQ(mem_readd(vector), expected);

    MEM_SetPageHandler(top_page, 1, bios);
    PAGING_ClearTLB();
    MEM_A20_Enable(saved_a20);
}

/* Video memory writes charge (CPU_CycleMax * delay_ns * 3) / 4e6 cycles. The
   charge is cached; a stale one after a cycles change would shift guest
   timing. */
TEST(VgaMemoryDelay, ChargeFollowsCycleMax)
{
    const auto saved_max = CPU_CycleMax;
    const auto saved_ns = vga_memio_delay_ns;
    vga_memio_delay_ns = 1000;
    for (const Bits max : {Bits(100000), Bits(300000)}) {
        CPU_CycleMax = max;
        const auto before = CPU_Cycles;
        VGAMEM_USEC_write_delay();
        EXPECT_EQ(before - CPU_Cycles, (max * 1000 * 3) / (1000000 * 4));
        CPU_Cycles = before;
    }
    CPU_CycleMax = saved_max;
    vga_memio_delay_ns = saved_ns;
}

/* FPU memory loads read their operand through generated code; a 64-bit
   operand is read as two halves, which must not be swapped. */
TEST_F(DynrecTest, FpuLoadsReadMemoryOperands)
{
    mem_writed(DATA + 0x10, 0x00000000); // 2.5 as a double
    mem_writed(DATA + 0x14, 0x40040000);
    mem_writew(DATA + 0x18, 0xfffd);     // -3
    mem_writed(DATA + 0x1c, 0x40800000); // 4.0f

    Run({
        0xdb, 0xe3,             // fninit
        0xdd, 0x06, 0x10, 0x00, // fld qword [10h]
        0xdf, 0x06, 0x18, 0x00, // fild word [18h]
        0xd8, 0x06, 0x1c, 0x00, // fadd dword [1ch]
        0xde, 0xc9,             // fmulp st1,st
        0xdd, 0x1e, 0x20, 0x00, // fstp qword [20h]
    });

    EXPECT_EQ(mem_readd(DATA + 0x20), 0x00000000u); // 2.5 * (-3 + 4) = 2.5
    EXPECT_EQ(mem_readd(DATA + 0x24), 0x40040000u);
}

/* FPU memory stores write their result from generated code; a 64-bit
   result is written as two halves, which must not be swapped. */
TEST_F(DynrecTest, FpuStoresWriteMemoryOperands)
{
    mem_writew(DATA + 0x10, 0xfffd); // -3

    Run({
        0xdb, 0xe3,             // fninit
        0xdf, 0x06, 0x10, 0x00, // fild word [10h]
        0xd9, 0x16, 0x20, 0x00, // fst dword [20h]
        0xdd, 0x16, 0x24, 0x00, // fst qword [24h]
        0xdf, 0x16, 0x2c, 0x00, // fist word [2ch]
        0xdb, 0x1e, 0x30, 0x00, // fistp dword [30h]
    });

    EXPECT_EQ(mem_readd(DATA + 0x20), 0xc0400000u); // -3.0f
    EXPECT_EQ(mem_readd(DATA + 0x24), 0x00000000u); // -3.0
    EXPECT_EQ(mem_readd(DATA + 0x28), 0xc0080000u);
    EXPECT_EQ(mem_readw(DATA + 0x2c), 0xfffd);
    EXPECT_EQ(mem_readd(DATA + 0x30), 0xfffffffdu);
}

/* Flat 32-bit protected mode with the first 4 MiB mapped to themselves,
   except Missing, which is not present. */
const PhysPt PageDir = 0x10000, PageTable = 0x11000, Gdt = 0x12000, Idt = 0x13000;
const PhysPt Code = 0x20000, Handler = 0x21000, Stack = 0x30000, Missing = 0x40000;

class PagedDynrecTest : public DynrecTest {
protected:

    void SetUp() override
    {
        DynrecTest::SetUp();
        for (PhysPt page = 0; page < 0x400000; page += 4096) Map(page, page == Missing ? 0 : page);
        phys_writed(PageDir, PageTable | 3);
        for (unsigned i = 1; i < 1024; i++) phys_writed(PageDir + i * 4, 0);
        const uint32_t descriptors[] = {0, 0, 0x0000ffff, 0x00cf9a00, 0x0000ffff, 0x00cf9200};
        for (unsigned i = 0; i < 6; i++) phys_writed(Gdt + i * 4, descriptors[i]);
        phys_writed(Idt + 14 * 8, (0x08 << 16) | (Handler & 0xffff));
        phys_writed(Idt + 14 * 8 + 4, (Handler & 0xffff0000) | 0x8e00);

        saved_gdt = cpu.gdt;
        saved_idt = cpu.idt;
        saved_big = cpu.code.big;
        saved_stack_big = cpu.stack.big;
        saved_cpl = cpu.cpl;
        saved_with_paging = use_dynamic_core_with_paging;
        saved_decoder = cpudecoder;
        use_dynamic_core_with_paging = true;
        cpu.gdt.SetBase(Gdt);
        cpu.gdt.SetLimit(23);
        cpu.idt.SetBase(Idt);
        cpu.idt.SetLimit(0x7ff);
        CPU_SET_CRX(3, PageDir);
        CPU_SET_CRX(0, cpu.cr0 | CR0_PROTECTION | CR0_PAGING);
        cpu.cpl = 0;
        cpu.code.big = true;
        Segs.val[cs] = 0x08;
        Segs.phys[cs] = 0;
        CPU_SetSegGeneral(ds, 0x10);
        CPU_SetSegGeneral(es, 0x10);
        CPU_SetSegGeneral(ss, 0x10);
        reg_esp = Stack;
    }

    void TearDown() override
    {
        CPU_SET_CRX(0, saved_cr0);
        cpu.gdt = saved_gdt;
        cpu.idt = saved_idt;
        cpu.code.big = saved_big;
        cpu.stack.big = saved_stack_big;
        cpu.cpl = saved_cpl;
        cpudecoder = saved_decoder;
        use_dynamic_core_with_paging = saved_with_paging;
        DynrecTest::TearDown();
    }

    static void Map(PhysPt linear, PhysPt physical)
    {
        phys_writed(PageTable + (linear >> 12) * 4, physical ? physical | 3 : 0);
    }

    /* Writes through the mapping, which drops blocks compiled from the old bytes. */
    static void Write(PhysPt linear, std::vector<uint8_t> bytes)
    {
        for (size_t i = 0; i < bytes.size(); i++) mem_writeb(linear + i, bytes[i]);
    }

    /* Runs from linear address at until a "jmp $". */
    static void RunFrom(uint32_t at, Bits (*core)(void) = CPU_Core_Dynrec_Run)
    {
        reg_eip = at;
        for (int i = 0; i < 100 && (i == 0 || mem_readw(reg_eip) != 0xfeeb); i++) {
            CPU_Cycles = 100000;
            core();
        }
    }

    decltype(cpu.gdt) saved_gdt;
    decltype(cpu.idt) saved_idt;
    bool saved_big = false;
    bool saved_stack_big = false;
    Bitu saved_cpl = 0;
    bool saved_with_paging = false;
    CPU_Decoder * saved_decoder = nullptr;
};

#if C_DEBUG && (defined(__aarch64__) || defined(_M_ARM64)) && !defined(DRC_REGION_PROFILE)
class MmxTest : public PagedDynrecTest {
protected:
    void SetUp() override
    {
        PagedDynrecTest::SetUp();
        saved_arch = CPU_ArchitectureType;
        CPU_ArchitectureType = CPU_ARCHTYPE_PENTIUMII;
        FPU_FINIT();
    }

    void TearDown() override
    {
        CPU_ArchitectureType = saved_arch;
        FPU_FINIT();
        PagedDynrecTest::TearDown();
    }

    static std::vector<uint8_t> Stream(bool load, bool store)
    {
        std::vector<uint8_t> code;
        for (unsigned i = 0; load && i < 8; ++i)
            code.insert(code.end(), {0x0f, 0x6f, uint8_t(0x46 + 8*i), uint8_t(8*i)});
        for (unsigned i = 0; store && i < 8; ++i)
            code.insert(code.end(), {0x0f, 0x7f, uint8_t(0x47 + (load ? 8*(7-i) : 0)), uint8_t(8*i)});
        code.insert(code.end(), {0xeb, 0xfe});
        return code;
    }

    unsigned char saved_arch = 0;
};

TEST_F(MmxTest, MovqStreamsNoLongerExitAtEachInstruction)
{
    for (unsigned mode = 1; mode <= 3; ++mode) {
        const auto code = Stream(mode & 1, mode & 2);
        const PhysPt at = Code + 128*mode;
        Write(at, code);
        EXPECT_EQ(CPU_Core_Dynrec_TranslateAt(at), code.size());
        const auto bytes = CPU_Core_Dynrec_RegionBytesAt(at);
        EXPECT_GT(bytes, 0u);
        EXPECT_LE(bytes, (code.size() - 2) * 5);
    }
}

// Trace the RAM-hit path with CR0.EM/TS clear, cycles left and JNZ taken.
// Count from the first instruction revisited, including the backedge.
static unsigned TakenLoopWords(const uint32_t *const words, const Bitu count)
{
    unsigned visited[192] = {}, steps = 0, pc = 0;
    while (!visited[pc]) {
        visited[pc] = ++steps;
        const auto op = words[pc];
        if (pc + 1 == count) {
            EXPECT_EQ(op >> 26, 5u); // B to the linked block
            pc = 0;
        } else if ((op & 0xff00001f) == 0x34000000 || // CBZ w0, coprocessor available
                   (op & 0xff000000) == 0x35000000 || // CBNZ counter
                   (op & 0xff00001f) == 0x54000001 || // B.NE
                   (op & 0xff00001f) == 0x5400000c) { // B.GT
            pc += int32_t(op << 8) >> 13;
        } else {
            EXPECT_NE(op >> 26, 5u); // fell through to the wrong link
            ++pc;
        }
        if (pc >= count)
            return ~0u;
    }
    return steps + 1 - visited[pc];
}

static const std::vector<uint8_t> LinkedLoop = {
    0x83, 0xc0, 1,    // add eax,1
    0x39, 0xd0,       // cmp eax,edx
    0x74, 7,          // je exit
    0x83, 0xc3, 2,    // add ebx,2
    0x39, 0xcb,       // cmp ebx,ecx
    0x75, 0xf2,       // jne Code
    0xeb, 0xfe,
};

static void RunLinkedLoop(const int cycles, const PhysPt start = Code)
{
    reg_eax = reg_ebx = reg_ecx = reg_edx = 0;
    reg_eip = start;
    CPU_Cycles = cycles;
    CPU_Core_Dynrec_Run();
}

static void ExpectLinkedLoopBudget(const unsigned max_words)
{
    // Follow JE untaken, JNE taken and both direct links with cycles left.
    Bitu sizes[2] = {};
    const uint32_t *const blocks[] = {
        CPU_Core_Dynrec_LinkedWordsAt(Code, sizes[0]),
        CPU_Core_Dynrec_LinkedWordsAt(Code + 7, sizes[1]),
    };
    ASSERT_NE(blocks[0], nullptr);
    ASSERT_NE(blocks[1], nullptr);

    unsigned total = 0;
    unsigned skipped = 0;
    for (unsigned i = 0; i < 2; ++i) {
        const unsigned successor = 1 - i;
        const auto next = reinterpret_cast<uintptr_t>(blocks[successor]);
        Bitu pc = 0;
        for (;;) {
            ASSERT_LT(pc, sizes[i]);
            ASSERT_LE(++total, 96u);

            const auto op = blocks[i][pc];
            if (op >> 26 == 5) { // B
                const auto branch = reinterpret_cast<uintptr_t>(blocks[i] + pc);
                const auto target = branch + (int32_t(op << 6) >> 4);
                ASSERT_GE(target, next);
                ASSERT_LT(target, next + sizeof(uint32_t) * sizes[successor]);
                skipped += unsigned((target - next) / sizeof(uint32_t));
                break;
            }

            if ((op & 0xff00001f) == 0x54000001 || // B.NE
                (op & 0xff000000) == 0x35000000)   // CBNZ
                pc += int32_t(op << 8) >> 13;
            else
                ++pc;
        }
    }

    // Each direct link skips the successor's ordinary entry instructions.
    EXPECT_LE(total - skipped, max_words);
}

TEST_F(PagedDynrecTest, LinkedBranchesReloadedCyclesAndEipAtBothBlockBoundaries)
{
    Write(Code, LinkedLoop);
    RunLinkedLoop(60);
    ASSERT_EQ(reg_eip, Code);
    ASSERT_EQ(reg_eax, 10u);
    ASSERT_EQ(reg_ebx, 20u);
    ASSERT_EQ(CPU_Cycles, 0);

    ExpectLinkedLoopBudget(21);
}

TEST_F(PagedDynrecTest, LinkedUpdatesSpilledTheSameRegisterAtBothBranches)
{
    Write(Code, LinkedLoop);
    Write(Code + 7, {0x83, 0xc0, 2, 0x39, 0xc8}); // add eax,2; cmp eax,ecx
    RunLinkedLoop(60);
    ASSERT_EQ(reg_eip, Code);
    ASSERT_EQ(reg_eax, 30u);
    ASSERT_EQ(CPU_Cycles, 0);

    // Both successors update EAX. Neither link needs the intermediate store.
    ExpectLinkedLoopBudget(19);
}

TEST_F(PagedDynrecTest, LinkedTestEmittedAnUnnecessaryAndBeforeTheBranch)
{
    Write(Code, LinkedLoop);
    Write(Code + 10, {0x85, 0xdb}); // test ebx,ebx
    RunLinkedLoop(60);
    ASSERT_EQ(reg_eip, Code);
    ASSERT_EQ(reg_ebx, 20u);
    ASSERT_EQ(CPU_Cycles, 0);

    // CBNZ can consume EBX directly. The lazy result still needs EBX.
    ExpectLinkedLoopBudget(18);
}

TEST_F(PagedDynrecTest, LinkedFallthroughStoredFlagsOnlyTheTakenEdgeRead)
{
    Write(Code, LinkedLoop);
    Write(Code + 14, {0x9c, 0x5e, 0xeb, 0xfe}); // pushfd; pop esi
    RunLinkedLoop(60);
    ASSERT_EQ(reg_eip, Code);
    ASSERT_EQ(reg_eax, 10u);
    ASSERT_EQ(reg_ebx, 20u);

    // The fall-through ADD overwrites all flags. Only JE needs the CMP record.
    ExpectLinkedLoopBudget(21);

    // An interrupt before ADD still sees the completed comparison.
    reg_edx = 2;
    reg_eax = 0;
    reg_eip = Code;
    CPU_Cycles = 3;
    CPU_Core_Dynrec_Run();
    ASSERT_EQ(reg_eip, Code + 7);
    RunFrom(Code + 14);
    EXPECT_EQ(reg_esi & FMASK_TEST, FLAG_CF | FLAG_SF | FLAG_AF | FLAG_PF);

    // Take JE with cycles left so the target can read the flags immediately.
    reg_edx = 1;
    reg_eax = 0;
    RunFrom(Code);
    EXPECT_EQ(reg_esi & FMASK_TEST, FLAG_ZF | FLAG_PF);
}

TEST_F(PagedDynrecTest, ComparisonWasLostBeforeTheNextBlockOverwroteFlags)
{
    Write(Handler, {0x9c, 0x5e, 0xeb, 0xfe}); // pushfd; pop esi
    const auto check = [](const PhysPt at, const std::vector<uint8_t> &prefix, const int cycles) {
        Write(at, prefix);
        const PhysPt boundary = at + prefix.size();
        Write(boundary, {0x31, 0xdb, 0x9c, 0x5e, 0xeb, 0xfe}); // xor ebx,ebx; pushfd; pop esi
        for (const uint32_t eax : {1u, 3u}) {
            reg_eax = eax;
            reg_edx = 2;
            reg_eip = at;
            CPU_Cycles = cycles;
            CPU_Core_Dynrec_Run();
            ASSERT_EQ(reg_eip, boundary);
            ASSERT_EQ(CPU_Cycles, 0);

            // The guest can receive an interrupt here, before XOR kills the flags.
            RunFrom(Handler);
            const auto expected = eax == 1 ? FLAG_CF | FLAG_SF | FLAG_AF | FLAG_PF : 0u;
            EXPECT_EQ(reg_esi & FMASK_TEST, expected) << at;
        }
    };

    // STI allows one more instruction before checking for interrupts.
    check(Code, {0x39, 0xd0, 0xfb, 0x90}, 3);                 // cmp eax,edx; sti; nop
    check(Code + 32, {0x39, 0xd0, 0x74, 4, 0xfb, 0x90}, 4); // cmp eax,edx; je past XOR; sti; nop

    // The decoder can see beyond the 32-instruction block limit.
    std::vector<uint8_t> straight = {0x39, 0xd0};
    straight.insert(straight.end(), 31, 0x90);
    check(Code + 64, straight, 32);

    std::vector<uint8_t> fallthrough = {0x39, 0xd0, 0x74, 34}; // je past XOR
    fallthrough.insert(fallthrough.end(), 32, 0x90);
    check(Code + 128, fallthrough, 34);

    std::vector<uint8_t> taken = {0x39, 0xd0, 0x75, 2, 0x9c, 0x5e}; // jne over pushfd; pop esi
    taken.insert(taken.end(), 32, 0x90);
    check(Code + 192, taken, 34);
}

struct LinkedReadObserver : PageHandler {
    uint32_t ip = 0;
    uint32_t eax = 0;
    uint32_t ecx = 0;
    unsigned reads = 0;

    uint32_t readd(PhysPt) override
    {
        ip = reg_eip;
        eax = reg_eax;
        ecx = reg_ecx;
        ++reads;
        return 7;
    }
};

TEST_F(PagedDynrecTest, LinkedLoadHandlerSawStaleDestinationBeforeOverwrite)
{
    // EAX and ECX share a store pair. Only EAX is written by the successor.
    Write(Code, {
        0x83, 0xc1, 2,    // add ecx,2
        0x83, 0xc0, 1,    // add eax,1
        0x39, 0xd0,       // cmp eax,edx
        0x74, 7,          // je exit
        0x8b, 0x46, 4,    // mov eax,[esi+4]
        0x39, 0xd0,       // cmp eax,edx
        0x75, 0xef,       // jne Code
        0xeb, 0xfe,
    });
    reg_esi = 0x50000;
    mem_writed(reg_esi + 4, 1);
    RunLinkedLoop(70);
    ASSERT_EQ(reg_eax, 1u);

    LinkedReadObserver handler;
    auto *const old = MEM_GetPageHandler(0x70);
    MEM_SetPageHandler(0x70, 1, &handler);
    PAGING_LinkPage(0x70, 0x70);
    reg_esi = 0x70000;
    RunLinkedLoop(14);
    EXPECT_EQ(handler.reads, 2u);
    EXPECT_EQ(handler.eax, 8u);
    EXPECT_EQ(handler.ecx, 4u);
    EXPECT_EQ(reg_eax, 7u);
    EXPECT_EQ(reg_eip, Code);
    EXPECT_EQ(CPU_Cycles, 0);

    // Replacing the destination must restore the incoming EAX store.
    mem_writeb(Code + 11, 0x5e); // mov ebx,[esi+4]
    RunLinkedLoop(70);
    MEM_SetPageHandler(0x70, 1, old);
    PAGING_ClearTLB();

    EXPECT_EQ(handler.eax, 10u);
    EXPECT_EQ(handler.ecx, 20u);
    EXPECT_EQ(reg_eax, 10u);
    EXPECT_EQ(reg_ebx, 7u);
    EXPECT_EQ(reg_eip, Code);
    EXPECT_EQ(CPU_Cycles, 0);
}

TEST_F(PagedDynrecTest, LinkedHandlerSeesBlockIpAndResumesAtTheCorrectBranch)
{
    LinkedReadObserver handler;
    Write(Code, LinkedLoop);
    Write(Code + 7, {0x8b, 0x5e, 4}); // mov ebx,[esi+4]
    reg_esi = 0x50000;
    mem_writed(reg_esi + 4, 1);
    RunLinkedLoop(60);

    // Re-enter the same linear code with a different CS base.
    Segs.phys[cs] = 0x100;
    const uint32_t ip = Code - Segs.phys[cs];
    auto *const old = MEM_GetPageHandler(0x70);
    MEM_SetPageHandler(0x70, 1, &handler);
    PAGING_LinkPage(0x70, 0x70);
    reg_esi = 0x70000;
    RunLinkedLoop(15, ip);
    MEM_SetPageHandler(0x70, 1, old);
    PAGING_ClearTLB();

    EXPECT_EQ(handler.reads, 2u);
    EXPECT_EQ(handler.ip, ip + 7);
    EXPECT_EQ(handler.eax, 2u);
    EXPECT_EQ(reg_eip, ip + 7);
    EXPECT_EQ(reg_ebx, 7u);
    EXPECT_EQ(reg_eax, 3u);
    EXPECT_EQ(CPU_Cycles, 0);
}

TEST_F(PagedDynrecTest, LinkedBranchesStopAtEveryOriginalCycleBoundary)
{
    Write(Code, LinkedLoop);
    Write(Handler, {0x9c, 0x5e, 0xeb, 0xfe}); // pushfd; pop esi
    RunLinkedLoop(60);
    for (int cycles = 1; cycles <= 18; ++cycles) {
        RunLinkedLoop(cycles);
        const unsigned blocks = (cycles + 2) / 3;
        EXPECT_EQ(reg_eip, blocks % 2 ? Code + 7 : Code) << cycles;
        EXPECT_EQ(reg_eax, (blocks + 1) / 2);
        EXPECT_EQ(reg_ebx, (blocks / 2) * 2);
        EXPECT_EQ(CPU_Cycles, cycles - 3 * int(blocks));
        RunFrom(Handler);
        const unsigned result = blocks % 2 ? reg_eax : reg_ebx;
        EXPECT_EQ(reg_esi & FMASK_TEST, result == 3 || result == 6 ? FLAG_PF : 0u) << cycles;
    }

    // Take the other edge of the first comparison with no cycles left.
    reg_eax = 0;
    reg_edx = 1;
    reg_eip = Code;
    CPU_Cycles = 3;
    CPU_Core_Dynrec_Run();
    ASSERT_EQ(reg_eip, Code + 14);
    EXPECT_EQ(CPU_Cycles, 0);
    RunFrom(Handler);
    EXPECT_EQ(reg_esi & FMASK_TEST, FLAG_ZF | FLAG_PF);
}

TEST_F(PagedDynrecTest, LinkedBranchPublishesCyclesWhenItsTargetIsRewritten)
{
    Write(Code, LinkedLoop);
    RunLinkedLoop(60);
    Bitu count = 0;
    const auto *const source = CPU_Core_Dynrec_LinkedWordsAt(Code + 7, count);
    ASSERT_NE(source, nullptr);
    mem_writeb(Code + 2, 5); // add eax,5
    ASSERT_EQ(CPU_Core_Dynrec_LinkedWordsAt(Code + 7, count), source);
    RunLinkedLoop(3, Code + 7);
    EXPECT_EQ(reg_eip, Code);
    EXPECT_EQ(reg_eax, 0u);
    EXPECT_EQ(CPU_Cycles, 0);
    RunLinkedLoop(12);
    EXPECT_EQ(reg_eax, 10u);
    EXPECT_EQ(reg_ebx, 4u);
    EXPECT_EQ(CPU_Cycles, 0);
}

TEST_F(PagedDynrecTest, FaultAtLinkedTargetChargesPrecedingBlockOnce)
{
    Write(Code, LinkedLoop);
    Write(Code + 7, {0x8b, 0x5e, 4}); // mov ebx,[esi+4]
    Write(Handler, {0x31, 0xff, 0xeb, 0xfe});
    reg_esi = 0x50000;
    mem_writed(reg_esi + 4, 1);
    RunLinkedLoop(60);
    ASSERT_EQ(reg_eax, 10u);
    reg_esi = Missing - 4;
    RunLinkedLoop(4);
    ASSERT_EQ(reg_eip, Handler);
    EXPECT_EQ(mem_readd(reg_esp + 4), Code + 7);
    EXPECT_EQ(paging.cr2, Missing);
    EXPECT_EQ(CPU_Cycles, 0);
    EXPECT_EQ(reg_eax, 1u);
    EXPECT_EQ(reg_ebx, 0u);
}

TEST_F(PagedDynrecTest, LinkedBranchesKeepCycleCheckOnOrdinaryAndRemappedTargets)
{
    for (const PhysPt at : {Code, Code + 0xfe0}) {
        const PhysPt target = at + 32;
        Write(at, {0x83, 0xc0, 1, 0x39, 0xd0, 0x75, 25, 0xeb, 0xfe});
        Write(target, {0xbb, 17, 0, 0, 0, 0xeb, 0xfe}); // mov ebx,17; jmp $
        for (unsigned i = 0; i < 3; ++i) {
            RunLinkedLoop(5, at);
            ASSERT_EQ(reg_ebx, 17u);
            ASSERT_EQ(reg_eip, target + 5);
        }
        RunLinkedLoop(2, at);
        EXPECT_EQ(reg_eip, target);
        EXPECT_EQ(reg_ebx, 0u);
        EXPECT_EQ(CPU_Cycles, -1);
        if (target % 4096 == 0) {
            Map(target, 0x81000);
            PAGING_ClearTLB();
            Write(target, {0xbb, 42, 0, 0, 0, 0xeb, 0xfe});
            RunLinkedLoop(5, at);
            EXPECT_EQ(reg_ebx, 42u);
            EXPECT_EQ(CPU_Cycles, 0);
        }
    }
}

static const std::vector<uint8_t> IndexedLoop = {
    0x8b, 0x03,       // mov eax,[ebx]
    0x03, 0x06,       // add eax,[esi]
    0x89, 0x02,       // mov [edx],eax
    0x83, 0xc6, 4,    // add esi,4
    0x39, 0xfe,       // cmp esi,edi
    0x75, 0xf3,       // jne Code
    0x9c, 0x59, 0xeb, 0xfe,
};

TEST_F(PagedDynrecTest, IndexedLoopPublishedCompareFlagsOnEveryRamHit)
{
    Write(Code, IndexedLoop);
    uint32_t words[192] = {};
    const auto count = CPU_Core_Dynrec_BranchWordsAt(Code, words, 192);
    ASSERT_GT(count, 0u);
    // Both pages hit and the cycle budget stays in a register.
    EXPECT_LE(TakenLoopWords(words, count), 19u);
}

TEST_F(PagedDynrecTest, IndexedFaultDistinguishesEntryFlagsFromPreviousComparison)
{
    Write(Code - 4, {0x31, 0xc9, 0xeb, 0}); // xor ecx,ecx; jmp Code
    Write(Code, IndexedLoop);
    Write(Handler, {0xeb, 0xfe});
    for (const bool repeat : {false, true}) {
        reg_esp = Stack;
        reg_ebx = 0x50000;
        reg_edx = 0x60000;
        reg_esi = repeat ? Missing - 4 : Missing;
        reg_edi = Missing + 4;
        mem_writed(reg_ebx, 17);
        mem_writed(reg_edx, 0);
        mem_writed(Missing - 4, 25);
        RunFrom(Code - 4);
        ASSERT_EQ(reg_eip, Handler);
        EXPECT_EQ(mem_readd(reg_esp + 4), Code + 2);
        EXPECT_EQ(mem_readd(reg_esp + 12) & FMASK_TEST,
                  repeat ? FLAG_CF | FLAG_SF | FLAG_AF | FLAG_PF : FLAG_ZF | FLAG_PF);
        EXPECT_EQ(mem_readd(reg_edx), repeat ? 42u : 0u);
        EXPECT_EQ(reg_eax, 17u);
        EXPECT_EQ(reg_esi, Missing);
    }
}

TEST_F(PagedDynrecTest, IndexedLoopPublishesComparisonAtInterruptAndFallthrough)
{
    Write(Code, IndexedLoop);
    Write(Handler, {0x9c, 0x59, 0xeb, 0xfe}); // pushfd; pop ecx
    reg_ebx = 0x50000;
    reg_edx = 0x60000;
    reg_esi = 0x70000;
    reg_edi = reg_esi + 12;
    mem_writed(reg_ebx, 10);
    for (unsigned i = 0; i < 3; ++i) mem_writed(reg_esi + 4*i, i);
    mem_writed(reg_edx, 0);
    reg_eip = Code;
    CPU_Cycles = 12;
    CPU_Core_Dynrec_Run();
    ASSERT_EQ(reg_eip, Code);
    EXPECT_EQ(CPU_Cycles, 0);
    EXPECT_EQ(mem_readd(reg_edx), 11u);
    RunFrom(Handler);
    EXPECT_EQ(reg_ecx & FMASK_TEST, FLAG_CF | FLAG_SF | FLAG_AF | FLAG_PF);
    Map(0x70000, 0x81000);
    PAGING_ClearTLB();
    phys_writed(0x81008, 32);
    RunFrom(Code);
    EXPECT_EQ(mem_readd(reg_edx), 42u);
    EXPECT_EQ(reg_ecx & FMASK_TEST, FLAG_ZF | FLAG_PF);
}

TEST_F(PagedDynrecTest, IndexedFaultChargesCompletedIterationsBeforeHandlerEntry)
{
    Write(Code, IndexedLoop);
    Write(Handler, {0x31, 0xff, 0xeb, 0xfe}); // xor edi,edi; jmp $
    reg_ebx = 0x50000;
    reg_edx = 0x60000;
    reg_esi = Missing - 8;
    reg_edi = Missing + 4;
    mem_writed(reg_ebx, 10);
    mem_writed(reg_edx, 0);
    mem_writed(reg_esi, 1);
    mem_writed(reg_esi + 4, 2);
    reg_eip = Code;
    CPU_Cycles = 13; // two six-instruction iterations, then the fault at instruction two
    CPU_Core_Dynrec_Run();
    ASSERT_EQ(reg_eip, Handler);
    EXPECT_EQ(CPU_Cycles, -1);
    EXPECT_EQ(reg_edi, Missing + 4);
    EXPECT_EQ(mem_readd(reg_esp + 4), Code + 2);
    EXPECT_EQ(mem_readd(reg_edx), 12u);
}

TEST_F(PagedDynrecTest, IndexedLoopHonorsCycleChangesByPageHandlerOnEitherExit)
{
    struct Timer : PageHandler {
        int seen = 0;
        uint32_t readd(PhysPt) override
        {
            seen = CPU_Cycles;
            CPU_Cycles = 5;
            return 32;
        }
    } timer;
    Write(Code, IndexedLoop);
    auto *const old = MEM_GetPageHandler(0x71);
    MEM_SetPageHandler(0x71, 1, &timer);
    PAGING_LinkPage(0x71, 0x71);
    for (bool taken : {false, true}) {
        timer.seen = 0;
        reg_ebx = 0x50000;
        reg_edx = 0x60000;
        reg_esi = 0x70ff8;
        reg_edi = taken ? 0x71008 : 0x71004;
        mem_writed(reg_ebx, 10);
        mem_writed(reg_edx, 0);
        mem_writed(reg_esi, 1);
        mem_writed(reg_esi + 4, 2);
        reg_eip = Code;
        CPU_Cycles = 24;
        CPU_Core_Dynrec_Run();
        EXPECT_EQ(timer.seen, 12);
        EXPECT_EQ(CPU_Cycles, -1);
        EXPECT_EQ(reg_eip, taken ? Code : Code + 13);
        EXPECT_EQ(mem_readd(reg_edx), 42u);
    }
    MEM_SetPageHandler(0x71, 1, old);
    PAGING_ClearTLB();
}

static const std::vector<uint8_t> IndexedStores = {
    0x89, 0x04, 0xb3,       // mov [ebx+esi*4],eax
    0x89, 0x54, 0xb3, 4,    // mov [ebx+esi*4+4],edx
    0x83, 0xc6, 2,          // add esi,2
    0x39, 0xfe,             // cmp esi,edi
    0x75, 0xf2,             // jne Code
    0x9c, 0x59, 0xeb, 0xfe,
};

TEST_F(PagedDynrecTest, AdjacentIndexedStoresRepeatedAddressAndPageChecks)
{
    Write(Code, IndexedStores);
    uint32_t words[192] = {};
    const auto count = CPU_Core_Dynrec_BranchWordsAt(Code, words, 192);
    ASSERT_GT(count, 0u);
    EXPECT_LE(TakenLoopWords(words, count), 17u);
}

TEST_F(PagedDynrecTest, IndexedStoresFaultInOrderOnTheNextIteration)
{
    Write(Code, IndexedStores);
    Write(Handler, {0xeb, 0xfe});
    reg_ebx = Missing - 20;
    reg_esi = 2;
    reg_edi = 6;
    reg_eax = 17;
    reg_edx = 25;
    for (unsigned i = 1; i <= 3; ++i) mem_writed(Missing - 4*i, 0);
    RunFrom(Code);
    ASSERT_EQ(reg_eip, Handler);
    EXPECT_EQ(paging.cr2, Missing);
    EXPECT_EQ(mem_readd(reg_esp + 4), Code + 3);
    EXPECT_EQ(mem_readd(reg_esp + 12) & FMASK_TEST, FLAG_CF | FLAG_SF | FLAG_AF);
    EXPECT_EQ(reg_esi, 4u);
    EXPECT_EQ(mem_readd(Missing - 12), 17u);
    EXPECT_EQ(mem_readd(Missing - 8), 25u);
    EXPECT_EQ(mem_readd(Missing - 4), 17u);
}

TEST_F(MmxTest, CountedTransfersFitFiveArmInstructionsPerGuest)
{
    for (unsigned mode = 1; mode <= 3; ++mode) {
        auto code = Stream(mode & 1, mode & 2);
        code.resize(code.size() - 2);
        const auto transfers = code.size()/4;
        code.insert(code.end(), {0x83, uint8_t(mode == 2 ? 0xc7 : 0xc6), 64, 0x49,
                                 0x75, uint8_t(-int(code.size()) - 6), 0x9c, 0x5b, 0xeb, 0xfe});
        const PhysPt at = Code + 128*mode;
        Write(at, code);
        uint32_t words[192] = {};
        const auto count = CPU_Core_Dynrec_BranchWordsAt(at, words, 192);
        ASSERT_GT(count, 0u);
        // Each transfer needs two instructions plus a share of the
        // page guard. Allow 31 for setup, address arithmetic and control.
        EXPECT_LE(TakenLoopWords(words, count), 3*transfers + 31) << mode;
    }
}

TEST_F(MmxTest, CountedTransfersKeepCarryAndCounterFlagsOnEveryExit)
{
    Write(Code, {
        0x0f, 0x6f, 0x06,    // movq mm0,[esi]
        0x0f, 0x6f, 0x4e, 8, // movq mm1,[esi+8]
        0x83, 0xc7, 64,      // add edi,64
        0x49,                // dec ecx
        0x75, 0xf3,          // jnz Code
        0x9c, 0x5b,          // pushfd; pop ebx
        0xeb, 0xfe,
    });
    Write(Handler, {0x9c, 0x5b, 0xeb, 0xfe});
    reg_esi = 0x50000;
    mem_writed(reg_esi, 12);
    for (int trips = 1; trips <= 4; ++trips) {
        for (const uint32_t initial : {4u, 0x80000001u}) {
            reg_ecx = initial;
            reg_edi = 0xffffff80;
            reg_eip = Code;
            CPU_Cycles = 5 * trips - 1;
            CPU_Core_Dynrec_Run();
            const uint32_t result = initial - trips;
            ASSERT_EQ(reg_eip, result ? Code : Code + 13);
            ASSERT_EQ(CPU_Cycles, -1);
            EXPECT_EQ(reg_ecx, result);
            EXPECT_EQ(reg_edi, 0xffffff80u + trips*64);
            RunFrom(Handler);
            EXPECT_EQ(bool(reg_ebx & FLAG_CF), trips == 2);
            EXPECT_EQ(bool(reg_ebx & FLAG_ZF), result == 0);
            EXPECT_EQ(bool(reg_ebx & FLAG_SF), result >= 0x80000000u);
            EXPECT_EQ(bool(reg_ebx & FLAG_OF), result == 0x7fffffffu);
            EXPECT_EQ(bool(reg_ebx & FLAG_AF), (result & 15) == 15);
        }
    }
}

TEST_F(MmxTest, NextIterationFaultSeesCompletedCounterAndCarry)
{
    Write(Code, {0x0f, 0x6f, 0x06, 0x0f, 0x6f, 0x4e, 8, // movq mm0,[esi]; movq mm1,[esi+8]
                 0x83, 0xc6, 16, 0x49, 0x75, 0xf3, 0xeb, 0xfe});
    Write(Handler, {0xeb, 0xfe});
    reg_esi = Missing - 16;
    mem_writed(reg_esi, 42);
    reg_ecx = 0x80000000;
    RunFrom(Code);
    ASSERT_EQ(reg_eip, Handler);
    EXPECT_EQ(mem_readd(reg_esp + 4), Code);
    EXPECT_EQ(reg_ecx, 0x7fffffffu);
    EXPECT_EQ(reg_esi, Missing);
    EXPECT_EQ(mem_readd(reg_esp + 12) & FMASK_TEST, FLAG_AF | FLAG_PF | FLAG_OF);
}

TEST_F(MmxTest, InPlaceReversePreservesBothHalvesAndSetsX87Tags)
{
    Write(Code, Stream(true, true));
    for (const PhysPt at : {0x50001u, 0x50fdcu}) {
        Map(0x51000, 0x61000);
        PAGING_ClearTLB();
        reg_esi = reg_edi = at;
        for (unsigned i = 0; i < 16; ++i) mem_writed(at + 4*i, 0xa1230000 + i);
        FPU_FINIT();
        fpu.sw.reg = 0x7900;
        RunFrom(Code);
        ASSERT_EQ(reg_eip, Code + 64);
        EXPECT_EQ(fpu.sw.reg, 0x4100);
        for (unsigned i = 0; i < 8; ++i) {
            EXPECT_TRUE(fpu.regvalid[i]);
            EXPECT_TRUE(fpu.use80[i]);
            EXPECT_EQ(reg_mmx[i]->fpu.e, 0xffff);
            EXPECT_EQ(mem_readd(at + 8*i), 0xa1230000u + 2*(7-i));
            EXPECT_EQ(mem_readd(at + 8*i + 4), 0xa1230001u + 2*(7-i));
        }
    }
}

TEST_F(MmxTest, SplitLoadRestartsAfterEarlierMoveWithoutChangingDestination)
{
    reg_esi = Missing - 12;
    mem_writed(reg_esi, 0x12345678);
    mem_writed(reg_esi + 4, 0x9abcdef0);
    reg_mmx[1]->q = 0xdeadbeef;
    Write(Handler, {0xeb, 0xfe});
    Write(Code, {0x0f, 0x6f, 0x06, 0x0f, 0x6f, 0x4e, 8, 0xeb, 0xfe});
    RunFrom(Code);
    ASSERT_EQ(reg_eip, Handler);
    EXPECT_EQ(paging.cr2, Missing);
    EXPECT_EQ(mem_readd(reg_esp + 4), Code + 3);
    EXPECT_EQ(reg_mmx[0]->q, 0x9abcdef012345678ull);
    EXPECT_EQ(reg_mmx[1]->q, 0xdeadbeefu);
}

TEST_F(MmxTest, DwordAlignedMoveUsesBothPageMappings)
{
    reg_esi = 0x50ffc;
    reg_edi = 0x60ffc;
    Map(0x51000, 0x52000);
    Map(0x61000, 0x62000);
    PAGING_ClearTLB();
    mem_writed(reg_esi, 9);
    phys_writed(0x51000, 10);
    phys_writed(0x52000, 11);
    mem_writed(reg_edi, 0);
    phys_writed(0x61000, 12);
    phys_writed(0x62000, 13);
    Write(Code, {0x0f, 0x6f, 0x06, 0x0f, 0x7f, 0x07, 0xeb, 0xfe});
    RunFrom(Code);
    EXPECT_EQ(mem_readd(reg_edi), 9u);
    EXPECT_EQ(phys_readd(0x61000), 12u);
    EXPECT_EQ(phys_readd(0x62000), 11u);
}

TEST_F(MmxTest, CachedMoveChecksCr0BeforeTouchingMemoryOrTags)
{
    Write(Code, {0x0f, 0x6f, 0x06, 0xeb, 0xfe});
    Write(Handler, {0xeb, 0xfe});
    reg_esi = 0x50000;
    mem_writed(reg_esi, 7);
    RunFrom(Code);
    for (unsigned vector : {7u, 6u}) {
        phys_writed(Idt + vector*8, (0x08 << 16) | (Handler & 0xffff));
        phys_writed(Idt + vector*8 + 4, (Handler & 0xffff0000) | 0x8e00);
        FPU_FINIT();
        reg_esi = Missing;
        reg_esp = Stack;
        cpu.cr0 |= vector == 7 ? CR0_TASKSWITCH : CR0_FPUEMULATION;
        RunFrom(Code);
        ASSERT_EQ(reg_eip, Handler);
        EXPECT_EQ(mem_readd(reg_esp), Code);
        EXPECT_FALSE(fpu.regvalid[0]);
    }
}

TEST_F(MmxTest, OlderCpuAndMandatoryPrefixesStayWithInterpreter)
{
    CPU_ArchitectureType = CPU_ARCHTYPE_PENTIUM;
    Write(Code, Stream(true, false));
    // An unsupported opcode must stop before fetching a possibly unmapped ModR/M.
    EXPECT_EQ(CPU_Core_Dynrec_TranslateAt(Code), 2u);
    EXPECT_EQ(CPU_Core_Dynrec_RegionBytesAt(Code), 0u);
    CPU_ArchitectureType = CPU_ARCHTYPE_PENTIUM4;
    for (uint8_t prefix : {0x66, 0xf2, 0xf3}) {
        Write(Code, {prefix, 0x0f, 0x6f, 0x06, 0xeb, 0xfe});
        EXPECT_EQ(CPU_Core_Dynrec_RegionBytesAt(Code), 0u);
    }
}

TEST_F(MmxTest, StoreHandlerRemapsEarlierReadRange)
{
    struct Remap : PageHandler {
        std::vector<uint32_t> words;
        void writed(PhysPt, uint32_t value) override
        {
            words.push_back(value);
            PAGING_LinkPage(0x50, 0x60);
        }
    } handler;
    reg_esi = 0x50000;
    reg_edi = 0x70000;
    mem_writed(reg_esi, 1);
    mem_writed(reg_esi + 4, 2);
    mem_writed(reg_esi + 8, 3);
    phys_writed(0x60008, 4);
    phys_writed(0x6000c, 5);
    Write(Code, {
        0x0f, 0x6f, 0x06,    // movq mm0,[esi]
        0x0f, 0x7f, 0x07,    // movq [edi],mm0
        0x0f, 0x6f, 0x4e, 8, // movq mm1,[esi+8]
        0xeb, 0xfe,
    });
    auto *const old = MEM_GetPageHandler(0x70);
    MEM_SetPageHandler(0x70, 1, &handler);
    PAGING_LinkPage(0x70, 0x70);
    RunFrom(Code);
    MEM_SetPageHandler(0x70, 1, old);
    PAGING_ClearTLB();
    EXPECT_EQ(handler.words, (std::vector<uint32_t>{1, 2}));
    EXPECT_EQ(reg_mmx[1]->q, 0x500000004ull);
}

TEST_F(MmxTest, StoreReplacesFollowingCodeBeforeItExecutes)
{
    reg_edi = Code + 3;
    reg_mmx[0]->q = 0x90feeb0000002ab8ull; // mov eax,42; jmp $
    Write(Code, {0x0f, 0x7f, 0x07, 0xb8, 5, 0, 0, 0, 0xeb, 0xfe, 0x90});
    RunFrom(Code);
    EXPECT_EQ(reg_eip, Code + 8);
    EXPECT_EQ(reg_eax, 42u);
}

TEST_F(MmxTest, MovqResetsTopBetweenX87OperationsAndEmmsEmptiesTags)
{
    reg_esi = 0x50000;
    mem_writed(reg_esi, 1);
    Write(Code, {
        0xd9, 0xe8,        // fld1
        0x0f, 0x6f, 0x06,  // movq mm0,[esi]
        0xdf, 0xe0,        // fnstsw ax
        0x0f, 0x77,        // emms
        0xd9, 0xe8,        // fld1
        0xeb, 0xfe,
    });
    RunFrom(Code);
    EXPECT_EQ(reg_ax & 0x3800u, 0u);
    EXPECT_EQ(fpu.sw.top, 7u);
    for (unsigned i = 0; i < 8; ++i) EXPECT_EQ(fpu.regvalid[i], i == 7);
}

TEST_F(PagedDynrecTest, NarrowBranchesAvoidRedundantFlagAndMemoryTraffic)
{
    // Include both links and the entry and cycle checks in each budget.
    const auto check = [](PhysPt at, std::vector<uint8_t> code, unsigned limit) {
        code.insert(code.end(), {0x9c, 0x5b, 0xeb, 0xfe});
        Write(at, code);
        uint32_t words[96] = {};
        const auto count = CPU_Core_Dynrec_BranchWordsAt(at, words, 96);
        ASSERT_GT(count, 0u);
        EXPECT_LE(count, limit);
    };
    check(Code, {0xf6, 0xc4, 0x41, 0x74, 2}, 21); // test ah,41h; jz
    check(Code + 32, {0x38, 0x1c, 0x07, 0x75, 2}, 32); // cmp [edi+eax],bl; jnz
    check(Code + 64, {0x66, 0x8b, 0x2c, 0x5f, // mov bp,[edi+ebx*2]
                      0x3b, 0x6c, 0x24, 0x1c, 0x76, 2}, 44); // cmp ebp,[esp+1ch]; jbe
    check(Code + 96, {0xf6, 0xc2, 1, 0x8b, 0x6e, 4, 0x74, 2}, 32); // test dl,1; mov ebp,[esi+4]; jz
    check(Code + 128, {0x83, 0xe2, 1, 0x74, 2}, 24); // and edx,1; jz
    check(Code + 160, {0x38, 0xdc, 0x75, 1, 0x90}, 23); // cmp ah,bl; jnz over nop
}

TEST_F(PagedDynrecTest, OrdinaryBranchDuplicatedTheFlagRecordAtBothExits)
{
    const auto cost = [](const PhysPt at, const bool overwrite) {
        Write(at, {
            0xd9, 0x01,             // fld dword [ecx]
            0xd8, 0x19,             // fcomp dword [ecx]
            0xdf, 0xe0,             // fnstsw ax
            0xf6, 0xc4, 0x41,       // test ah,41h
            0x74, 2,                // jz read_flags
            0x90, 0x90,             // nop; nop
            0x9c, 0x5e, 0xeb, 0xfe, // read_flags: pushfd; pop esi
        });
        if (overwrite)
            Write(at + 11, {0x01, 0xd8}); // add eax,ebx
        uint32_t words[192] = {};
        return CPU_Core_Dynrec_BranchWordsAt(at, words, 192);
    };

    // Both exits can interrupt at the next block entry, before ADD executes.
    const auto both_read = cost(Code, false);
    const auto taken_reads = cost(Code + 32, true);
    ASSERT_GT(both_read, 0u);
    ASSERT_GT(taken_reads, 0u);
    EXPECT_LE(taken_reads, both_read);
}

TEST_F(PagedDynrecTest, MixedAddressesLoadedTheGuardedSegmentTwice)
{
    Segs.phys[ds] = 0x10000;
    Write(Code, {
        0x8b, 0x07,                  // mov eax,[edi]
        0x3b, 0x05, 0, 0, 2, 0,     // cmp eax,[20000h]
        0x75, 2, 0x9c, 0x59, 0xeb, 0xfe,
    });
    uint32_t words[64] = {};
    const auto count = CPU_Core_Dynrec_BranchWordsAt(Code, words, 64);
    ASSERT_GT(count, 0u);
    unsigned reads = 0;
    const auto offset = uintptr_t(&Segs.phys[ds]) - uintptr_t(&cpu_regs);
    for (Bitu i = 0; i < count; ++i)
        reads += (words[i] & ~31u) == (0xb9400280u | (offset << 8)); // ldr wN,[x20,#offset]
    EXPECT_EQ(reads, 1u);
}

TEST_F(PagedDynrecTest, IndexedAccessesRebuiltTheSameLargeDisplacement)
{
    const auto cost = [](PhysPt at, uint8_t high) {
        Write(at, {
            0x8a, 0x86, 0x55, 0, high, 0, // mov al,[esi+disp]
            0x8a, 0x8f, 0x59, 0, high, 0, // mov cl,[edi+disp+4]
            0x8a, 0x93, 0x5d, 0, high, 0, // mov dl,[ebx+disp+8]
            0x39, 0xf7, 0x75, 2, 0x9c, 0x59, 0xeb, 0xfe,
        });
        uint32_t words[96] = {};
        return CPU_Core_Dynrec_BranchWordsAt(at, words, 96);
    };
    const auto small = cost(Code, 0);
    const auto large = cost(Code + 32, 0x31);
    ASSERT_GT(small, 0u);
    ASSERT_GT(large, 0u);
    EXPECT_LE(large, small + 1);
}

TEST_F(PagedDynrecTest, BranchExitsWroteAdjacentGuestRegistersOneAtATime)
{
    Write(Code, {
        0x89, 0xf0, 0x89, 0xf9, // mov eax,esi; mov ecx,edi
        0x89, 0xea, 0x89, 0xe3, // mov edx,ebp; mov ebx,esp
        0x39, 0xd8, 0x75, 2,    // cmp eax,ebx; jne
        0x9c, 0x59, 0xeb, 0xfe,
    });
    uint32_t words[64] = {};
    const auto count = CPU_Core_Dynrec_BranchWordsAt(Code, words, 64);
    ASSERT_GT(count, 0u);
    // Both exits write four consecutive GPRs. Allow two stores per exit.
    unsigned stores = 0;
    for (Bitu i = 0; i < count; ++i) {
        const auto w = words[i];
        if ((w & 0xffffe3e0u) == 0xb9000280u || // str wN,[x20,#0..28]
            (w & 0xfffc03e0u) == 0x29000280u)   // stp wN,wM,[x20,#0..28]
            ++stores;
    }
    EXPECT_EQ(stores, 4u);
}

TEST_F(PagedDynrecTest, CounterBranchesNeedAtMostOneCallToPreserveCarry)
{
    for (unsigned i = 0; i < 2; ++i) {
        const PhysPt at = Code + i * 32;
        Write(at, {uint8_t(i ? 0x49 : 0x41), 0x75, 2, 0x9c, 0x59, 0xeb, 0xfe});
        uint32_t words[64] = {};
        const auto count = CPU_Core_Dynrec_BranchWordsAt(at, words, 64);
        ASSERT_GT(count, 0u);
        unsigned calls = 0;
        for (Bitu j = 0; j < count; ++j)
            calls += (words[j] & 0xfffffc1fu) == 0xd63f0000u;
        EXPECT_LE(calls, 1u);
    }
}

TEST_F(PagedDynrecTest, PartialFlagsBeforePagedTransfersCalledHelpersOnRamHits)
{
    for (unsigned i = 0; i < 4; ++i) {
        const PhysPt at = Code + i * 32;
        Write(at, {
            uint8_t(i < 2 ? 0xff : 0xd1), uint8_t(i & 1 ? 0xc8 : 0xc0), // inc, dec, rol, ror eax
            0x89, 0x07,             // mov [edi],eax
            0x8b, 0x0e,             // mov ecx,[esi]
            0x39, 0xd1, 0x75, 2,    // cmp ecx,edx; jne
            0x9c, 0x59, 0xeb, 0xfe,
        });
        uint32_t words[128] = {};
        const auto count = CPU_Core_Dynrec_BranchWordsAt(at, words, 128);
        ASSERT_GT(count, 0u);
        for (Bitu j = 0; j < count; ++j)
            EXPECT_NE(words[j] & 0xfffffc1fu, 0xd63f0000u) << i; // blr
    }
}

TEST_F(PagedDynrecTest, ShiftsBeforePagedTransfersAvoidFlagRoundTrips)
{
    Write(Code, {
        0xc1, 0xea, 4,          // shr edx,4
        0x8b, 0x07,             // mov eax,[edi]
        0xc1, 0xe0, 8,          // shl eax,8
        0x89, 0x06,             // mov [esi],eax
        0xc1, 0xf9, 3,          // sar ecx,3
        0x8a, 0x1e,             // mov bl,[esi]
        0x39, 0xea, 0x75, 2,    // cmp edx,ebp; jne
        0x9c, 0x59, 0xeb, 0xfe,
    });
    uint32_t words[128] = {};
    const auto count = CPU_Core_Dynrec_BranchWordsAt(Code, words, 128);
    ASSERT_GT(count, 0u);
    EXPECT_LE(count, 56u);
}

TEST_F(PagedDynrecTest, CarryChainsAcrossPagedTransfersAvoidFlagRoundTrips)
{
    Write(Code, {
        0x03, 0x16,             // add edx,[esi]
        0x19, 0xc9,             // sbb ecx,ecx
        0x88, 0x47, 3,          // mov [edi+3],al
        0x03, 0xdd,             // add ebx,ebp
        0x8a, 0x06,             // mov al,[esi]
        0x13, 0x74, 0x8f, 4,    // adc esi,[edi+ecx*4+4]
        0x8b, 0x17,             // mov edx,[edi]
        0x39, 0xea, 0x75, 2,    // cmp edx,ebp; jne
        0x9c, 0x59, 0xeb, 0xfe,
    });
    uint32_t words[192] = {};
    const auto count = CPU_Core_Dynrec_BranchWordsAt(Code, words, 192);
    ASSERT_GT(count, 0u);
    // Five checked transfers, two carry chains and both block exits.
    EXPECT_LE(count, 80u);
}

TEST_F(PagedDynrecTest, FaultOnlyFlagsStayOffTheRamHitPath)
{
    // Both paths replace ADD's flags. Only a failed load needs them.
    Write(Code, {0x83, 0xc7, 4,       // add edi,4
                 0x38, 0x1f,          // cmp [edi],bl
                 0x75, 2, 0x9c, 0x5a, 0xeb, 0xfe});
    uint32_t words[64] = {};
    const auto count = CPU_Core_Dynrec_BranchWordsAt(Code, words, 64);
    ASSERT_GT(count, 0u);
    EXPECT_LE(count, 33u);
    Write(Handler, {0xeb, 0xfe});
    reg_edi = Missing - 4;
    RunFrom(Code);
    ASSERT_EQ(reg_eip, Handler);
    EXPECT_EQ(mem_readd(reg_esp + 4), Code + 3);
    EXPECT_EQ(reg_edi, Missing);
    EXPECT_EQ(mem_readd(reg_esp + 12) & FMASK_TEST, FLAG_AF | FLAG_PF);
}

TEST_F(PagedDynrecTest, EnablingPagingRestoresFlagsOmittedByUnpagedCode)
{
    Write(Code, {0x83, 0xc7, 4, 0x38, 0x1f, 0x75, 2, 0x9c, 0x5a, 0xeb, 0xfe});
    Write(Handler, {0xeb, 0xfe});
    CPU_SET_CRX(0, cpu.cr0 & ~CR0_PAGING);
    uint32_t words[64] = {};
    const auto count = CPU_Core_Dynrec_BranchWordsAt(Code, words, 64);
    ASSERT_GT(count, 0u);
    EXPECT_LE(count, 31u);

    CPU_SET_CRX(0, cpu.cr0 | CR0_PAGING);
    use_dynamic_core_with_paging = true;
    reg_edi = Missing - 4;
    RunFrom(Code);
    ASSERT_EQ(reg_eip, Handler);
    EXPECT_EQ(mem_readd(reg_esp + 4), Code + 3);
    EXPECT_EQ(mem_readd(reg_esp + 12) & FMASK_TEST, FLAG_AF | FLAG_PF);
}

TEST_F(PagedDynrecTest, FixedPageCopiesFitFourArmInstructionsPerGuest)
{
    Write(Code, {
        0xa1, 0x20, 0, 5, 0, 0xa3, 0x20, 0, 6, 0,
        0xa1, 0x24, 0, 5, 0, 0xa3, 0x24, 0, 6, 0,
        0xa1, 0x28, 0, 5, 0, 0xa3, 0x28, 0, 6, 0,
        0xeb, 0xfe,
    });
    const auto bytes = CPU_Core_Dynrec_RegionBytesAt(Code);
    ASSERT_GT(bytes, 0u);
    EXPECT_LE(bytes, 6u * 4 * 4);
}

TEST_F(PagedDynrecTest, IndexedLoadsFitFiveArmInstructionsPerGuest)
{
    Write(Code, {
        0x8b, 0x04, 0x33,    // mov eax,[ebx+esi]
        0x8b, 0x4c, 0x1e, 4, // mov ecx,[esi+ebx+4]
        0x8b, 0x54, 0x33, 8, // mov edx,[ebx+esi+8]
        0x8b, 0x7c, 0x1e, 12, // mov edi,[esi+ebx+12]
        0xeb, 0xfe,
    });
    const auto bytes = CPU_Core_Dynrec_RegionBytesAt(Code);
    ASSERT_GT(bytes, 0u);
    EXPECT_LE(bytes, 4u * 5 * 4);
}

TEST_F(PagedDynrecTest, X87StackOperandsSharePageChecks)
{
    FPU_FINIT();
    Write(Code, {
        0xd9, 0xd0,             // fnop establishes the block's x87 checks
        0xd9, 0x44, 0x24, 0x3c, // fld [esp+3c]
        0xd8, 0x4c, 0x24, 0x44, // fmul [esp+44]
        0xd9, 0x44, 0x24, 0x40, // fld [esp+40]
        0xd8, 0x4c, 0x24, 0x30, // fmul [esp+30]
        0xde, 0xe9,             // fsubp
        0xd9, 0x5d, 4,          // fstp [ebp+4]
        0xd9, 0x44, 0x24, 0x40, // fld [esp+40]
        0xd8, 0x4c, 0x24, 0x2c, // fmul [esp+2c]
        0xeb, 0xfe,
    });
    const auto bytes = CPU_Core_Dynrec_RegionBytesAt(Code);
    ASSERT_GT(bytes, 0u);
    EXPECT_LE(bytes, 8u * 5 * 4);
    // The store aliases a later load on both direct and split-page paths.
    for (uint32_t base : {Stack, Stack + 0xfc2u, Stack + 0xff0u}) {
        FPU_FINIT();
        reg_esp = base;
        reg_ebp = base + 0x3c;
        mem_writed(base + 0x3c, 0x40000000); // 2
        mem_writed(base + 0x44, 0x40400000); // 3
        mem_writed(base + 0x40, 0x40800000); // 4
        mem_writed(base + 0x30, 0x3f800000); // 1
        mem_writed(base + 0x2c, 0x40a00000); // 5
        RunFrom(Code);
        EXPECT_EQ(mem_readd(base + 0x40), 0x40000000u);
        ASSERT_EQ(fpu.sw.top, 7u);
        EXPECT_EQ(fpu.regs[7].v, 10.0);
    }
}

TEST_F(PagedDynrecTest, X87VectorSquaresFitFiveArmInstructionsPerGuest)
{
    FPU_FINIT();
    Write(Code, {
        0xd9, 0xd0,           // fnop
        0xd9, 0x45, 0xec,     // fld [ebp-20]
        0xd8, 0x4d, 0xec,     // fmul [ebp-20]
        0xd9, 0x45, 0xe8,     // fld [ebp-24]
        0xd8, 0x4d, 0xe8,     // fmul [ebp-24]
        0xde, 0xc1,           // faddp
        0xd9, 0x45, 0xe4,     // fld [ebp-28]
        0xd8, 0x4d, 0xe4,     // fmul [ebp-28]
        0xde, 0xc1,           // faddp
        0xeb, 0xfe,
    });
    const auto bytes = CPU_Core_Dynrec_RegionBytesAt(Code);
    ASSERT_GT(bytes, 0u);
    EXPECT_LE(bytes, 8u * 5 * 4);
    reg_ebp = 0x50100;
    mem_writed(reg_ebp - 20, 0x40000000);
    mem_writed(reg_ebp - 24, 0x40400000);
    mem_writed(reg_ebp - 28, 0x40800000);
    RunFrom(Code);
    ASSERT_EQ(fpu.sw.top, 7u);
    EXPECT_EQ(fpu.regs[7].v, 29.0);
}

TEST_F(PagedDynrecTest, X87PairSharesOneRangeCheck)
{
    FPU_FINIT();
    Write(Code, {
        0xd9, 0xd0,             // fnop
        0xd9, 0x44, 0x24, 0x3c, // fld [esp+3c]
        0xd8, 0x4c, 0x24, 0x28, // fmul [esp+28]
        0xeb, 0xfe,
    });
    const auto bytes = CPU_Core_Dynrec_RegionBytesAt(Code);
    ASSERT_GT(bytes, 0u);
    EXPECT_LE(bytes, 15u * 4);
}

TEST_F(PagedDynrecTest, X87CompareForwardsStatusToAx)
{
    FPU_FINIT();
    Write(Code, {
        0xd9, 0xe8,              // fld1
        0xd8, 0x1d, 0, 0, 5, 0, // fcomp [50000h]
        0xdf, 0xe0,              // fnstsw ax
        0xeb, 0xfe,
    });
    const auto bytes = CPU_Core_Dynrec_RegionBytesAt(Code);
    ASSERT_GT(bytes, 0u);
    EXPECT_LE(bytes, 23u * 4);
    const uint32_t values[] = {0, 0x3f800000, 0x40000000, 0x7fc00000};
    const uint16_t status[] = {0, 0x4000, 0x100, 0x4500};
    for (unsigned i = 0; i < 4; ++i) {
        FPU_FINIT();
        fpu.sw.reg = 0x4700;
        reg_eax = 0x1234ffff;
        mem_writed(0x50000, values[i]);
        RunFrom(Code);
        EXPECT_EQ(reg_eax, 0x12340000u | status[i]);
        EXPECT_EQ(fpu.sw.reg, status[i]);
    }
}
#endif

TEST_F(PagedDynrecTest, NarrowBranchesAndSavedFlagsMatchNormalCore)
{
    const std::vector<std::vector<uint8_t>> ops = {
        {0x38, 0x1f},             // cmp [edi],bl
        {0x3a, 0x27},             // cmp ah,[edi]
        {0x3c, 0x80},             // cmp al,80h
        {0x80, 0xfc, 0xff},       // cmp ah,0ffh
        {0x84, 0xdc},             // test ah,bl
        {0xa8, 0x81},             // test al,81h
        {0xf6, 0xc4, 0x41},       // test ah,41h
        {0x66, 0x85, 0xd8},       // test ax,bx
        {0x66, 0xa9, 0, 0x80},    // test ax,8000h
        {0x66, 0xf7, 0x07, 1, 0x80}, // test word [edi],8001h
        {0xf7, 0xc0, 1, 0, 0, 0x80}, // test eax,80000001h
    };
    PhysPt at = Code;
    for (const auto &op : ops) {
        for (unsigned cc = 0; cc < 16; ++cc, at += 16) {
            auto code = op;
            // Jcc skips MOV CL,1. Both paths save the comparison flags.
            code.insert(code.end(), {uint8_t(0x70 + cc), 2, 0xb1, 1, 0x9c, 0x5a, 0xeb, 0xfe});
            Write(at, code);
            for (const uint32_t v : {0x81000000u, 0x00808080u, 0xffff7fffu, 0x12ff0181u}) {
                SCOPED_TRACE(testing::Message() << std::hex << at << " input " << v);
                const auto run = [&](Bits (*core)(void)) {
                    reg_eax = v;
                    reg_ebx = 0x23450080;
                    reg_ecx = 0;
                    reg_edi = 0x50fff;
                    mem_writew(reg_edi, 0x8080);
                    RunFrom(at, core);
                    EXPECT_EQ(reg_eip, at + code.size() - 2);
                    EXPECT_EQ(reg_eax, v);
                    return (reg_edx & FMASK_TEST) | (reg_ecx << 16);
                };
                const auto expected = run(CPU_Core_Normal_Run);
                ASSERT_EQ(run(CPU_Core_Dynrec_Run), expected);
            }
        }
    }
}

TEST_F(PagedDynrecTest, NarrowLoadFaultKeepsEarlierByteFlagsAndFullDestination)
{
    Write(Code, {0x38, 0xdc,             // cmp ah,bl
                 0x66, 0x8b, 0x2f,       // mov bp,[edi]
                 0x85, 0xed, 0xeb, 0xfe}); // test ebp,ebp
    Write(Handler, {0xeb, 0xfe});
    reg_eax = 0x12348000;
    reg_ebx = 1;
    reg_ebp = 0x56789abc;
    reg_edi = Missing - 1;
    RunFrom(Code);
    ASSERT_EQ(reg_eip, Handler);
    EXPECT_EQ(mem_readd(reg_esp + 4), Code + 2);
    EXPECT_EQ(reg_ebp, 0x56789abcu);
    EXPECT_EQ(mem_readd(reg_esp + 12) & FMASK_TEST, FLAG_OF | FLAG_AF);
}

TEST_F(PagedDynrecTest, SecondLoadFaultSeesCompletedWordMoveAndEarlierFlags)
{
    Write(Code, {0x31, 0xc0,       // xor eax,eax
                 0x66, 0x8b, 0x2e, // mov bp,[esi]
                 0x3b, 0x2f,       // cmp ebp,[edi]
                 0x76, 2, 0x9c, 0x5a, 0xeb, 0xfe});
    Write(Handler, {0xeb, 0xfe});
    reg_ebp = 0x56789abc;
    reg_esi = 0x50fff;
    reg_edi = Missing;
    mem_writew(reg_esi, 0x1234);
    PAGING_ClearTLB();
    RunFrom(Code);
    ASSERT_EQ(reg_eip, Handler);
    EXPECT_EQ(mem_readd(reg_esp + 4), Code + 5);
    EXPECT_EQ(reg_ebp, 0x56781234u);
    EXPECT_EQ(mem_readd(reg_esp + 12) & FMASK_TEST, FLAG_ZF | FLAG_PF);
}

TEST_F(PagedDynrecTest, ByteTestBranchSurvivesLoadIntoTestedRegister)
{
    Write(Code, {0xf6, 0xc2, 1, // test dl,1
                 0x8b, 0x16,    // mov edx,[esi]
                 0x74, 2, 0xb1, 1, 0x9c, 0x58, 0xeb, 0xfe});
    for (const uint32_t bit : {0u, 1u}) {
        reg_ecx = 0;
        reg_edx = 0xffffff00u | bit;
        reg_esi = 0x50000;
        mem_writed(reg_esi, 1 - bit);
        PAGING_ClearTLB();
        RunFrom(Code);
        EXPECT_EQ(reg_edx, 1 - bit);
        EXPECT_EQ(reg_ecx, bit);
        EXPECT_EQ(bool(reg_eax & FLAG_ZF), !bit);
    }
}

TEST_F(PagedDynrecTest, IncKeepsCarryWhenAdcLeavesItsOperandUnchanged)
{
    Write(Code, {0xf9,                   // stc
                 0x83, 0xd0, 0xff,       // adc eax,-1
                 0x41,                   // inc ecx
                 0x9c, 0x5a, 0xeb, 0xfe}); // pushfd; pop edx
    reg_eax = 42;
    reg_ecx = 0xffffffff;
    RunFrom(Code);
    EXPECT_EQ(reg_eax, 42u);
    EXPECT_EQ(reg_ecx, 0u);
    EXPECT_EQ(reg_edx & (FLAG_CF | FLAG_ZF), FLAG_CF | FLAG_ZF);
}

TEST_F(PagedDynrecTest, FaultBeforeFlagOverwriteKeepsWordComparison)
{
    Write(Code, {0x66, 0x39, 0xd8,       // cmp ax,bx
                 0x8b, 0x2f,             // mov ebp,[edi]
                 0x85, 0xed, 0xeb, 0xfe}); // test ebp,ebp
    Write(Handler, {0xeb, 0xfe});
    reg_eax = 0x8000;
    reg_ebx = 1;
    reg_edi = Missing;
    RunFrom(Code);
    ASSERT_EQ(reg_eip, Handler);
    EXPECT_EQ(mem_readd(reg_esp + 4), Code + 3);
    EXPECT_EQ(mem_readd(reg_esp + 12) & FMASK_TEST, FLAG_OF | FLAG_AF | FLAG_PF);
}

TEST_F(PagedDynrecTest, FaultAfterRegisterReusePreservesPartialAndShiftFlags)
{
    Write(Handler, {0xeb, 0xfe});
    const uint32_t kept = FLAG_ZF | FLAG_AF | FLAG_PF;
    struct Case {
        uint8_t opcode, modrm;
        uint32_t input, flags;
    };
    const Case cases[] = {
        {0xff, 0xc0, 0xffffffff, FLAG_CF | kept}, // inc
        {0xff, 0xc8, 0x80000000, FLAG_CF | FLAG_OF | FLAG_AF | FLAG_PF}, // dec
        {0xd1, 0xc0, 0x80000000, kept | FLAG_CF | FLAG_OF}, // rol
        {0xd1, 0xc8, 0x40000000, kept}, // ror
        {0xd1, 0xe0, 0x80000000, FLAG_CF | FLAG_OF | kept}, // shl
        {0xd1, 0xe8, 0x80000001, FLAG_CF | FLAG_OF | FLAG_AF | FLAG_PF}, // shr
        {0xd1, 0xf8, 0xffffffff, FLAG_CF | FLAG_SF | FLAG_AF | FLAG_PF}, // sar
    };
    PhysPt at = Code;
    for (const auto &c : cases) {
        Write(at, {0x83, 0xc2, 1,           // add edx,1 sets CF, ZF, AF, PF
                   c.opcode, c.modrm,
                   0x89, 0xd8,             // mov eax,ebx
                   0x89, 0x07,             // mov [edi],eax
                   0x31, 0xc9, 0xeb, 0xfe}); // xor ecx,ecx
        reg_esp = Stack;
        reg_edi = Missing;
        reg_edx = 0xffffffff;
        reg_ebx = 42;
        reg_eax = c.input;
        RunFrom(at);
        ASSERT_EQ(reg_eip, Handler);
        EXPECT_EQ(mem_readd(reg_esp + 4), at + 7);
        EXPECT_EQ(reg_eax, 42u);
        EXPECT_EQ(mem_readd(reg_esp + 12) & FMASK_TEST, c.flags) << unsigned(c.modrm);
        at += 32;
    }
}

TEST_F(PagedDynrecTest, IndexedStoreKeptTheOldIndexOnlyForFaultFlags)
{
    const auto translate = [](const PhysPt at, const uint8_t opcode, const uint8_t modrm,
                              const uint32_t immediate) {
        Write(at, {
            opcode, modrm,
            uint8_t(immediate), uint8_t(immediate >> 8),
            uint8_t(immediate >> 16), uint8_t(immediate >> 24),
            0x89, 0x14, 0x86, // mov [esi+eax*4],edx
            0x31, 0xc9,       // xor ecx,ecx
            0x9c, 0x5b,       // pushfd; pop ebx
            0xeb, 0xfe,
        });
        return CPU_Core_Dynrec_RegionBytesAt(at);
    };

    Write(Handler, {0xeb, 0xfe});
    const struct {
        bool subtract;
        uint32_t input, immediate, result, flags;
    } cases[] = {
        {false, 0x7fffffff, 1, 0x80000000, FLAG_OF | FLAG_SF | FLAG_AF | FLAG_PF},
        {true, 0x80000000, 1, 0x7fffffff, FLAG_OF | FLAG_AF | FLAG_PF},
        {false, 0xedcba988, 0x12345678, 0, FLAG_CF | FLAG_AF | FLAG_ZF | FLAG_PF},
        {true, 0x12345678, 0x12345678, 0, FLAG_ZF | FLAG_PF},
        {false, 0, 0, 0, FLAG_ZF | FLAG_PF},
    };
    PhysPt at = Code;
    for (const auto &test : cases) {
        // The hit path should cost no more than LEA, which leaves flags untouched.
        const uint32_t delta = test.subtract ? -test.immediate : test.immediate;
        const auto lea = translate(at + 32, 0x8d, 0x80, delta);
        const auto arithmetic = translate(at, 0x81, test.subtract ? 0xe8 : 0xc0, test.immediate);
        ASSERT_GT(lea, 0u);
        ASSERT_GT(arithmetic, 0u);
        EXPECT_LE(arithmetic, lea);

        reg_esp = Stack;
        reg_eax = test.input;
        reg_esi = Missing - test.result * 4;
        RunFrom(at);
        ASSERT_EQ(reg_eip, Handler);
        EXPECT_EQ(paging.cr2, Missing);
        EXPECT_EQ(mem_readd(reg_esp + 4), at + 6);
        EXPECT_EQ(reg_eax, test.result);
        EXPECT_EQ(mem_readd(reg_esp + 12) & FMASK_TEST, test.flags);
        at += 64;
    }
}

TEST_F(PagedDynrecTest, FaultingStoreKeepsOverflowAfterSourceRegisterReuse)
{
    Write(Handler, {0xeb, 0xfe});
    for (unsigned sub = 0; sub < 2; ++sub) {
        const PhysPt at = Code + sub * 32;
        Write(at, {uint8_t(sub ? 0x29 : 0x01), 0xd8, // sub/add eax,ebx
                   0x89, 0xcb,                     // mov ebx,ecx
                   0x89, 0x07,                     // mov [edi],eax
                   0x31, 0xc9, 0xeb, 0xfe});       // xor ecx,ecx
        reg_esp = Stack;
        reg_edi = Missing;
        reg_eax = sub ? 0x80000000u : 0x7fffffffu;
        reg_ebx = 1;
        reg_ecx = 42;
        RunFrom(at);
        ASSERT_EQ(reg_eip, Handler);
        EXPECT_EQ(mem_readd(reg_esp + 4), at + 4);
        EXPECT_EQ(reg_eax, sub ? 0x7fffffffu : 0x80000000u);
        EXPECT_EQ(reg_ebx, 42u);
        EXPECT_EQ(mem_readd(reg_esp + 12) & FMASK_TEST,
                  FLAG_OF | FLAG_AF | FLAG_PF | (sub ? 0 : FLAG_SF));
    }
}

TEST_F(PagedDynrecTest, FaultingStorePreservesCarryArithmeticFlags)
{
    Write(Handler, {0xeb, 0xfe});
    for (unsigned sub = 0; sub < 2; ++sub) {
        const PhysPt at = Code + sub * 32;
        Write(at, {0x83, 0xc0, 1,           // add eax,1
                   uint8_t(sub ? 0x19 : 0x11), 0xd9, // sbb/adc ecx,ebx
                   0x89, 0x0f,             // mov [edi],ecx
                   0x31, 0xd2, 0xeb, 0xfe}); // xor edx,edx
        for (const uint32_t carry : {0u, 1u}) {
            reg_esp = Stack;
            reg_edi = Missing;
            reg_eax = 0u - carry;
            reg_ecx = 0;
            reg_ebx = 0xffffffff;
            RunFrom(at);
            ASSERT_EQ(reg_eip, Handler);
            EXPECT_EQ(mem_readd(reg_esp + 4), at + 5);
            EXPECT_EQ(reg_ecx, carry ? 0u : sub ? 1u : 0xffffffffu);
            const uint32_t expected = carry ? FLAG_ZF | FLAG_CF | FLAG_PF | FLAG_AF :
                                      sub ? FLAG_CF | FLAG_AF : FLAG_SF | FLAG_PF;
            EXPECT_EQ(mem_readd(reg_esp + 12) & FMASK_TEST, expected);
        }
    }
}

TEST_F(PagedDynrecTest, X87RangeSurvivesComparisonAndDoubleLoad)
{
    FPU_FINIT();
    reg_esi = 0x50000;
    mem_writed(reg_esi, 0x40000000);      // 2
    mem_writed(reg_esi + 4, 0x40400000);  // 3
    mem_writed(reg_esi + 8, 0);
    mem_writed(reg_esi + 12, 0x40100000); // 4.0 as a double
    mem_writed(reg_esi + 16, 0x40a00000); // 5
    Write(Code, {
        0xd9, 0xd0,           // fnop
        0xd9, 0x06,           // fld dword [esi]
        0xd8, 0x56, 4,        // fcom dword [esi+4]
        0xdc, 0x46, 8,        // fadd qword [esi+8]
        0xd8, 0x4e, 16,       // fmul dword [esi+16]
        0xdf, 0xe0,           // fnstsw ax
        0xeb, 0xfe,
    });
    RunFrom(Code);
    ASSERT_EQ(fpu.sw.top, 7u);
    EXPECT_EQ(fpu.regs[7].v, 30.0);
    EXPECT_EQ(reg_ax & 0x4500, 0x100);
}

TEST_F(PagedDynrecTest, X87RangeFaultPreservesEarlierStoresAndUnpoppedValue)
{
    FPU_FINIT();
    reg_edi = Missing - 8;
    Write(Handler, {0xeb, 0xfe});
    Write(Code, {
        0xd9, 0xe8,           // fld1
        0xd9, 0x17,           // fst [edi]
        0xd8, 0xc0,           // fadd st,st
        0xd9, 0x57, 4,        // fst [edi+4]
        0xd9, 0x5f, 8,        // fstp [edi+8]
        0xeb, 0xfe,
    });
    RunFrom(Code);
    ASSERT_EQ(reg_eip, Handler);
    EXPECT_EQ(paging.cr2, Missing);
    EXPECT_EQ(mem_readd(reg_esp + 4), Code + 9);
    EXPECT_EQ(mem_readd(Missing - 8), 0x3f800000u);
    EXPECT_EQ(mem_readd(Missing - 4), 0x40000000u);
    ASSERT_EQ(fpu.sw.top, 7u);
    EXPECT_EQ(fpu.regs[7].v, 2.0);
}

TEST_F(PagedDynrecTest, X87StoreHandlerRemapsUnalignedLoadRange)
{
    struct Remap : PageHandler {
        uint32_t stored = 0;
        void writed(PhysPt, uint32_t value) override
        {
            stored = value;
            PAGING_LinkPage(0x50, 0x60);
        }
    } handler;
    FPU_FINIT();
    reg_esi = 0x50001;
    reg_edi = 0x70000;
    mem_writed(reg_esi, 0x40000000);      // 2
    mem_writed(reg_esi + 4, 0x40400000);  // 3
    mem_writed(reg_esi + 8, 0x40800000);  // 4
    phys_writed(0x60009, 0x40a00000);     // 5
    Write(Code, {
        0xd9, 0xd0,           // fnop
        0xd9, 0x06,           // fld [esi]
        0xd8, 0x4e, 4,        // fmul [esi+4]
        0xd9, 0x17,           // fst [edi]
        0xd8, 0x46, 8,        // fadd [esi+8]
        0xeb, 0xfe,
    });
    auto *const old = MEM_GetPageHandler(0x70);
    MEM_SetPageHandler(0x70, 1, &handler);
    PAGING_LinkPage(0x70, 0x70);
    RunFrom(Code);
    MEM_SetPageHandler(0x70, 1, old);
    PAGING_ClearTLB();
    EXPECT_EQ(handler.stored, 0x40c00000u);
    ASSERT_EQ(fpu.sw.top, 7u);
    EXPECT_EQ(fpu.regs[7].v, 11.0);
}

TEST_F(PagedDynrecTest, X87RangeKeepsAddressSharedWithStoreAndPageSplit)
{
    Write(Code, {
        0xd9, 0xd0,        // fnop
        0xd9, 0x46, 12,    // fld [esi+12]
        0xd8, 0x46, 8,     // fadd [esi+8]
        0xd9, 0x56, 12,    // fst [esi+12]
        0xd8, 0x46, 4,     // fadd [esi+4]
        0xeb, 0xfe,
    });
    for (uint32_t base : {0x50000u, 0x50ff6u, 0x50ffeu}) {
        FPU_FINIT();
        reg_esi = base;
        mem_writed(base, 0);
        mem_writed(base + 4, 0x3f800000);
        mem_writed(base + 8, 0x40000000);
        mem_writed(base + 12, 0x40800000);
        RunFrom(Code);
        EXPECT_EQ(mem_readd(base), 0u);
        EXPECT_EQ(mem_readd(base + 12), 0x40c00000u);
        ASSERT_EQ(fpu.sw.top, 7u);
        EXPECT_EQ(fpu.regs[7].v, 7.0);
    }
}

TEST_F(PagedDynrecTest, ChangingDataSegmentDoesNotConsumeAnExtraCycle)
{
    Write(Code, {
        0xa1, 0, 0, 5, 0, // mov eax,[50000h]
        0xa3, 4, 0, 5, 0, // mov [50004h],eax
        0xeb, 0xfe,
    });
    for (uint32_t base : {0x10000u, 0u, 0x1000u}) {
        Segs.phys[ds] = base;
        mem_writed(0x50000 + base, 42 + base);
        mem_writed(0x50004 + base, 0);
        reg_eip = Code;
        CPU_Cycles = 3;
        CPU_Core_Dynrec_Run();
        EXPECT_EQ(reg_eip, Code + 10);
        EXPECT_EQ(CPU_Cycles, 0);
        EXPECT_EQ(mem_readd(0x50004 + base), 42 + base);
    }
}

#if defined(__aarch64__) || defined(_M_ARM64)
TEST_F(PagedDynrecTest, SegmentGuardResumesAtFullCodeOffset)
{
    // Keep the 64 KiB boundary inside one translation page.
    Segs.phys[cs] = 0x100;
    const uint32_t start = 0x2fffc;
    const uint32_t linear = SegPhys(cs) + start;
    Write(linear, {
        0x66, 0xb9, 7, 0, // mov cx,7
        0xa1, 0, 0, 5, 0, // mov eax,[50000h]
        0x66, 0xeb, 0xfe, // operand size differs from the code size
    });
    reg_eip = start;
    ASSERT_EQ(CPU_Core_Dynrec_TranslateAt(linear), 12u);
    Segs.phys[ds] = 0x10000;
    CPU_Cycles = 1;
    CPU_Core_Dynrec_Run();
    EXPECT_EQ(reg_cx, 7);
    EXPECT_EQ(reg_eip, start + 4);
    EXPECT_EQ(CPU_Cycles, 0);
}
#endif

TEST_F(PagedDynrecTest, IndexedRangeKeepsOriginalSegmentAndFaultOrder)
{
    Write(Code, {
        0x8b, 0x44, 0x35, 0,  // mov eax,[ebp+esi] (SS)
        0x8b, 0x0c, 0x2e,     // mov ecx,[esi+ebp] (DS)
        0x8b, 0x54, 0x2e, 4,  // mov edx,[esi+ebp+4]
        0x8b, 0x7c, 0x2e, 8,  // mov edi,[esi+ebp+8]
        0xeb, 0xfe,
    });
    Write(Handler, {0xeb, 0xfe});
    Segs.phys[ds] = 0x10000;
    reg_esi = Missing - 0x10000 - 16;
    reg_ebp = 8;
    reg_edi = 99;
    mem_writed(Missing - 0x10000 - 8, 11);
    mem_writed(Missing - 8, 22);
    mem_writed(Missing - 4, 33);
    RunFrom(Code);
    EXPECT_EQ(reg_eax, 11u);
    EXPECT_EQ(reg_ecx, 22u);
    EXPECT_EQ(reg_edx, 33u);
    EXPECT_EQ(reg_edi, 99u);
    EXPECT_EQ(reg_eip, Handler);
    EXPECT_EQ(paging.cr2, Missing);
    EXPECT_EQ(mem_readd(reg_esp + 4), Code + 11);
}

TEST_F(PagedDynrecTest, FixedAddressesUseCurrentHighPageAndWrapAt32Bits)
{
    const uint32_t base = 0x10000000;
    Segs.phys[ds] = base;
    phys_writed(PageDir + (base >> 22) * 4, PageTable | 3);
    Write(Code, {
        0xa1, 0x20, 0, 5, 0,      // mov eax,[50020h]
        0xa3, 0x24, 0, 5, 0,      // mov [50024h],eax
        0xa1, 0x28, 0, 5, 0xf0,   // mov eax,[f0050028h]
        0xeb, 0xfe,
    });
    phys_writed(0x50028, 91);
    for (uint32_t page : {0x60000u, 0x70000u}) {
        PAGING_ClearTLB();
        PAGING_LinkPage((base + 0x50000) >> 12, page >> 12);
        phys_writed(page + 0x20, page + 1);
        phys_writed(page + 0x24, 0);
        RunFrom(Code);
        EXPECT_EQ(phys_readd(page + 0x24), page + 1);
        EXPECT_EQ(reg_eax, 91u);
    }
}

TEST_F(PagedDynrecTest, FixedPageLoadsSeeRemapBetweenDifferentOffsets)
{
    struct Remap : PageHandler {
        void writed(PhysPt, uint32_t) override { PAGING_LinkPage(0x50, 0x60); }
    } handler;
    Write(Code, {
        0xa1, 0, 0, 5, 0,          // mov eax,[50000h]
        0xa3, 0, 0, 7, 0,          // mov [70000h],eax
        0x8b, 0x0d, 0, 8, 5, 0,    // mov ecx,[50800h]
        0xeb, 0xfe,
    });
    mem_writed(0x50000, 17);
    mem_writed(0x50800, 19);
    phys_writed(0x60800, 23);
    auto *const old = MEM_GetPageHandler(0x70);
    MEM_SetPageHandler(0x70, 1, &handler);
    PAGING_LinkPage(0x70, 0x70);
    RunFrom(Code);
    MEM_SetPageHandler(0x70, 1, old);
    PAGING_ClearTLB();
    EXPECT_EQ(reg_eax, 17u);
    EXPECT_EQ(reg_ecx, 23u);
}

TEST_F(PagedDynrecTest, ResetFromPortWriteReachesMachineLoopInsteadOfAborting)
{
    IO_WriteHandleObject device;
    device.Install(0x1234, [](Bitu, Bitu, Bitu) { throw 3; }, IO_MB);
    Write(Code, {
        0xb0, 0xfe, // mov al,feh
        0xee,       // out dx,al
        0x43,       // inc ebx
        0xeb, 0xfe,
    });
    reg_dx = 0x1234;
    reg_ebx = 0;
    try {
        RunFrom(Code);
        FAIL() << "Lost guest reset";
    } catch (int signal) {
        EXPECT_EQ(signal, 3);
    }
    EXPECT_EQ(reg_ebx, 0u);
    RunFrom(Code + 3);
    EXPECT_EQ(reg_ebx, 1u);
}

TEST_F(PagedDynrecTest, PortResetResumesAtVectorWithoutOldBlockOffset)
{
    IO_WriteHandleObject device;
    device.Install(0x1234, [](Bitu, Bitu, Bitu) {
        reg_eip = 0x5678;
        CPU_Cycles = 0;
        throw 4; // CMOS shutdown resumes at the vector set by the handler
    }, IO_MB);
    Write(Code, {0xb0, 0xfe, 0xee, 0xeb, 0xfe}); // mov al,feh / out dx,al
    reg_dx = 0x1234;
    EXPECT_THROW(RunFrom(Code), int);
    EXPECT_EQ(reg_eip, 0x5678u);
    EXPECT_EQ(CPU_Cycles, 0);
}

/* Each checked memory access adds out-of-line code at the block's end. The
   decoder counted only the inline code, so this block from Quake's
   640x400 timedemo wrote 12384 bytes into a 12288-byte cache block
   ("CacheBlock overrun 2"). */
TEST_F(PagedDynrecTest, QuakeBlockFitsItsCacheBlock)
{
    Write(0x200000, {
        0x83, 0xec, 0x74, 0x55, 0x57, 0x56, 0x53, 0x8b, 0xac, 0x24, 0x88, 0x00, 0x00, 0x00,
        0xdd, 0x05, 0x82, 0x29, 0x01, 0x00, 0xdc, 0x0d, 0x6c, 0x08, 0x08, 0x00,
        0xd9, 0xbc, 0x24, 0x80, 0x00, 0x00, 0x00, 0x8b, 0x84, 0x24, 0x80, 0x00, 0x00, 0x00,
        0xb4, 0x0c, 0x89, 0x44, 0x24, 0x7c, 0xd9, 0x6c, 0x24, 0x7c, 0xdb, 0x5c, 0x24, 0x6c,
        0xd9, 0xac, 0x24, 0x80, 0x00, 0x00, 0x00, 0x8b, 0x54, 0x24, 0x6c, 0x83, 0xe2, 0x7f,
        0x8d, 0x04, 0x95, 0x80, 0x34, 0x0b, 0x00, 0xa3, 0x24, 0x5a, 0x09, 0x00,
        0xc7, 0x05, 0x2c, 0x5a, 0x09, 0x00, 0x00, 0x00, 0x00, 0x00,
        0xc7, 0x05, 0x3c, 0x5a, 0x09, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x8b, 0x15, 0x3c, 0x05, 0x06, 0x00, 0x89, 0x15, 0x20, 0x5a, 0x09, 0x00,
        0xd9, 0x05, 0x8a, 0x29, 0x01, 0x00, 0xd9, 0x05, 0x08, 0x05, 0x06, 0x00, 0xd8, 0xc9,
        0xd9, 0x5c, 0x24, 0x78, 0xd9, 0x05, 0x0c, 0x05, 0x06, 0x00, 0xd8, 0xc9,
        0xd9, 0x5c, 0x24, 0x74, 0xd8, 0x0d, 0x10, 0x05, 0x06, 0x00, 0xd9, 0x5c, 0x24, 0x70,
        0xeb, 0xfe,
    });

    RunFrom(0x200000);

    EXPECT_LE(CPU_Core_Dynrec_LargestTailEntry(), Bitu(128));   // DYN_SAVE_INFO_MAX
    EXPECT_LE(CPU_Core_Dynrec_LargestBlock(), Bitu(4096 * 3));  // CACHE_MAXSIZE
}

/* A page fault inside a helper that generated code calls (rep stosb here)
   was handled by running the guest's handler nested inside that helper, so
   a handler that never returns hung the core. It must leave the block at the
   faulting instruction, with the progress made so far, like 86Box does. */
TEST_F(PagedDynrecTest, PageFaultInHelperLeavesBlock)
{
    Write(Code, {
        0xb9, 0x08, 0x00, 0x00, 0x00, // mov ecx,8
        0xbf, 0xfc, 0xff, 0x03, 0x00, // mov edi,3fffch
        0xb0, 0xaa,                   // mov al,0aah
        0xf3, 0xaa,                   // rep stosb
        0xeb, 0xfe,                   // jmp $
    });
    Write(Handler, {0xb8, 0x34, 0x12, 0x00, 0x00, 0xeb, 0xfe}); // mov eax,1234h; jmp $

    RunFrom(Code);

    EXPECT_EQ(reg_eip, Handler + 5);
    EXPECT_EQ(reg_eax, 0x1234u);
    EXPECT_EQ(paging.cr2, Missing);
    EXPECT_EQ(reg_ecx, 4u);
    EXPECT_EQ(reg_edi, Missing);
    EXPECT_EQ(phys_readd(Missing - 4), 0xaaaaaaaau);
}

/* A page fault after x87 ops in the same block leaves it through out-of-line
   code, which must put the x87 stack the ops built in memory. */
TEST_F(PagedDynrecTest, PageFaultWritesBackX87Stack)
{
    FPU_FINIT();
    Write(Code, {
        0xd9, 0xe8,                   // fld1
        0xd9, 0xe8,                   // fld1
        0xde, 0xc1,                   // faddp   2
        0xd9, 0xe8,                   // fld1    1, 2
        0xa1, 0x00, 0x00, 0x04, 0x00, // mov eax,[Missing]
        0xeb, 0xfe,                   // jmp $
    });
    Write(Handler, {0xeb, 0xfe});

    RunFrom(Code);

    ASSERT_EQ(reg_eip, Handler);
    ASSERT_EQ(fpu.sw.top, 6u);
    EXPECT_EQ(fpu.regs[6].v, 1.0);
    EXPECT_EQ(fpu.regs[7].v, 2.0);
    EXPECT_TRUE(fpu.regvalid[6] && fpu.regvalid[7]);
}

/* Generated code found the target of a ret by linear address alone, so after
   the guest mapped that address to other code it went on running the old. */
TEST_F(PagedDynrecTest, IndirectBranchFollowsRemappedPage)
{
    const PhysPt target = 0x50000, other = 0x60000;
    Write(Code, {0x68, 0x00, 0x00, 0x05, 0x00, 0xc3}); // push 50000h; ret
    // inc ebx; dec ecx; jnz Code; jmp $
    Write(target, {0x43, 0x49, 0x0f, 0x85, 0xf8, 0xff, 0xfc, 0xff, 0xeb, 0xfe});
    // add ebx,16; dec ecx; jnz Code; jmp $
    Write(other, {0x83, 0xc3, 0x10, 0x49, 0x0f, 0x85, 0xf6, 0xff, 0xfc, 0xff, 0xeb, 0xfe});
    reg_ebx = 0;
    reg_ecx = 3;
    RunFrom(Code);
    ASSERT_EQ(reg_ebx, 3u);

    Map(target, other);
    PAGING_ClearTLB();
    reg_ebx = 0;
    reg_ecx = 3;
    RunFrom(Code);

    EXPECT_EQ(reg_ebx, 48u);
}


/* A patched call still incremented EBX after the new page replaced INC with DEC. */
TEST_F(PagedDynrecTest, DirectCallFollowsRemappedCodePage)
{
    Write(Code, {0xe8, 0xfb, 0xff, 2, 0, 0xeb, 0xfe}); // call 50000h
    Write(0x50000, {0x43, 0xc3}); // inc ebx; ret
    Write(0x60000, {0x4b, 0xc3}); // dec ebx; ret
    reg_ebx = 0;
    RunFrom(Code);
    RunFrom(Code);
    ASSERT_EQ(reg_ebx, 2u);
    Map(0x50000, 0x60000);
    PAGING_ClearTLB();
    RunFrom(Code);
    EXPECT_EQ(reg_ebx, 1u);
    EXPECT_EQ(reg_esp, Stack);

    PAGING_LinkPage(0x50, 0x50);
    RunFrom(Code);
    EXPECT_EQ(reg_ebx, 2u);
}

TEST_F(PagedDynrecTest, ReturnReadsChangedStackAndInvalidatedCode)
{
    const PhysPt callee = Code + 32, other = 0x50000;
    Write(Code, {
        0xe8, 27, 0, 0, 0, // call callee
        0x43, 0xeb, 0xfe,  // inc ebx
    });
    Write(callee, {0xc3});
    Write(other, {0x83, 0xc3, 5, 0xeb, 0xfe}); // add ebx,5
    reg_ebx = 0;
    RunFrom(Code);
    RunFrom(Code);
    ASSERT_EQ(reg_ebx, 2u);
    reg_eip = Code;
    CPU_Cycles = 1;
    CPU_Core_Dynrec_Run();
    ASSERT_EQ(reg_eip, callee);
    ASSERT_EQ(reg_esp, Stack - 4);
    EXPECT_EQ(mem_readd(reg_esp), Code + 5);
    mem_writed(reg_esp, other);
    RunFrom(callee);
    EXPECT_EQ(reg_ebx, 7u);
    EXPECT_EQ(reg_esp, Stack);
    RunFrom(Code);
    Write(Code + 5, {0x4b}); // dec ebx
    RunFrom(Code);
    EXPECT_EQ(reg_ebx, 7u);
}

/* The first alias still ran INC after the second replaced it with DEC. */
TEST_F(PagedDynrecTest, ReturnDropsAliasedTranslationAfterCodeWrite)
{
    const PhysPt target = 0x50000, alias = 0x60000;
    Map(alias, target);
    PAGING_ClearTLB();
    Write(Code, {0x68, 0, 0, 5, 0, 0xc3}); // push 50000h; ret
    Write(target, {0x43, 0xeb, 0xfe}); // inc ebx
    reg_ebx = 0;
    RunFrom(Code);
    RunFrom(alias);
    ASSERT_EQ(reg_ebx, 2u);
    Write(alias, {0x4b}); // dec ebx
    RunFrom(Code);
    EXPECT_EQ(reg_ebx, 1u);
}

class CallLoopTest : public PagedDynrecTest {
protected:
    enum : PhysPt { Leaf = 0x50000, Data = 0x60000, Stop = Code + 0x100 };

    void SetUp() override
    {
        PagedDynrecTest::SetUp();
        Write(Code, {
            0xe8, 0xfb, 0xff, 2, 0, // call Leaf
            0x89, 0xc2,             // mov edx,eax
            0x29, 0xf2,             // sub edx,esi
            0x72, 0xf5,             // jb Code
            0xeb, 0xfe,
        });
        Write(Leaf, {0xa1, 0, 0, 6, 0, 0xc3}); // mov eax,[Data]; ret
        Write(Stop, {0xeb, 0xfe});
        Write(Handler, {0x19, 0xdb, 0xeb, 0xfe}); // sbb ebx,ebx
        mem_writed(Data, 4);
        reg_esi = 5;
        RunFrom(Stop);
        WarmLeaf();
    }

    static void WarmLeaf()
    {
        reg_esp = Stack - 4;
        mem_writed(reg_esp, Stop);
        RunFrom(Leaf);
        ASSERT_EQ(reg_esp, Stack);
        ASSERT_EQ(reg_eip, Stop);
    }

    static void RunCycles(Bits budget)
    {
        reg_eip = Code;
        CPU_Cycles = budget;
        CPU_Core_Dynrec_Run();
    }
};

TEST_F(CallLoopTest, InterruptCanStopAtEveryOriginalBlockBoundary)
{
    for (Bits budget = 1; budget <= 24; budget++) {
        reg_eax = 111;
        reg_edx = 222;
        reg_esp = Stack;
        RunCycles(budget);
        const auto phase = (budget - 1) % 6 + 1;
        EXPECT_EQ(reg_eip, phase == 1 ? Leaf : phase <= 3 ? Code + 5 : Code);
        EXPECT_EQ(CPU_Cycles, phase - (phase == 1 ? 1 : phase <= 3 ? 3 : 6));
        EXPECT_EQ(reg_esp, phase == 1 ? Stack - 4 : Stack);
        EXPECT_EQ(mem_readd(Stack - 4), Code + 5);
        EXPECT_EQ(reg_eax, budget == 1 ? 111u : 4u);
        EXPECT_EQ(reg_edx, budget <= 3 ? 222u : 0xffffffffu);
    }
    RunFrom(Handler);
    EXPECT_EQ(reg_ebx, 0xffffffffu);
}

TEST_F(CallLoopTest, ExitPublishesFlagsAndReloadsChangedData)
{
    RunCycles(60);
    ASSERT_EQ(reg_eip, Code);
    mem_writed(Data, 9);
    RunCycles(6);
    EXPECT_EQ(reg_eip, Code + 11);
    EXPECT_EQ(CPU_Cycles, 0);
    EXPECT_EQ(reg_eax, 9u);
    EXPECT_EQ(reg_edx, 4u);
    RunFrom(Handler);
    EXPECT_EQ(reg_ebx, 0u);
}

TEST_F(CallLoopTest, RecompiledLeafAndRewrittenContinuationTakeEffect)
{
    RunCycles(12);
    ASSERT_EQ(reg_eip, Code);
    mem_writed(Data + 4, 17);
    Write(Leaf + 1, {4}); // mov eax,[Data+4]
    WarmLeaf();
    RunCycles(6);
    EXPECT_EQ(reg_eip, Code + 11);
    EXPECT_EQ(reg_edx, 12u);
    Write(Leaf + 1, {0});
    WarmLeaf();
    Write(Code + 9, {0x73}); // jae Code
    RunCycles(6);
    EXPECT_EQ(reg_eip, Code + 11);
    EXPECT_EQ(reg_edx, 0xffffffffu);
}

TEST_F(CallLoopTest, RemappedLeafAndMissingDataUseOrdinaryFaultPath)
{
    RunCycles(18);
    ASSERT_EQ(reg_eip, Code);
    Write(0x70000, {0xa1, 0, 0, 4, 0, 0xc3}); // mov eax,[Missing]; ret
    Write(Handler, {0xeb, 0xfe});
    Map(Leaf, 0x70000);
    PAGING_ClearTLB();
    reg_eax = 13;
    RunFrom(Code);
    EXPECT_EQ(reg_eip, Handler);
    EXPECT_EQ(paging.cr2, Missing);
    EXPECT_EQ(mem_readd(reg_esp + 4), Leaf);
    EXPECT_EQ(mem_readd(Stack - 4), Code + 5);
    EXPECT_EQ(reg_eax, 13u);
}

TEST_F(CallLoopTest, StackWritePrecedesAliasedLeafRead)
{
    reg_esp = Data + 4;
    RunCycles(6);
    EXPECT_EQ(reg_eip, Code + 11);
    EXPECT_EQ(reg_esp, Data + 4);
    EXPECT_EQ(reg_eax, Code + 5);
    EXPECT_EQ(mem_readd(Data), Code + 5);
}

TEST_F(CallLoopTest, NewStackAndDataSegmentsAreReadAtEntry)
{
    RunCycles(12);
    Segs.phys[ss] = 0x20000;
    Segs.phys[ds] = 0x10000;
    mem_writed(0x70000, 25);
    mem_writed(0x50000 - 4, 0);
    RunCycles(6);
    EXPECT_EQ(reg_eip, Code + 11);
    EXPECT_EQ(reg_edx, 20u);
    EXPECT_EQ(mem_readd(0x50000 - 4), Code + 5);
}

TEST_F(CallLoopTest, ChangingComparisonOperandsRemainLoopCarried)
{
    Write(Code + 5, {
        0x29, 0xc6, // sub esi,eax
        0x75, 0xf7, // jne Code
        0xeb, 0xfe,
    });
    reg_esi = 20;
    RunCycles(25);
    EXPECT_EQ(CPU_Cycles, 0);
    EXPECT_EQ(reg_esi, 0u);
    EXPECT_EQ(reg_eip, Code + 9);
}

TEST_F(CallLoopTest, SignedAndUnsignedBackedgesStopOnBudgetExhaustion)
{
    // CMP 4,5 sets CF and SF and clears ZF and OF.
    const bool taken[] = {false,true,true,false,false,true,true,false,
                          true,false,true,false,true,false,true,false};
    for (unsigned cc = 0; cc < 16; cc++) {
        SCOPED_TRACE(cc);
        const PhysPt at = Code + 0x200 + cc * 16;
        const uint32_t rel = Leaf - (at + 5);
        Write(at, {
            0xe8, uint8_t(rel), uint8_t(rel >> 8), uint8_t(rel >> 16), uint8_t(rel >> 24),
            0x39, 0xf0,                // cmp eax,esi
            uint8_t(0x70 + cc), 0xf7,  // jcc at
            0xeb, 0xfe,
        });
        reg_eip = at;
        CPU_Cycles = 10;
        CPU_Core_Dynrec_Run();
        EXPECT_EQ(reg_eip, taken[cc] ? at : at + 9);
        EXPECT_EQ(reg_esp, Stack);
        EXPECT_EQ(mem_readd(Stack - 4), at + 5);
    }
}

TEST_F(CallLoopTest, RegisterBasedLeafUsesCurrentBaseAndSignedDisplacement)
{
    Write(Leaf, {0x8b, 0x43, 0xfc, 0xc3}); // mov eax,[ebx-4]; ret
    reg_ebx = Data + 4;
    WarmLeaf();
    RunCycles(12);
    EXPECT_EQ(reg_eip, Code);
    mem_writed(Data + 8, 77);
    reg_ebx += 8;
    RunCycles(6);
    EXPECT_EQ(reg_eip, Code + 11);
    EXPECT_EQ(reg_eax, 77u);
    EXPECT_EQ(reg_edx, 72u);
}

TEST_F(PagedDynrecTest, LoopReloadsReadAndWriteMappingsAfterCycleExit)
{
    Write(Code, {
        0xa1, 0, 0, 5, 0,       // mov eax,[50000h]
        0x83, 0xc0, 1,          // add eax,1
        0xa3, 0, 0, 5, 0,       // mov [50000h],eax
        0x83, 0xf8, 10,         // cmp eax,10
        0x75, 0xee,             // jne Code
        0xeb, 0xfe,
    });
    mem_writed(0x50000, 0);
    reg_eip = Code;
    CPU_Cycles = 15;
    CPU_Core_Dynrec_Run();
    ASSERT_EQ(reg_eip, Code);
    EXPECT_EQ(CPU_Cycles, 0);
    EXPECT_EQ(phys_readd(0x50000), 3u);

    Map(0x50000, 0x60000);
    PAGING_ClearTLB();
    phys_writed(0x60000, 6);
    ASSERT_EQ(mem_readd(0x50000), 6u); // warm the read mapping only
    RunFrom(Code);
    EXPECT_EQ(reg_eip, Code + 18);
    EXPECT_EQ(phys_readd(0x50000), 3u);
    EXPECT_EQ(phys_readd(0x60000), 10u);
    EXPECT_NE(phys_readd(PageTable + 0x50 * 4) & 0x40, 0u); // dirty
}

TEST_F(PagedDynrecTest, IndexedStoreNeedsWriteMappingEvenOnWarmReadPage)
{
    Write(Code, IndexedLoop);
    reg_ebx = 0x60000;
    reg_esi = 0x50000;
    reg_edi = reg_esi + 12;
    reg_edx = 0x50080;
    mem_writed(reg_ebx, 10);
    Map(0x50000, 0x80000);
    PAGING_ClearTLB();
    for (unsigned i = 0; i < 3; ++i) phys_writed(0x80000 + 4*i, i);
    ASSERT_EQ(mem_readd(reg_esi), 0u);
    ASSERT_EQ(phys_readd(PageTable + 0x50 * 4) & 0x40, 0u);
    RunFrom(Code);
    EXPECT_EQ(phys_readd(0x80080), 12u);
    EXPECT_NE(phys_readd(PageTable + 0x50 * 4) & 0x40, 0u);
}

TEST_F(PagedDynrecTest, IndexedCopyChecksBothEndsOfEachRangeAcrossRemappedPages)
{
    Write(Code, {
        0x8b, 0x06,          // mov eax,[esi]
        0x8b, 0x4e, 0xfc,    // mov ecx,[esi-4]
        0x89, 0x0f,          // mov [edi],ecx
        0x89, 0x47, 4,       // mov [edi+4],eax
        0x83, 0xc6, 8,       // add esi,8
        0x83, 0xc7, 8,       // add edi,8
        0x39, 0xd7,          // cmp edi,edx
        0x75, 0xec,          // jne Code
        0xeb, 0xfe,
    });
    Map(0x51000, 0x80000);
    Map(0x61000, 0x90000);
    PAGING_ClearTLB();
    for (unsigned skew = 0; skew < 8; ++skew) {
        const PhysPt src = 0x50fec + skew, dst = 0x60ff0 - skew;
        for (unsigned i = 0; i < 10; ++i) {
            mem_writed(src + 4*i, 0x87654320 + i);
            mem_writed(dst + 4*i, 0);
        }
        reg_esi = src + 4;
        reg_edi = dst;
        reg_edx = dst + 40;
        RunFrom(Code);
        ASSERT_EQ(reg_eip, Code + 20);
        for (unsigned i = 0; i < 10; ++i)
            EXPECT_EQ(mem_readd(dst + 4*i), 0x87654320u + i) << skew << " " << i;
    }
}

TEST_F(PagedDynrecTest, InterveningHandlerInvalidatesPreviousIterationsWriteMapping)
{
    struct Remap : PageHandler {
        void writeb(PhysPt, uint8_t) override { PAGING_LinkPage(0x60, 0x80); }
    } handler;
    Write(Code, {
        0x8b, 0x06,          // mov eax,[esi]
        0x8b, 0x4e, 4,       // mov ecx,[esi+4]
        0x88, 0x03,          // mov [ebx],al
        0x89, 0x07,          // mov [edi],eax
        0x89, 0x4f, 4,       // mov [edi+4],ecx
        0x83, 0xc3, 1,       // add ebx,1
        0x83, 0xc6, 8,       // add esi,8
        0x83, 0xc7, 8,       // add edi,8
        0x39, 0xd7,          // cmp edi,edx
        0x75, 0xe7,          // jne Code
        0xeb, 0xfe,
    });
    reg_esi = 0x50000;
    reg_edi = 0x60000;
    reg_edx = 0x60010;
    reg_ebx = 0x70fff;
    mem_writeb(reg_ebx, 0);
    for (unsigned i = 0; i < 4; ++i) {
        mem_writed(reg_esi + 4*i, 11 + i);
        mem_writed(reg_edi + 4*i, 0);
        phys_writed(0x80000 + 4*i, 0);
    }
    auto *const old = MEM_GetPageHandler(0x71);
    MEM_SetPageHandler(0x71, 1, &handler);
    PAGING_LinkPage(0x71, 0x71);
    RunFrom(Code);
    MEM_SetPageHandler(0x71, 1, old);
    PAGING_ClearTLB();
    ASSERT_EQ(reg_eip, Code + 25);
    EXPECT_EQ(phys_readd(0x60000), 11u);
    EXPECT_EQ(phys_readd(0x60004), 12u);
    EXPECT_EQ(phys_readd(0x60008), 0u);
    EXPECT_EQ(phys_readd(0x80008), 13u);
    EXPECT_EQ(phys_readd(0x8000c), 14u);
}

TEST_F(PagedDynrecTest, RepeatedReadFollowsRemapByInterveningWriteHandler)
{
    struct Remap : PageHandler {
        void writed(PhysPt, uint32_t) override { PAGING_LinkPage(0x50, 0x60); }
    } handler;
    Write(Code, {
        0x8b, 0x03, // mov eax,[ebx]
        0x89, 0x02, // mov [edx],eax
        0x8b, 0x0b, // mov ecx,[ebx]
        0xeb, 0xfe,
    });
    reg_ebx = 0x50000;
    reg_edx = 0x70000;
    mem_writed(0x50000, 17);
    phys_writed(0x60000, 23);
    auto *const old = MEM_GetPageHandler(0x70);
    MEM_SetPageHandler(0x70, 1, &handler);
    PAGING_LinkPage(0x70, 0x70);
    RunFrom(Code);
    MEM_SetPageHandler(0x70, 1, old);
    PAGING_ClearTLB();
    EXPECT_EQ(reg_eax, 17u);
    EXPECT_EQ(reg_ecx, 23u);
}

/* The VGA handler received all of EAX as a byte index and read past its table. */
TEST_F(PagedDynrecTest, CheckedStoresNarrowGuestRegistersBeforeCallingHandlers)
{
    struct Capture : PageHandler {
        uint32_t byte_value = 0, word_value = 0;
        bool writeb_checked(PhysPt, uint8_t value) override
        {
            byte_value = value;
            return false;
        }
        bool writew_checked(PhysPt, uint16_t value) override
        {
            word_value = value;
            return false;
        }
    } handler;
    Write(Code, {
        0x88, 0x03,       // mov [ebx],al
        0x66, 0x89, 0x03, // mov [ebx],ax
        0xeb, 0xfe,
    });
    reg_ebx = 0x70000;
    reg_eax = 0x428905;
    auto *const old = MEM_GetPageHandler(0x70);
    MEM_SetPageHandler(0x70, 1, &handler);
    PAGING_LinkPage(0x70, 0x70);
    RunFrom(Code);
    MEM_SetPageHandler(0x70, 1, old);
    PAGING_ClearTLB();
    EXPECT_EQ(handler.byte_value, 0x05u);
    EXPECT_EQ(handler.word_value, 0x8905u);
}

TEST_F(PagedDynrecTest, DescendingByteLoadsAcrossRemappedPages)
{
    Write(Code, {
        0x0f, 0xb6, 0x43, 3, // movzx eax,byte [ebx+3]
        0x0f, 0xbe, 0x4b, 2, // movsx ecx,byte [ebx+2]
        0x0f, 0xb6, 0x53, 1, // movzx edx,byte [ebx+1]
        0x0f, 0xb6, 0x33,    // movzx esi,byte [ebx]
        0xeb, 0xfe,
    });
    Map(0x51000, 0x60000);
    PAGING_ClearTLB();
    for (uint32_t base : {0x50000u, 0x50ffcu, 0x50ffeu}) {
        reg_ebx = base;
        for (unsigned i = 0; i < 4; i++) mem_writeb(base + i, 0x80 + i);
        RunFrom(Code);
        EXPECT_EQ(reg_eax, 0x83u);
        EXPECT_EQ(reg_ecx, 0xffffff82u);
        EXPECT_EQ(reg_edx, 0x81u);
        EXPECT_EQ(reg_esi, 0x80u);
    }
}

TEST_F(PagedDynrecTest, AdjacentStoresStopAtFirstMissingPage)
{
    Write(Code, {
        0x89, 0x03,       // mov [ebx],eax
        0x89, 0x4b, 4,    // mov [ebx+4],ecx
        0x89, 0x53, 8,    // mov [ebx+8],edx
        0xeb, 0xfe,
    });
    Write(Handler, {0xeb, 0xfe});
    reg_eax = 17;
    reg_ecx = 23;
    reg_edx = 31;
    for (uint32_t base : {Missing - 12, Missing - 8}) {
        reg_ebx = base;
        mem_writed(base, 0);
        RunFrom(Code);
        EXPECT_EQ(mem_readd(base), 17u);
        EXPECT_EQ(mem_readd(base + 4), 23u);
        if (base + 8 == Missing) {
            EXPECT_EQ(reg_eip, Handler);
            EXPECT_EQ(paging.cr2, Missing);
            EXPECT_EQ(mem_readd(reg_esp + 4), Code + 5);
        } else {
            EXPECT_EQ(mem_readd(base + 8), 31u);
        }
    }
}

/* An interrupt at cycle exhaustion saw a clear carry after CMP 1,2. */
TEST_F(PagedDynrecTest, PollingCompareExitsWithExactCyclesAndFlags)
{
    Write(Code, {
        0x3b, 0x03, // cmp eax,[ebx]
        0x75, 0xfc, // jne Code
        0xeb, 0xfe,
    });
    Write(Handler, {0x19, 0xd2, 0xeb, 0xfe}); // sbb edx,edx
    reg_ebx = 0x50000;
    reg_eax = 1;
    mem_writed(reg_ebx, 2);
    reg_eip = Code;
    CPU_Cycles = 15;
    CPU_Core_Dynrec_Run();
    EXPECT_EQ(reg_eip, Code);
    EXPECT_EQ(CPU_Cycles, -1);
    RunFrom(Handler);
    EXPECT_EQ(reg_edx, 0xffffffffu);

    Map(reg_ebx, 0x60000);
    PAGING_ClearTLB();
    phys_writed(0x60000, 1);
    reg_eip = Code;
    CPU_Cycles = 2;
    CPU_Core_Dynrec_Run();
    EXPECT_EQ(reg_eip, Code + 4);
    EXPECT_EQ(CPU_Cycles, 0);
    RunFrom(Handler);
    EXPECT_EQ(reg_edx, 0u);
}

TEST_F(PagedDynrecTest, WiderReadAtSameAddressFaultsOnSecondPage)
{
    Write(Code, {
        0x0f, 0xb6, 0x03, // movzx eax,byte [ebx]
        0x8b, 0x13,       // mov edx,[ebx]
        0xeb, 0xfe,
    });
    Write(Handler, {0xeb, 0xfe});
    reg_ebx = Missing - 1;
    mem_writeb(reg_ebx, 42);
    reg_edx = 99;
    RunFrom(Code);
    EXPECT_EQ(reg_eip, Handler);
    EXPECT_EQ(paging.cr2, Missing);
    EXPECT_EQ(reg_eax, 42u);
    EXPECT_EQ(reg_edx, 99u);
}

TEST_F(PagedDynrecTest, LoopAdvancesBaseAcrossNoncontiguousPages)
{
    Write(Code, {
        0x03, 0x03,       // add eax,[ebx]
        0x83, 0xc3, 4,    // add ebx,4
        0x39, 0xcb,       // cmp ebx,ecx
        0x75, 0xf7,       // jne Code
        0xeb, 0xfe,
    });
    Map(0x51000, 0x70000);
    PAGING_ClearTLB();
    reg_eax = 0;
    reg_ebx = 0x50ffc;
    reg_ecx = 0x51004;
    mem_writed(0x50ffc, 7);
    mem_writed(0x51000, 13);
    RunFrom(Code);
    EXPECT_EQ(reg_eax, 20u);
    EXPECT_EQ(reg_ebx, reg_ecx);
}

TEST_F(PagedDynrecTest, SegmentBasesAndScaledOffsetsFollowPageRemapping)
{
    Write(Code, {
        0x8b, 0x04, 0x8d, 0x00, 0x10, 0x00, 0x00, // mov eax,[ecx*4+1000h]
        0x8b, 0x55, 0xfc,                         // mov edx,[ebp-4]
        0x36, 0x89, 0x04, 0xe3,                   // mov ss:[ebx],eax (SIB without index)
        0x8d, 0x75, 0xfc,                         // lea esi,[ebp-4]
        0xeb, 0xfe,                               // jmp $
    });
    Segs.phys[ds] = 0x50000;
    Segs.phys[ss] = 0x60000;
    reg_ecx = 3;
    reg_ebp = 0x1010;
    reg_ebx = 0x1020;
    phys_writed(0x6100c, 0x12345678);
    for (const PhysPt page : {0x70000u, 0x80000u}) {
        Map(0x51000, page);
        PAGING_ClearTLB();
        phys_writed(page + 12, page);
        RunFrom(Code);
        EXPECT_EQ(reg_eax, page);
        EXPECT_EQ(reg_edx, 0x12345678u);
        EXPECT_EQ(phys_readd(0x61020), page);
        EXPECT_EQ(reg_esi, 0x100cu);
    }
}

TEST_F(PagedDynrecTest, ReusedPushFollowsChangedStackBase)
{
    Write(Code, {0x50, 0xeb, 0xfe});
    reg_eax = 11;
    RunFrom(Code);
    reg_esp = Stack;
    Segs.phys[ss] = 0x20000;
    reg_eax = 22;
    RunFrom(Code);
    EXPECT_EQ(reg_esp, Stack - 4);
    EXPECT_EQ(mem_readd(Stack - 4), 11u);
    EXPECT_EQ(mem_readd(0x20000 + Stack - 4), 22u);
}

/* A block translated while the stack was 32-bit moves ESP and addresses the
   stack without the stack masks; entered with a 16-bit stack, it must still
   wrap SP and keep ESP's high word. */
TEST_F(PagedDynrecTest, BlockForFlatStackFollows16BitStack)
{
    Write(Code, {0x50, 0xeb, 0xfe});  // push eax; jmp $
    reg_eax = 0x11111111;
    RunFrom(Code);
    EXPECT_EQ(reg_esp, Stack - 4);

    cpu.stack.big = false;
    cpu.stack.mask = 0xffff;
    cpu.stack.notmask = 0xffff0000;
    reg_esp = 0x00030000;
    reg_eax = 0x22222222;
    RunFrom(Code);
    EXPECT_EQ(reg_esp, 0x0003fffcu);
    EXPECT_EQ(mem_readd(0xfffc), 0x22222222u);
}

/* With ESP in a host register, a push that missed the TLB went through the C
   helper, which moved ESP in cpu_regs only; the next push reused the old ESP. */
TEST_F(PagedDynrecTest, PushThroughHelperMovesPinnedEsp)
{
    PAGING_ClearTLB(); // the first push misses the TLB
    Write(Code, {
        0xb8, 0x11, 0x11, 0x11, 0x11, // mov eax,11111111h
        0xbb, 0x22, 0x22, 0x22, 0x22, // mov ebx,22222222h
        0x50,                         // push eax
        0x53,                         // push ebx
        0x59,                         // pop ecx
        0x5a,                         // pop edx
        0xeb, 0xfe,                   // jmp $
    });

    RunFrom(Code);

    EXPECT_EQ(reg_esp, Stack);
    EXPECT_EQ(reg_ecx, 0x22222222u);
    EXPECT_EQ(reg_edx, 0x11111111u);
    EXPECT_EQ(mem_readd(Stack - 4), 0x11111111u);
}


/* The registers, flags and memory a random sequence of 32-bit integer ops
   leaves, liftable ones mixed with ops that read their flags or end a
   region, are the normal core's. */
TEST_F(PagedDynrecTest, CarryIsLiveOnlyOnTheLoopBackedge)
{
    Write(Code, {
        0x31, 0xdb,             // xor ebx,ebx
        0x83, 0xd3, 0x00,       // adc ebx,0
        0xb8, 0, 0, 0, 0,       // mov eax,0
        0x83, 0xe8, 0x01,       // sub eax,1
        0x49,                   // dec ecx
        0x75, 0xf2,             // jnz back to adc
        0x31, 0xc0,             // xor eax,eax
        0xeb, 0xfe,
    });
    reg_ecx = 4;
    RunFrom(Code);
    EXPECT_EQ(reg_ebx, 3u);
    EXPECT_EQ(reg_ecx, 0u);
}

/* inc keeps the CF of the sbb before it, which the dynrec loaded with code
   that overwrote it with the old CF: 0 here instead of 1. */
TEST_F(PagedDynrecTest, IncKeepsCarryOfSbb)
{
    Write(Code, {
        0xf8,                         // clc
        0xb8, 0x78, 0x56, 0x34, 0x12, // mov eax,12345678h
        0x1d, 0x7b, 0xed, 0x9d, 0xc1, // sbb eax,0c19ded7bh: borrows
        0x41,                         // inc ecx
        0x9c, 0x5b,                   // pushfd; pop ebx
        0xeb, 0xfe,
    });
    RunFrom(Code);

    EXPECT_EQ(reg_eax, 0x509668fdu);
    EXPECT_EQ(reg_ebx & FLAG_CF, FLAG_CF);
}

/* Doom's renderer rewrites the immediates of its adds. The instruction list
   stopped at the first rewritten byte, so nothing after it was lifted; a
   lifted immediate is read where it lives, so each rewrite takes effect. */
TEST_F(PagedDynrecTest, RewrittenImmediateInRegionTakesEffect)
{
    Write(Code, {
        0xb8, 0x01, 0x00, 0x00, 0x00, // mov eax,1
        0x05, 0x00, 0x00, 0x00, 0x00, // add eax,imm32: rewritten
        0x83, 0xc0, 0x00,             // add eax,imm8: rewritten
        0x89, 0xc3,                   // mov ebx,eax
        0xeb, 0xfe,
    });
    for (uint32_t pass = 1; pass <= 6; pass++) {
        for (int k = 0; k < 4; k++) mem_writeb(Code + 6 + k, uint8_t((pass << 4) >> (8 * k)));
        mem_writeb(Code + 12, uint8_t(-int(pass)));
        RunFrom(Code);

        EXPECT_EQ(reg_ebx, 1 + (pass << 4) - pass) << pass;
    }
}

/* Repeated computations share one register. Thirteen of them, all live at
   once, are more than the region has registers for, so the region is
   emitted without sharing; it used to abort translation. */
TEST_F(PagedDynrecTest, RegionWithMoreSharedValuesThanRegisters)
{
    const PhysPt data = 0x50000;
    std::vector<uint8_t> code;
    uint32_t expect = 0;
    for (uint8_t k = 1; k <= 13; k++) code.insert(code.end(), {0x8d, 0x56, uint8_t(k * 4)}); // lea edx,[esi+k*4]
    for (uint8_t k = 1; k <= 13; k++) {
        code.insert(code.end(), {0x03, 0x46, uint8_t(k * 4)}); // add eax,[esi+k*4]
        mem_writed(data + k * 4, 0x01010101u * k);
        expect += 0x01010101u * k;
    }
    code.insert(code.end(), {0xeb, 0xfe});
    Write(Code, code);
    reg_eax = 0;
    reg_esi = data;
    RunFrom(Code);

    EXPECT_EQ(reg_eax, expect);
}

/* PF is the parity of the result's low byte. jp and jnp took it from all 32
   bits, so they disagreed with pushfd, in both cores. */
TEST_F(PagedDynrecTest, JnpReadsParityOfLowByte)
{
    Bits (*const cores[2])(void) = {CPU_Core_Normal_Run, CPU_Core_Dynrec_Run};
    for (int c = 0; c < 2; c++) {
        CPU_Core_Dynrec_Cache_Reset();
        Write(Code, {
            0xb8, 0x00, 0x00, 0x00, 0xe0, // mov eax,0e0000000h
            0xb9, 0x00, 0x00, 0x2b, 0x6d, // mov ecx,6d2b0000h
            0xc1, 0xe8, 0x1a,             // shr eax,26: 38h
            0x31, 0xc1,                   // xor ecx,eax: 38h, odd; all of ecx even
            0x7b, 0x03,                   // jnp over the setb
            0x0f, 0x92, 0xc1,             // setb cl
            0x7b, 0x01,                   // jnp over the inc
            0x45,                         // inc ebp
            0xeb, 0xfe,
        });
        reg_ebp = 0;
        RunFrom(Code, cores[c]);

        EXPECT_EQ(reg_ecx, 0x6d2b0038u) << c;
        EXPECT_EQ(reg_ebp, 0u) << c;
    }
}

/* The decoder ended a block once the open region's size bound, which counts
   each access's slow path at its largest, left no room: a run of loads was
   cut into blocks of 17 instructions. The region is emitted instead, and each
   emitted slow path reserves only its own size. */
TEST_F(PagedDynrecTest, LongRegionDoesNotEndBlock)
{
    std::vector<uint8_t> code;
    for (unsigned k = 0; k < 28; k++) code.insert(code.end(), {0x8b, 0x05, uint8_t(4 * k), 0x00, 0x05, 0x00});  // mov eax,[0x50000+4k]
    code.insert(code.end(), {0xeb, 0xfe});
    Write(Code, code);
    EXPECT_EQ(CPU_Core_Dynrec_TranslateAt(Code), code.size());
}

/* In 32-bit code x87 ops are lifted into regions with the integer ops around
   them. */
TEST_F(PagedDynrecTest, X87SequencesMatchNormalCore)
{
    X87SequencesMatchNormalCore(true, 0x50000, [](std::vector<uint8_t> code, Bits (*core)(void)) {
        CPU_Core_Dynrec_Cache_Reset();
        code.insert(code.end(), {0xeb, 0xfe});
        Write(Code, code);
        RunFrom(Code, core);
    });
}

TEST_F(PagedDynrecTest, IntegerSequencesMatchNormalCore)
{
    std::mt19937 rng(386);
    const auto pick = [&rng](unsigned n) { return unsigned(rng() % n); };
    const PhysPt data = 0x50000;
    const uint8_t dst[] = {0, 1, 2, 3, 5}; // never esp, or esi and edi, the pointers
    const auto src = [&pick]() { const unsigned r = pick(7); return uint8_t(r < 4 ? r : r + 1); };

    for (int round = 0; round < 400; round++) {
        std::vector<uint8_t> code;
        const auto imm32 = [&code](uint32_t v) {
            for (int k = 0; k < 4; k++) code.push_back(uint8_t(v >> (8 * k)));
        };
        // modrm with reg, then a register or a memory operand
        const auto rm = [&](uint8_t reg, bool mem, uint8_t r) {
            if (!mem) { code.push_back(uint8_t(0xc0 | reg << 3 | r)); return; }
            const uint8_t at = uint8_t(4 * pick(12) + (pick(8) ? 0 : 1));
            switch (pick(3)) {
            case 0: code.push_back(uint8_t(reg << 3 | 5)); imm32(data + at); break;          // [disp32]
            case 1: code.insert(code.end(), {uint8_t(0x47 | reg << 3), at}); break;          // [edi+disp8]
            default: code.insert(code.end(), {uint8_t(0x44 | reg << 3), 0xb7, at}); break;   // [edi+esi*4+disp8]
            }
        };
        // random, small, or where signed overflow happens
        const auto rand32 = [&]() { return pick(2) ? uint32_t(rng()) : pick(2) ? uint32_t(pick(5)) - 2 : 0x7ffffffeu + pick(4); };
        bool af_undefined = false; // after shld and shrd, which both cores leave as last filled
        for (int n = 0; n < 30; n++) {
            const uint8_t d = dst[pick(5)];
            switch (pick(21)) {
            case 0: case 1: { // alu r/m,r and r,r/m: add or adc sbb and sub xor cmp
                const uint8_t op = uint8_t(pick(8) << 3), mem = uint8_t(pick(2));
                if (pick(2)) { code.push_back(uint8_t(op | 1)); rm(src(), mem, d); }
                else { code.push_back(uint8_t(op | 3)); rm(d, mem, src()); }
                break;
            }
            case 2: { // alu r/m,imm
                const bool byte = pick(2);
                code.push_back(byte ? 0x83 : 0x81);
                rm(uint8_t(pick(8)), pick(2), d);
                if (byte) code.push_back(uint8_t(rand32()));
                else imm32(rand32());
                break;
            }
            case 3: code.push_back(uint8_t(pick(8) << 3 | 5)); imm32(rand32()); break; // alu eax,imm
            case 4: code.push_back(0x85); rm(src(), pick(2), src()); break;           // test
            case 5: code.push_back(0xa9); imm32(rand32()); break;
            case 6: code.push_back(0x89); { const bool mem = pick(2); rm(src(), mem, d); } break;
            case 7: code.push_back(0x8b); rm(d, pick(2), src()); break;
            case 8: code.push_back(0x8d); rm(d, true, 0); break;                     // lea
            case 9:
                if (pick(2)) { code.push_back(uint8_t(0xb8 + d)); imm32(rand32()); }
                else { code.push_back(0xc7); rm(0, pick(2), d); imm32(rand32()); }
                break;
            case 10: code.push_back(uint8_t((pick(2) ? 0x40 : 0x48) + d)); break;  // inc, dec
            case 11: { // shl, shr, sar r,imm
                const uint8_t ops[] = {4, 5, 7};
                code.insert(code.end(), {0xc1, uint8_t(0xc0 | ops[pick(3)] << 3 | d), uint8_t(pick(34))});
                break;
            }
            case 12: { // movzx, movsx
                const uint8_t op = uint8_t(0xb6 + (pick(2) ? 8 : 0) + pick(2));
                code.insert(code.end(), {0x0f, op});
                rm(d, pick(2), uint8_t(pick(8)));
                break;
            }
            case 13: // readers of the flags: setcc, jcc over an inc or a setcc, pushfd and pop
                switch (pick(4)) {
                case 0: code.insert(code.end(), {0x0f, uint8_t(0x90 + pick(16)), uint8_t(0xc0 + pick(4))}); break;
                case 1: code.insert(code.end(), {uint8_t(0x70 + pick(16)), 0x01, uint8_t(0x40 + d)}); break;
                case 2: // only the path that does not branch reads the flags
                    code.insert(code.end(), {uint8_t(0x70 + pick(16)), 0x03, 0x0f, uint8_t(0x90 + pick(16)), uint8_t(0xc0 + pick(4))});
                    break;
                default: code.insert(code.end(), {0x9c, uint8_t(0x58 + d)}); break;
                }
                break;
            case 14: code.insert(code.end(), {0x66, 0x01, uint8_t(0xc0 | src() << 3 | d)}); break; // 16-bit, ends a region
            case 15: // byte moves, al..bh
                switch (pick(4)) {
                case 0: code.push_back(0x88); rm(uint8_t(pick(8)), pick(2), uint8_t(pick(8))); break;
                case 1: code.push_back(0x8a); rm(uint8_t(pick(8)), pick(2), uint8_t(pick(8))); break;
                case 2: code.push_back(0xc6); rm(0, pick(2), uint8_t(pick(8))); code.push_back(uint8_t(rng())); break;
                default: code.insert(code.end(), {uint8_t(0xb0 + pick(8)), uint8_t(rng())}); break;
                }
                break;
            case 17: // push, pop; call +0, and ret to the next instruction
                switch (pick(6)) {
                case 4: code.push_back(0xe8); imm32(0); break;
                case 5: {
                    const bool imm = pick(2) != 0;
                    code.push_back(0x68); imm32(Code + uint32_t(code.size()) + 4 + (imm ? 3 : 1));
                    if (imm) code.insert(code.end(), {0xc2, 0x08, 0x00}); // and drops 8 bytes
                    else code.push_back(0xc3);
                    break;
                }
                case 0: code.push_back(uint8_t(0x50 + src())); break;
                case 1: code.push_back(0x68); imm32(rand32()); break;
                case 2: code.insert(code.end(), {0x6a, uint8_t(rng())}); break;
                default: code.push_back(uint8_t(0x58 + d)); break;
                }
                break;
            case 19: // rol, ror, shld, shrd by an immediate
                if (pick(2)) code.insert(code.end(), {0xc1, uint8_t(0xc0 | pick(2) << 3 | d), uint8_t(pick(40))});
                else {
                    code.insert(code.end(), {0x0f, uint8_t(pick(2) ? 0xa4 : 0xac), uint8_t(0xc0 | src() << 3 | d), uint8_t(pick(40))});
                    af_undefined = true;
                }
                break;
            case 18: // inc, dec r/m32, then often a jcc
                code.push_back(0xff); rm(uint8_t(pick(2)), pick(2), d);
                if (pick(2)) code.insert(code.end(), {uint8_t(0x70 + pick(16)), 0x01, 0x90});
                break;
            case 16: // mov al/eax,[moffs] and back
                code.push_back(uint8_t(0xa0 + pick(4)));
                imm32(data + 4 * pick(12) + (pick(8) ? 0 : 1));
                break;
            default: code.push_back(pick(4) ? 0x90 : 0x41); break; // nop, or inc ecx
            }
        }
        code.insert(code.end(), {0x9c, 0x8f, 0x05}); // pushfd; pop [data+0x80]
        imm32(data + 0x80);
        code.insert(code.end(), {0xeb, 0xfe});

        struct State { uint32_t regs[8], flags; uint8_t mem[64]; } got[2];
        Bits (*const cores[2])(void) = {CPU_Core_Normal_Run, CPU_Core_Dynrec_Run};
        std::mt19937 state_rng{uint32_t(round)};
        uint32_t regs[8], mem[16];
        for (auto& r : regs) r = state_rng();
        for (auto& m : mem) m = state_rng();
        for (int c = 0; c < 2; c++) {
            CPU_Core_Dynrec_Cache_Reset();
            Write(Code, code);
            for (unsigned k = 0; k < 16; k++) mem_writed(data + 4 * k, mem[k]);
            for (unsigned k = 0; k < 8; k++) cpu_regs.regs[k].dword[DW_INDEX] = regs[k];
            const bool small_stack = (round & 3) == 3;
            cpu.stack.mask = small_stack ? 0xffff : 0xffffffff;
            cpu.stack.notmask = ~cpu.stack.mask;
            reg_esp = small_stack ? 0x12348010 : Stack; // a 16-bit stack at 8010h
            // the final pushfd writes where a pop reads, so each run starts from the same stack
            const PhysPt top = small_stack ? 0x8010 : Stack;
            for (PhysPt k = top - 0x100; k < top + 0x100; k += 4) mem_writed(k, k * 0x9e3779b9u);
            reg_esi = regs[6] & 3;
            reg_edi = data;
            CPU_SetFlags(regs[0], FMASK_TEST);
            if (round & 1) PAGING_ClearTLB(); // the accesses take their slow paths
            RunFrom(Code, cores[c]);
            State& st = got[c];
            for (unsigned k = 0; k < 8; k++) st.regs[k] = cpu_regs.regs[k].dword[DW_INDEX];
            st.flags = mem_readd(data + 0x80) & FMASK_TEST;
            for (unsigned k = 0; k < 64; k++) st.mem[k] = mem_readb(data + k);
        }
        testing::Message bytes;
        for (uint8_t byte : code) bytes << std::hex << unsigned(byte) << ' ';
        SCOPED_TRACE(testing::Message() << "round " << round << ": " << bytes);
        for (unsigned k = 0; k < 8; k++) ASSERT_EQ(got[1].regs[k], got[0].regs[k]) << "reg " << k;
        const uint32_t flags_mask = af_undefined ? ~uint32_t(FLAG_AF) : ~0u;
        ASSERT_EQ(got[1].flags & flags_mask, got[0].flags & flags_mask);
        ASSERT_EQ(0, memcmp(got[1].mem, got[0].mem, 64));
    }
}

/* A fault inside a run of instructions emitted together leaves the
   instructions before it done and the ones after it undone. */
TEST_F(PagedDynrecTest, FaultInRegionKeepsEarlierInstructions)
{
    const uint8_t loads[] = {0x8b, 0x1d}, stores[] = {0x89, 0x05}; // mov ebx,[m]; mov [m],eax
    for (const uint8_t* access : {loads, stores}) {
        CPU_Core_Dynrec_Cache_Reset();
        std::vector<uint8_t> code = {
            0xb8, 0x01, 0x00, 0x00, 0x00, // mov eax,1
            0x8d, 0x50, 0x05,             // lea edx,[eax+5]
            access[0], access[1],
        };
        for (int k = 0; k < 4; k++) code.push_back(uint8_t((Missing + 8) >> (8 * k)));
        code.insert(code.end(), {0x41, 0x89, 0xc3, 0xeb, 0xfe}); // inc ecx; mov ebx,eax
        Write(Code, code);
        Write(Handler, {0x8b, 0x74, 0x24, 0x04, 0xeb, 0xfe}); // mov esi,[esp+4]: the faulting eip
        reg_esp = Stack;
        reg_ebx = 0x77;
        reg_ecx = 0x10;

        RunFrom(Code);

        EXPECT_EQ(reg_eip, Handler + 4);
        EXPECT_EQ(paging.cr2, Missing + 8);
        EXPECT_EQ(reg_esi, Code + 8);
        EXPECT_EQ(reg_eax, 1u);
        EXPECT_EQ(reg_edx, 6u);
        EXPECT_EQ(reg_ebx, 0x77u);
        EXPECT_EQ(reg_ecx, 0x10u);
    }
}

/* A push, call or ret whose stack access faults leaves ESP as it was. The
   region moved ESP before the write, so the fault frame held ESP 4 low and
   Quake quit at start. Runs at ring 3, so the frame goes to the ring 0 stack. */
TEST_F(PagedDynrecTest, FaultingStackOpInRegionKeepsEsp)
{
    const PhysPt tss = 0x14000;
    const uint32_t user[] = {0x0000ffff, 0x00cffa00, 0x0000ffff, 0x00cff200, // ring 3 code and data
                             (tss << 16) | 0x67, 0x00008900 | (tss >> 16)};    // 32-bit tss
    for (unsigned i = 0; i < 6; i++) phys_writed(Gdt + 24 + i * 4, user[i]);
    cpu.gdt.SetLimit(47);
    phys_writed(tss + 4, Stack); // esp0
    phys_writed(tss + 8, 0x10);  // ss0
    ASSERT_FALSE(CPU_LTR(0x28));
    phys_writed(PageDir, PageTable | 7);
    for (PhysPt page = 0; page < 0x400000; page += 4096) Map(page, page == Missing ? 0 : page);
    for (PhysPt page = 0; page < 0x400000; page += 4096)
        if (page != Missing) phys_writed(PageTable + (page >> 12) * 4, page | 7);
    PAGING_ClearTLB();
    // mov edx,[esp+16]; mov esi,[esp+4]: the esp and eip pushed
    Write(Handler, {0x8b, 0x54, 0x24, 0x10, 0x8b, 0x74, 0x24, 0x04, 0xeb, 0xfe});
    const struct { std::vector<uint8_t> op; uint32_t esp; } cases[] = {
        {{0x53}, Missing + 4},                         // push ebx
        {{0xe8, 0x00, 0x00, 0x00, 0x00}, Missing + 4}, // call +0
        {{0xc3}, Missing},                             // ret
    };
    for (const auto& c : cases) {
        CPU_Core_Dynrec_Cache_Reset();
        cpu.cpl = 3;
        Segs.val[cs] = 0x1b;
        ASSERT_FALSE(CPU_SetSegGeneral(ss, 0x23));
        ASSERT_FALSE(CPU_SetSegGeneral(ds, 0x23));
        std::vector<uint8_t> code = {0xb8, 0x01, 0x00, 0x00, 0x00}; // mov eax,1
        code.insert(code.end(), c.op.begin(), c.op.end());
        code.insert(code.end(), {0xeb, 0xfe});
        Write(Code, code);
        reg_eax = 0;
        reg_esp = c.esp;

        RunFrom(Code);

        EXPECT_EQ(reg_eip, Handler + 8) << int(c.op[0]);
        EXPECT_EQ(paging.cr2, Missing) << int(c.op[0]);
        EXPECT_EQ(reg_eax, 1u) << int(c.op[0]);
        EXPECT_EQ(reg_edx, c.esp) << int(c.op[0]);
        EXPECT_EQ(reg_esi, Code + 5) << int(c.op[0]);
    }
}

/* A guarded helper that faulted part way through (pushad here) left ESP
   where its last push stopped, so the fault frame and every later pop were
   off: Explorer and PCMark died with "illegal operation" under Windows 98. */
TEST_F(PagedDynrecTest, FaultInHelperRestoresEsp)
{
    const uint32_t esp = Missing + 0x1000 + 20; // five pushes fit, the sixth faults
    Write(Code, {0x60, 0xeb, 0xfe});            // pushad; jmp $
    Write(Handler, {0x89, 0xe3, 0xeb, 0xfe});   // mov ebx,esp; jmp $
    reg_esp = esp;

    RunFrom(Code);

    EXPECT_EQ(reg_eip, Handler + 2);
    EXPECT_EQ(paging.cr2, Missing + 0xffc);
    EXPECT_EQ(reg_ebx, esp - 16); // error code, eip, cs and eflags only
}


/* Far transfers set EIP to their own start before calling the helper, and a
   fault in it added the instruction's offset in the block once more, so the
   guest restarted past the faulting instruction. */
TEST_F(PagedDynrecTest, FaultInFarReturnRestartsIt)
{
    Write(Code, {0x90, 0xcb});                           // nop; retf
    Write(Handler, {0x8b, 0x5c, 0x24, 0x04, 0xeb, 0xfe}); // mov ebx,[esp+4]; jmp $
    reg_esp = Missing - 4; // the offset pops, the selector faults
    phys_writed(Missing - 4, Code);

    RunFrom(Code);

    EXPECT_EQ(reg_eip, Handler + 4);
    EXPECT_EQ(reg_ebx, Code + 1); // the faulting retf
}


/* A string instruction without rep runs its helper with a count of one, and
   a fault there wrote that count into ECX as if a rep had stopped part way. */
TEST_F(PagedDynrecTest, FaultInSingleStringOpKeepsEcx)
{
    Write(Code, {
        0xb9, 0x78, 0x56, 0x34, 0x12, // mov ecx,12345678h
        0xbe, 0x00, 0x00, 0x04, 0x00, // mov esi,Missing
        0xac,                         // lodsb
        0xeb, 0xfe,                   // jmp $
    });
    Write(Handler, {0xeb, 0xfe});

    RunFrom(Code);

    EXPECT_EQ(reg_eip, Handler);
    EXPECT_EQ(paging.cr2, Missing);
    EXPECT_EQ(reg_ecx, 0x12345678u);
}

}

#endif
