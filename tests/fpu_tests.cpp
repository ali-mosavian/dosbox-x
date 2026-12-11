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

namespace
{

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

}

#endif
