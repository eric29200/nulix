#include <x86/fpu.h>
#include <x86/cpu.h>
#include <string.h>
#include <stdio.h>

#define CR0_MP			0x00000002		/* monitor coprocessor */
#define CR0_EM			0x00000004		/* x87 emulation (must be off) */
#define CR0_TS			0x00000008		/* task switched (lazy FPU, unused) */
#define CR0_NE			0x00000020		/* native x87 error reporting (exception 16) */
#define CR4_OSFXSR		0x00000200		/* OS supports FXSAVE/FXRSTOR (enables SSE) */
#define CR4_OSXMMEXCPT		0x00000400		/* OS handles SIMD exceptions (exception 19) */

#define MXCSR_DEFAULT		0x1F80			/* all SSE exceptions masked */

/* save/restore 64 bits instruction and operand pointers on x86_64 */
#ifdef __x86_64__
#define FXSAVE			"fxsave64"
#define FXRSTOR			"fxrstor64"
#else
#define FXSAVE			"fxsave"
#define FXRSTOR			"fxrstor"
#endif

/* FXSAVE/FXRSTOR supported ? */
static int has_fxsr = 0;

/* clean FPU state (given to new programs) */
static union fpu_state init_fpu_state;

/*
 * Save current FPU registers.
 */
void fpu_save(union fpu_state *state)
{
	if (has_fxsr)
		__asm__ __volatile__(FXSAVE " %0" : "=m" (state->fxsave));
	else
		__asm__ __volatile__("fnsave %0; fwait; frstor %0" : "+m" (state->fsave));
}

/*
 * Load FPU registers.
 */
void fpu_restore(union fpu_state *state)
{
	if (has_fxsr)
		__asm__ __volatile__(FXRSTOR " %0" :: "m" (state->fxsave));
	else
		__asm__ __volatile__("frstor %0" :: "m" (state->fsave));
}

/*
 * Restore FPU registers given by user space (signal return).
 */
void fpu_restore_user(union fpu_state *state)
{
	uint32_t mxcsr_mask;

	if (has_fxsr) {
		mxcsr_mask = init_fpu_state.fxsave.mxcsr_mask ? init_fpu_state.fxsave.mxcsr_mask : 0xFFBF;
		state->fxsave.mxcsr &= mxcsr_mask;
	}

	fpu_restore(state);
}

/*
 * Get a clean FPU state.
 */
void fpu_init_state(union fpu_state *state)
{
	memcpy(state, &init_fpu_state, sizeof(union fpu_state));
}

/*
 * Reset current FPU registers.
 */
void fpu_reset()
{
	fpu_restore(&init_fpu_state);
}

/*
 * Init FPU.
 */
void init_fpu()
{
	uint32_t mxcsr = MXCSR_DEFAULT;
	unsigned long cr0, cr4;

	/* native FPU, no emulation, no lazy switch */
	__asm__ __volatile__("mov %%cr0, %0" : "=r" (cr0));
	cr0 &= ~(CR0_EM | CR0_TS);
	cr0 |= CR0_MP | CR0_NE;
	__asm__ __volatile__("mov %0, %%cr0" :: "r" (cr0));

	/* enable FXSAVE/FXRSTOR and SSE */
	has_fxsr = cpu_has_feature(X86_FEATURE_FXSR);
	if (has_fxsr) {
		__asm__ __volatile__("mov %%cr4, %0" : "=r" (cr4));
		cr4 |= CR4_OSFXSR;
		if (cpu_has_feature(X86_FEATURE_SSE))
			cr4 |= CR4_OSXMMEXCPT;
		__asm__ __volatile__("mov %0, %%cr4" :: "r" (cr4));
	}

	/* reset FPU */
	__asm__ __volatile__("fninit");
	if (cpu_has_feature(X86_FEATURE_SSE))
		__asm__ __volatile__("ldmxcsr %0" :: "m" (mxcsr));

	/* save clean state */
	memset(&init_fpu_state, 0, sizeof(union fpu_state));
	fpu_save(&init_fpu_state);

	/* print message */
	printk("FPU : %s\n", has_fxsr ? (cpu_has_feature(X86_FEATURE_SSE) ? "x87 + SSE (fxsave)" : "x87 (fxsave)") : "x87 (fnsave)");
}