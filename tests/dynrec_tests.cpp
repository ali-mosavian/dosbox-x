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

#include <vector>

#include <gtest/gtest.h>

#include "cpu.h"
#include "mem.h"
#include "paging.h"
#include "regs.h"

void CPU_Core_Dynrec_Cache_Init(bool enable_cache);
void CPU_Core_Dynrec_Cache_Reset(void);
extern bool use_dynamic_core_with_paging;

namespace
{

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
    void Run(std::vector<uint8_t> code)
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
            CPU_Core_Dynrec_Run();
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

/* A page fault inside a helper that generated code calls (rep stosb here)
   was handled by running the guest's handler nested inside that helper, so
   a handler that never returns hung the core. It must leave the block at the
   faulting instruction, with the progress made so far, like 86Box does. */
TEST_F(DynrecTest, PageFaultInHelperLeavesBlock)
{
    const PhysPt page_dir = 0x10000, page_table = 0x11000, gdt = 0x12000, idt = 0x13000;
    const PhysPt code = 0x20000, handler = 0x21000, stack = 0x30000, missing = 0x40000;
    auto write = [](PhysPt at, std::vector<uint8_t> bytes) {
        for (size_t i = 0; i < bytes.size(); i++) phys_writeb(at + i, bytes[i]);
    };
    for (PhysPt page = 0; page < 0x400000; page += 4096)
        phys_writed(page_table + (page >> 12) * 4, page == missing ? 0 : page | 3);
    phys_writed(page_dir, page_table | 3);
    for (unsigned i = 1; i < 1024; i++) phys_writed(page_dir + i * 4, 0);
    const uint32_t descriptors[] = {0, 0, 0x0000ffff, 0x00cf9a00, 0x0000ffff, 0x00cf9200};
    for (unsigned i = 0; i < 6; i++) phys_writed(gdt + i * 4, descriptors[i]);
    phys_writed(idt + 14 * 8, (0x08 << 16) | (handler & 0xffff));
    phys_writed(idt + 14 * 8 + 4, (handler & 0xffff0000) | 0x8e00);
    write(code, {
        0xb9, 0x08, 0x00, 0x00, 0x00, // mov ecx,8
        0xbf, 0xfc, 0xff, 0x03, 0x00, // mov edi,3fffch
        0xb0, 0xaa,                   // mov al,0aah
        0xf3, 0xaa,                   // rep stosb
        0xeb, 0xfe,                   // jmp $
    });
    write(handler, {0xb8, 0x34, 0x12, 0x00, 0x00, 0xeb, 0xfe}); // mov eax,1234h; jmp $

    const auto saved_gdt = cpu.gdt;
    const auto saved_idt = cpu.idt;
    const bool saved_big = cpu.code.big;
    const bool saved_stack_big = cpu.stack.big;
    const Bitu saved_cpl = cpu.cpl;
    const bool saved_with_paging = use_dynamic_core_with_paging;
    CPU_Decoder * const saved_decoder = cpudecoder;
    use_dynamic_core_with_paging = true;
    cpu.gdt.SetBase(gdt);
    cpu.gdt.SetLimit(23);
    cpu.idt.SetBase(idt);
    cpu.idt.SetLimit(0x7ff);
    CPU_SET_CRX(3, page_dir);
    CPU_SET_CRX(0, cpu.cr0 | CR0_PROTECTION | CR0_PAGING);
    cpu.cpl = 0;
    cpu.code.big = true;
    Segs.val[cs] = 0x08;
    Segs.phys[cs] = 0;
    CPU_SetSegGeneral(ds, 0x10);
    CPU_SetSegGeneral(es, 0x10);
    CPU_SetSegGeneral(ss, 0x10);
    reg_esp = stack;
    reg_eip = code;

    for (int i = 0; i < 100 && (i == 0 || mem_readw(reg_eip) != 0xfeeb); i++) {
        CPU_Cycles = 100000;
        CPU_Core_Dynrec_Run();
    }
    const uint32_t eip = reg_eip, eax = reg_eax, ecx = reg_ecx, edi = reg_edi;
    const uint32_t cr2 = paging.cr2;

    CPU_SET_CRX(0, saved_cr0);
    cpu.gdt = saved_gdt;
    cpu.idt = saved_idt;
    cpu.code.big = saved_big;
    cpu.stack.big = saved_stack_big;
    cpu.cpl = saved_cpl;
    cpudecoder = saved_decoder;
    use_dynamic_core_with_paging = saved_with_paging;

    EXPECT_EQ(eip, handler + 5);
    EXPECT_EQ(eax, 0x1234u);
    EXPECT_EQ(cr2, missing);
    EXPECT_EQ(ecx, 4u);
    EXPECT_EQ(edi, missing);
    EXPECT_EQ(phys_readd(missing - 4), 0xaaaaaaaau);
}

}

#endif
