/*
 * Instruction encodings of the Xnix extension.
 *
 * The same numbers appear in patches/binutils-2.46-xnix.patch, which
 * teaches the assembler and the disassembler the mnemonics.
 */
#ifndef XNIX_ENCODING_H
#define XNIX_ENCODING_H

/* xcall idx: call import idx of the running store path, return to pc + 4. */
#define XNIX_MATCH_XCALL 0x0000000bu
#define XNIX_MASK_XCALL 0x00000fffu

/* xtail idx: call import idx of the running store path, return to ra. */
#define XNIX_MATCH_XTAIL 0x0000008bu
#define XNIX_MASK_XTAIL 0x00000fffu

/* The import index of xcall and xtail is the upper 20 bits. */
#define XNIX_IMPORT_SHIFT 12

/* xret: return from the store path that xcall or xtail entered. */
#define XNIX_MATCH_XRET 0x0000002bu
#define XNIX_MASK_XRET 0xffffffffu

/* xlend rs1, rs2: lend rs2 bytes at rs1 to the next callee, read-only. */
#define XNIX_MATCH_XLEND 0x0000102bu
#define XNIX_MASK_XLEND 0xfe007fffu

/* xlendw rs1, rs2: lend rs2 bytes at rs1 to the next callee, writable. */
#define XNIX_MATCH_XLENDW 0x0200102bu
#define XNIX_MASK_XLENDW 0xfe007fffu

/* xcheck rs1, rs2: fault unless rs2 bytes at rs1 were lent for the current call. */
#define XNIX_MATCH_XCHECK 0x0000202bu
#define XNIX_MASK_XCHECK 0xfe007fffu

/* xcheckw rs1, rs2: fault unless rs2 bytes at rs1 were lent writable for the current call. */
#define XNIX_MATCH_XCHECKW 0x0200202bu
#define XNIX_MASK_XCHECKW 0xfe007fffu

/* Register fields of the R-type xlend, xlendw, xcheck and xcheckw. */
#define XNIX_RS1_SHIFT 15
#define XNIX_RS2_SHIFT 20
#define XNIX_REG_MASK 0x1fu

/*
 * xentry and xshare: the two instructions an xcall may land on. The
 * encodings are the HINTs `slti x0, x0, 0x649` and `slti x0, x0, 0x64a`,
 * so a core without Xnix runs an export as a no-op and never traps on
 * one.
 *
 * An xcall that lands on xentry enters the callee: the callee's code
 * runs with the callee's memory. An xcall that lands on xshare does
 * not: the callee's code runs with the caller's memory, and cannot
 * touch the callee's own data.
 */
#define XNIX_MATCH_XENTRY 0x64902013u
#define XNIX_MATCH_XSHARE 0x64a02013u

#endif
