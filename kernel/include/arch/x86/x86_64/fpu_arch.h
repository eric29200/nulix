#ifndef _X86_FPU_ARCH_H_
#define _X86_FPU_ARCH_H_

#include <stddef.h>

/* save/restore 64 bits instruction and operand pointers */
#define FXSAVE			"fxsave64"
#define FXRSTOR			"fxrstor64"

/*
 * x87/MMX/SSE registers state, FXSAVE format (512 bytes, must be 16 bytes aligned).
 */
struct fxsave_struct {
	uint16_t			cwd;			/* control word */
	uint16_t			swd;			/* status word */
	uint16_t			twd;			/* tag word */
	uint16_t			fop;			/* last instruction opcode */
	uint64_t			fip;			/* last instruction pointer */
	uint64_t			foo;			/* last operand offset */
	uint32_t			mxcsr;			/* SSE control/status */
	uint32_t			mxcsr_mask;
	uint32_t			st_space[32];		/* 8 x87 registers (16 bytes each) */
	uint32_t			xmm_space[64];		/* 16 SSE registers (16 bytes each) */
	uint32_t			padding[24];
} __attribute__((packed));

#endif
