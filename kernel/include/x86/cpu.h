#ifndef _CPU_H_
#define _CPU_H_

#include <stddef.h>

#define X86_FEATURE_TSC		0x00000010	/* Time Stamp Counter */
#define X86_FEATURE_FXSR	0x01000000	/* FXSAVE/FXRSTOR */
#define X86_FEATURE_SSE		0x02000000	/* SSE */

void init_cpu();
int cpu_has_feature(uint32_t feature);
uint32_t cpu_get_features();
size_t get_cpuinfo(char *page);

#endif
