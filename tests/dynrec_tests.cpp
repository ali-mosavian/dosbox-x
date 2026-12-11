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
#include "regs.h"

void CPU_Core_Dynrec_Cache_Init(bool enable_cache);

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
        CPU_Core_Dynrec_Cache_Init(true);
    }

    void TearDown() override
    {
        cpu_regs = saved_regs;
        Segs = saved_segs;
        CPU_Cycles = saved_cycles;
    }

    /* Runs code at CODE_SEG:CODE_OFF until it reaches its closing "jmp $". */
    void Run(std::vector<uint8_t> code)
    {
        code.push_back(0xeb); // jmp $
        code.push_back(0xfe);
        const PhysPt base = (CODE_SEG << 4) + CODE_OFF;
        for (size_t i = 0; i < code.size(); i++) mem_writeb(base + i, code[i]);

        SegSet16(cs, CODE_SEG);
        SegSet16(ds, DATA_SEG);
        reg_eip = CODE_OFF;
        const uint32_t end = CODE_OFF + code.size() - 2;
        for (int i = 0; i < 1000 && reg_eip != end; i++) {
            CPU_Cycles = 10;
            CPU_Core_Dynrec_Run();
        }
        ASSERT_EQ(reg_eip, end);
    }

    CPU_Regs saved_regs = {};
    Segments saved_segs = {};
    cpu_cycles_count_t saved_cycles = 0;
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

}

#endif
