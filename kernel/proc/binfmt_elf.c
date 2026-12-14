#include <proc/elf.h>
#include <proc/sched.h>
#include <proc/binfmt.h>
#include <proc/ptrace.h>
#include <mm/mm.h>
#include <fs/fs.h>
#include <sys/syscall.h>
#include <drivers/char/mem.h>
#include <x86/cpu.h>
#include <fcntl.h>
#include <stderr.h>
#include <stdio.h>
#include <string.h>

#define ELF_MIN_ALIGN		PAGE_SIZE
#define ELF_PAGESTART(_v)	((_v) & ~(unsigned long)(ELF_MIN_ALIGN - 1))
#define ELF_PAGEOFFSET(_v)	((_v) & (ELF_MIN_ALIGN - 1))
#define ELF_PAGEALIGN(_v)	(((_v) + ELF_MIN_ALIGN - 1) & ~(ELF_MIN_ALIGN - 1))

#define DLINFO_ITEMS		16		/* number of auxiliary table entries (including AT_NULL) */
#define AT_RANDOM_LEN		16		/* number of random bytes given to user space */

/*
 * Check header file
 */
static int elf_check(struct elf_header *elf_header)
{
	if (elf_header->e_ident[EI_MAG0] != ELFMAG0
		|| elf_header->e_ident[EI_MAG1] != ELFMAG1
		|| elf_header->e_ident[EI_MAG2] != ELFMAG2
		|| elf_header->e_ident[EI_MAG3] != ELFMAG3)
		return -ENOEXEC;

	if (elf_header->e_ident[EI_CLASS] != ELFCLASS32)
		return -ENOEXEC;

	if (elf_header->e_ident[EI_DATA] != ELFDATA2LSB)
		return -ENOEXEC;

	if (elf_header->e_ident[EI_VERSION] != EV_CURRENT)
		return -ENOEXEC;

	if (elf_header->e_machine != EM_386)
		return -ENOEXEC;

	if (elf_header->e_type != ET_EXEC && elf_header->e_type != ET_DYN)
		return -ENOEXEC;

	return 0;
}

/*
 * Map an ELF segment in memory.
 */
static unsigned long elf_map(struct file *filp, unsigned long addr, struct elf_prog_header *ph, int prot, int type)
{
	return do_mmap(filp,
		ELF_PAGESTART(addr),
		ELF_PAGEOFFSET(ph->p_vaddr) + ph->p_filesz,
		prot,
		type,
		ph->p_offset - ELF_PAGEOFFSET(ph->p_vaddr));
}

/*
 * Setup BSS and BRK sections.
 */
static void set_brk(unsigned long start, unsigned long end)
{
	/* page align addresses */
	start = ELF_PAGEALIGN(start);
	end = ELF_PAGEALIGN(end);
	if (end <= start)
		return;

	/* map sections */
	do_mmap(NULL, start, end - start, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_FIXED | MAP_PRIVATE, 0);
}

/*
 * Memzero fractionnal page of bss section.
 */
static void padzero(unsigned long elf_bss)
{
	size_t nbyte = ELF_PAGEOFFSET(elf_bss);

	if (nbyte) {
		nbyte = PAGE_SIZE - nbyte;
		memset((void *) elf_bss, 0, nbyte);
	}
}

/*
 * Create ELF tables and setup stack.
 */
static int elf_create_tables(struct binprm *bprm, struct elf_header *elf_header, unsigned long load_addr, unsigned long load_bias, unsigned long interp_load_addr)
{
	unsigned long sp, *csp, start, end, args_str, random_addr;
	int i;

	/* setup stack */
	sp = USTACK_START;
	sp -= bprm->argv_len + bprm->envp_len;
	args_str = sp;

	/* random bytes (used by the C library to init stack protector) */
	sp = (sp - AT_RANDOM_LEN) & ~15UL;
	random_addr = sp;

	/* auxiliary table, argc, argv and envp */
	sp -= 2 * DLINFO_ITEMS * sizeof(unsigned long);
	sp -= (1 + (bprm->argc + 1) + (bprm->envc + 1)) * sizeof(unsigned long);

	/* i386 ABI : stack must be 16 bytes aligned at program entry */
	sp &= ~15UL;

	/* map initial stack */
	start = PAGE_ALIGN_DOWN(sp);
	end = USTACK_START;
	do_mmap(NULL, start, end - start, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_FIXED | VM_GROWSDOWN, 0);

	/* put string arguments at the end of the stack */
	memcpy((void *) args_str, bprm->buf_args, bprm->argv_len + bprm->envp_len);

	/* put random bytes */
	random_read(NULL, (char *) random_addr, AT_RANDOM_LEN, NULL);

	/* put argc */
	csp = (unsigned long *) sp;
	*csp++ = bprm->argc;

	/* put argv */
	current->mm->arg_start = (unsigned long) csp;
	for (i = 0; i < bprm->argc; i++) {
		*csp++ = (unsigned long) args_str;
		args_str += strlen((char *) args_str) + 1;
	}

	/* finish argv with NULL pointer */
	current->mm->arg_end = (unsigned long) csp;
	*csp++ = 0;

	/* put envp */
	current->mm->env_start = (unsigned long) csp;
	for (i = 0; i < bprm->envc; i++) {
		*csp++ = (unsigned long) args_str;
		args_str += strlen((char *) args_str) + 1;
	}

	/* finish envp with NULL pointer */
	current->mm->env_end = (unsigned long) csp;
	*csp++ = 0;

#define AUX_ENT(id, val)	*csp++ = id; *csp++ = val;
	AUX_ENT(AT_PHDR, load_addr + elf_header->e_phoff);
	AUX_ENT(AT_PHENT, sizeof(struct elf_prog_header));
	AUX_ENT(AT_PHNUM, elf_header->e_phnum);
	AUX_ENT(AT_PAGESZ, PAGE_SIZE);
	AUX_ENT(AT_BASE, interp_load_addr);
	AUX_ENT(AT_FLAGS, 0);
	AUX_ENT(AT_ENTRY, load_bias + elf_header->e_entry);
	AUX_ENT(AT_UID, current->uid);
	AUX_ENT(AT_EUID, current->euid);
	AUX_ENT(AT_GID, current->gid);
	AUX_ENT(AT_EGID, current->egid);
	AUX_ENT(AT_SECURE, current->uid != current->euid || current->gid != current->egid);
	AUX_ENT(AT_CLKTCK, USER_HZ);
	AUX_ENT(AT_HWCAP, cpu_get_features());
	AUX_ENT(AT_RANDOM, random_addr);
	AUX_ENT(AT_NULL, 0);
#undef AUX_ENT

	return sp;
}

/*
 * Load an ELF interpreter in memory.
 */
static unsigned long elf_load_interpreter(struct elf_header *elf_header, struct dentry *interp_dentry, unsigned long *interp_load_addr)
{
	unsigned long i, load_addr = 0, map_addr, k, elf_bss = 0, last_bss = 0, ret = ~0UL;
	int fd = -1, elf_type, elf_prot, load_addr_set = 0;
	struct elf_prog_header *ph, *first_ph = NULL;
	struct file *filp;
	size_t size;

	/* check elf header */
	if (elf_header->e_type != ET_EXEC && elf_header->e_type != ET_DYN)
		goto out;

	/* check elf header */
	if (elf_check(elf_header))
		goto out;

	/* open file */
	fd = open_dentry(interp_dentry, O_RDONLY);
	if (fd < 0)
		goto out;

	/* get file */
	filp = current->files->filp[fd];

	/* allocate program header */
	size = sizeof(struct elf_prog_header) * elf_header->e_phnum;
	first_ph = (struct elf_prog_header *) kmalloc(size);
	if (!first_ph) {
		ret = -ENOMEM;
		goto out;
	}

	/* read first program header */
	if (read_exec(interp_dentry, elf_header->e_phoff, (char *) first_ph, size) < 0)
		goto out;

	/* read each elf segment */
	for (i = 0, ph = first_ph; i < elf_header->e_phnum; i++, ph++) {
		/* skip non load segment */
		if (ph->p_type != PT_LOAD)
			continue;

		elf_type = MAP_PRIVATE | MAP_DENYWRITE;
		elf_prot = 0;

		/* set mmap protocol */
		if (ph->p_flags & FLAG_READ)
			elf_prot |= PROT_READ;
		if (ph->p_flags & FLAG_WRITE)
			elf_prot |= PROT_WRITE;
		if (ph->p_flags & FLAG_EXEC)
			elf_prot |= PROT_EXEC;

		/* set mmap type */
		if (elf_header->e_type == ET_EXEC || load_addr_set)
			elf_type |= MAP_FIXED;

		/* map elf segment */
		map_addr = elf_map(filp, ph->p_vaddr + load_addr, ph, elf_prot, elf_type);
		if (map_addr > UMAP_END) {
			ret = map_addr;
			goto out;
		}

		/* set load address */
		if (!load_addr_set && elf_header->e_type == ET_DYN) {
			load_addr = map_addr - ELF_PAGESTART(ph->p_vaddr);
			load_addr_set = 1;
		}

		/* find the end of the file mapping */
		k = load_addr + ph->p_vaddr + ph->p_filesz;
		if (k > elf_bss)
			elf_bss = k;

		/* find the end of the memory mapping */
		k = load_addr + ph->p_vaddr + ph->p_memsz;
		if (k > last_bss)
			last_bss = k;
	}

	/* memzero fractionnal page of bss section */
	padzero(elf_bss);

	/* fill out BSS section */
	elf_bss = ELF_PAGESTART(elf_bss + PAGE_SIZE - 1);
	if (last_bss > elf_bss)
		do_mmap(NULL, elf_bss, last_bss - elf_bss, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_FIXED, 0);

	/* apply load bias */
	*interp_load_addr = load_addr;
	ret = elf_header->e_entry + load_addr;
out:
	if (fd >= 0)
		sys_close(fd);
	kfree(first_ph);
	return ret;
}

/*
 * Load an ELF file in memory.
 */
static int elf_load_binary(struct binprm *bprm)
{
	unsigned long elf_entry, elf_bss = 0, elf_brk = 0, start_code = ~0UL, end_code = 0, end_data = 0;
	unsigned long i, k, sp, load_addr = 0, load_bias = 0, interp_load_addr = 0, map_addr;
	struct elf_header elf_header, interp_elf_header = { 0 };
	int fd, ret, elf_type, elf_prot, load_addr_set = 0;
	char name[TASK_NAME_LEN], *elf_interpreter = NULL;
	struct elf_prog_header *ph, *first_ph;
	struct dentry *interp_dentry = NULL;
	struct file *filp = NULL;
	size_t size;

	/* check elf header */
	elf_header = *((struct elf_header *) bprm->buf);
	ret = elf_check(&elf_header);
	if (ret)
		return ret;

	/* open binary program */
	fd = open_dentry(bprm->dentry, O_RDONLY);
	if (fd < 0)
		return fd;

	/* get file */
	filp = current->files->filp[fd];

	/* save path */
	strncpy(name, bprm->filename, TASK_NAME_LEN - 1);
	name[TASK_NAME_LEN - 1] = 0;

	/* allocate program header */
	size = elf_header.e_phentsize * elf_header.e_phnum;
	first_ph = (struct elf_prog_header *) kmalloc(size);
	if (!first_ph) {
		ret = -ENOMEM;
		goto out;
	}

	/* read first program header */
	ret = read_exec(bprm->dentry, elf_header.e_phoff, (char *) first_ph, size);
	if (ret < 0)
		goto out;

	/* check if an ELF interpreter is needed */
	for (i = 0, ph = first_ph; i < elf_header.e_phnum; i++, ph++) {
		/* skip non interp segment */
		if (ph->p_type != PT_INTERP)
			continue;

		/* only one intepreter */
		ret = -ENOEXEC;
		if (elf_interpreter || ph->p_filesz < 2 || ph->p_filesz > PATH_MAX)
			goto out;

		/* allocate interpreter path */
		elf_interpreter = (char *) kmalloc(ph->p_filesz);
		if (!elf_interpreter) {
			ret = -ENOMEM;
			goto out;
		}

		/* read interpreter path */
		ret = read_exec(bprm->dentry, ph->p_offset, elf_interpreter, ph->p_filesz);
		if (ret < 0)
			goto out;

		/* check interpreter path */
		if ((size_t) ret != ph->p_filesz || elf_interpreter[ph->p_filesz - 1]) {
			ret = -ENOEXEC;
			goto out;
		}

		/* resolve interpreter path */
		interp_dentry = open_namei(AT_FDCWD, elf_interpreter, 1, 0);
		ret = PTR_ERR(interp_dentry);
		if (IS_ERR(interp_dentry))
			goto out;

		/* check permissions */
		ret = permission(interp_dentry->d_inode, MAY_EXEC);
		if (ret)
			goto out;

		/* read header */
		ret = read_exec(interp_dentry, 0, bprm->buf, 128);
		if (ret < 0)
			goto out;

		/* get exec headers */
		interp_elf_header = *((struct elf_header *) bprm->buf);
		break;
	}

	/* clear current executable */
	ret = flush_old_exec(bprm);
	if (ret)
		goto out;

	/* reset code */
	current->mm->end_data = 0;
	current->mm->end_code = 0;
	elf_entry = elf_header.e_entry;

	/* load dynamic programs out of the way of the default mmap base */
	load_bias = ELF_PAGESTART(elf_header.e_type == ET_DYN ? ELF_ET_DYN_BASE : 0);

	/* read each elf segment */
	for (i = 0, ph = first_ph; i < elf_header.e_phnum; i++, ph++) {
		/* skip non load segment */
		if (ph->p_type != PT_LOAD)
			continue;

		elf_type = MAP_PRIVATE;
		elf_prot = 0;

		/* set mmap protocol */
		if (ph->p_flags & FLAG_READ)
			elf_prot |= PROT_READ;
		if (ph->p_flags & FLAG_WRITE)
			elf_prot |= PROT_WRITE;
		if (ph->p_flags & FLAG_EXEC)
			elf_prot |= PROT_EXEC;

		/* set mmap type */
		if (elf_header.e_type == ET_EXEC || load_addr_set)
			elf_type |= MAP_FIXED;

		/* map elf segment */
		map_addr = elf_map(filp, ph->p_vaddr + load_bias, ph, elf_prot, elf_type);
		if (map_addr > UMAP_END) {
			ret = map_addr;
			goto out;
		}

		/* set load address */
		if (!load_addr_set) {
			load_addr_set = 1;
			load_addr = ph->p_vaddr - ph->p_offset;
			if (elf_header.e_type == ET_DYN) {
				load_bias += map_addr - ELF_PAGESTART(load_bias + ph->p_vaddr);
				load_addr += load_bias;
			}
		}

		/* find the start of code section */
		k = ph->p_vaddr;
		if (k < start_code)
			start_code = k;

		/* find the end of the file mapping */
		k = ph->p_vaddr + ph->p_filesz;
		if (k > elf_bss)
			elf_bss = k;

		/* find the end of code section */
		if ((ph->p_flags & PF_X) && end_code < k)
			end_code = k;

		/* find the end of data section */
		if (end_data < k)
			end_data = k;

		/* find the end of the memory mapping */
		k = ph->p_vaddr + ph->p_memsz;
		if (k > elf_brk)
			elf_brk = k;
	}

	/* no loadable segment */
	if (start_code == ~0UL)
		start_code = 0;

	/* apply load bias */
	elf_entry += load_bias;
	elf_bss += load_bias;
	elf_brk += load_bias;
	start_code += load_bias;
	end_code += load_bias;
	end_data += load_bias;

	/* load ELF interpreter */
	if (elf_interpreter) {
		elf_entry = elf_load_interpreter(&interp_elf_header, interp_dentry, &interp_load_addr);
		if (elf_entry == ~0UL) {
			ret = -ENOEXEC;
			goto out;
		}
	}

	/* setup BSS and BRK sections */
	set_brk(elf_bss, elf_brk);
	padzero(elf_bss);

	/* compute credentials */
	compute_creds(bprm);

	/* create ELF tables */
	sp = elf_create_tables(bprm, &elf_header, load_addr, load_bias, interp_load_addr);

	/* update task sections */
	current->mm->start_brk = elf_brk;
	current->mm->end_brk = elf_brk;
	current->mm->start_code = start_code;
	current->mm->end_code = end_code;
	current->mm->end_data = end_data;

	/* change task name */
	memcpy(current->name, name, TASK_NAME_LEN);

	/* clear registers */
	current->thread.regs.ebx = 0;
	current->thread.regs.ecx = 0;
	current->thread.regs.edx = 0;
	current->thread.regs.esi = 0;
	current->thread.regs.edi = 0;
	current->thread.regs.ebp = 0;

	/* setup task entry and stack pointer */
	current->thread.regs.eip = elf_entry;
	current->thread.regs.useresp = sp;

	/* trace process */
	if (current->ptrace & PT_PTRACED)
		send_sig(current, SIGTRAP, 0);
out:
	sys_close(fd);
	if (interp_dentry && !IS_ERR(interp_dentry))
		dput(interp_dentry);
	kfree(elf_interpreter);
	kfree(first_ph);
	if (bprm->buf_args) {
		kfree(bprm->buf_args);
		bprm->buf_args = NULL;
	}

	return ret;
}

/*
 * ELF binary format.
 */
static struct binfmt elf_format = {
	.load_binary		= elf_load_binary,
};

/*
 * Init ELF binary format.
 */
int init_elf_binfmt()
{
	return register_binfmt(&elf_format);
}
