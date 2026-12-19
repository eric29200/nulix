#ifndef _X86_ELF_H_
#define _X86_ELF_H_

#include <asm/pgtable.h>

/* relocate ET_DYN program at the middle of user address space (needed to make sure brk can grow without intersecting vmas) */
#define ELF_ET_DYN_BASE		(UMAP_END / 2)

#define ELF_CLASS		ELFCLASS32
#define ELF_MACHINE		EM_386
#define UTS_MACHINE		"i686"

#endif
