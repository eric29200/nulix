#ifndef _X86_ELF_H_
#define _X86_ELF_H_

#include <asm/pgtable.h>

/* relocate ET_DYN program at the middle of user address space (needed to make sure brk can grow without intersecting vmas) */
#define ELF_ET_DYN_BASE		(UMAP_END / 2)

#define ELF_CLASS		ELFCLASS64
#define ELF_MACHINE		EM_X86_64
#define UTS_MACHINE		"x86_64"

#endif
