#ifndef _X86_FPU_ARCH_H_
#define _X86_FPU_ARCH_H_

#include <stddef.h>

#define FXSAVE			"fxsave"
#define FXRSTOR			"fxrstor"

/*
 * x87/MMX/SSE registers state, FXSAVE format (512 bytes, must be 16 bytes aligned).
 */
struct fxsave_struct {
	uint16_t			cwd;			/* control word */
	uint16_t			swd;			/* status word */
	uint16_t			twd;			/* tag word */
	uint16_t			fop;			/* last instruction opcode */
	uint32_t			fip;			/* last instruction pointer */
	uint32_t			fcs;			/* last instruction code segment */
	uint32_t			foo;			/* last operand offset */
	uint32_t			fos;			/* last operand segment */
	uint32_t			mxcsr;			/* SSE control/status */
	uint32_t			mxcsr_mask;
	uint32_t			st_space[32];		/* 8 x87 registers (16 bytes each) */
	uint32_t			xmm_space[32];		/* 8 SSE registers (16 bytes each) */
	uint32_t			padding[56];
} __attribute__((packed));

#endif
