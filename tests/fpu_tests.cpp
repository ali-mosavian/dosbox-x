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

/* The x87 status word's exception flags while every exception is masked. */

#include "config.h"

#if C_FPU

#include <gtest/gtest.h>

#include "fpu.h"
#include "mem.h"

namespace
{

const uint16_t STATUS_IE = 0x0001;
const uint16_t STATUS_DE = 0x0002;
const uint16_t STATUS_ZE = 0x0004;
const uint16_t STATUS_SF = 0x0040;
const uint16_t STATUS_PE = 0x0020;

/* 1/pi in ST1, ST0 popped: inexact, raised by the host's divide. */
void DivideOneByPi()
{
    FPU_FINIT();
    FPU_FLD1();
    FPU_FLDPI();
    FPU_FDIV(STV(1), TOP);
    FPU_FPOP();
}

/* 1+1: exact. */
void AddOneToOne()
{
    FPU_FLD1();
    FPU_FLD1();
    FPU_FADD(TOP, STV(1));
}

TEST(FpuMaskedExceptions, InexactIsReported)
{
    DivideOneByPi();

    EXPECT_TRUE(FPU_GetStatusWord() & STATUS_PE);
}

/* A cleared flag stays clear: host flags left from before FCLEX were reported again by the next status read. */
TEST(FpuMaskedExceptions, ClearedFlagStaysClear)
{
    DivideOneByPi();
    FPU_FCLEX();
    AddOneToOne();

    EXPECT_FALSE(FPU_GetStatusWord() & STATUS_PE);
}

/* The same after FINIT. */
TEST(FpuMaskedExceptions, InitClearsFlags)
{
    DivideOneByPi();
    FPU_FINIT();
    AddOneToOne();

    EXPECT_FALSE(FPU_GetStatusWord() & STATUS_PE);
}

/* Special operands of arithmetic still take their checks: skipped, an empty register read as a
   number and infinity minus infinity gave the host's NaN. */
TEST(FpuSpecialOperands, DivideByZero)
{
    FPU_FINIT();
    FPU_FLD1();
    FPU_FLDZ();
    FPU_FDIV(STV(1), TOP);

    EXPECT_TRUE(FPU_GetStatusWord() & STATUS_ZE);
}

TEST(FpuSpecialOperands, InfinityMinusInfinity)
{
    FPU_FINIT();
    FPU_FLD1();
    FPU_FLDZ();
    FPU_FDIV(STV(1), TOP); // ST1 = +inf
    FPU_FPOP();
    FPU_FLD(TOP);
    FPU_FSUB(TOP, STV(1));

    const PhysPt result = 0x80000;
    FPU_FST_F64(result);
    EXPECT_TRUE(FPU_GetStatusWord() & STATUS_IE);
    EXPECT_EQ(mem_readq(result), 0xfff8000000000000ULL); // the default NaN, not the host's
}

TEST(FpuSpecialOperands, EmptyRegister)
{
    FPU_FINIT();
    FPU_FLD1();
    FPU_FADD(TOP, STV(1));

    EXPECT_EQ(FPU_GetStatusWord() & (STATUS_IE | STATUS_SF), STATUS_IE | STATUS_SF);
}

TEST(FpuSpecialOperands, DenormalOperand)
{
    const PhysPt denormal = 0x80000;
    mem_writed(denormal, 0x00000001); // smallest single precision denormal
    FPU_FINIT();
    FPU_FLD1();
    FPU_FLD_F32_EA(denormal);
    FPU_FMUL(TOP, 8);

    EXPECT_TRUE(FPU_GetStatusWord() & STATUS_DE);
}

/* Loads from memory push the value, or on a full stack the default NaN with IE and SF. */
TEST(FpuLoads, IntegerAndSingle)
{
    const PhysPt operand = 0x80000;
    const PhysPt result = 0x80010;
    FPU_FINIT();
    mem_writed(operand, 0xfffffffb); // -5
    FPU_FLD_I32(operand);
    FPU_FST_F64(result);
    EXPECT_EQ(mem_readq(result), 0xc014000000000000ULL);

    mem_writed(operand, 0x3fc00000); // 1.5f
    FPU_FLD_F32(operand);
    FPU_FST_F64(result);
    EXPECT_EQ(mem_readq(result), 0x3ff8000000000000ULL);
}

TEST(FpuLoads, StackOverflow)
{
    const PhysPt operand = 0x80000;
    const PhysPt result = 0x80010;
    mem_writed(operand, 7);
    FPU_FINIT();
    for (int i = 0; i < 8; i++) FPU_FLD_I32(operand);
    EXPECT_FALSE(FPU_GetStatusWord() & STATUS_IE);

    FPU_FLD_I32(operand);
    EXPECT_EQ(FPU_GetStatusWord() & (STATUS_IE | STATUS_SF), STATUS_IE | STATUS_SF);
    FPU_FST_F64(result);
    EXPECT_EQ(mem_readq(result), 0xfff8000000000000ULL);
}

}

#endif
