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



/* ARMv8 (little endian, 64-bit) backend by M-HT */


// some configuring defines that specify the capabilities of this architecture
// or aspects of the recompiling

// protect FC_ADDR over function calls if necessary
#define DRC_PROTECT_ADDR_REG

// try to use non-flags generating functions if possible
#define DRC_FLAGS_INVALIDATION
// try to replace _simple functions by code
#define DRC_FLAGS_INVALIDATION_DCODE

// type with the same size as a pointer
#define DRC_PTR_SIZE_IM uint64_t

// calling convention modifier
#define DRC_CALL_CONV	/* nothing */
#define DRC_FC			/* nothing */

// use FC_REGS_ADDR to hold the address of "cpu_regs" and to access it using FC_REGS_ADDR
#define DRC_USE_REGS_ADDR
// use FC_SEGS_ADDR to hold the address of "Segs" and to access it using FC_SEGS_ADDR
#define DRC_USE_SEGS_ADDR
// emit the TLB lookup of memory accesses inline, see gen_tlb_read and gen_tlb_write
#define DRC_USE_INLINE_TLB

// emit flags-setting ALU ops inline, see gen_flags_op
#define DRC_USE_INLINE_FLAGS_OPS

// push and pop through the TLB inline, see gen_stack_op
#define DRC_USE_INLINE_STACK

// link blocks by patching a direct branch, see gen_jmp_patchable
#define DRC_USE_PATCHED_LINKS
#define DRC_LINK_BUDGET HOST_x8
// gen_run_code saves LR on the stack. A memory stub reloads EIP after BLR.
#define DRC_LINK_EIP HOST_lr

// find the target of indirect branches in generated code, see gen_block_lookup
#define DRC_USE_BLOCK_LOOKUP

// register mapping
typedef uint8_t HostReg;

// registers
#define HOST_r0		 0
#define HOST_r1		 1
#define HOST_r2		 2
#define HOST_r3		 3
#define HOST_r4		 4
#define HOST_r5		 5
#define HOST_r6		 6
#define HOST_r7		 7
#define HOST_r8		 8
#define HOST_r9		 9
#define HOST_r10	10
#define HOST_r11	11
#define HOST_r12	12
#define HOST_r13	13
#define HOST_r14	14
#define HOST_r15	15
#define HOST_r16	16
#define HOST_r17	17
#define HOST_r18	18
#define HOST_r19	19
#define HOST_r20	20
#define HOST_r21	21
#define HOST_r22	22
#define HOST_r23	23
#define HOST_r24	24
#define HOST_r25	25
#define HOST_r26	26
#define HOST_r27	27
#define HOST_r28	28
#define HOST_r29	29
#define HOST_r30	30
// special registers
#define HOST_sp		31
#define HOST_zr		31

// register aliases
// 32-bit registers
#define HOST_w0		HOST_r0
#define HOST_w1		HOST_r1
#define HOST_w2		HOST_r2
#define HOST_w3		HOST_r3
#define HOST_w4		HOST_r4
#define HOST_w5		HOST_r5
#define HOST_w6		HOST_r6
#define HOST_w7		HOST_r7
#define HOST_w8		HOST_r8
#define HOST_w9		HOST_r9
#define HOST_w10	HOST_r10
#define HOST_w11	HOST_r11
#define HOST_w12	HOST_r12
#define HOST_w13	HOST_r13
#define HOST_w14	HOST_r14
#define HOST_w15	HOST_r15
#define HOST_w16	HOST_r16
#define HOST_w17	HOST_r17
#define HOST_w18	HOST_r18
#define HOST_w19	HOST_r19
#define HOST_w20	HOST_r20
#define HOST_w21	HOST_r21
#define HOST_w22	HOST_r22
#define HOST_w23	HOST_r23
#define HOST_w24	HOST_r24
#define HOST_w25	HOST_r25
#define HOST_w26	HOST_r26
#define HOST_w27	HOST_r27
#define HOST_w28	HOST_r28
#define HOST_w29	HOST_r29
#define HOST_w30	HOST_r30
#define HOST_wsp	HOST_sp
#define HOST_wzr	HOST_zr
// 64-bit registers
#define HOST_x0		HOST_r0
#define HOST_x1		HOST_r1
#define HOST_x2		HOST_r2
#define HOST_x3		HOST_r3
#define HOST_x4		HOST_r4
#define HOST_x5		HOST_r5
#define HOST_x6		HOST_r6
#define HOST_x7		HOST_r7
#define HOST_x8		HOST_r8
#define HOST_x9		HOST_r9
#define HOST_x10	HOST_r10
#define HOST_x11	HOST_r11
#define HOST_x12	HOST_r12
#define HOST_x13	HOST_r13
#define HOST_x14	HOST_r14
#define HOST_x15	HOST_r15
#define HOST_x16	HOST_r16
#define HOST_x17	HOST_r17
#define HOST_x18	HOST_r18
#define HOST_x19	HOST_r19
#define HOST_x20	HOST_r20
#define HOST_x21	HOST_r21
#define HOST_x22	HOST_r22
#define HOST_x23	HOST_r23
#define HOST_x24	HOST_r24
#define HOST_x25	HOST_r25
#define HOST_x26	HOST_r26
#define HOST_x27	HOST_r27
#define HOST_x28	HOST_r28
#define HOST_x29	HOST_r29
#define HOST_x30	HOST_r30
#define HOST_xzr	HOST_zr
#define HOST_ip0	HOST_r16
#define HOST_ip1	HOST_r17
#define HOST_fp		HOST_r29
#define HOST_lr		HOST_r30


// temporary registers
#define temp1 HOST_r10
#define temp2 HOST_r11
#define temp3 HOST_r12

// register that holds function return values
#define FC_RETOP HOST_r0

// register used for address calculations,
#define FC_ADDR HOST_r14			// has to be saved across calls, see DRC_PROTECT_ADDR_REG

// register that holds the first parameter
#define FC_OP1 HOST_r0

// register that holds the second parameter
#define FC_OP2 HOST_r1

// special register that holds the third parameter for _R3 calls (byte accessible)
#define FC_OP3 HOST_r2

// register that holds byte-accessible temporary values
#define FC_TMP_BA1 HOST_r0

// register that holds byte-accessible temporary values
#define FC_TMP_BA2 HOST_r1

// temporary register for LEA
#define TEMP_REG_DRC HOST_r9

// used to hold the address of "cpu_regs" - preferably filled in function gen_run_code
#define FC_REGS_ADDR HOST_r20

// used to hold the address of "paging.tlb.read" - filled in function gen_run_code;
// paging.tlb.write follows it
#define tlb_read_addr HOST_r23

// Guest general registers live in these host registers while generated code
// runs, indexed by guest register number. They are
// loaded in gen_run_code, stored in gen_return_function, and synced around
// calls to C, see gen_call_function_raw.
#define DRC_PINNED_GUEST_REGS
static const HostReg pinned_guest_reg[8] = {
	HOST_r21, HOST_r22, HOST_r24, HOST_r25, HOST_r19, HOST_r26, HOST_r27, HOST_r28
};

// scratch registers of the inline TLB lookup
#define tlb_page HOST_ip0
#define tlb_entry HOST_ip1


// instruction encodings

// move
// mov dst, src, lsl #imm
#define MOV_REG_LSL_IMM(dst, src, imm) ORR_REG_LSL_IMM(dst, HOST_wzr, src, imm)
// movz dst, #(imm lsl simm)		@	0 <= imm <= 65535	&	simm = 0/16
#define MOVZ(dst, imm, simm) (0x52800000 + (dst) + ((imm) << 5) + ((simm)?0x00200000:0) )
// movn dst, #(imm lsl simm)		@	0 <= imm <= 65535	&	simm = 0/16
#define MOVN(dst, imm, simm) (0x12800000 + (dst) + ((imm) << 5) + ((simm)?0x00200000:0) )
// movk dst, #(imm lsl simm)		@	0 <= imm <= 65535	&	simm = 0/16
#define MOVK(dst, imm, simm) (0x72800000 + (dst) + ((imm) << 5) + ((simm)?0x00200000:0) )
// movz dst, #(imm lsl simm)		@	0 <= imm <= 65535	&	simm = 0/16/32/48
#define MOVZ64(dst, imm, simm) (0xd2800000 + (dst) + ((imm) << 5) + (((simm) >> 4) << 21) )
// movk dst, #(imm lsl simm)		@	0 <= imm <= 65535	&	simm = 0/16/32/48
#define MOVK64(dst, imm, simm) (0xf2800000 + (dst) + ((imm) << 5) + (((simm) >> 4) << 21) )
// lslv dst, src, rreg
#define LSLV(dst, src, rreg) (0x1ac02000 + (dst) + ((src) << 5) + ((rreg) << 16) )
// lsrv dst, src, rreg
#define LSRV(dst, src, rreg) (0x1ac02400 + (dst) + ((src) << 5) + ((rreg) << 16) )
// asrv dst, src, rreg
#define ASRV(dst, src, rreg) (0x1ac02800 + (dst) + ((src) << 5) + ((rreg) << 16) )
// rorv dst, src, rreg
#define RORV(dst, src, rreg) (0x1ac02c00 + (dst) + ((src) << 5) + ((rreg) << 16) )
// lslv dst, src, rreg
#define LSLV64(dst, src, rreg) (0x9ac02000 + (dst) + ((src) << 5) + ((rreg) << 16) )
// lsrv dst, src, rreg
#define LSRV64(dst, src, rreg) (0x9ac02400 + (dst) + ((src) << 5) + ((rreg) << 16) )
// lsr dst, src, #imm
#define LSR64_IMM(dst, src, imm) UBFM64(dst, src, imm, 63)

// arithmetic
// add dst, src, #(imm lsl simm)		@	0 <= imm <= 4095	&	simm = 0/12
#define ADD_IMM(dst, src, imm, simm) (0x11000000 + (dst) + ((src) << 5) + ((imm) << 10) + ((simm)?0x00400000:0) )
// add dst, src1, src2, lsl #imm
#define ADD_REG_LSL_IMM(dst, src1, src2, imm) (0x0b000000 + (dst) + ((src1) << 5) + ((src2) << 16) + ((imm) << 10) )
// sub dst, src, #(imm lsl simm)		@	0 <= imm <= 4095	&	simm = 0/12
#define SUB_IMM(dst, src, imm, simm) (0x51000000 + (dst) + ((src) << 5) + ((imm) << 10) + ((simm)?0x00400000:0) )
// sub dst, src1, src2, lsl #imm
#define SUB_REG_LSL_IMM(dst, src1, src2, imm) (0x4b000000 + (dst) + ((src1) << 5) + ((src2) << 16) + ((imm) << 10) )
// cmp src, #(imm lsl simm)		@	0 <= imm <= 4095	&	simm = 0/12
#define CMP_IMM(src, imm, simm) (0x7100001f + ((src) << 5) + ((imm) << 10) + ((simm)?0x00400000:0) )
// nop
#define NOP (0xd503201f)
// tst Wn, #(2^width-1)
#define TST_LOW_BITS(src, width) (0x7200001f + ((src) << 5) + (((width) - 1) << 10) )
// csel Xd, xzr, Xd, ne
#define CSEL64_ZR_NE(dst) (0x9a8013e0 + (dst) + ((dst) << 16) )

// logical
// and dst, src1, src2, lsl #imm		@	0 <= imm <= 31
#define AND_REG_LSL_IMM(dst, src1, src2, imm) (0x0a000000 + (dst) + ((src1) << 5) + ((src2) << 16) + ((imm) << 10) )
// orr dst, src1, src2, lsl #imm		@	0 <= imm <= 31
#define ORR_REG_LSL_IMM(dst, src1, src2, imm) (0x2a000000 + (dst) + ((src1) << 5) + ((src2) << 16) + ((imm) << 10) )
// eor dst, src1, src2, lsl #imm		@	0 <= imm <= 31
#define EOR_REG_LSL_IMM(dst, src1, src2, imm) (0x4a000000 + (dst) + ((src1) << 5) + ((src2) << 16) + ((imm) << 10) )
// orn dst, src1, src2, lsl #imm		@	0 <= imm <= 31
#define ORN_REG_LSL_IMM(dst, src1, src2, imm) (0x2a200000 + (dst) + ((src1) << 5) + ((src2) << 16) + ((imm) << 10) )
// bic dst, src1, src2, lsl #imm		@	0 <= imm <= 31
#define BIC_REG_LSL_IMM(dst, src1, src2, imm) (0x0a200000 + (dst) + ((src1) << 5) + ((src2) << 16) + ((imm) << 10) )
// and dst, src1, src2, lsl #imm		@	0 <= imm <= 63
#define AND64_REG_LSL_IMM(dst, src1, src2, imm) (0x8a000000 + (dst) + ((src1) << 5) + ((src2) << 16) + ((imm) << 10) )

// load
// ldr reg, [pc, #imm]		@	-1M <= imm < 1M	&	imm mod 4 = 0
#define LDR64_PC(reg, imm) (0x58000000 + (reg) + (((imm) << 3) & 0x00ffffe0) )
// ldp reg1, reg2 [addr, #imm]		@	-512 <= imm < 512	&	imm mod 8 = 0
#define LDP64_IMM(reg1, reg2, addr, imm) (0xa9400000 + (reg1) + ((reg2) << 10) + ((addr) << 5) + ((imm) << 12) )
// ldr reg, [addr, #imm]		@	0 <= imm < 32768	&	imm mod 8 = 0
#define LDR64_IMM(reg, addr, imm) (0xf9400000 + (reg) + ((addr) << 5) + ((imm) << 7) )
// ldr reg, [addr, #imm]		@	0 <= imm < 16384	&	imm mod 4 = 0
#define LDR_IMM(reg, addr, imm) (0xb9400000 + (reg) + ((addr) << 5) + ((imm) << 8) )
// ldrh reg, [addr, #imm]		@	0 <= imm < 8192	&	imm mod 2 = 0
#define LDRH_IMM(reg, addr, imm) (0x79400000 + (reg) + ((addr) << 5) + ((imm) << 9) )
// ldrb reg, [addr, #imm]		@	0 <= imm < 4096
#define LDRB_IMM(reg, addr, imm) (0x39400000 + (reg) + ((addr) << 5) + ((imm) << 10) )
// ldr reg, [addr1, addr2, lsl #imm]		@	imm = 0/2
#define LDR64_REG_LSL_IMM(reg, addr1, addr2, imm) (0xf8606800 + (reg) + ((addr1) << 5) + ((addr2) << 16) + ((imm)?0x00001000:0) )
// ldr Wt, [Xn, Wm, uxtw]
#define LDR_REG_UXTW(reg, addr1, addr2) (0xb8604800 + (reg) + ((addr1) << 5) + ((addr2) << 16) )
// ldrh Wt, [Xn, Wm, uxtw]
#define LDRH_REG_UXTW(reg, addr1, addr2) (0x78604800 + (reg) + ((addr1) << 5) + ((addr2) << 16) )
// ldrb Wt, [Xn, Wm, uxtw]
#define LDRB_REG_UXTW(reg, addr1, addr2) (0x38604800 + (reg) + ((addr1) << 5) + ((addr2) << 16) )
// str Wt, [Xn, Wm, uxtw]
#define STR_REG_UXTW(reg, addr1, addr2) (0xb8204800 + (reg) + ((addr1) << 5) + ((addr2) << 16) )
// strh Wt, [Xn, Wm, uxtw]
#define STRH_REG_UXTW(reg, addr1, addr2) (0x78204800 + (reg) + ((addr1) << 5) + ((addr2) << 16) )
// strb Wt, [Xn, Wm, uxtw]
#define STRB_REG_UXTW(reg, addr1, addr2) (0x38204800 + (reg) + ((addr1) << 5) + ((addr2) << 16) )
// ldur reg, [addr, #imm]		@	-256 <= imm < 256
#define LDUR64_IMM(reg, addr, imm) (0xf8400000 + (reg) + ((addr) << 5) + (((imm) << 12) & 0x001ff000) )
// ldur reg, [addr, #imm]		@	-256 <= imm < 256
#define LDUR_IMM(reg, addr, imm) (0xb8400000 + (reg) + ((addr) << 5) + (((imm) << 12) & 0x001ff000) )
// ldurh reg, [addr, #imm]		@	-256 <= imm < 256
#define LDURH_IMM(reg, addr, imm) (0x78400000 + (reg) + ((addr) << 5) + (((imm) << 12) & 0x001ff000) )
// ldurb reg, [addr, #imm]		@	-256 <= imm < 256
#define LDURB_IMM(reg, addr, imm) (0x38400000 + (reg) + ((addr) << 5) + (((imm) << 12) & 0x001ff000) )

// store
// stp reg1, reg2 [addr, #imm]		@	-512 <= imm < 512	&	imm mod 8 = 0
#define STP64_IMM(reg1, reg2, addr, imm) (0xa9000000 + (reg1) + ((reg2) << 10) + ((addr) << 5) + ((imm) << 12) )
// str reg, [addr, #imm]		@	0 <= imm < 32768	&	imm mod 8 = 0
#define STR64_IMM(reg, addr, imm) (0xf9000000 + (reg) + ((addr) << 5) + ((imm) << 7) )
// str reg, [addr, #imm]		@	0 <= imm < 16384	&	imm mod 4 = 0
#define STR_IMM(reg, addr, imm) (0xb9000000 + (reg) + ((addr) << 5) + ((imm) << 8) )
// strh reg, [addr, #imm]		@	0 <= imm < 8192	&	imm mod 2 = 0
#define STRH_IMM(reg, addr, imm) (0x79000000 + (reg) + ((addr) << 5) + ((imm) << 9) )
// strb reg, [addr, #imm]		@	0 <= imm < 4096
#define STRB_IMM(reg, addr, imm) (0x39000000 + (reg) + ((addr) << 5) + ((imm) << 10) )
// stur reg, [addr, #imm]		@	-256 <= imm < 256
#define STUR64_IMM(reg, addr, imm) (0xf8000000 + (reg) + ((addr) << 5) + (((imm) << 12) & 0x001ff000) )
// stur reg, [addr, #imm]		@	-256 <= imm < 256
#define STUR_IMM(reg, addr, imm) (0xb8000000 + (reg) + ((addr) << 5) + (((imm) << 12) & 0x001ff000) )
// sturh reg, [addr, #imm]		@	-256 <= imm < 256
#define STURH_IMM(reg, addr, imm) (0x78000000 + (reg) + ((addr) << 5) + (((imm) << 12) & 0x001ff000) )
// sturb reg, [addr, #imm]		@	-256 <= imm < 256
#define STURB_IMM(reg, addr, imm) (0x38000000 + (reg) + ((addr) << 5) + (((imm) << 12) & 0x001ff000) )

// branch
// bgt pc+imm		@	0 <= imm < 1M	&	imm mod 4 = 0
#define BGT_FWD(imm) (0x5400000c + ((imm) << 3) )
// b pc+imm		@	0 <= imm < 128M	&	imm mod 4 = 0
#define B_FWD(imm) (0x14000000 + ((imm) >> 2) )
// br reg
#define BR(reg) (0xd61f0000 + ((reg) << 5) )
// blr reg
#define BLR_REG(reg) (0xd63f0000 + ((reg) << 5) )
// cbz reg, pc+imm		@	0 <= imm < 1M	&	imm mod 4 = 0
#define CBZ_FWD(reg, imm) (0x34000000 + (reg) + ((imm) << 3) )
// cbnz reg, pc+imm		@	0 <= imm < 1M	&	imm mod 4 = 0
#define CBNZ_FWD(reg, imm) (0x35000000 + (reg) + ((imm) << 3) )
// cbz Xt, label
#define CBZ64_FWD(reg, imm) (0xb4000000 + (reg) + ((imm) << 3) )
// ret reg
#define RET_REG(reg) (0xd65f0000 + ((reg) << 5) )
// ret
#define RET RET_REG(HOST_x30)

// extend
// sxth dst, src
#define SXTH(dst, src) SBFM(dst, src, 0, 15)
// sxtb dst, src
#define SXTB(dst, src) SBFM(dst, src, 0, 7)
// uxth dst, src
#define UXTH(dst, src) UBFM(dst, src, 0, 15)
// uxtb dst, src
#define UXTB(dst, src) UBFM(dst, src, 0, 7)

// bit field
// bfi dst, src, #lsb, #width		@	lsb >= 0, width >= 1, lsb+width <= 32
#define BFI(dst, src, lsb, width) BFM(dst, src, (32 - (lsb)) & 0x1f, (width) - 1)
// bfm dst, src, #rimm, #simm		@	0 <= rimm < 32, 0 <= simm < 32
#define BFM(dst, src, rimm, simm) (0x33000000 + (dst) + ((src) << 5) + ((rimm) << 16) + ((simm) << 10) )
// sbfm dst, src, #rimm, #simm		@	0 <= rimm < 32, 0 <= simm < 32
#define SBFM(dst, src, rimm, simm) (0x13000000 + (dst) + ((src) << 5) + ((rimm) << 16) + ((simm) << 10) )
// ubfm dst, src, #rimm, #simm		@	0 <= rimm < 32, 0 <= simm < 32
#define UBFM(dst, src, rimm, simm) (0x53000000 + (dst) + ((src) << 5) + ((rimm) << 16) + ((simm) << 10) )
// bfi dst, src, #lsb, #width		@	lsb >= 0, width >= 1, lsb+width <= 64
#define BFI64(dst, src, lsb, width) BFM64(dst, src, (64 - (lsb)) & 0x3f, (width) - 1)
// bfm dst, src, #rimm, #simm		@	0 <= rimm < 64, 0 <= simm < 64
#define BFM64(dst, src, rimm, simm) (0xb3400000 + (dst) + ((src) << 5) + ((rimm) << 16) + ((simm) << 10) )
// ubfm dst, src, #rimm, #simm		@	0 <= rimm < 64, 0 <= simm < 64
#define UBFM64(dst, src, rimm, simm) (0xd3400000 + (dst) + ((src) << 5) + ((rimm) << 16) + ((simm) << 10) )


// move a full register from reg_src to reg_dst
static void gen_mov_regs(HostReg reg_dst,HostReg reg_src) {
	if(reg_src == reg_dst) return;
	cache_addd( MOV_REG_LSL_IMM(reg_dst, reg_src, 0) );      // mov reg_dst, reg_src
}

// move a 32bit constant value into dest_reg
static void gen_mov_dword_to_reg_imm(HostReg dest_reg,uint32_t imm) {
	if ( (imm & 0xffff0000) == 0 ) {
		cache_addd( MOVZ(dest_reg, imm, 0) );               // movz dest_reg, #imm
	} else if ( (imm & 0x0000ffff) == 0 ) {
		cache_addd( MOVZ(dest_reg, imm >> 16, 16) );        // movz dest_reg, #(imm >> 16), lsl #16
	} else if ( ((~imm) & 0xffff0000) == 0 ) {
		cache_addd( MOVN(dest_reg, ~imm, 0) );              // movn dest_reg, #(~imm)
	} else if ( ((~imm) & 0x0000ffff) == 0 ) {
		cache_addd( MOVN(dest_reg, (~imm) >> 16, 16) );     // movn dest_reg, #(~imm >> 16), lsl #16
	} else {
		cache_addd( MOVZ(dest_reg, imm & 0xffff, 0) );      // movz dest_reg, #(imm & 0xffff)
		cache_addd( MOVK(dest_reg, imm >> 16, 16) );        // movk dest_reg, #(imm >> 16), lsl #16
	}
}

// A linked entry can inherit unpublished values for registers this block
// writes. The pinned registers remain authoritative until a helper or exit.
// Out-of-line exits use the full dirty set, even after an unconditional save.
static uint8_t gen_pinned_dirty = 0xff;
static uint8_t gen_pinned_unsaved = 0xff;
static bool gen_pinned_out_of_line = false;

// Host register guest register reg (0-7) lives in, marked written if write.
static HostReg gen_pinned_guest(Bitu reg, bool write) {
	if (write) {
		gen_pinned_dirty |= 1 << reg;
		gen_pinned_unsaved |= 1 << reg;
	}
	return pinned_guest_reg[reg];
}

// Host register a guest register field of cpu_regs lives in, or HOST_zr.
static HostReg gen_pinned_reg(uint64_t offset) {
	return offset < 32 ? pinned_guest_reg[offset / 4] : HOST_zr;
}

// Reads size bytes at byte offset in cpu_regs from its pinned register.
static bool gen_pinned_read(HostReg dest_reg, uint64_t offset, Bitu size) {
	const HostReg pinned = gen_pinned_reg(offset);
	if (pinned == HOST_zr) return false;
	switch (size) {
		case 4: cache_addd( MOV_REG_LSL_IMM(dest_reg, pinned, 0) ); break;              // mov dest_reg, pinned
		case 2: cache_addd( UXTH(dest_reg, pinned) ); break;                             // uxth dest_reg, pinned
		case 1: cache_addd( UBFM(dest_reg, pinned, (offset & 3) * 8, (offset & 3) * 8 + 7) ); break; // ubfx dest_reg, pinned, #lsb, #8
		default: return false;
	}
	return true;
}

// Writes size bytes of src_reg at byte offset in cpu_regs to its pinned register.
static bool gen_pinned_write(HostReg src_reg, uint64_t offset, Bitu size) {
	const HostReg pinned = gen_pinned_reg(offset);
	if (pinned == HOST_zr) return false;
	gen_pinned_dirty |= 1 << (offset / 4);
	gen_pinned_unsaved |= 1 << (offset / 4);
	switch (size) {
		case 4: cache_addd( MOV_REG_LSL_IMM(pinned, src_reg, 0) ); break;               // mov pinned, src_reg
		case 2: cache_addd( BFI(pinned, src_reg, 0, 16) ); break;                        // bfi pinned, src_reg, #0, #16
		case 1: cache_addd( BFI(pinned, src_reg, (offset & 3) * 8, 8) ); break;          // bfi pinned, src_reg, #lsb, #8
		default: return false;
	}
	return true;
}

static bool gen_pinned_to_reg(HostReg dest_reg, void *data, Bitu size) {
	const uint64_t offset = (uint64_t)data - (uint64_t)&cpu_regs;
	return (uint64_t)data >= (uint64_t)&cpu_regs && gen_pinned_read(dest_reg, offset, size);
}

static bool gen_pinned_from_reg(HostReg src_reg, void *data, Bitu size) {
	const uint64_t offset = (uint64_t)data - (uint64_t)&cpu_regs;
	return (uint64_t)data >= (uint64_t)&cpu_regs && gen_pinned_write(src_reg, offset, size);
}

// helper function
static bool gen_mov_memval_to_reg_helper(HostReg dest_reg, uint64_t data, Bitu size, HostReg addr_reg, uint64_t addr_data) {
	switch (size) {
		case 8:
			if (((data & 7) == 0) && (data >= addr_data) && (data < addr_data + 32768)) {
				cache_addd( LDR64_IMM(dest_reg, addr_reg, data - addr_data) );      // ldr dest_reg, [addr_reg, #(data - addr_data)]
				return true;
			} else if ((data < addr_data + 256) && (data >= addr_data - 256)) {
				cache_addd( LDUR64_IMM(dest_reg, addr_reg, data - addr_data) );     // ldur dest_reg, [addr_reg, #(data - addr_data)]
				return true;
			}
			break;
		case 4:
			if (((data & 3) == 0) && (data >= addr_data) && (data < addr_data + 16384)) {
				cache_addd( LDR_IMM(dest_reg, addr_reg, data - addr_data) );        // ldr dest_reg, [addr_reg, #(data - addr_data)]
				return true;
			} else if ((data < addr_data + 256) && (data >= addr_data - 256)) {
				cache_addd( LDUR_IMM(dest_reg, addr_reg, data - addr_data) );       // ldur dest_reg, [addr_reg, #(data - addr_data)]
				return true;
			}
			break;
		case 2:
			if (((data & 1) == 0) && (data >= addr_data) && (data < addr_data + 8192)) {
				cache_addd( LDRH_IMM(dest_reg, addr_reg, data - addr_data) );       // ldrh dest_reg, [addr_reg, #(data - addr_data)]
				return true;
			} else if ((data < addr_data + 256) && (data >= addr_data - 256)) {
				cache_addd( LDURH_IMM(dest_reg, addr_reg, data - addr_data) );      // ldurh dest_reg, [addr_reg, #(data - addr_data)]
				return true;
			}
			break;
		case 1:
			if ((data >= addr_data) && (data < addr_data + 4096)) {
				cache_addd( LDRB_IMM(dest_reg, addr_reg, data - addr_data) );       // ldrb dest_reg, [addr_reg, #(data - addr_data)]
				return true;
			} else if ((data < addr_data) && (data >= addr_data - 256)) {
				cache_addd( LDURB_IMM(dest_reg, addr_reg, data - addr_data) );      // ldurb dest_reg, [addr_reg, #(data - addr_data)]
				return true;
			}
		default:
			break;
	}
	return false;
}

// helper function
static bool gen_mov_memval_to_reg(HostReg dest_reg, void *data, Bitu size) {
	if (gen_pinned_to_reg(dest_reg, data, size)) return true;
	return gen_mov_memval_to_reg_helper(dest_reg, (uint64_t)data, size, FC_REGS_ADDR, (uint64_t)&cpu_regs);
}

// helper function - move a 64bit constant value into dest_reg
static void gen_mov_qword_to_reg_imm(HostReg dest_reg,uint64_t imm) {
	// three or more moves: an address within 4 GiB of the code is adrp and add
	const Bitu moves = ((imm & 0xffff) != 0) + (((imm >> 16) & 0xffff) != 0) + (((imm >> 32) & 0xffff) != 0) + ((imm >> 48) != 0);
	const int64_t pages = (int64_t)(imm >> 12) - (int64_t)((uint64_t)cache_rwtox(cache.pos) >> 12);
	if (moves > 2 && pages >= -(1 << 20) && pages < (1 << 20)) {
		cache_addd( 0x90000000 + (((uint32_t)pages & 3) << 29) + ((((uint32_t)pages >> 2) & 0x7ffff) << 5) + dest_reg ); // adrp dest_reg, imm
		if (imm & 0xfff) cache_addd( 0x91000000 + dest_reg + (dest_reg << 5) + ((imm & 0xfff) << 10) );  // add dest_reg, dest_reg, #(imm & 0xfff)
		return;
	}
	bool isfirst = true;

	if ( (imm & 0xffff) != 0 ) {
		cache_addd( MOVZ64(dest_reg, imm & 0xffff, 0) );                // movz dest_reg, #(imm & 0xffff)
		isfirst = false;
	}
	if ( ((imm >> 16) & 0xffff) != 0 ) {
		if (isfirst) {
			isfirst = false;
			cache_addd( MOVZ64(dest_reg, (imm >> 16) & 0xffff, 16) );   // movz dest_reg, #((imm >> 16) & 0xffff), lsl #16
		} else {
			cache_addd( MOVK64(dest_reg, (imm >> 16) & 0xffff, 16) );   // movk dest_reg, #((imm >> 16) & 0xffff), lsl #16
		}
	}
	if ( ((imm >> 32) & 0xffff) != 0 ) {
		if (isfirst) {
			isfirst = false;
			cache_addd( MOVZ64(dest_reg, (imm >> 32) & 0xffff, 32) );   // movz dest_reg, #((imm >> 32) & 0xffff), lsl #32
		} else {
			cache_addd( MOVK64(dest_reg, (imm >> 32) & 0xffff, 32) );   // movk dest_reg, #((imm >> 32) & 0xffff), lsl #32
		}
	}
	if ( ((imm >> 48) & 0xffff) != 0 ) {
		if (isfirst) {
			isfirst = false;
			cache_addd( MOVZ64(dest_reg, (imm >> 48) & 0xffff, 48) );   // movz dest_reg, #((imm >> 48) & 0xffff), lsl #48
		} else {
			cache_addd( MOVK64(dest_reg, (imm >> 48) & 0xffff, 48) );   // movk dest_reg, #((imm >> 48) & 0xffff), lsl #48
		}
	}
	if (isfirst) {
		cache_addd( MOVZ64(dest_reg, 0, 0) );                           // movz dest_reg, #0
	}
}

// helper function for gen_mov_word_to_reg
static void gen_mov_word_to_reg_helper(HostReg dest_reg,void* data,bool dword,HostReg data_reg) {
	(void)data;
	if (dword) {
		cache_addd( LDR_IMM(dest_reg, data_reg, 0) );       // ldr dest_reg, [data_reg]
	} else {
		cache_addd( LDRH_IMM(dest_reg, data_reg, 0) );      // ldrh dest_reg, [data_reg]
	}
}

// move a 32bit (dword==true) or 16bit (dword==false) value from memory into dest_reg
// 16bit moves may destroy the upper 16bit of the destination register
static void gen_mov_word_to_reg(HostReg dest_reg,void* data,bool dword) {
	if (!gen_mov_memval_to_reg(dest_reg, data, (dword)?4:2)) {
		gen_mov_qword_to_reg_imm(temp1, (uint64_t)data);
		gen_mov_word_to_reg_helper(dest_reg, data, dword, temp1);
	}
}

// move a 16bit constant value into dest_reg
// the upper 16bit of the destination register may be destroyed
static void INLINE gen_mov_word_to_reg_imm(HostReg dest_reg,uint16_t imm) {
	cache_addd( MOVZ(dest_reg, imm, 0) );   // movz dest_reg, #imm
}

// helper function
static bool gen_mov_memval_from_reg_helper(HostReg src_reg, uint64_t data, Bitu size, HostReg addr_reg, uint64_t addr_data) {
	switch (size) {
		case 8:
			if (((data & 7) == 0) && (data >= addr_data) && (data < addr_data + 32768)) {
				cache_addd( STR64_IMM(src_reg, addr_reg, data - addr_data) );       // str src_reg, [addr_reg, #(data - addr_data)]
				return true;
			} else if ((data < addr_data + 256) && (data >= addr_data - 256)) {
				cache_addd( STUR64_IMM(src_reg, addr_reg, data - addr_data) );      // stur src_reg, [addr_reg, #(data - addr_data)]
				return true;
			}
			break;
		case 4:
			if (((data & 3) == 0) && (data >= addr_data) && (data < addr_data + 16384)) {
				cache_addd( STR_IMM(src_reg, addr_reg, data - addr_data) );         // str src_reg, [addr_reg, #(data - addr_data)]
				return true;
			} else if ((data < addr_data + 256) && (data >= addr_data - 256)) {
				cache_addd( STUR_IMM(src_reg, addr_reg, data - addr_data) );        // stur src_reg, [addr_reg, #(data - addr_data)]
				return true;
			}
			break;
		case 2:
			if (((data & 1) == 0) && (data >= addr_data) && (data < addr_data + 8192)) {
				cache_addd( STRH_IMM(src_reg, addr_reg, data - addr_data) );        // strh src_reg, [addr_reg, #(data - addr_data)]
				return true;
			} else if ((data < addr_data + 256) && (data >= addr_data - 256)) {
				cache_addd( STURH_IMM(src_reg, addr_reg, data - addr_data) );       // sturh src_reg, [addr_reg, #(data - addr_data)]
				return true;
			}
			break;
		case 1:
			if ((data >= addr_data) && (data < addr_data + 4096)) {
				cache_addd( STRB_IMM(src_reg, addr_reg, data - addr_data) );        // strb src_reg, [addr_reg, #(data - addr_data)]
				return true;
			} else if ((data < addr_data) && (data >= addr_data - 256)) {
				cache_addd( STURB_IMM(src_reg, addr_reg, data - addr_data) );       // sturb src_reg, [addr_reg, #(data - addr_data)]
				return true;
			}
		default:
			break;
	}
	return false;
}

// helper function
static bool gen_mov_memval_from_reg(HostReg src_reg, void *dest, Bitu size) {
	if (gen_pinned_from_reg(src_reg, dest, size)) return true;
	return gen_mov_memval_from_reg_helper(src_reg, (uint64_t)dest, size, FC_REGS_ADDR, (uint64_t)&cpu_regs);
}

// helper function for gen_mov_word_from_reg
static void gen_mov_word_from_reg_helper(HostReg src_reg,void* dest,bool dword, HostReg data_reg) {
	(void)dest;
	if (dword) {
		cache_addd( STR_IMM(src_reg, data_reg, 0) );        // str src_reg, [data_reg]
	} else {
		cache_addd( STRH_IMM(src_reg, data_reg, 0) );       // strh src_reg, [data_reg]
	}
}

// move 32bit (dword==true) or 16bit (dword==false) of a register into memory
static void gen_mov_word_from_reg(HostReg src_reg,void* dest,bool dword) {
	if (!gen_mov_memval_from_reg(src_reg, dest, (dword)?4:2)) {
		gen_mov_qword_to_reg_imm(temp1, (uint64_t)dest);
		gen_mov_word_from_reg_helper(src_reg, dest, dword, temp1);
	}
}

// move an 8bit value from memory into dest_reg
// the upper 24bit of the destination register can be destroyed
// this function does not use FC_OP1/FC_OP2 as dest_reg as these
// registers might not be directly byte-accessible on some architectures
static void gen_mov_byte_to_reg_low(HostReg dest_reg,void* data) {
	if (!gen_mov_memval_to_reg(dest_reg, data, 1)) {
		gen_mov_qword_to_reg_imm(temp1, (uint64_t)data);
		cache_addd( LDRB_IMM(dest_reg, temp1, 0) );     // ldrb dest_reg, [temp1]
	}
}

// move an 8bit value from memory into dest_reg
// the upper 24bit of the destination register can be destroyed
// this function can use FC_OP1/FC_OP2 as dest_reg which are
// not directly byte-accessible on some architectures
static void INLINE gen_mov_byte_to_reg_low_canuseword(HostReg dest_reg,void* data) {
	gen_mov_byte_to_reg_low(dest_reg, data);
}

// move an 8bit constant value into dest_reg
// the upper 24bit of the destination register can be destroyed
// this function does not use FC_OP1/FC_OP2 as dest_reg as these
// registers might not be directly byte-accessible on some architectures
static void gen_mov_byte_to_reg_low_imm(HostReg dest_reg,uint8_t imm) {
	cache_addd( MOVZ(dest_reg, imm, 0) );   // movz dest_reg, #imm
}

// move an 8bit constant value into dest_reg
// the upper 24bit of the destination register can be destroyed
// this function can use FC_OP1/FC_OP2 as dest_reg which are
// not directly byte-accessible on some architectures
static void INLINE gen_mov_byte_to_reg_low_imm_canuseword(HostReg dest_reg,uint8_t imm) {
	gen_mov_byte_to_reg_low_imm(dest_reg, imm);
}

// move the lowest 8bit of a register into memory
static void gen_mov_byte_from_reg_low(HostReg src_reg,void* dest) {
	if (!gen_mov_memval_from_reg(src_reg, dest, 1)) {
		gen_mov_qword_to_reg_imm(temp1, (uint64_t)dest);
		cache_addd( STRB_IMM(src_reg, temp1, 0) );      // strb src_reg, [temp1]
	}
}



// convert an 8bit word to a 32bit dword
// the register is zero-extended (sign==false) or sign-extended (sign==true)
static void gen_extend_byte(bool sign,HostReg reg) {
	if (sign) {
		cache_addd( SXTB(reg, reg) );      // sxtb reg, reg
	} else {
		cache_addd( UXTB(reg, reg) );      // uxtb reg, reg
	}
}

// convert a 16bit word to a 32bit dword
// the register is zero-extended (sign==false) or sign-extended (sign==true)
static void gen_extend_word(bool sign,HostReg reg) {
	if (sign) {
		cache_addd( SXTH(reg, reg) );      // sxth reg, reg
	} else {
		cache_addd( UXTH(reg, reg) );      // uxth reg, reg
	}
}

// add a 32bit value from memory to a full register
static void gen_add(HostReg reg,void* op) {
	gen_mov_word_to_reg(temp3, op, 1);
	cache_addd( ADD_REG_LSL_IMM(reg, reg, temp3, 0) );      // add reg, reg, temp3
}

// add a 32bit constant value to a full register
static void gen_add_imm(HostReg reg,uint32_t imm) {
	uint32_t imm2;

	if(!imm) return;

	imm2 = (uint32_t) (-((int32_t)imm));

	if (imm < 4096) {
		cache_addd( ADD_IMM(reg, reg, imm, 0) );            // add reg, reg, #imm
	} else if ((imm & 0xff000fff) == 0) {
		cache_addd( ADD_IMM(reg, reg, imm >> 12, 12) );     // add reg, reg, #(imm >> 12), lsl #12
	} else if (imm2 < 4096) {
		cache_addd( SUB_IMM(reg, reg, imm2, 0) );           // sub reg, reg, #(-imm)
	} else if ((imm2 & 0xff000fff) == 0) {
		cache_addd( SUB_IMM(reg, reg, imm2 >> 12, 12) );    // sub reg, reg, #(-imm >> 12), lsl #12
	} else if (imm2 < 0x10000) {
		cache_addd( MOVZ(temp2, imm2, 0) );                 // movz temp2, #(-imm)
		cache_addd( SUB_REG_LSL_IMM(reg, reg, temp2, 0) );  // sub reg, reg, temp2
	} else {
		gen_mov_dword_to_reg_imm(temp2, imm);
		cache_addd( ADD_REG_LSL_IMM(reg, reg, temp2, 0) );  // add reg, reg, temp2
	}
}

// and a 32bit constant value with a full register
static void gen_and_imm(HostReg reg,uint32_t imm) {
	uint32_t imm2;

	imm2 = ~imm;
	if(!imm2) return;

	if (!imm) {
		cache_addd( MOVZ(reg, 0, 0) );                          // movz reg, #0
	} else if (imm2 < 0x10000) {
		cache_addd( MOVZ(temp2, imm2, 0) );                     // movz temp2, #(~imm)
		cache_addd( BIC_REG_LSL_IMM(reg, reg, temp2, 0) );      // bic reg, reg, temp2
	} else if ((imm2 & 0xffff) == 0) {
		cache_addd( MOVZ(temp2, imm2 >> 16, 16) );              // movz temp2, #(~imm >> 16), lsl #16
		cache_addd( BIC_REG_LSL_IMM(reg, reg, temp2, 0) );      // bic reg, reg, temp2
	} else {
		gen_mov_dword_to_reg_imm(temp2, imm);
		cache_addd( AND_REG_LSL_IMM(reg, reg, temp2, 0) );      // and reg, reg, temp2
	}
}

// shift right a register by an 8-bit constant
static void gen_shr_imm(HostReg reg,uint8_t imm) {
    cache_addd( LSR64_IMM(reg, reg, imm) );
}


// move a 32bit constant value into memory
static void gen_mov_direct_dword(void* dest,uint32_t imm) {
	gen_mov_dword_to_reg_imm(temp3, imm);
	gen_mov_word_from_reg(temp3, dest, 1);
}

// move an address into memory
static void INLINE gen_mov_direct_ptr(void* dest,DRC_PTR_SIZE_IM imm) {
	gen_mov_qword_to_reg_imm(temp3, imm);
	if (!gen_mov_memval_from_reg(temp3, dest, 8)) {
		gen_mov_qword_to_reg_imm(temp1, (uint64_t)dest);
		cache_addd( STR64_IMM(temp3, temp1, 0) );       // str temp3, [temp1]
	}
}

// add a 32bit (dword==true) or 16bit (dword==false) constant value to a memory value
static void gen_add_direct_word(void* dest,uint32_t imm,bool dword) {
	if (!dword) imm &= 0xffff;
	if(!imm) return;

	if (!gen_mov_memval_to_reg(temp3, dest, (dword)?4:2)) {
		gen_mov_qword_to_reg_imm(temp1, (uint64_t)dest);
		gen_mov_word_to_reg_helper(temp3, dest, dword, temp1);
	}
	gen_add_imm(temp3, imm);
	if (!gen_mov_memval_from_reg(temp3, dest, (dword)?4:2)) {
		gen_mov_word_from_reg_helper(temp3, dest, dword, temp1);
	}
}

// add an 8bit constant value to a dword memory value
static void gen_add_direct_byte(void* dest,int8_t imm) {
	gen_add_direct_word(dest, (int32_t)imm, 1);
}

// subtract a 32bit (dword==true) or 16bit (dword==false) constant value from a memory value
static void gen_sub_direct_word(void* dest,uint32_t imm,bool dword) {
	uint32_t imm2;

	if (!dword) imm &= 0xffff;
	if(!imm) return;

	if (!gen_mov_memval_to_reg(temp3, dest, (dword)?4:2)) {
		gen_mov_qword_to_reg_imm(temp1, (uint64_t)dest);
		gen_mov_word_to_reg_helper(temp3, dest, dword, temp1);
	}

	imm2 = (uint32_t) (-((int32_t)imm));

	if (imm < 4096) {
		cache_addd( SUB_IMM(temp3, temp3, imm, 0) );            // sub temp3, temp3, #imm
	} else if ((imm & 0xff000fff) == 0) {
		cache_addd( SUB_IMM(temp3, temp3, imm >> 12, 12) );     // sub temp3, temp3, #(imm >> 12), lsl #12
	} else if (imm2 < 4096) {
		cache_addd( ADD_IMM(temp3, temp3, imm2, 0) );           // add temp3, temp3, #(-imm)
	} else if ((imm2 & 0xff000fff) == 0) {
		cache_addd( ADD_IMM(temp3, temp3, imm2 >> 12, 12) );    // add temp3, temp3, #(-imm >> 12), lsl #12
	} else if (imm2 < 0x10000) {
		cache_addd( MOVZ(temp2, imm2, 0) );                     // movz temp2, #(-imm)
		cache_addd( ADD_REG_LSL_IMM(temp3, temp3, temp2, 0) );  // add temp3, temp3, temp2
	} else {
		gen_mov_dword_to_reg_imm(temp2, imm);
		cache_addd( SUB_REG_LSL_IMM(temp3, temp3, temp2, 0) );  // sub temp3, temp3, temp2
	}

	if (!gen_mov_memval_from_reg(temp3, dest, (dword)?4:2)) {
		gen_mov_word_from_reg_helper(temp3, dest, dword, temp1);
	}
}

// subtract an 8bit constant value from a dword memory value
static void gen_sub_direct_byte(void* dest,int8_t imm) {
	gen_sub_direct_word(dest, (int32_t)imm, 1);
}

// effective address calculation, destination is dest_reg
// scale_reg is scaled by scale (scale_reg*(2^scale)) and
// added to dest_reg, then the immediate value is added
static INLINE void gen_lea(HostReg dest_reg,HostReg scale_reg,Bitu scale,Bits imm) {
	cache_addd( ADD_REG_LSL_IMM(dest_reg, dest_reg, scale_reg, scale) );      // add dest_reg, dest_reg, scale_reg, lsl #scale
	gen_add_imm(dest_reg, imm);
}

// effective address calculation, destination is dest_reg
// dest_reg is scaled by scale (dest_reg*(2^scale)),
// then the immediate value is added
static INLINE void gen_lea(HostReg dest_reg,Bitu scale,Bits imm) {
	if (scale) {
		cache_addd( MOV_REG_LSL_IMM(dest_reg, dest_reg, scale) );      // mov dest_reg, dest_reg, lsl #scale
	}
	gen_add_imm(dest_reg, imm);
}

// Link patching and initial emission must use the same pairing rules.
static uint8_t *gen_transfer_pinned(uint8_t *pos, const bool store, const uint8_t mask)
{
	if (!mask)
		return pos;

	const auto needed = [mask](const Bitu index) {
		return (mask & (1u << index)) && pinned_guest_reg[index] != HOST_zr;
	};

	for (Bitu i = 0; i < 8; ++i) {
		if (!needed(i))
			continue;

		const HostReg reg = pinned_guest_reg[i];
		const Bitu offset = i * sizeof(uint32_t);
		if (i + 1 < 8 && needed(i + 1)) {
			// STP/LDP Wt, Wt2, [cpu_regs, #offset]
			const uint32_t opcode = store ? 0x29000000 : 0x29400000;
			cache_addd(opcode + (i << 15) + (pinned_guest_reg[i + 1] << 10) +
			           (FC_REGS_ADDR << 5) + reg, pos);
			++i;
		} else if (store) {
			cache_addd(STR_IMM(reg, FC_REGS_ADDR, offset), pos);
		} else {
			cache_addd(LDR_IMM(reg, FC_REGS_ADDR, offset), pos);
		}
		pos += sizeof(uint32_t);
	}
	return pos;
}

static void gen_sync_pinned_regs(const bool store, const bool all = false)
{
	const uint8_t dirty = gen_pinned_out_of_line ? gen_pinned_dirty : gen_pinned_unsaved;
	cache.pos = gen_transfer_pinned(cache.pos, store, !store || all ? 0xff : dirty);
}

// What a call to C needs of the pinned guest registers, see DynCallSync.
enum GenCallSync { CALL_SYNC_FULL, CALL_SYNC_STORE, CALL_SYNC_NONE };
static GenCallSync gen_call_sync = CALL_SYNC_FULL;
// calls run on every path through the code that follows them
static bool gen_call_unconditional = false;

// calls to helpers that may page fault go through dyn_call_guarded
#define DRC_GUARDED_CALLS
// runs of instructions are emitted from values, see dyn_region.h
#define DRC_REGION_IR
#define DRC_REGION_BACKEND "backend/arm64/emitter.h"
static bool dyn_call_may_fault(const void * func);
static Bitu dyn_call_guarded(Bitu a,Bitu b,Bitu c,Bitu d);
static void dyn_check_guarded_fault(void);

template <typename T> static void INLINE gen_call_function_raw(const T func) {
    const GenCallSync sync = gen_call_sync;
    const bool guarded = dyn_call_may_fault((const void *)func);
    if (sync != CALL_SYNC_NONE) gen_sync_pinned_regs(true);
    uint64_t target = (uint64_t)func;
    if (guarded) {
        gen_mov_qword_to_reg_imm(temp1, target);
        gen_mov_qword_to_reg_imm(temp2, (uint64_t)&dyn_guarded_func);
        cache_addd( STR64_IMM(temp1, temp2, 0) );                          // str temp1, [temp2]
        target = (uint64_t)dyn_call_guarded;
    }
    cache_addd( MOVZ64(temp1, target & 0xffff, 0) );                       // movz dest_reg, #(func & 0xffff)
    cache_addd( MOVK64(temp1, (target >> 16) & 0xffff, 16) );             // movk dest_reg, #((func >> 16) & 0xffff), lsl #16
    cache_addd( MOVK64(temp1, (target >> 32) & 0xffff, 32) );             // movk dest_reg, #((func >> 32) & 0xffff), lsl #32
    cache_addd( MOVK64(temp1, (target >> 48) & 0xffff, 48) );             // movk dest_reg, #((func >> 48) & 0xffff), lsl #48
    cache_addd( BLR_REG(temp1) );      // blr temp1
    if (sync == CALL_SYNC_FULL) gen_sync_pinned_regs(false);
    if (sync != CALL_SYNC_NONE && gen_call_unconditional && !gen_pinned_out_of_line) gen_pinned_unsaved = 0;
    if (guarded) dyn_check_guarded_fault();
}

// generate a call to a function with paramcount parameters
// note: the parameters are loaded in the architecture specific way
// using the gen_load_param_ functions below
template <typename T> static DRC_PTR_SIZE_IM INLINE gen_call_function_setup(const T func,Bitu paramcount,bool fastcall=false) {
	(void)paramcount;
	(void)fastcall;

    DRC_PTR_SIZE_IM proc_addr = (DRC_PTR_SIZE_IM)cache.pos;
	gen_call_function_raw(func);
	return proc_addr;
}

// load an immediate value as param'th function parameter
static void INLINE gen_load_param_imm(Bitu imm,Bitu param) {
	gen_mov_qword_to_reg_imm(param, imm);
}

// load an address as param'th function parameter
static void INLINE gen_load_param_addr(DRC_PTR_SIZE_IM addr,Bitu param) {
	gen_mov_qword_to_reg_imm(param, addr);
}

// load a host-register as param'th function parameter
static void INLINE gen_load_param_reg(Bitu reg,Bitu param) {
	gen_mov_regs(param, reg);
}

// load a value from memory as param'th function parameter
static void INLINE gen_load_param_mem(Bitu mem,Bitu param) {
	gen_mov_word_to_reg(param, (void *)mem, 1);
}

// jump to an address pointed at by ptr, offset is in imm
#ifndef DRC_USE_PATCHED_LINKS
static void gen_jmp_ptr(void * ptr,Bits imm=0) {
	gen_sync_pinned_regs(true);
	if (!gen_mov_memval_to_reg(temp3, ptr, 8)) {
		gen_mov_qword_to_reg_imm(temp1, (uint64_t)ptr);
		cache_addd( LDR64_IMM(temp3, temp1, 0) );     // ldr temp3, [temp1]
	}

	if (((imm & 7) == 0) && (imm >= 0) && (imm < 32768)) {
		cache_addd( LDR64_IMM(temp1, temp3, imm) );                 // ldr temp1, [temp3, #imm]
	} else if ((imm < 256) && (imm >= -256)) {
		cache_addd( LDUR64_IMM(temp1, temp3, imm) );                // ldur temp1, [temp3, #imm]
	} else {
		gen_mov_qword_to_reg_imm(temp2, imm);
		cache_addd( LDR64_REG_LSL_IMM(temp1, temp3, temp2, 0) );    // ldr temp1, [temp3, temp2]
	}

	cache_addd( BR(temp1) );      // br temp1
}
#endif

// short conditional jump (+-127 bytes) if register is zero
// the destination is set by gen_fill_branch() later
static DRC_PTR_SIZE_IM gen_create_branch_on_zero(HostReg reg,bool dword) {
	if (dword) {
		cache_addd( CBZ_FWD(reg, 0) );      // cbz reg, j
	} else {
		cache_addd( UXTH(temp1, reg) );     // uxth temp1, reg
		cache_addd( CBZ_FWD(temp1, 0) );    // cbz temp1, j
	}
	return ((DRC_PTR_SIZE_IM)cache.pos-4);
}

// short conditional jump (+-127 bytes) if register is nonzero
// the destination is set by gen_fill_branch() later
static DRC_PTR_SIZE_IM gen_create_branch_on_nonzero(HostReg reg,bool dword) {
	if (dword) {
		cache_addd( CBNZ_FWD(reg, 0) );     // cbnz reg, j
	} else {
		cache_addd( UXTH(temp1, reg) );     // uxth temp1, reg
		cache_addd( CBNZ_FWD(temp1, 0) );   // cbnz temp1, j
	}
	return ((DRC_PTR_SIZE_IM)cache.pos-4);
}

// calculate relative offset and fill it into the location pointed to by data
static void INLINE gen_fill_branch(DRC_PTR_SIZE_IM data) {
#if C_DEBUG
	Bits len=(uint64_t)cache.pos-data;
	if (len<0) len=-len;
	if (len>=0x00100000) LOG_MSG("Big jump %d",(int)len);
#endif
	*(uint32_t*)data=( (*(uint32_t*)data) & 0xff00001f ) | ( ( ((uint64_t)cache.pos - data) << 3 ) & 0x00ffffe0 );
}

// conditional jump if register is nonzero
// for isdword==true the 32bit of the register are tested
// for isdword==false the lowest 8bit of the register are tested
static DRC_PTR_SIZE_IM gen_create_branch_long_nonzero(HostReg reg,bool isdword) {
	if (!isdword) cache_addd( UXTB(temp1,reg) );
	return gen_create_branch_on_nonzero(isdword ? reg : temp1,true);
}

static DRC_PTR_SIZE_IM gen_create_branch_long_leqzero(HostReg reg) {
	cache_addd( CMP_IMM(reg,0,0) );
	cache_addd( 0x5400000d ); // b.le
	return (DRC_PTR_SIZE_IM)cache.pos-4;
}

// Exception and cycle exits are always in the same cache block.
static void INLINE gen_fill_branch_long(DRC_PTR_SIZE_IM data) {
	static_assert(CACHE_MAXSIZE < (1u<<20), "conditional branch range");
	gen_fill_branch(data);
}

// unconditional jump, the destination is set by gen_fill_jump() later
static DRC_PTR_SIZE_IM gen_create_jump(void) {
	cache_addd( B_FWD(0) );         // b j
	return ((DRC_PTR_SIZE_IM)cache.pos-4);
}

static void INLINE gen_fill_jump(DRC_PTR_SIZE_IM data) {
	*(uint32_t*)data=B_FWD((uint64_t)cache.pos-data);
}

// A zero entry routes a miss or an unaligned access to its memory handler.
// An aligned access cannot cross a guest page.
static void gen_tlb_entry(bool write,HostReg reg_addr,Bitu size,HostReg entry) {
	static_assert(offsetof(PagingBlock, tlb.write) - offsetof(PagingBlock, tlb.read) == 0x800000,
	              "paging.tlb.write is 8 MiB after paging.tlb.read");
	HostReg tlb_addr = tlb_read_addr;
	if (write) {
		cache_addd( 0x91400000 + entry + (tlb_read_addr << 5) + (0x800 << 10) ); // add entry, tlb_read_addr, #0x800, lsl #12
		tlb_addr = entry;
	}
	cache_addd( UBFM(tlb_page, reg_addr, 12, 31) );                     // lsr tlb_page, reg_addr, #12
	cache_addd( LDR64_REG_LSL_IMM(entry, tlb_addr, tlb_page, 1) );  // ldr entry, [tlb_addr, tlb_page, lsl #3]
	if (size > 1) {
		cache_addd( TST_LOW_BITS(reg_addr, size == 8 ? 3 : size == 4 ? 2 : 1) );       // tst reg_addr, #(size-1)
		cache_addd( CSEL64_ZR_NE(entry) );                          // csel entry, xzr, entry, ne
	}
}

static DRC_PTR_SIZE_IM gen_tlb_lookup(bool write,HostReg reg_addr,Bitu size) {
	gen_tlb_entry(write,reg_addr,size,tlb_entry);
	cache_addd( CBZ64_FWD(tlb_entry, 0) );                              // cbz tlb_entry, j
	return ((DRC_PTR_SIZE_IM)cache.pos-4);
}

// read size bytes at the linear address in reg_addr into reg_dst through the TLB
// branches if the access needs the memory handlers, see gen_tlb_lookup
static DRC_PTR_SIZE_IM gen_tlb_read(HostReg reg_addr,HostReg reg_dst,Bitu size) {
	const DRC_PTR_SIZE_IM slow = gen_tlb_lookup(false, reg_addr, size);
	switch (size) {
		case 1: cache_addd( LDRB_REG_UXTW(reg_dst, tlb_entry, reg_addr) ); break;  // ldrb reg_dst, [tlb_entry, reg_addr, uxtw]
		case 2: cache_addd( LDRH_REG_UXTW(reg_dst, tlb_entry, reg_addr) ); break;  // ldrh reg_dst, [tlb_entry, reg_addr, uxtw]
		default: cache_addd( LDR_REG_UXTW(reg_dst, tlb_entry, reg_addr) ); break;  // ldr reg_dst, [tlb_entry, reg_addr, uxtw]
	}
	return slow;
}

// write size bytes of reg_val to the linear address in reg_addr through the TLB
// branches if the access needs the memory handlers, see gen_tlb_lookup
static DRC_PTR_SIZE_IM gen_tlb_write(HostReg reg_addr,HostReg reg_val,Bitu size) {
	const DRC_PTR_SIZE_IM slow = gen_tlb_lookup(true, reg_addr, size);
	switch (size) {
		case 1: cache_addd( STRB_REG_UXTW(reg_val, tlb_entry, reg_addr) ); break;  // strb reg_val, [tlb_entry, reg_addr, uxtw]
		case 2: cache_addd( STRH_REG_UXTW(reg_val, tlb_entry, reg_addr) ); break;  // strh reg_val, [tlb_entry, reg_addr, uxtw]
		default: cache_addd( STR_REG_UXTW(reg_val, tlb_entry, reg_addr) ); break;  // str reg_val, [tlb_entry, reg_addr, uxtw]
	}
	return slow;
}

// x86 imul of 32-bit operands: dst = (int64)a * (int64)b
#define DRC_INLINE_IMUL
static void gen_imul_dword(HostReg dst,HostReg a,HostReg b) {
	cache_addd( 0x9b207c00 + dst + (a << 5) + (b << 16) );            // smull dst, a, b
}

// Byte offset of field from base, if a 32-bit load or store reaches it.
static bool gen_word_offset(const void* field,const void* base,uint32_t &offset) {
	if ((uint64_t)field<(uint64_t)base || ((uint64_t)field-(uint64_t)base)&3) return false;
	offset=(uint32_t)((uint64_t)field-(uint64_t)base);
	return offset<16384;
}

// Pushes FC_OP1 or pops into FC_RETOP like the C helper func, which it calls
// when the stack page needs the memory handlers. Clobbers temp1-temp3, x13.
template <typename T> static void gen_stack_op(bool push,Bitu size,const T func) {
	uint32_t esp,mask,ss_phys;
	if (!gen_word_offset(&reg_esp,&cpu_regs,esp) || !gen_word_offset(&cpu.stack.mask,&cpu_regs,mask) ||
	    !gen_word_offset(&Segs.phys[ss],&cpu_regs,ss_phys)) {
		gen_call_function_raw(func);
		return;
	}
	const HostReg old_esp=temp1, new_esp=temp2, temp=temp3, addr=HOST_r13;
	gen_mov_word_to_reg(old_esp, &reg_esp, true);
	cache_addd( LDR_IMM(temp, FC_REGS_ADDR, mask) );                    // ldr temp, [cpu.stack.mask]
	if (push) cache_addd( SUB_IMM(new_esp, old_esp, size, 0) );          // sub new_esp, old_esp, #size
	else cache_addd( ADD_IMM(new_esp, old_esp, size, 0) );               // add new_esp, old_esp, #size
	// new_esp keeps the bits of old_esp outside the stack mask
	cache_addd( EOR_REG_LSL_IMM(new_esp, new_esp, old_esp, 0) );        // eor new_esp, new_esp, old_esp
	cache_addd( AND_REG_LSL_IMM(new_esp, new_esp, temp, 0) );           // and new_esp, new_esp, temp
	cache_addd( EOR_REG_LSL_IMM(new_esp, new_esp, old_esp, 0) );        // eor new_esp, new_esp, old_esp
	cache_addd( AND_REG_LSL_IMM(addr, push ? new_esp : old_esp, temp, 0) ); // and addr, esp, temp
	cache_addd( LDR_IMM(temp, FC_REGS_ADDR, ss_phys) );                 // ldr temp, [Segs.phys[ss]]
	cache_addd( ADD_REG_LSL_IMM(addr, addr, temp, 0) );                 // add addr, addr, temp
	const DRC_PTR_SIZE_IM slow = push ? gen_tlb_write(addr, FC_OP1, size)
	                                  : gen_tlb_read(addr, FC_RETOP, size);
	gen_mov_word_from_reg(new_esp, &reg_esp, true);
	const DRC_PTR_SIZE_IM done = gen_create_jump();
	gen_fill_branch(slow);
	const GenCallSync sync = gen_call_sync;
	gen_call_sync = CALL_SYNC_FULL;     // the helper moves ESP
	gen_call_function_raw(func);
	gen_call_sync = sync;
	gen_fill_jump(done);
}


static void gen_run_code(void) {
	cache_addd( 0xa9b67bfd );                                           // stp fp, lr, [sp, #-160]!
	cache_addd( 0x910003fd );                                           // mov fp, sp
	cache_addd( STP64_IMM(HOST_x19, HOST_x20, HOST_sp, 16) );           // stp x19, x20, [sp, #16]
	cache_addd( STP64_IMM(HOST_x21, HOST_x22, HOST_sp, 32) );           // stp x21, x22, [sp, #32]
	cache_addd( STP64_IMM(HOST_x23, HOST_x24, HOST_sp, 48) );           // stp x23, x24, [sp, #48]
	cache_addd( STP64_IMM(HOST_x25, HOST_x26, HOST_sp, 64) );           // stp x25, x26, [sp, #64]
	cache_addd( STP64_IMM(HOST_x27, HOST_x28, HOST_sp, 80) );           // stp x27, x28, [sp, #80]
	for (uint32_t d=8;d<16;d+=2)                                        // stp d, d+1, [sp, #96+8*(d-8)]
		cache_addd( 0x6d000000 + d + ((d + 1) << 10) + (HOST_sp << 5) + ((12 + d - 8) << 15) );

	uint8_t *pos2 = cache.pos;
	cache_addd( 0 );
	uint8_t *pos4 = cache.pos;
	cache_addd( 0 );
	gen_sync_pinned_regs(false);

	cache_addd( BR(HOST_x0) );			// br x0

	// align cache.pos to 32 bytes
	if ((((Bitu)cache.pos) & 0x1f) != 0) {
		cache.pos = cache.pos + (32 - (((Bitu)cache.pos) & 0x1f));
	}

	*(uint32_t *)pos2 = LDR64_PC(FC_REGS_ADDR, cache.pos - pos2);   // ldr FC_REGS_ADDR, [pc, #(&cpu_regs)]
	cache_addq((uint64_t)&cpu_regs);                  // address of "cpu_regs"

	*(uint32_t *)pos4 = LDR64_PC(tlb_read_addr, cache.pos - pos4);  // ldr tlb_read_addr, [pc, #(&paging.tlb.read)]
	cache_addq((uint64_t)&paging.tlb.read);           // address of "paging.tlb.read"

	// align cache.pos to 32 bytes
	if ((((Bitu)cache.pos) & 0x1f) != 0) {
		cache.pos = cache.pos + (32 - (((Bitu)cache.pos) & 0x1f));
	}
}

// return from a function
// The one copy of the return code, which blocks branch to: from gen_epilogue it
// stores the pinned registers first, from gen_epilogue_after_call it leaves
// cpu_regs as a call to C left it. Reset when the code cache is set up.
static uint8_t * gen_epilogue = nullptr;
static uint8_t * gen_epilogue_after_call = nullptr;

static void gen_branch_to(const uint8_t * target) {
	cache_addd( 0x14000000 + ((uint32_t)((target - cache.pos) >> 2) & 0x03ffffff) );   // b target
}

static void gen_return_function(void) {
	if (gen_epilogue) {
		gen_branch_to(gen_epilogue);
		return;
	}
	uint8_t * const epilogue = cache.pos;
	gen_sync_pinned_regs(true, true);
	gen_epilogue_after_call = cache.pos;
	gen_epilogue = epilogue;
	cache_addd( LDP64_IMM(HOST_x19, HOST_x20, HOST_sp, 16) );           // ldp x19, x20, [sp, #16]
	cache_addd( LDP64_IMM(HOST_x21, HOST_x22, HOST_sp, 32) );           // ldp x21, x22, [sp, #32]
	cache_addd( LDP64_IMM(HOST_x23, HOST_x24, HOST_sp, 48) );           // ldp x23, x24, [sp, #48]
	cache_addd( LDP64_IMM(HOST_x25, HOST_x26, HOST_sp, 64) );           // ldp x25, x26, [sp, #64]
	cache_addd( LDP64_IMM(HOST_x27, HOST_x28, HOST_sp, 80) );           // ldp x27, x28, [sp, #80]
	for (uint32_t d=8;d<16;d+=2)                                        // ldp d, d+1, [sp, #96+8*(d-8)]
		cache_addd( 0x6d400000 + d + ((d + 1) << 10) + (HOST_sp << 5) + ((12 + d - 8) << 15) );
	cache_addd( 0xa8ca7bfd );                                           // ldp fp, lr, [sp], #160
	cache_addd( RET );                                                  // ret
}

static void cache_block_closing(uint8_t* block_start,Bitu block_size);

static void gen_publish_link_state()
{
	gen_mov_word_from_reg(DRC_LINK_EIP, &reg_eip, true);
	gen_mov_word_from_reg(DRC_LINK_BUDGET, &CPU_Cycles, true);
}

static void gen_set_budget_entry(CacheBlockDynRec *const block)
{
	static_assert(CACHE_MAXSIZE <= UINT16_MAX, "linked entry offset");
	block->page.budget_entry = (uint16_t) (cache.pos - block->cache.start);
}

// A linked predecessor has already checked the budget. Publish its
// state before entering a body that uses memory for EIP and cycles.
static void gen_budget_entry(CacheBlockDynRec *const block, const uint8_t *const body)
{
	if (block->page.carries_budget)
		return;
	gen_set_budget_entry(block);
	gen_publish_link_state();
	gen_branch_to(body);
}

static void gen_patch_jmp(uint8_t *const site, const uint8_t *const target,
                          uint8_t *const first_store = nullptr)
{
	const intptr_t offset = (target - static_cast<const uint8_t *>(cache_rwtox(site))) >> 2;
	cache_addd(0x14000000 | static_cast<uint32_t>(offset & 0x03ffffff), site);

	auto *const start = first_store ? first_store : site;
	cache_block_closing(static_cast<uint8_t *>(cache_rwtox(start)),
	                    site - start + sizeof(uint32_t));
}

static void gen_patch_link(const CacheBlockDynRec &source, const Bitu index,
                           const uint8_t *const target, const CacheBlockDynRec *const successor)
{
	auto *const site = source.link[index].site;
	if (!source.page.carries_budget) {
		gen_patch_jmp(site, target);
		return;
	}

	// A compatible successor publishes its own writes on every exit and
	// before checked accesses. It can inherit those registers already dirty.
	const Bitu offset = successor ? successor->page.budget_entry : 0;
	const bool compatible = successor && successor->page.carries_budget;
	const uint8_t inherited = compatible ? successor->link_registers : 0;
	const uint8_t stores = source.link_registers & ~inherited;

	// Removing registers cannot increase the number of transfers. Rebuild
	// from the original mask on unlink, even if a pair became a single store.
	auto *const start = site - source.link_store_bytes;
	auto *const branch = gen_transfer_pinned(start, true, stores);
	assert(branch <= site);
	gen_patch_jmp(branch, target + offset, start);
}

static uint8_t *gen_jmp_patchable(CacheBlockDynRec &block, const uint8_t *const target)
{
	const auto *const start = cache.pos;
	gen_sync_pinned_regs(true);
	if (block.page.carries_budget) {
		// A whole-region Jcc has the same guest writes on both edges.
		block.link_registers = gen_pinned_unsaved;
		block.link_store_bytes = static_cast<uint8_t>(cache.pos - start);
	}

	auto *const site = cache.pos;
	cache_addd(0x14000000);
	gen_patch_jmp(site, target);
	return site;
}

// Jumps to the block dyn_block_lookup holds for CS:EIP, if any.
static void gen_block_lookup(const uint32_t source)
{
	const HostReg ip = HOST_r9, slot = temp2, target = temp3, key = HOST_r13, state = HOST_ip0;
	const Bitu count = sizeof(dyn_lookup.hint) / sizeof(dyn_lookup.hint[0]);
	const Bitu hint =
	    offsetof(DynLookupState, hint) + DynBlockLookupSlot(source) % count * sizeof(void *);
	gen_sync_pinned_regs(true);
	gen_mov_word_to_reg(ip, &Segs.phys[cs], true);
	gen_mov_word_to_reg(slot, &reg_eip, true);
	cache_addd(ADD_REG_LSL_IMM(ip, ip, slot, 0));
	gen_mov_qword_to_reg_imm(state, (uint64_t) &dyn_lookup);
	cache_addd(LDR_IMM(temp1, state, offsetof(DynLookupState, generation)));
	cache_addd(LDR64_IMM(slot, state, hint));
	cache_addd(0xaa000000 + ip + (ip << 5) + (temp1 << 16) +
	           (32 << 10)); // orr ip, ip, temp1, lsl #32
	const auto probe = [&]() {
		cache_addd(LDP64_IMM(key, target, slot, 0));
		cache_addd(0xeb00001f + (ip << 16) + (key << 5)); // cmp key, ip
		cache_addd(0x54000001 + (8 << 3));                // b.ne +8
		cache_addd(BR(target));
	};
	probe();

	// A changed return address or a prediction collision uses the normal hash.
	cache_addd(0x4a400000 + slot + (ip << 5) + (DYN_LOOKUP_BITS << 10) +
	           (ip << 16)); // eor wslot, wip, wip, lsr #bits
	cache_addd(UBFM(slot, slot, 0, DYN_LOOKUP_BITS - 1));
	gen_mov_qword_to_reg_imm(target, (uint64_t) dyn_block_lookup);
	static_assert(sizeof(DynBlockLookup) == 16 && offsetof(DynBlockLookup, xstart) == 8,
	              "lookup pair layout");
	cache_addd(0x8b000000 + slot + (target << 5) + (slot << 16) +
	           (4 << 10)); // add slot, target, slot, lsl #4
	cache_addd(STR64_IMM(slot, state, hint));
	probe();
}

// return from a function after a call to C that may have changed cpu_regs
static void gen_return_function_after_call(void) {
	gen_branch_to(gen_epilogue_after_call);
}

// Byte offset of a lazy flags field from FC_REGS_ADDR, if a scaled store reaches it.
static bool gen_flags_field_offset(const void* field,Bitu size,uint32_t &offset) {
	const uint64_t base=(uint64_t)&cpu_regs;
	if ((uint64_t)field<base || ((uint64_t)field-base)%size) return false;
	offset=(uint32_t)((uint64_t)field-base);
	return offset<4096*size;
}

static uint32_t gen_flags_store(HostReg reg,uint32_t offset,Bitu size) {
	switch (size) {
		case 1: return STRB_IMM(reg, FC_REGS_ADDR, offset);
		case 2: return STRH_IMM(reg, FC_REGS_ADDR, offset);
		case 4: return STR_IMM(reg, FC_REGS_ADDR, offset);
		default: return STR64_IMM(reg, FC_REGS_ADDR, offset);
	}
}

// Computes dst = a op b and the lazy flags the C helper of flags_type would
// set. Six instructions, the op in the third, so that gen_fill_function_ptr
// can turn it into the op alone.
static bool gen_flags_op(Bitu flags_type,Bitu size,HostReg dst=FC_RETOP,HostReg a=HOST_w0,HostReg b=HOST_w1) {
	uint32_t op;
	switch (flags_type) {
		case t_ADDb: case t_ADDw: case t_ADDd: op=ADD_REG_LSL_IMM(dst, a, b, 0); break;
		case t_SUBb: case t_SUBw: case t_SUBd:
		case t_CMPb: case t_CMPw: case t_CMPd: op=SUB_REG_LSL_IMM(dst, a, b, 0); break;
		case t_ANDb: case t_ANDw: case t_ANDd:
		case t_TESTb: case t_TESTw: case t_TESTd: op=AND_REG_LSL_IMM(dst, a, b, 0); break;
		case t_ORb: case t_ORw: case t_ORd: op=ORR_REG_LSL_IMM(dst, a, b, 0); break;
		case t_XORb: case t_XORw: case t_XORd: op=EOR_REG_LSL_IMM(dst, a, b, 0); break;
		default: return false;
	}
	uint32_t var1,var2,res,type;
	if (!gen_flags_field_offset(&lflags.var1,size,var1) || !gen_flags_field_offset(&lflags.var2,size,var2) ||
	    !gen_flags_field_offset(&lflags.res,size,res) || !gen_flags_field_offset(&lflags.type,8,type) ||
	    flags_type>0xffff) return false;
	cache_addd( gen_flags_store(a, var1, size) );           // str var1, a
	cache_addd( gen_flags_store(b, var2, size) );           // str var2, b
	cache_addd( op );                                       // op dst, a, b
	cache_addd( gen_flags_store(dst, res, size) );          // str res, dst
	cache_addd( MOVZ64(temp3, flags_type, 0) );             // mov temp3, #flags_type
	cache_addd( gen_flags_store(temp3, type, 8) );          // str type, temp3
	return true;
}

// 32-bit dst = a shifted (b supplies the bits shifted in for t_DSHLd and
// t_DSHRd) with the lazy flags of flags_type. The count is imm (1-31), or the
// low five bits of count_reg unless that is HOST_zr; a zero count leaves dst=a
// and the flags alone, by a branch returned in skip for gen_fill_branch.
// Returns the start of the six-instruction layout of gen_flags_op, or nullptr.
static uint8_t* gen_shift_flags(Bitu flags_type,HostReg dst,HostReg a,HostReg b,HostReg count_reg,uint8_t imm,DRC_PTR_SIZE_IM &skip) {
	uint32_t var1,var2,res,type;
	if (!gen_flags_field_offset(&lflags.var1,4,var1) || !gen_flags_field_offset(&lflags.var2,1,var2) ||
	    !gen_flags_field_offset(&lflags.res,4,res) || !gen_flags_field_offset(&lflags.type,8,type)) return nullptr;
	const bool live=count_reg!=HOST_zr;
	skip=0;
	if (live) {
		cache_addd( UBFM(temp2, count_reg, 0, 4) );          // and temp2, count_reg, #0x1f
		gen_mov_regs(dst,a);
		skip=gen_create_branch_on_zero(temp2,true);
	} else {
		cache_addd( MOVZ(temp2, imm, 0) );                   // mov temp2, #imm
	}
	uint32_t op;
	switch (flags_type) {
		case t_SHLd: op=live ? LSLV(dst, a, temp2) : UBFM(dst, a, (32-imm)&31, 31-imm); break;
		case t_SHRd: op=live ? LSRV(dst, a, temp2) : UBFM(dst, a, imm, 31); break;
		case t_SARd: op=live ? ASRV(dst, a, temp2) : SBFM(dst, a, imm, 31); break;
		case t_DSHLd: case t_DSHRd: {
			const bool left=flags_type==t_DSHLd;
			if (!live) {
				// extr dst, hi, lo, #lsb: the low word of hi:lo >> lsb
				op=left ? 0x13800000 + dst + (a << 5) + (b << 16) + ((32-imm) << 10)
				        : 0x13800000 + dst + (b << 5) + (a << 16) + (imm << 10);
				break;
			}
			cache_addd( SUB_REG_LSL_IMM(temp3, HOST_zr, temp2, 0) );  // neg temp3, temp2
			if (left) {
				cache_addd( LSLV(temp1, a, temp2) );                  // lsl temp1, a, temp2
				cache_addd( LSRV(temp3, b, temp3) );                  // lsr temp3, b, 32-temp2
			} else {
				cache_addd( LSRV(temp1, a, temp2) );                  // lsr temp1, a, temp2
				cache_addd( LSLV(temp3, b, temp3) );                  // lsl temp3, b, 32-temp2
			}
			op=ORR_REG_LSL_IMM(dst, temp1, temp3, 0);
			break;
		}
		default: return nullptr;
	}
	uint8_t* start=cache.pos;
	cache_addd( gen_flags_store(a, var1, 4) );              // str var1, a
	cache_addd( gen_flags_store(temp2, var2, 1) );          // strb var2, temp2
	cache_addd( op );
	cache_addd( gen_flags_store(dst, res, 4) );             // str res, dst
	cache_addd( MOVZ64(temp3, flags_type, 0) );             // mov temp3, #flags_type
	cache_addd( gen_flags_store(temp3, type, 8) );          // str type, temp3
	return start;
}

static uint32_t gen_flags_load(HostReg reg,uint32_t offset,Bitu size) {
	switch (size) {
		case 1: return LDRB_IMM(reg, FC_REGS_ADDR, offset);
		case 2: return LDRH_IMM(reg, FC_REGS_ADDR, offset);
		default: return LDR_IMM(reg, FC_REGS_ADDR, offset);
	}
}

// FC_RETOP = 1 if the lazy-flags field at offset a, compared with the one at
// b (or with 0 if !use_b), meets arm64 condition cond, else 0. Fields of size
// bytes, sign-extended if sign.
static void gen_flags_compare(uint32_t a,uint32_t b,bool use_b,Bitu size,bool sign,uint32_t cond) {
	auto load=[&](HostReg reg,uint32_t offset) {
		switch (size) {
			case 1: cache_addd( (sign ? 0x39c00000 : 0x39400000) + reg + (FC_REGS_ADDR << 5) + (offset << 10) ); break;  // ldr(s)b
			case 2: cache_addd( (sign ? 0x79c00000 : 0x79400000) + reg + (FC_REGS_ADDR << 5) + (offset << 9) ); break;   // ldr(s)h
			default: cache_addd( LDR_IMM(reg, FC_REGS_ADDR, offset) ); break;
		}
	};
	load(temp1, a);
	if (use_b) load(temp2, b);
	cache_addd( 0x6b00001f + (temp1 << 5) + ((use_b ? temp2 : HOST_zr) << 16) );  // cmp temp1, temp2
	cache_addd( 0x1a9f07e0 + ((cond ^ 1) << 12) + FC_RETOP );                      // cset FC_RETOP, cond
}

// reg = the CF (0 or 1) that the lazy flags of prev_type give; temp2 and
// temp3 are scratch. False if prev_type is not handled.
static bool gen_cf_to_reg(Bitu prev_type,HostReg reg) {
	Bitu size=4;
	enum { CF_ADD, CF_SUB, CF_ZERO, CF_KEPT, CF_ADC, CF_SBB } kind;
	switch (prev_type) {
		case t_ADDb: size=1; kind=CF_ADD; break;
		case t_ADDw: size=2; kind=CF_ADD; break;
		case t_ADDd: kind=CF_ADD; break;
		case t_SUBb: case t_CMPb: size=1; kind=CF_SUB; break;
		case t_SUBw: case t_CMPw: size=2; kind=CF_SUB; break;
		case t_SUBd: case t_CMPd: kind=CF_SUB; break;
		case t_ANDb: case t_ANDw: case t_ANDd: case t_ORb: case t_ORw: case t_ORd:
		case t_XORb: case t_XORw: case t_XORd: case t_TESTb: case t_TESTw: case t_TESTd:
			kind=CF_ZERO; break;
		case t_INCb: case t_INCw: case t_INCd: case t_DECb: case t_DECw: case t_DECd:
			kind=CF_KEPT; break;
		case t_ADCd: kind=CF_ADC; break;
		case t_SBBd: kind=CF_SBB; break;
		default: return false;
	}
	uint32_t flags,var1,var2,res,oldcf;
	if (!gen_flags_field_offset(&reg_flags,4,flags) || !gen_flags_field_offset(&lflags.var1,size,var1) ||
	    !gen_flags_field_offset(&lflags.var2,size,var2) || !gen_flags_field_offset(&lflags.res,size,res) ||
	    !gen_flags_field_offset(&lflags.oldcf,1,oldcf)) return false;
	switch (kind) {
		case CF_ADC: case CF_SBB: {
			// adc: res < var1, or oldcf and res == var1; sbb: var1 < res, or
			// oldcf and var2 == 0xffffffff
			const bool adc=kind==CF_ADC;
			cache_addd( gen_flags_load(temp2, adc ? res : var1, 4) );
			cache_addd( gen_flags_load(temp3, adc ? var1 : res, 4) );
			// reg may be temp2. Capture both LO and EQ before overwriting it.
			cache_addd( 0x6b00001f + (temp3 << 16) + (temp2 << 5) ); // cmp temp2, temp3
			cache_addd( 0x1a9f27e0 + reg );                           // cset reg, lo
			if (!adc) {
				cache_addd( gen_flags_load(temp3, var2, 4) );
				cache_addd( 0x3100001f + (1 << 10) + (temp3 << 5) );            // cmn temp3, #1
			}
			cache_addd( LDRB_IMM(temp3, FC_REGS_ADDR, oldcf) );
			cache_addd( 0x1a800000 + (HOST_zr << 16) + (0 << 12) + (temp3 << 5) + temp3 );  // csel temp3, temp3, wzr, eq
			cache_addd( ORR_REG_LSL_IMM(reg, reg, temp3, 0) );
			break;
		}
		case CF_ZERO:
			cache_addd( MOVZ(reg, 0, 0) );                             // mov reg, #0
			break;
		case CF_KEPT:
			cache_addd( LDR_IMM(reg, FC_REGS_ADDR, flags) );          // ldr reg, reg_flags
			cache_addd( UBFM(reg, reg, 0, 0) );                        // and reg, reg, #1
			break;
		default: {
			// the borrow out of a - b, both zero-extended to 64 bits
			const bool add=kind==CF_ADD;
			cache_addd( gen_flags_load(temp2, add ? res : var1, size) );
			cache_addd( gen_flags_load(temp3, add ? var1 : var2, size) );
			cache_addd( 0xcb000000 + reg + (temp2 << 5) + (temp3 << 16) );  // sub reg, temp2, temp3 (64-bit)
			cache_addd( UBFM64(reg, reg, 63, 63) );                    // lsr reg, reg, #63
			break;
		}
	}
	return true;
}

// dst = a + b + CF (adc) or a - (b + CF) (sbb), 32-bit, with the lazy flags
// of t_ADCd or t_SBBd; CF from prev_type, see gen_cf_to_reg. Returns the
// start of the six-instruction layout of gen_flags_op, or nullptr.
static uint8_t* gen_adcsbb_flags(bool sbb,Bitu prev_type,HostReg dst,HostReg a,HostReg b) {
	uint32_t var1,var2,res,type,oldcf;
	if (!gen_flags_field_offset(&lflags.var1,4,var1) || !gen_flags_field_offset(&lflags.var2,4,var2) ||
	    !gen_flags_field_offset(&lflags.res,4,res) || !gen_flags_field_offset(&lflags.type,8,type) ||
	    !gen_flags_field_offset(&lflags.oldcf,1,oldcf)) return nullptr;
	if (!gen_cf_to_reg(prev_type,temp1)) return nullptr;
	cache_addd( gen_flags_store(temp1, oldcf, 1) );         // strb oldcf, temp1
	cache_addd( ADD_REG_LSL_IMM(temp1, b, temp1, 0) );      // add temp1, b, temp1
	uint8_t* start=cache.pos;
	cache_addd( gen_flags_store(a, var1, 4) );              // str var1, a
	cache_addd( gen_flags_store(b, var2, 4) );              // str var2, b
	cache_addd( sbb ? SUB_REG_LSL_IMM(dst, a, temp1, 0) : ADD_REG_LSL_IMM(dst, a, temp1, 0) );
	cache_addd( gen_flags_store(dst, res, 4) );             // str res, dst
	cache_addd( MOVZ64(temp3, sbb ? t_SBBd : t_ADCd, 0) );  // mov temp3, #type
	cache_addd( gen_flags_store(temp3, type, 8) );          // str type, temp3
	return start;
}

// Writes into reg_flags the CF that the lazy flags of prev_type (the type
// the previous instruction set) give. False if prev_type is not handled.
static bool gen_load_cf(Bitu prev_type) {
	switch (prev_type) {
		case t_INCb: case t_INCw: case t_INCd: case t_DECb: case t_DECw: case t_DECd:
			return true;  // CF is in reg_flags already
		default: break;
	}
	uint32_t flags;
	if (!gen_flags_field_offset(&reg_flags,4,flags)) return false;
	if (!gen_cf_to_reg(prev_type,temp2)) return false;
	cache_addd( LDR_IMM(temp1, FC_REGS_ADDR, flags) );            // ldr temp1, reg_flags
	cache_addd( BFI(temp1, temp2, 0, 1) );                        // bfi temp1, temp2, #0, #1
	cache_addd( STR_IMM(temp1, FC_REGS_ADDR, flags) );            // str temp1, reg_flags
	return true;
}

// 32-bit dst = a +/- 1 with the lazy flags of t_INCd or t_DECd, in the
// six-instruction layout of gen_flags_op; returns its start, or nullptr.
// [cf_start,cf_end) is the code that loaded CF for it, which
// gen_fill_function_ptr jumps over when the flags are dead.
static uint8_t* gen_incdec_flags(bool dec,HostReg dst,HostReg a,const uint8_t* cf_start,const uint8_t* cf_end) {
	uint32_t var1,res,type;
	if (!gen_flags_field_offset(&lflags.var1,4,var1) || !gen_flags_field_offset(&lflags.res,4,res) ||
	    !gen_flags_field_offset(&lflags.type,8,type)) return nullptr;
	uint8_t* start=cache.pos;
	cache_addd( gen_flags_store(a, var1, 4) );              // str var1, a
	const uint32_t back=(uint32_t)(start-cf_start)/4, len=(uint32_t)(cf_end-cf_start)/4;
	if (back>=1024 || len>=64) return nullptr;
	cache_addd( MOVZ(temp2, (back << 6) | len, 0) );       // mov temp2, #where the CF code is
	cache_addd( dec ? SUB_IMM(dst, a, 1, 0) : ADD_IMM(dst, a, 1, 0) );
	cache_addd( gen_flags_store(dst, res, 4) );             // str res, dst
	cache_addd( MOVZ64(temp3, dec ? t_DECd : t_INCd, 0) );  // mov temp3, #type
	cache_addd( gen_flags_store(temp3, type, 8) );          // str type, temp3
	return start;
}

// x87 on host doubles, as 86Box does: ST(i) is fpu.regs[i].v, written with
// use80 cleared; no exceptions, stack faults or precision control. While a
// block runs, d8-d15, which calls keep, hold the x87 registers it loaded; see
// dyn_fpu_stack.h.
#define DRC_FPU_HOST_DOUBLES

enum FpuArith { FPU_ARITH_ADD, FPU_ARITH_MUL, FPU_ARITH_SUB, FPU_ARITH_SUBR, FPU_ARITH_DIV, FPU_ARITH_DIVR };
enum FpuMemType { FPU_MEM_F32, FPU_MEM_F64, FPU_MEM_I16, FPU_MEM_I32 };

static const HostReg fpu_base=temp1;    // &fpu while an x87 op is emitted
static const uint32_t fpu_d0=16, fpu_d1=17;
static const uint32_t fpu_stack_d=8;    // d8-d15

static uint32_t gen_fpu_offset(const void* field) {
	return (uint32_t)((const uint8_t*)field-(const uint8_t*)&fpu);
}

static void gen_fpu_base(void) {
	static_assert(sizeof(fpu.regs[0])==8 && sizeof(fpu.use80[0])==1 && sizeof(fpu.regvalid[0])==1,
	              "x87 register layout");
	gen_mov_qword_to_reg_imm(fpu_base,(uint64_t)&fpu);
}

// add dst, fpu_base, #offset of field
static void gen_fpu_field(HostReg dst,const void* field) {
	const uint32_t off=gen_fpu_offset(field);
	cache_addd( 0x91000000 + dst + (fpu_base << 5) + ((off & 0xfff) << 10) );          // add dst, fpu_base, #off
	if (off >> 12) cache_addd( 0x91400000 + dst + (dst << 5) + ((off >> 12) << 10) );  // add dst, dst, #off, lsl #12
}

// dst = TOP
static void gen_fpu_top(HostReg dst) {
	cache_addd( LDRH_IMM(dst, fpu_base, gen_fpu_offset(&fpu.sw.reg)) );
	cache_addd( UBFM(dst, dst, 11, 13) );                     // ubfx dst, dst, #11, #3
}

// dst = (top + slot) & 7
static void gen_fpu_index(HostReg dst,HostReg top,Bitu slot) {
	cache_addd( ADD_IMM(dst, top, slot, 0) );
	cache_addd( UBFM(dst, dst, 0, 2) );                       // and dst, dst, #7
}

// dst = the x87 exceptions raised and unmasked, zero if none
static void gen_fpu_unmasked_pending(HostReg dst) {
	gen_fpu_base();
	cache_addd( LDRH_IMM(dst, fpu_base, gen_fpu_offset(&fpu.sw.reg)) );
	cache_addd( LDRH_IMM(temp3, fpu_base, gen_fpu_offset(&fpu.cw.reg)) );
	cache_addd( BIC_REG_LSL_IMM(dst, dst, temp3, 0) );        // bic dst, dst, temp3
	cache_addd( UBFM(dst, dst, 0, 5) );                       // and dst, dst, #0x3f
}

// dst = nonzero unless the exception masks are all set, TOP is top and the
// rounding control rc
static void gen_fpu_state_differs(HostReg dst,Bitu top,Bitu rc) {
	const uint32_t cw=gen_fpu_offset(&fpu.cw.reg);
	if (gen_fpu_offset(&fpu.sw.reg)!=cw+2) IllegalOptionDynrec("gen_fpu_state_differs");
	gen_fpu_base();
	cache_addd( LDR_IMM(dst, fpu_base, cw) );	// the control word, the status word above it
	gen_mov_dword_to_reg_imm(temp3,FPUStatusWord::exceptionMask | fpu.cw.RC.mask | ((uint32_t)fpu.sw.top.mask << 16));
	cache_addd( AND_REG_LSL_IMM(dst, dst, temp3, 0) );
	gen_mov_dword_to_reg_imm(temp3,FPUStatusWord::exceptionMask | (uint32_t)(rc << 10) | (uint32_t)(top << 27));
	cache_addd( EOR_REG_LSL_IMM(dst, dst, temp3, 0) );
}

// d = fpu.regs[TOP+slot].v, TOP being mem_top unless that is -1
static void gen_fpu_load_slot(uint32_t d,Bitu slot,int mem_top) {
	gen_fpu_base();
	if (mem_top>=0) {
		const uint32_t off=gen_fpu_offset(&fpu.regs[(mem_top+slot)&7]);
		cache_addd( 0xfd400000 + d + (fpu_base << 5) + ((off/8) << 10) );   // ldr d, [fpu_base, #off]
		return;
	}
	gen_fpu_top(temp3);
	gen_fpu_index(temp3,temp3,slot);
	cache_addd( 0xfc607800 + d + (fpu_base << 5) + (temp3 << 16) );   // ldr d, [fpu_base, temp3, lsl #3]
}

// For each slot s of the stack at TOP: fpu.regs[TOP+s] = d-register reg[s],
// use80 clear and regvalid set if s is in written, regvalid clear if it is
// only in freed. Then TOP += top. TOP is mem_top unless that is -1.
static void gen_fpu_writeback(const uint8_t reg[8],uint8_t written,uint8_t freed,Bitu top,int mem_top) {
	gen_fpu_base();
	if (written) cache_addd( MOVZ(HOST_x9, 1, 0) );
	if (mem_top>=0) {
		for (Bitu s=0;s<8;s++) {
			if (!(((written|freed)>>s)&1)) continue;
			const Bitu i=(mem_top+s)&7;
			if ((written>>s)&1) {
				cache_addd( 0xfd000000 + reg[s] + (fpu_base << 5) + ((gen_fpu_offset(&fpu.regs[i])/8) << 10) );  // str d, [fpu_base, #off]
				cache_addd( STRB_IMM(HOST_zr, fpu_base, gen_fpu_offset(&fpu.use80[i])) );
			}
			cache_addd( STRB_IMM((written>>s)&1 ? HOST_x9 : HOST_zr, fpu_base, gen_fpu_offset(&fpu.regvalid[i])) );
		}
		if (top) {
			cache_addd( LDRH_IMM(temp3, fpu_base, gen_fpu_offset(&fpu.sw.reg)) );
			cache_addd( MOVZ(HOST_x13, (mem_top+top)&7, 0) );
			cache_addd( BFI(temp3, HOST_x13, 11, 3) );
			cache_addd( STRH_IMM(temp3, fpu_base, gen_fpu_offset(&fpu.sw.reg)) );
		}
		return;
	}
	gen_fpu_top(temp3);
	gen_fpu_field(temp2,&fpu.use80[0]);
	gen_fpu_field(HOST_x17,&fpu.regvalid[0]);
	for (Bitu s=0;s<8;s++) {
		if (!(((written|freed)>>s)&1)) continue;
		gen_fpu_index(HOST_x13,temp3,s);
		if ((written>>s)&1) {
			cache_addd( 0xfc207800 + reg[s] + (fpu_base << 5) + (HOST_x13 << 16) );  // str d, [fpu_base, x13, lsl #3]
			cache_addd( 0x38206800 + HOST_zr + (temp2 << 5) + (HOST_x13 << 16) );    // strb wzr, [use80, x13]
			cache_addd( 0x38206800 + HOST_x9 + (HOST_x17 << 5) + (HOST_x13 << 16) );  // strb w9, [regvalid, x13]
		} else {
			cache_addd( 0x38206800 + HOST_zr + (HOST_x17 << 5) + (HOST_x13 << 16) ); // strb wzr, [regvalid, x13]
		}
	}
	if (top) {
		gen_fpu_index(HOST_x13,temp3,top);
		cache_addd( LDRH_IMM(temp3, fpu_base, gen_fpu_offset(&fpu.sw.reg)) );
		cache_addd( BFI(temp3, HOST_x13, 11, 3) );
		cache_addd( STRH_IMM(temp3, fpu_base, gen_fpu_offset(&fpu.sw.reg)) );
	}
}

// Bytes gen_fpu_writeback emits at most.
static Bitu gen_fpu_writeback_size(uint8_t written,uint8_t freed,Bitu top) {
	if (!written && !freed && !top) return 0;
	Bitu n=4+2+4+1+(top ? 5 : 0);
	for (Bitu s=0;s<8;s++) n+=((written>>s)&1) ? 5 : ((freed>>s)&1) ? 3 : 0;
	return 4*n;
}

// dst = the status word with TOP + top in place of TOP, TOP being mem_top
// unless that is -1
static void gen_fpu_status(HostReg dst,Bitu top,int mem_top,bool after_compare=false) {
	if (after_compare) gen_mov_regs(dst,HOST_w16);
	else {
		gen_fpu_base();
		cache_addd( LDRH_IMM(dst, fpu_base, gen_fpu_offset(&fpu.sw.reg)) );
	}
	if (!top) return;
	if (mem_top>=0) cache_addd( MOVZ(temp3, (mem_top+top)&7, 0) );
	else {
		cache_addd( UBFM(temp3, dst, 11, 13) );
		gen_fpu_index(temp3,temp3,top);
	}
	cache_addd( BFI(dst, temp3, 11, 3) );
}

// a = a op b; SUBR and DIVR take b op a
static void gen_fpu_arith(FpuArith op,uint32_t a,uint32_t b) {
	uint32_t n=a, m=b, base;
	switch (op) {
		case FPU_ARITH_ADD: base=0x1e602800; break;
		case FPU_ARITH_MUL: base=0x1e600800; break;
		case FPU_ARITH_SUB: base=0x1e603800; break;
		case FPU_ARITH_SUBR: base=0x1e603800; n=b; m=a; break;
		case FPU_ARITH_DIV: base=0x1e601800; break;
		default: base=0x1e601800; n=b; m=a; break;
	}
	cache_addd( base + a + (n << 5) + (m << 16) );
}

static void gen_fpu_mov(uint32_t dst,uint32_t src) {
	if (dst!=src) cache_addd( 0x1e604000 + dst + (src << 5) );   // fmov dst, src
}

static void gen_fpu_neg(uint32_t d) {
	cache_addd( 0x1e614000 + d + (d << 5) );                     // fneg d, d
}

static void gen_fpu_abs(uint32_t d) {
	cache_addd( 0x1e60c000 + d + (d << 5) );                     // fabs d, d
}

// d = 1.0 or 0.0
static void gen_fpu_const(uint32_t d,bool one) {
	if (one) cache_addd( 0x1e6e1000 + d );                       // fmov d, #1.0
	else cache_addd( 0x9e6703e0 + d );                           // fmov d, xzr
}

// dst = the 64 bits of lo and hi, each zero-extended
static void gen_fpu_raw64(HostReg dst,HostReg lo,HostReg hi) {
	cache_addd( 0xaa000000 + dst + (lo << 5) + (hi << 16) + (32 << 10) );	// orr dst, lo, hi, lsl #32
}

// d = the raw memory operand in src. For F32, HOST_zr means the region
// loaded the single into s16 directly.
static void gen_fpu_from_raw(FpuMemType type,uint32_t d,HostReg src) {
	switch (type) {
		case FPU_MEM_F32:
			if (src!=HOST_zr) cache_addd( 0x1e270000 + fpu_d0 + (src << 5) ); // fmov s16, wsrc
			cache_addd( 0x1e22c000 + d + (fpu_d0 << 5) );    // fcvt d, s16
			break;
		case FPU_MEM_F64:
			cache_addd( 0x9e670000 + d + (src << 5) );       // fmov d, xsrc
			break;
		case FPU_MEM_I16:
			cache_addd( SBFM(temp3, src, 0, 15) );            // sxth temp3, wsrc
			cache_addd( 0x1e620000 + d + (temp3 << 5) );     // scvtf d, temp3
			break;
		default:
			cache_addd( 0x1e620000 + d + (src << 5) );       // scvtf d, wsrc
			break;
	}
}

// FCOM: C3, C2 and C0 of a compared with b, C1 clear.
static void gen_fpu_compare(uint32_t a,uint32_t b) {
	gen_fpu_base();
	cache_addd( 0x1e602000 + (b << 16) + (a << 5) );                  // fcmp a, b
	cache_addd( 0x1a9f07e0 + ((6 ^ 1) << 12) + temp2 );               // cset temp2, vs (unordered)
	cache_addd( 0x1a9f07e0 + ((0 ^ 1) << 12) + HOST_x17 );            // cset w17, eq
	cache_addd( 0x1a9f07e0 + ((11 ^ 1) << 12) + temp3 );              // cset temp3, lt (less or unordered)
	cache_addd( ORR_REG_LSL_IMM(HOST_x17, HOST_x17, temp2, 0) );     // C3 = equal or unordered
	cache_addd( LDRH_IMM(HOST_w16, fpu_base, gen_fpu_offset(&fpu.sw.reg)) );
	cache_addd( BFI(HOST_w16, temp3, 8, 2) );                          // C0 and a zero C1
	cache_addd( BFI(HOST_w16, temp2, 10, 1) );
	cache_addd( BFI(HOST_w16, HOST_x17, 14, 1) );
	cache_addd( STRH_IMM(HOST_w16, fpu_base, gen_fpu_offset(&fpu.sw.reg)) );
}

// d0 = d rounded to an integer as the control word's RC says
static void gen_fpu_round(uint32_t d) {
	gen_fpu_base();
	cache_addd( LDRH_IMM(temp3, fpu_base, gen_fpu_offset(&fpu.cw.reg)) );
	cache_addd( UBFM(temp3, temp3, 10, 11) );                         // ubfx temp3, temp3, #10, #2
	const auto frint=[d](uint32_t base) { return base + fpu_d0 + (d << 5); };
	// RC 0 falls through to nearest; 1-3 branch to down, up and chop
	cache_addd( CMP_IMM(temp3, 1, 0) );
	cache_addd( 0x54000000 + (7 << 5) );                              // b.eq down
	cache_addd( CMP_IMM(temp3, 2, 0) );
	cache_addd( 0x54000000 + (7 << 5) );                              // b.eq up
	cache_addd( CMP_IMM(temp3, 3, 0) );
	cache_addd( 0x54000000 + (7 << 5) );                              // b.eq chop
	cache_addd( frint(0x1e644000) );                                  // frintn d0, d
	cache_addd( 0x14000000 + 6 );                                     // b done
	cache_addd( frint(0x1e654000) );                                  // down: frintm d0, d
	cache_addd( 0x14000000 + 4 );                                     // b done
	cache_addd( frint(0x1e64c000) );                                  // up: frintp d0, d
	cache_addd( 0x14000000 + 2 );                                     // b done
	cache_addd( frint(0x1e65c000) );                                  // chop: frintz d0, d
}

// dst = d rounded to a dword (or word) as rounding control rc says, or the
// control word's RC when rc is -1; NaN and values out of range give the
// integer indefinite, as the x87 stores.
static void gen_fpu_to_int(HostReg dst,uint32_t d,bool dword,int rc) {
	// fcvtns, fcvtms, fcvtps and fcvtzs xdst, d: the four RCs
	static const uint32_t fcvt[4]={0x9e600000,0x9e700000,0x9e680000,0x9e780000};
	if (rc<0) {
		gen_fpu_round(d);
		d=fpu_d0;
		rc=FPUControlWord::Chop;
	}
	cache_addd( fcvt[rc] + dst + (d << 5) );
	cache_addd( 0x93400000 + temp3 + (dst << 5) + ((dword ? 31 : 15) << 10) ); // sxtw/sxth xtemp3, xdst
	cache_addd( 0xeb00001f + (dst << 5) + (temp3 << 16) );            // cmp xdst, xtemp3
	cache_addd( 0x1e600400 + (d << 16) + (d << 5) );                  // fccmp d, d, #0, eq: unordered is ne
	cache_addd( MOVZ(temp3, 0x8000, dword) );
	cache_addd( 0x1a800000 + dst + (dst << 5) + (temp3 << 16) );      // csel dst, dst, temp3, eq
}

// dst = d as a float (F32), or the low or high dword of it as a double (F64)
static void gen_fpu_to_raw(FpuMemType type,HostReg dst,uint32_t d,bool high=false) {
	if (type==FPU_MEM_F32) {
		cache_addd( 0x1e624000 + fpu_d0 + (d << 5) );        // fcvt s0, d
		if (dst!=HOST_zr) cache_addd( 0x1e260000 + dst + (fpu_d0 << 5) ); // fmov dst, s16
		return;
	}
	cache_addd( 0x9e660000 + dst + (d << 5) );               // fmov xdst, d
	if (high) cache_addd( UBFM64(dst, dst, 32, 63) );        // lsr xdst, xdst, #32
}

#ifdef DRC_FLAGS_INVALIDATION

// called when a call to a function can be replaced by a
// call to a simpler function
static void gen_fill_function_ptr(uint8_t * pos,void* fct_ptr,Bitu flags_type) {
	if (!fct_ptr) {
		// a call whose only work is the flags: drop it (gen_call_function_raw
		// without sync: four moves and the blr)
		for (int k=0;k<5;k++) *(uint32_t*)(pos+4*k)=NOP;
		return;
	}
	if ((*(uint32_t*)(pos+16) & 0xffe0001f)==MOVZ64(temp3, 0, 0)) {
		// gen_flags_op: keep the op, drop the flags
		if (flags_type==t_INCd || flags_type==t_DECd) {
			const uint32_t where=(*(uint32_t*)(pos+4) >> 5) & 0xffff;
			const uint32_t back=where >> 6, len=where & 63;
			if (len) *(uint32_t*)(pos-back*4)=0x14000000 + len;  // b over the CF code
		}
		// last thing emitted and no branch targets its end (shifts have one):
		// keep the op alone instead of padding it with five nops
		if (pos+24==cache.pos && flags_type!=t_UNKNOWN && !(flags_type>=t_SHLb && flags_type<=t_DSHRd)) {
			*(uint32_t*)pos=*(uint32_t*)(pos+8);
			cache.pos=pos+4;
			return;
		}
		*(uint32_t*)pos=NOP;
		*(uint32_t*)(pos+4)=NOP;
		*(uint32_t*)(pos+12)=NOP;
		*(uint32_t*)(pos+16)=NOP;
		*(uint32_t*)(pos+20)=NOP;
		return;
	}
#ifdef DRC_FLAGS_INVALIDATION_DCODE
	// try to avoid function calls but rather directly fill in code
	switch (flags_type) {
		case t_ADDb:
		case t_ADDw:
		case t_ADDd:
			*(uint32_t*)pos=NOP;					// nop
			*(uint32_t*)(pos+4)=NOP;				// nop
			*(uint32_t*)(pos+8)=ADD_REG_LSL_IMM(FC_RETOP, HOST_w0, HOST_w1, 0);	// add FC_RETOP, w0, w1
			*(uint32_t*)(pos+12)=NOP;				// nop
			*(uint32_t*)(pos+16)=NOP;				// nop
			break;
		case t_ORb:
		case t_ORw:
		case t_ORd:
			*(uint32_t*)pos=NOP;					// nop
			*(uint32_t*)(pos+4)=NOP;				// nop
			*(uint32_t*)(pos+8)=ORR_REG_LSL_IMM(FC_RETOP, HOST_w0, HOST_w1, 0);	// orr FC_RETOP, w0, w1
			*(uint32_t*)(pos+12)=NOP;				// nop
			*(uint32_t*)(pos+16)=NOP;				// nop
			break;
		case t_ANDb:
		case t_ANDw:
		case t_ANDd:
			*(uint32_t*)pos=NOP;					// nop
			*(uint32_t*)(pos+4)=NOP;				// nop
			*(uint32_t*)(pos+8)=AND_REG_LSL_IMM(FC_RETOP, HOST_w0, HOST_w1, 0);	// and FC_RETOP, w0, w1
			*(uint32_t*)(pos+12)=NOP;				// nop
			*(uint32_t*)(pos+16)=NOP;				// nop
			break;
		case t_SUBb:
		case t_SUBw:
		case t_SUBd:
			*(uint32_t*)pos=NOP;					// nop
			*(uint32_t*)(pos+4)=NOP;				// nop
			*(uint32_t*)(pos+8)=SUB_REG_LSL_IMM(FC_RETOP, HOST_w0, HOST_w1, 0);	// sub FC_RETOP, w0, w1
			*(uint32_t*)(pos+12)=NOP;				// nop
			*(uint32_t*)(pos+16)=NOP;				// nop
			break;
		case t_XORb:
		case t_XORw:
		case t_XORd:
			*(uint32_t*)pos=NOP;					// nop
			*(uint32_t*)(pos+4)=NOP;				// nop
			*(uint32_t*)(pos+8)=EOR_REG_LSL_IMM(FC_RETOP, HOST_w0, HOST_w1, 0);	// eor FC_RETOP, w0, w1
			*(uint32_t*)(pos+12)=NOP;				// nop
			*(uint32_t*)(pos+16)=NOP;				// nop
			break;
		case t_CMPb:
		case t_CMPw:
		case t_CMPd:
		case t_TESTb:
		case t_TESTw:
		case t_TESTd:
			*(uint32_t*)pos=NOP;					// nop
			*(uint32_t*)(pos+4)=NOP;				// nop
			*(uint32_t*)(pos+8)=NOP;				// nop
			*(uint32_t*)(pos+12)=NOP;				// nop
			*(uint32_t*)(pos+16)=NOP;				// nop
			break;
		case t_INCb:
		case t_INCw:
		case t_INCd:
			*(uint32_t*)pos=NOP;					// nop
			*(uint32_t*)(pos+4)=NOP;				// nop
			*(uint32_t*)(pos+8)=ADD_IMM(FC_RETOP, HOST_w0, 1, 0);	// add FC_RETOP, w0, #1
			*(uint32_t*)(pos+12)=NOP;				// nop
			*(uint32_t*)(pos+16)=NOP;				// nop
			break;
		case t_DECb:
		case t_DECw:
		case t_DECd:
			*(uint32_t*)pos=NOP;					// nop
			*(uint32_t*)(pos+4)=NOP;				// nop
			*(uint32_t*)(pos+8)=SUB_IMM(FC_RETOP, HOST_w0, 1, 0);	// sub FC_RETOP, w0, #1
			*(uint32_t*)(pos+12)=NOP;				// nop
			*(uint32_t*)(pos+16)=NOP;				// nop
			break;
		case t_SHLb:
		case t_SHLw:
		case t_SHLd:
			*(uint32_t*)pos=NOP;					// nop
			*(uint32_t*)(pos+4)=NOP;				// nop
			*(uint32_t*)(pos+8)=LSLV(FC_RETOP, HOST_w0, HOST_w1);	// lslv FC_RETOP, w0, w1
			*(uint32_t*)(pos+12)=NOP;				// nop
			*(uint32_t*)(pos+16)=NOP;				// nop
			break;
		case t_SHRb:
			*(uint32_t*)pos=NOP;					// nop
			*(uint32_t*)(pos+4)=UXTB(FC_RETOP, HOST_w0);				// uxtb FC_RETOP, w0
			*(uint32_t*)(pos+8)=NOP;				// nop
			*(uint32_t*)(pos+12)=LSRV(FC_RETOP, FC_RETOP, HOST_w1);	// lsrv FC_RETOP, FC_RETOP, w1
			*(uint32_t*)(pos+16)=NOP;				// nop
			break;
		case t_SHRw:
			*(uint32_t*)pos=NOP;					// nop
			*(uint32_t*)(pos+4)=UXTH(FC_RETOP, HOST_w0);				// uxth FC_RETOP, w0
			*(uint32_t*)(pos+8)=NOP;				// nop
			*(uint32_t*)(pos+12)=LSRV(FC_RETOP, FC_RETOP, HOST_w1);	// lsrv FC_RETOP, FC_RETOP, w1
			*(uint32_t*)(pos+16)=NOP;				// nop
			break;
		case t_SHRd:
			*(uint32_t*)pos=NOP;					// nop
			*(uint32_t*)(pos+4)=NOP;				// nop
			*(uint32_t*)(pos+8)=LSRV(FC_RETOP, HOST_w0, HOST_w1);	// lsrv FC_RETOP, w0, w1
			*(uint32_t*)(pos+12)=NOP;				// nop
			*(uint32_t*)(pos+16)=NOP;				// nop
			break;
		case t_SARb:
			*(uint32_t*)pos=NOP;					// nop
			*(uint32_t*)(pos+4)=SXTB(FC_RETOP, HOST_w0);				// sxtb FC_RETOP, w0
			*(uint32_t*)(pos+8)=NOP;				// nop
			*(uint32_t*)(pos+12)=ASRV(FC_RETOP, FC_RETOP, HOST_w1);	// asrv FC_RETOP, FC_RETOP, w1
			*(uint32_t*)(pos+16)=NOP;				// nop
			break;
		case t_SARw:
			*(uint32_t*)pos=NOP;					// nop
			*(uint32_t*)(pos+4)=SXTH(FC_RETOP, HOST_w0);				// sxth FC_RETOP, w0
			*(uint32_t*)(pos+8)=NOP;				// nop
			*(uint32_t*)(pos+12)=ASRV(FC_RETOP, FC_RETOP, HOST_w1);	// asrv FC_RETOP, FC_RETOP, w1
			*(uint32_t*)(pos+16)=NOP;				// nop
			break;
		case t_SARd:
			*(uint32_t*)pos=NOP;					// nop
			*(uint32_t*)(pos+4)=NOP;				// nop
			*(uint32_t*)(pos+8)=ASRV(FC_RETOP, HOST_w0, HOST_w1);	// asrv FC_RETOP, w0, w1
			*(uint32_t*)(pos+12)=NOP;				// nop
			*(uint32_t*)(pos+16)=NOP;				// nop
			break;
		case t_RORb:
			*(uint32_t*)pos=NOP;					// nop
			*(uint32_t*)(pos+4)=BFI(HOST_w0, HOST_w0, 8, 8);			// bfi w0, w0, 8, 8
			*(uint32_t*)(pos+8)=BFI(HOST_w0, HOST_w0, 16, 16);		// bfi w0, w0, 16, 16
			*(uint32_t*)(pos+12)=RORV(FC_RETOP, HOST_w0, HOST_w1);	// rorv FC_RETOP, w0, w1
			*(uint32_t*)(pos+16)=NOP;				// nop
			break;
		case t_RORw:
			*(uint32_t*)pos=NOP;					// nop
			*(uint32_t*)(pos+4)=BFI(HOST_w0, HOST_w0, 16, 16);		// bfi w0, w0, 16, 16
			*(uint32_t*)(pos+8)=NOP;				// nop
			*(uint32_t*)(pos+12)=RORV(FC_RETOP, HOST_w0, HOST_w1);	// rorv FC_RETOP, w0, w1
			*(uint32_t*)(pos+16)=NOP;				// nop
			break;
		case t_RORd:
			*(uint32_t*)pos=NOP;					// nop
			*(uint32_t*)(pos+4)=NOP;				// nop
			*(uint32_t*)(pos+8)=RORV(FC_RETOP, HOST_w0, HOST_w1);	// rorv FC_RETOP, w0, w1
			*(uint32_t*)(pos+12)=NOP;				// nop
			*(uint32_t*)(pos+16)=NOP;				// nop
			break;
		case t_ROLb:
			*(uint32_t*)pos=MOVZ(HOST_w2, 32, 0);									// movz w2, #32
			*(uint32_t*)(pos+4)=BFI(HOST_w0, HOST_w0, 8, 8);						// bfi w0, w0, 8, 8
			*(uint32_t*)(pos+8)=SUB_REG_LSL_IMM(HOST_w2, HOST_w2, HOST_w1, 0);	// sub w2, w2, w1
			*(uint32_t*)(pos+12)=BFI(HOST_w0, HOST_w0, 16, 16);					// bfi w0, w0, 16, 16
			*(uint32_t*)(pos+16)=RORV(FC_RETOP, HOST_w0, HOST_w2);				// rorv FC_RETOP, w0, w2
			break;
		case t_ROLw:
			*(uint32_t*)pos=MOVZ(HOST_w2, 32, 0);									// movz w2, #32
			*(uint32_t*)(pos+4)=BFI(HOST_w0, HOST_w0, 16, 16);					// bfi w0, w0, 16, 16
			*(uint32_t*)(pos+8)=SUB_REG_LSL_IMM(HOST_w2, HOST_w2, HOST_w1, 0);	// sub w2, w2, w1
			*(uint32_t*)(pos+12)=NOP;				// nop
			*(uint32_t*)(pos+16)=RORV(FC_RETOP, HOST_w0, HOST_w2);				// rorv FC_RETOP, w0, w2
			break;
		case t_ROLd:
			*(uint32_t*)pos=NOP;					// nop
			*(uint32_t*)(pos+4)=MOVZ(HOST_w2, 32, 0);								// movz w2, #32
			*(uint32_t*)(pos+8)=SUB_REG_LSL_IMM(HOST_w2, HOST_w2, HOST_w1, 0);	// sub w2, w2, w1
			*(uint32_t*)(pos+12)=RORV(FC_RETOP, HOST_w0, HOST_w2);				// rorv FC_RETOP, w0, w2
			*(uint32_t*)(pos+16)=NOP;				// nop
			break;
		case t_NEGb:
		case t_NEGw:
		case t_NEGd:
			*(uint32_t*)pos=NOP;					// nop
			*(uint32_t*)(pos+4)=NOP;				// nop
			*(uint32_t*)(pos+8)=SUB_REG_LSL_IMM(FC_RETOP, HOST_wzr, HOST_w0, 0);	// sub FC_RETOP, wzr, w0
			*(uint32_t*)(pos+12)=NOP;				// nop
			*(uint32_t*)(pos+16)=NOP;				// nop
			break;
		case t_DSHLd:
			*(uint32_t*)pos=MOVZ64(HOST_x3, 0x1f, 0);								// movz x3, #0x1f
			*(uint32_t*)(pos+4)=BFI64(HOST_x1, HOST_x0, 32, 32);					// bfi x1, x0, 32, 32
			*(uint32_t*)(pos+8)=AND64_REG_LSL_IMM(HOST_x2, HOST_x2, HOST_x3, 0);	// and x2, x2, x3
			*(uint32_t*)(pos+12)=LSLV64(FC_RETOP, HOST_x1, HOST_x2);				// lslv FC_RETOP, x1, x2
			*(uint32_t*)(pos+16)=LSR64_IMM(FC_RETOP, FC_RETOP, 32);				// lsr FC_RETOP, FC_RETOP, #32
			break;
		case t_DSHRd:
			*(uint32_t*)pos=MOVZ64(HOST_x3, 0x1f, 0);								// movz x3, #0x1f
			*(uint32_t*)(pos+4)=BFI64(HOST_x0, HOST_x1, 32, 32);					// bfi x0, x1, 32, 32
			*(uint32_t*)(pos+8)=AND64_REG_LSL_IMM(HOST_x2, HOST_x2, HOST_x3, 0);	// and x2, x2, x3
			*(uint32_t*)(pos+12)=NOP;												// nop
			*(uint32_t*)(pos+16)=LSRV64(FC_RETOP, HOST_x0, HOST_x2);				// lsrv FC_RETOP, x0, x2
			break;
		default:
			*(uint32_t*)pos=MOVZ64(temp1, ((uint64_t)fct_ptr) & 0xffff, 0);                 // movz temp1, #(fct_ptr & 0xffff)
			*(uint32_t*)(pos+4)=MOVK64(temp1, (((uint64_t)fct_ptr) >> 16) & 0xffff, 16);    // movk temp1, #((fct_ptr >> 16) & 0xffff), lsl #16
			*(uint32_t*)(pos+8)=MOVK64(temp1, (((uint64_t)fct_ptr) >> 32) & 0xffff, 32);    // movk temp1, #((fct_ptr >> 32) & 0xffff), lsl #32
			*(uint32_t*)(pos+12)=MOVK64(temp1, (((uint64_t)fct_ptr) >> 48) & 0xffff, 48);   // movk temp1, #((fct_ptr >> 48) & 0xffff), lsl #48
			break;

	}
#else
	*(uint32_t*)pos=MOVZ64(temp1, ((uint64_t)fct_ptr) & 0xffff, 0);                 // movz temp1, #(fct_ptr & 0xffff)
	*(uint32_t*)(pos+4)=MOVK64(temp1, (((uint64_t)fct_ptr) >> 16) & 0xffff, 16);    // movk temp1, #((fct_ptr >> 16) & 0xffff), lsl #16
	*(uint32_t*)(pos+8)=MOVK64(temp1, (((uint64_t)fct_ptr) >> 32) & 0xffff, 32);    // movk temp1, #((fct_ptr >> 32) & 0xffff), lsl #32
	*(uint32_t*)(pos+12)=MOVK64(temp1, (((uint64_t)fct_ptr) >> 48) & 0xffff, 48);   // movk temp1, #((fct_ptr >> 48) & 0xffff), lsl #48
#endif
}
#endif

static void cache_block_closing(uint8_t* block_start,Bitu block_size) {
#ifdef _MSC_VER
    //flush cache - Win32 API for MSVC
    FlushInstructionCache(GetCurrentProcess(), block_start, block_size);
#else
	//flush cache - GCC/LLVM builtin
	__builtin___clear_cache((char *)block_start, (char *)(block_start+block_size));
#endif
}

static void cache_block_before_close(void) { }

#ifdef DRC_USE_SEGS_ADDR

// mov 16bit value from Segs[index] into dest_reg using FC_SEGS_ADDR (index modulo 2 must be zero)
// 16bit moves may destroy the upper 16bit of the destination register
static void gen_mov_seg16_to_reg(HostReg dest_reg,Bitu index) {
	gen_mov_word_to_reg(dest_reg, (uint8_t*)&Segs + index, false);
}

// mov 32bit value from Segs[index] into dest_reg using FC_SEGS_ADDR (index modulo 4 must be zero)
static void gen_mov_seg32_to_reg(HostReg dest_reg,Bitu index) {
	gen_mov_word_to_reg(dest_reg, (uint8_t*)&Segs + index, true);
}

// add a 32bit value from Segs[index] to a full register using FC_SEGS_ADDR (index modulo 4 must be zero)
static void gen_add_seg32_to_reg(HostReg reg,Bitu index) {
	gen_mov_word_to_reg(temp2, (uint8_t*)&Segs + index, true);
	cache_addd( ADD_REG_LSL_IMM(reg, reg, temp2, 0) );      // add reg, reg, temp2
}

#endif

#ifdef DRC_USE_REGS_ADDR

// mov 16bit value from cpu_regs[index] into dest_reg using FC_REGS_ADDR (index modulo 2 must be zero)
// 16bit moves may destroy the upper 16bit of the destination register
static void gen_mov_regval16_to_reg(HostReg dest_reg,Bitu index) {
	if (gen_pinned_read(dest_reg, index, 2)) return;
	cache_addd( LDRH_IMM(dest_reg, FC_REGS_ADDR, index) );      // ldrh dest_reg, [FC_REGS_ADDR, #index]
}

// mov 32bit value from cpu_regs[index] into dest_reg using FC_REGS_ADDR (index modulo 4 must be zero)
static void gen_mov_regval32_to_reg(HostReg dest_reg,Bitu index) {
	if (gen_pinned_read(dest_reg, index, 4)) return;
	cache_addd( LDR_IMM(dest_reg, FC_REGS_ADDR, index) );      // ldr dest_reg, [FC_REGS_ADDR, #index]
}

// move a 32bit (dword==true) or 16bit (dword==false) value from cpu_regs[index] into dest_reg using FC_REGS_ADDR (if dword==true index modulo 4 must be zero) (if dword==false index modulo 2 must be zero)
// 16bit moves may destroy the upper 16bit of the destination register
static void gen_mov_regword_to_reg(HostReg dest_reg,Bitu index,bool dword) {
	if (dword) gen_mov_regval32_to_reg(dest_reg, index);
	else gen_mov_regval16_to_reg(dest_reg, index);
}

// move an 8bit value from cpu_regs[index]  into dest_reg using FC_REGS_ADDR
// the upper 24bit of the destination register can be destroyed
// this function does not use FC_OP1/FC_OP2 as dest_reg as these
// registers might not be directly byte-accessible on some architectures
static void gen_mov_regbyte_to_reg_low(HostReg dest_reg,Bitu index) {
	if (gen_pinned_read(dest_reg, index, 1)) return;
	cache_addd( LDRB_IMM(dest_reg, FC_REGS_ADDR, index) );      // ldrb dest_reg, [FC_REGS_ADDR, #index]
}

// move an 8bit value from cpu_regs[index]  into dest_reg using FC_REGS_ADDR
// the upper 24bit of the destination register can be destroyed
// this function can use FC_OP1/FC_OP2 as dest_reg which are
// not directly byte-accessible on some architectures
static void gen_mov_regbyte_to_reg_low_canuseword(HostReg dest_reg,Bitu index) {
	gen_mov_regbyte_to_reg_low(dest_reg, index);
}


// add a 32bit value from cpu_regs[index] to a full register using FC_REGS_ADDR (index modulo 4 must be zero)
static void gen_add_regval32_to_reg(HostReg reg,Bitu index) {
	const HostReg pinned = gen_pinned_reg(index);
	if (pinned != HOST_zr) {
		cache_addd( ADD_REG_LSL_IMM(reg, reg, pinned, 0) );     // add reg, reg, pinned
		return;
	}
	cache_addd( LDR_IMM(temp2, FC_REGS_ADDR, index) );      // ldr temp2, [FC_REGS_ADDR, #index]
	cache_addd( ADD_REG_LSL_IMM(reg, reg, temp2, 0) );      // add reg, reg, temp2
}


// move 16bit of register into cpu_regs[index] using FC_REGS_ADDR (index modulo 2 must be zero)
static void gen_mov_regval16_from_reg(HostReg src_reg,Bitu index) {
	if (gen_pinned_write(src_reg, index, 2)) return;
	cache_addd( STRH_IMM(src_reg, FC_REGS_ADDR, index) );      // strh src_reg, [FC_REGS_ADDR, #index]
}

// move 32bit of register into cpu_regs[index] using FC_REGS_ADDR (index modulo 4 must be zero)
static void gen_mov_regval32_from_reg(HostReg src_reg,Bitu index) {
	if (gen_pinned_write(src_reg, index, 4)) return;
	cache_addd( STR_IMM(src_reg, FC_REGS_ADDR, index) );      // str src_reg, [FC_REGS_ADDR, #index]
}

// move 32bit (dword==true) or 16bit (dword==false) of a register into cpu_regs[index] using FC_REGS_ADDR (if dword==true index modulo 4 must be zero) (if dword==false index modulo 2 must be zero)
static void gen_mov_regword_from_reg(HostReg src_reg,Bitu index,bool dword) {
	if (dword) gen_mov_regval32_from_reg(src_reg, index);
	else gen_mov_regval16_from_reg(src_reg, index);
}

// move the lowest 8bit of a register into cpu_regs[index] using FC_REGS_ADDR
static void gen_mov_regbyte_from_reg_low(HostReg src_reg,Bitu index) {
	if (gen_pinned_write(src_reg, index, 1)) return;
	cache_addd( STRB_IMM(src_reg, FC_REGS_ADDR, index) );      // strb src_reg, [FC_REGS_ADDR, #index]
}

#endif
