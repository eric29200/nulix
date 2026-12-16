#include <fs/proc_fs.h>
#include <proc/sched.h>
#include <drivers/char/tty.h>
#include <stdio.h>
#include <dev.h>

/*
 * Process states.
 */
static char proc_states[] = {
	'R',				/* running */
	'S',				/* sleeping */
	'T',				/* stopped */
	'Z',				/* zombie */
};

/*
 * Process states.
 */
static char *proc_states_desc[] = {
	"R (running)",			/* running */
	"S (sleeping)",			/* sleeping */
	"T (stopped)",			/* stopped */
	"Z' (zombie)"			/* zombie */
};

/*
 * Read process stat.
 */
int proc_stat_read(struct task *task, char *page)
{
	struct vm_area *vma;
	size_t vsize = 0;

	/* compute virtual memory */
	if (task->mm)
		for (vma = task->mm->mmap; vma != NULL; vma = vma->vm_next)
			vsize += vma->vm_end - vma->vm_start;

	/* print informations in temporary buffer */
	return sprintf(page,	"%d (%s) "						/* pid, name */
				"%c %d "						/* state, ppid */
				"%d %d "						/* pgrp, session */
				"%d "							/* tty */
				"%d 0 "							/* tpgid, flags */
				"0 0 0 0 "						/* minflt, cminflt, majflt, cmajflt */
				"%ld %ld %ld %ld "					/* utime, stime, cutime, cstime */
				"%d %d "							/* priority, nice */
				"1 0 "							/* num_threads, itrealvalue */
				"%ld "							/* starttime */
				"%d %d 0 "						/* vsize, rss, rsslim */
				"0 0 0 0 0 "						/* startcode, endcode, startstack, kstkesp, kstkeip */
				"0 0 0 0 "						/* signal, blocked, sigignore, sigcatch */
				"0 0 0 "						/* wchan, nswap, cnswap */
				"0 0 0 0 "						/* exit_signal, processor, rt_priority, policy */
				"0 0 0 "						/* delayacct_blkio_ticks, guest_time, cguest_time */
				"0 0 0 0 0 0 0 0\n",					/* start_data, end_data, start_brk, arg_start, arg_end, env_start, env_end, exit_code */
				task->pid, task->name,
				proc_states[task->state - 1], task->parent ? task->parent->pid : task->pid,
				task->pgrp, task->session,
				task->tty ? dev_t_to_nr(task->tty->device) : 0,
				task->tty ? task->tty->pgrp : -1,
				jiffies_to_clock_t(task->utime), jiffies_to_clock_t(task->stime),
				jiffies_to_clock_t(task->cutime), jiffies_to_clock_t(task->cstime),
				20 + task_nice(task), task_nice(task),
				jiffies_to_clock_t(task->start_time),
				vsize, task->mm ? task->mm->rss : 0
			);
}

/*
 * Get task name.
 */
static char *task_name(struct task *task, char *buf)
{
	return buf + sprintf(buf, "Name:\t%s\n", task->name);
}

/*
 * Get task state.
 */
static char *task_state(struct task *task, char *buf)
{
	return buf + sprintf(buf, 	"State:\t%s\n"
					"Tgid:\t0\n"
					"Ngid:\t0\n"
					"Pid:\t%d\n"
					"PPid:\t%d\n"
					"TracerPid:\t0\n"
					"Uid:\t%d\t%d\t%d\t%d\n"
					"Gid:\t%d\t%d\t%d\t%d\n"
					"FDSize:\t0\n"
					"Groups:\t0\n",
					proc_states_desc[task->state - 1],
					task->pid,
					task->parent ? task->parent->pid : task->pid,
					task->uid, task->euid, task->suid, task->fsuid,
					task->gid, task->egid, task->sgid, task->fsgid
				);
}

/*
 * Get task memory.
 */
static char *task_mem(struct task *task, char *buf)
{
	size_t len, vsize = 0, data = 0, stack = 0, exec = 0, lib = 0;
	struct vm_area *vma;

	/* compute virtual memory */
	if (task->mm) {
		for (vma = task->mm->mmap; vma != NULL; vma = vma->vm_next) {
			len = (vma->vm_end - vma->vm_start) >> 10;

			/* update virtual size */
			vsize += len;

			/* update data/stack size */
			if (!vma->vm_file) {
				if (vma->vm_flags & VM_GROWSDOWN)
					stack += len;
				else
					data += len;

				continue;
			}

			/* update exec/lib size */
			if (!(vma->vm_flags & VM_WRITE) && vma->vm_flags & VM_EXEC) {
				if (vma->vm_flags & VM_EXECUTABLE)
					exec += len;
				else
					lib += len;
			}
		}
	}

	return buf + sprintf(buf, 	"VmSize:\t%d kB\n"
					"VmLck:\t0 kB\n"
					"VmRSS:\t%d kB\n"
					"VmData:\t%d kB\n"
					"VmStk:\t%d kB\n"
					"VmExe:\t%d kB\n"
					"VmLib:\t%d kB\n",
					vsize,
					task->mm ? task->mm->rss << (PAGE_SHIFT - 10) : 0,
					data,
					stack,
					exec,
					lib
				);
}

/*
 * Read process status.
 */
int proc_status_read(struct task *task, char *page)
{
	char *ori = page;

	page = task_name(task, page);
	page = task_state(task, page);
	page = task_mem(task, page);

	return page - ori;
}

/*
 * Statistics on pages.
 */
static void statm_pte_range(pmd_t *pmd, unsigned long address, size_t size, size_t *pages, size_t *shared)
{
	struct page *page;
	pte_t *ptep, pte;
	unsigned long end;

	if (pmd_none(*pmd))
		return;

	/* get first entry */
	ptep = pte_offset(pmd, address);

	/* compute end address */
	address &= ~PMD_MASK;
	end = address + size;
	if (end > PMD_SIZE)
		end = PMD_SIZE;

	/* for each page table entry */
	do {
		pte = *ptep;

		/* go to next entry */
		address += PAGE_SIZE;
		ptep++;

		if (pte_none(pte))
			continue;

		if (!pte_present(pte))
			continue;

		/* virtual page */
		page = pte_page(pte);
		if (!VALID_PAGE(page))
			continue;

		/* update number of present pages */
		*pages += 1;

		/* update number of shared pages */
		if (page->count > 1)
			*shared += 1;
	} while (address < end);
}

/*
 * Statistics on pages.
 */
static void statm_pmd_range(pgd_t *pgd, unsigned long address, size_t size, size_t *pages, size_t *shared)
{
	unsigned long end;
	pmd_t *pmd;

	/* get page table */
	pmd = pmd_offset(pgd);

	/* compute end address */
	address &= ~PGDIR_MASK;
	end = address + size;
	if (end > PGDIR_SIZE)
		end = PGDIR_SIZE;

	/* for each page table */
	do {
		statm_pte_range(pmd, address, end - address, pages, shared);
		address = (address + PMD_SIZE) & PMD_MASK;
		pmd++;
	} while (address < end);
}

/*
 * Statistics on pages.
 */
static void statm_pgd_range(pgd_t *pgd, unsigned long address, unsigned long end, size_t *pages, size_t *shared)
{
	/* for each page directory */
	while (address < end) {
		statm_pmd_range(pgd, address, end - address, pages, shared);
		address = (address + PGDIR_SIZE) & PGDIR_MASK;
		pgd++;
	}
}

/*
 * Read process memory.
 */
int proc_statm_read(struct task *task, char *page)
{
	size_t size = 0, resident = 0, share = 0, text = 0;
	struct vm_area *vma;
	pgd_t *pgd;

	/* compute virtual memory */
	if (task->mm) {
		for (vma = task->mm->mmap; vma != NULL; vma = vma->vm_next) {
			/* stat pages */
			size_t pages = 0, shared = 0;
			pgd = pgd_offset(current->mm->pgd, vma->vm_start);
			statm_pgd_range(pgd, vma->vm_start, vma->vm_end, &pages, &shared);

			/* update total, resident, shared and dirty pages */
			size += (vma->vm_end - vma->vm_start) >> PAGE_SHIFT;
			resident += pages;
			share += shared;

			/* update text, data, stack and library pages */
			if (vma->vm_flags & VM_EXECUTABLE)
				text += pages;
		}
	}

	return snprintf(page, PAGE_SIZE, "%d %d %d %d 0 %d 0\n", size, resident, share, text, size - share);
}

/*
 * Read strings of a process (from an array of pointers, in process memory).
 */
static int proc_read_strings(struct mm_struct *mm, unsigned long start, unsigned long end, char *page)
{
	unsigned long str;
	size_t len = 0, n;

	for (; start < end && len < PAGE_SIZE; start += sizeof(char *)) {
		/* get string address */
		if (read_process_memory(mm, start, &str, sizeof(char *)) != sizeof(char *))
			break;

		/* copy string (limited to the end of the buffer) */
		n = read_process_memory(mm, str, page + len, PAGE_SIZE - len);
		if (!n)
			break;

		/* go to next string */
		while (n-- && page[len++]);
	}

	return len;
}

/*
 * Read process command line.
 */
int proc_cmdline_read(struct task *task, char *page)
{
	struct mm_struct *mm = task->mm;
	int ret;

	/* dead task */
	if (!mm)
		return 0;

	/* task can exit while we sleep : keep a reference on its memory */
	mm->count++;
	ret = proc_read_strings(mm, mm->arg_start, mm->arg_end, page);
	mmput(mm);

	return ret;
}

/*
 * Read process environ.
 */
int proc_environ_read(struct task *task, char *page)
{
	struct mm_struct *mm = task->mm;
	int ret;

	/* dead task */
	if (!mm)
		return 0;

	/* switch to task's pgd */
	switch_pgd(task->mm->pgd);

	/* task can exit while we sleep : keep a reference on its memory */
	mm->count++;
	ret = proc_read_strings(mm, mm->env_start, mm->env_end, page);
	mmput(mm);

	return ret;
}

/*
 * Read process io.
 */
int proc_io_read(struct task *task, char *page)
{
	struct task_io_accounting acct = task->ioac;

	return snprintf(page,
			PAGE_SIZE,
			"rchar: %llu\n"
			"wchar: %llu\n"
			"syscr: %llu\n"
			"syscw: %llu\n"
			"read_bytes: %llu\n"
			"write_bytes: %llu\n"
			"cancelled_write_bytes: %llu\n",
			acct.rchar,
			acct.wchar,
			acct.syscr,
			acct.syscw,
			acct.read_bytes,
			acct.write_bytes,
			acct.cancelled_write_bytes);
}

/*
 * Read process name.
 */
int proc_comm_read(struct task *task, char *page)
{
	return snprintf(page, PAGE_SIZE, "%s\n", task->name);
}
