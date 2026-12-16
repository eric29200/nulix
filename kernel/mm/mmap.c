#include <mm/mmap.h>
#include <mm/mm.h>
#include <proc/sched.h>
#include <x86/uaccess.h>
#include <ipc/shm.h>
#include <stdio.h>
#include <stderr.h>
#include <fcntl.h>

/*
 * Page protection.
 */
uint32_t protection_map[16] = {
	__P000, __P001, __P010, __P011, __P100, __P101, __P110, __P111,
	__S000, __S001, __S010, __S011, __S100, __S101, __S110, __S111
};

/*
 * Find a memory region = return first VMA which satisfies addr < vm_end.
 */
struct vm_area *find_vma(struct mm_struct *mm, unsigned long addr)
{
	struct vm_area *vma, *tree = mm->mmap_avl;

	/* use cache first */
	vma = mm->mmap_cache;
	if (vma && addr >= vma->vm_start && addr < vma->vm_end)
		return vma;

	/* use linear list */
	if (!tree) {
		vma = mm->mmap;
		while (vma && vma->vm_end <= addr)
			vma = vma->vm_next;

		goto out;
	}

	/* use AVL tree */
	vma = NULL;
	for (;;) {
		if (!tree)
			break;

		if (tree->vm_end > addr) {
			vma = tree;
			if (tree->vm_start <= addr)
				break;
			tree = tree->vm_avl_left;
		} else {
			tree = tree->vm_avl_right;
		}
	}

out:
	if (vma)
		mm->mmap_cache = vma;
	return vma;
}

/*
 * Find previous memory region.
 */
static struct vm_area *find_vma_prev(struct mm_struct *mm, unsigned long addr, struct vm_area **pprev)
{
	struct vm_area *prev = NULL, *vma = NULL, *tree = mm->mmap_avl, *last_turn_right = NULL;

	/* use linear list */
	if (!tree) {
		vma = mm->mmap;
		while (vma && vma->vm_end <= addr) {
			prev = vma;
			vma = vma->vm_next;
		}
		*pprev = prev;
		return vma;
	}

	/* use AVL tree */
	for (;;) {
		if (!tree)
			break;
		if (tree->vm_end > addr) {
			vma = tree;
			prev = last_turn_right;
			if (tree->vm_start <= addr)
				break;
			tree = tree->vm_avl_left;
		} else {
			last_turn_right = tree;
			tree = tree->vm_avl_right;
		}
	}

	if (!vma) {
		*pprev = NULL;
		return NULL;
	}

	/* find previous region */
	if (vma->vm_avl_left) {
		prev = vma->vm_avl_left;
		while (prev->vm_avl_right)
			prev = prev->vm_avl_right;
	}

	/* check tree/list */
	if ((prev ? prev->vm_next : mm->mmap) != vma)
		printk("find_vma_prev: tree inconsistent with list\n");

	*pprev = prev;
	return vma;
}

/*
 * Find first vm intersecting start <-> end.
 */
struct vm_area *find_vma_intersection(struct mm_struct *mm, unsigned long start, unsigned long end)
{
	struct vm_area *vma = find_vma(mm, start);

	return vma && end <= vma->vm_start ? NULL : vma;
}

/*
 * Add a memory region to its inode.
 */
void insert_shared_vma(struct vm_area *vma)
{
	struct vm_area **head;

	if (!vma->vm_file)
		return;

	head = &vma->vm_file->f_dentry->d_inode->i_mmap;
	vma->vm_next_share = *head;
	if (*head)
		(*head)->vm_pprev_share = &vma->vm_next_share;
	*head = vma;
	vma->vm_pprev_share = head;
}

/*
 * Insert a memory region.
 */
static void insert_vma(struct vm_area *vma)
{
	struct vm_area **pprev, *prev, *next;
	struct mm_struct *mm = vma->vm_mm;

	/* use linear list or avl tree */
	if (!mm->mmap_avl) {
		pprev = &mm->mmap;
		while (*pprev && (*pprev)->vm_start <= vma->vm_start)
			pprev = &(*pprev)->vm_next;
	} else {
		avl_insert_neighbours(vma, &mm->mmap_avl, &prev, &next);
		pprev = prev ? &prev->vm_next : &mm->mmap;

		/* check tree/list */
		if (*pprev != next)
			printk("insert_vm_struct: tree inconsistent with list\n");
	}

	/* add it to linear list */
	vma->vm_next = *pprev;
	*pprev = vma;

	/* add memory region to inode */
	insert_shared_vma(vma);

	/* build AVL tree if needed */
	if (!mm->mmap_avl)
		build_mmap_avl(mm);
}

/*
 * Remove a memory region.
 */
void remove_shared_vma(struct vm_area *vma)
{
	struct file *filp = vma->vm_file;

	/* remove memory region from inode */
	if (filp) {
		if (vma->vm_next_share)
			vma->vm_next_share->vm_pprev_share = vma->vm_pprev_share;
		*vma->vm_pprev_share = vma->vm_next_share;
	}
}

/*
 * Try to merge segments.
 */
static void merge_segments(struct mm_struct *mm, unsigned long start_addr, unsigned long end_addr)
{
	struct vm_area *vma, *prev, *next;
	off_t off;

	/* find memory area */
	vma = find_vma_prev(mm, start_addr, &prev);
	if (!vma)
		return;

	if (!prev) {
		prev = vma;
		vma = vma->vm_next;
	}

	/* try to merge segments */
	for (; vma && prev->vm_start < end_addr ; prev = vma, vma = next) {
		next = vma->vm_next;

		/* to merge, we must have same file, operations... */
		if (vma->vm_file != prev->vm_file
			|| vma->vm_ops != prev->vm_ops
			|| vma->vm_flags != prev->vm_flags
			|| prev->vm_end != vma->vm_start)
			continue;

		/* offsets must be contiguous */
		if (vma->vm_file || vma->vm_flags & VM_SHM) {
			off = prev->vm_offset + prev->vm_end - prev->vm_start;
			if (off != vma->vm_offset)
				continue;
		}

		/* merge areas */
		if (mm->mmap_avl)
			avl_remove(vma, &mm->mmap_avl);
		prev->vm_end = vma->vm_end;
		prev->vm_next = vma->vm_next;
		mm->mmap_cache = NULL;
		if (vma->vm_ops && vma->vm_ops->close) {
			vma->vm_offset += vma->vm_end - vma->vm_start;
			vma->vm_start = vma->vm_end;
			vma->vm_ops->close(vma);
		}

		/* remove old area */
		remove_shared_vma(vma);
		if (vma->vm_file)
			fput(vma->vm_file);
		kfree(vma);

		/* go to next area */
		vma = prev;
	}

	/* kill the cache */
	mm->mmap_cache = NULL;
}

/*
 * Get one page table entry.
 */
static pte_t *get_one_pte(struct mm_struct *mm, unsigned long address)
{
	pgd_t *pgd;
	pmd_t *pmd;
	pte_t *pte;

	/* get pgd */
	pgd = pgd_offset(mm->pgd, address);

	/* get pmd */
	pmd = pmd_offset(pgd);
	if (pmd_none(*pmd))
		return NULL;

	/* get pte */
	pte = pte_offset(pmd, address);
	if (pte_none(*pte))
		return NULL;

	return pte;
}

/*
 * Allocate one page table entry.
 */
static pte_t *alloc_one_pte(struct mm_struct *mm, unsigned long address)
{
	pgd_t *pgd;
	pmd_t *pmd;

	/* get pgd */
	pgd = pgd_offset(mm->pgd, address);

	/* get pmd */
	pmd = pmd_alloc(pgd, address);
	if (!pmd)
		return NULL;

	/* allocate page table entry */
	return pte_alloc(pmd, address);
}

/*
 * Copy one page table entry.
 */
static int copy_one_pte(pte_t *src, pte_t *dst)
{
	int err = 0;
	pte_t pte;

	/* check src */
	if (pte_none(*src))
		return 0;

	/* get pte src and clear it */
	pte = *src;
	pte_clear(src);

	/* no dst : restore it */
	if (!dst) {
		dst = src;
		err = 1;
	}

	/* set dst */
	*dst = pte;

	return err;
}

/*
 * Move one page.
 */
static int move_one_page(struct mm_struct *mm, unsigned long old_address, unsigned long new_address)
{
	pte_t *src, *dst;

	/* get old pte */
	src = get_one_pte(mm, old_address);
	if (!src)
		return 0;

	/* allocate new pte */
	dst = alloc_one_pte(mm, new_address);

	/* copy pte */
	return copy_one_pte(src, dst);
}

/*
 * Move page tables.
 */
static int move_page_tables(struct mm_struct *mm, unsigned long new_address, unsigned long old_address, size_t len)
{
	unsigned long offset = len;

	/* move page one by one */
	while (offset) {
		offset -= PAGE_SIZE;
		if (move_one_page(mm, old_address + offset, new_address + offset))
			goto err;
	}

	flush_tlb(mm->pgd);
	return 0;
err:
	/* move pages back */
	while ((offset += PAGE_SIZE) < len)
		move_one_page(mm, new_address + offset, old_address + offset);
	zap_page_range(mm->pgd, new_address, len);
	return -ENOMEM;
}

/*
 * Move a memory region.
 */
static unsigned long move_vma(struct vm_area *vma, unsigned long old_address, size_t old_size, unsigned long new_address, size_t new_size)
{
	struct vm_area *vma_new;
	int ret;

	/* create new memory region */
	vma_new = (struct vm_area *) kmalloc(sizeof(struct vm_area));
	if (!vma_new)
		return -ENOMEM;

	/* move page tables */
	ret = move_page_tables(current->mm, new_address, old_address, old_size);
	if (ret) {
		kfree(vma_new);
		return ret;
	}

	/* set new memory region */
	*vma_new = *vma;
	vma_new->vm_start = new_address;
	vma_new->vm_end = new_address + new_size;
	vma_new->vm_offset = vma->vm_offset + (old_address - vma->vm_start);
	if (vma_new->vm_file)
		vma_new->vm_file->f_count++;
	if (vma_new->vm_file && vma_new->vm_ops && vma_new->vm_ops->open)
		vma_new->vm_ops->open(vma_new);

	/* insert new memory region */
	insert_vma(vma_new);
	merge_segments(vma_new->vm_mm, vma_new->vm_start, vma_new->vm_end);

	/* unmap old region */
	do_munmap(old_address, old_size);

	return new_address;
}

/*
 * Get an unmapped area.
 */
static int get_unmapped_area(unsigned long *addr, size_t len, int flags)
{
	struct vm_area *vma, *vma_prev = NULL, *vma_next = NULL;

	/* fixed address (must be in user address space) */
	if (flags & MAP_FIXED) {
		if (*addr & ~PAGE_MASK)
			return -EINVAL;
		if (!user_range_ok(*addr, len))
			return -ENOMEM;
		return 0;
	}

	/* try to use addr */
	if (*addr && user_range_ok(PAGE_ALIGN_UP(*addr), len)) {
		*addr = PAGE_ALIGN_UP(*addr);

		/* find previous and next vm */
		vma_next = find_vma_prev(current->mm, *addr, &vma_prev);

		/* addr is available */
		if (!vma_next || *addr + len <= vma_next->vm_start)
			return 0;
	}

	/* find a memory region */
	*addr = UMAP_START;
	for (vma = current->mm->mmap; vma != NULL; vma = vma->vm_next) {
		if (vma->vm_start >= *addr && vma->vm_start - *addr >= len)
			break;
		if (vma->vm_end > *addr)
			*addr = vma->vm_end;
	}

	/* check memory map overflow */
	if (*addr >= UMAP_END || len >= UMAP_END - *addr)
		return -ENOMEM;

	return 0;
}

/*
 * Memory map system call (memory map must be locked).
 */
unsigned long do_mmap(struct file *filp, unsigned long addr, size_t len, int prot, int flags, off_t offset)
{
	struct vm_area *vma;
	int ret;

	/* shared anonymous mapping : map a shared memory file */
	if (!filp && (flags & MAP_TYPE) == MAP_SHARED) {
		filp = shm_anon_file(PAGE_ALIGN_UP(len));
		if (IS_ERR(filp))
			return PTR_ERR(filp);

		/* file is then released on last unmap */
		addr = do_mmap(filp, addr, len, prot, flags, 0);
		fput(filp);
		return addr;
	}

	/* check flags */
	if (!filp && (flags & MAP_TYPE) != MAP_PRIVATE)
		return -EINVAL;

	/* check open mode */
	if (filp && !(filp->f_mode & FMODE_READ))
		return -EACCES;
	if (filp && (flags & MAP_SHARED) && (prot & PROT_WRITE) && !(filp->f_mode & FMODE_WRITE))
		return -EACCES;

	/* check if mmap is implemented */
	if (filp && (!filp->f_op || !filp->f_op->mmap))
		return -ENODEV;

	/* adjust length */
	if (len == 0)
		return addr;
	len = PAGE_ALIGN_UP(len);
	if (len == 0)
		return -ENOMEM;

	/* get unmapped area */
	ret = get_unmapped_area(&addr, len, flags);
	if (ret)
		return ret;

	/* create new memory region */
	vma = (struct vm_area *) kmalloc(sizeof(struct vm_area));
	if (!vma)
		return -ENOMEM;

	/* set new memory region */
	memset(vma, 0, sizeof(struct vm_area));
	vma->vm_start = addr;
	vma->vm_end = addr + len;
	vma->vm_flags = prot & (VM_READ | VM_WRITE | VM_EXEC);
	vma->vm_flags |= flags & (VM_GROWSDOWN | VM_DENYWRITE | VM_EXECUTABLE);
	vma->vm_page_prot = protection_map[vma->vm_flags & 0x0F];
	vma->vm_offset = offset;
	vma->vm_file = NULL;
	vma->vm_ops = NULL;
	vma->vm_mm = current->mm;

	/* shared mapping */
	if (filp && (flags & MAP_SHARED))
		vma->vm_flags |= VM_SHARED;

	/* unmap existing pages */
	do_munmap(addr, len);

	/* map file */
	if (filp) {
		/* check inode */
		ret = -EINVAL;
		if (!filp->f_dentry || !filp->f_dentry->d_inode)
			goto err;

		/* mmap file */
		ret = filp->f_op->mmap(filp, vma);
		if (ret)
			goto err;

		/* update file reference count */
		vma->vm_file = filp;
		filp->f_count++;
	}

	/* insert memory region */
	insert_vma(vma);

	/* merge segments */
	merge_segments(current->mm, addr, addr + len);

	return addr;
err:
	kfree(vma);
	return ret;
}

/*
 * Unmap a region (create a hole if needed).
 */
static struct vm_area *unmap_fixup(struct vm_area *vma, unsigned long addr, size_t len, struct vm_area *extra)
{
	unsigned long end = addr + len;
	struct vm_area *vma_new;

	/* unmap the whole area */
	if (addr == vma->vm_start && end == vma->vm_end) {
		if (vma->vm_ops && vma->vm_ops->close)
			vma->vm_ops->close(vma);
		if (vma->vm_file)
			fput(vma->vm_file);

		kfree(vma);
		return extra;
	}

	/* shrink area or create a hole */
	if (end == vma->vm_end) {
		vma->vm_end = addr;
	} else if (addr == vma->vm_start) {
		vma->vm_offset += (end - vma->vm_start);
		vma->vm_start = end;
	} else {
		/* use extra as new memory region */
		vma_new = extra;
		extra = NULL;

		/* set new memory region = after the hole */
		memset(vma_new, 0, sizeof(struct vm_area));
		vma_new->vm_start = end;
		vma_new->vm_end = vma->vm_end;
		vma_new->vm_flags = vma->vm_flags;
		vma_new->vm_page_prot = vma->vm_page_prot;
		vma_new->vm_offset = vma->vm_offset + (end - vma->vm_start);
		vma_new->vm_file = vma->vm_file;
		vma_new->vm_ops = vma->vm_ops;
		vma_new->vm_mm = vma->vm_mm;

		/* open region */
		if (vma_new->vm_file)
			vma_new->vm_file->f_count++;
		if (vma_new->vm_ops && vma_new->vm_ops->open)
			vma_new->vm_ops->open(vma_new);

		/* update old memory region */
		vma->vm_end = addr;

		/* insert new memory region */
		insert_vma(vma_new);
	}

	/* reinsert memory region */
	insert_vma(vma);

	return extra;
}

/*
 * Memory unmap system call (memory map must be locked).
 */
int do_munmap(unsigned long addr, size_t len)
{
	struct vm_area *mpnt, *prev, **npp, *free, *extra;
	struct mm_struct *mm = current->mm;
	unsigned long start, end, nr;

	/* add must be page aligned */
	if (addr & ~PAGE_MASK)
		return -EINVAL;

	/* adjust length */
	len = PAGE_ALIGN_UP(len);

	/* region must be in user address space */
	if (!len || !user_range_ok(addr, len))
		return -EINVAL;

	/* check if this memory area is ok */
	mpnt = find_vma_prev(mm, addr, &prev);
	if (!mpnt)
		return 0;

	/* we have addr < mpnt->vm_end */
	if (mpnt->vm_start >= addr+len)
		return 0;

	/* we may need one additional vma to fix up the mappings */
	extra = (struct vm_area *) kmalloc(sizeof(struct vm_area));
	if (!extra)
		return -ENOMEM;

	/* find regions to unmap */
	npp = prev ? &prev->vm_next : &mm->mmap;
	free = NULL;
	for (; mpnt && mpnt->vm_start < addr + len; mpnt = *npp) {
		*npp = mpnt->vm_next;
		mpnt->vm_next = free;
		free = mpnt;
		if (mm->mmap_avl)
			avl_remove(mpnt, &mm->mmap_avl);
	}

	/* kill the cache : swap_out() can use it while we sleep */
	mm->mmap_cache = NULL;

	/* release memory regions */
	while ((mpnt = free) != NULL) {
		free = free->vm_next;

		/* compute area to unmap */
		start = addr < mpnt->vm_start ? mpnt->vm_start : addr;
		end = addr + len > mpnt->vm_end ? mpnt->vm_end : addr + len;

		/* unmap */
		if (mpnt->vm_ops && mpnt->vm_ops->unmap)
			mpnt->vm_ops->unmap(mpnt, start, end - start);

		/* remove memory region */
		remove_shared_vma(mpnt);

		/* fix mappings */
		extra = unmap_fixup(mpnt, start, end - start, extra);
	}

	/* free additional vma */
	if (extra)
		kfree(extra);

	/* unmap region */
	nr = zap_page_range(mm->pgd, addr, len);

	/* update resident memory size */
	if (nr <= mm->rss)
		mm->rss -= nr;
	else
		mm->rss = 0;

	/* kill the cache */
	mm->mmap_cache = NULL;

	return 0;
}

/*
 * Memory region remap system call.
 */
static unsigned long do_mremap(unsigned long old_address, size_t old_size, size_t new_size, int flags, unsigned long new_address)
{
	struct vm_area *vma, *vma_next;
	int ret = -EINVAL;
	int map_flags;

	/* check flags */
	if (flags & ~(MREMAP_FIXED | MREMAP_MAYMOVE))
		goto err;

	/* old address must be page aligned */
	if (old_address & ~PAGE_MASK)
		goto err;

	/* page align lengths */
	old_size = PAGE_ALIGN_UP(old_size);
	new_size = PAGE_ALIGN_UP(new_size);
	if (!new_size)
		goto err;

	if (flags & MREMAP_FIXED) {
		/* new address must be page aligned, in user space and movable */
		if (new_address & ~PAGE_MASK)
			goto err;
		if (!user_range_ok(new_address, new_size))
			goto err;
		if (!(flags & MREMAP_MAYMOVE))
			goto err;

		/* allow new_size == 0 only if new_size == old_size */
		if (!new_size && new_size != old_size)
			goto err;

		/* new memory region must not overlap old memory region */
		if (new_address <= old_address && new_address + new_size > old_address)
			goto err;
		if (old_address <= new_address && old_address + old_size > new_address)
			goto err;

		/* unmap new region */
		ret = do_munmap(new_address, new_size);
		if (ret && new_size)
			goto err;
	}

	/* shrinking remap */
	if (old_size >= new_size) {
		/* unmap pages */
		ret = do_munmap(old_address + new_size, old_size - new_size);
		if (ret && old_size != new_size)
			goto err;

		/* done */
		if (!(flags & MREMAP_FIXED) || new_address == old_address)
			return old_address;

		/* only remaining pages have to be moved */
		old_size = new_size;
	}

	/* find old memory region */
	ret = -EFAULT;
	vma = find_vma(current->mm, old_address);
	if (!vma || vma->vm_start > old_address)
		goto err;

	/* check old memory region size */
	if (old_size > vma->vm_end - old_address)
		goto err;

	/* try to grow old region */
	if (old_size == vma->vm_end - old_address
		&& !(flags & MREMAP_FIXED)
		&& new_address != old_address
		&& (old_size != new_size || !(flags & MREMAP_MAYMOVE))) {
			/* get next vma */
			vma_next = vma->vm_next;

			/* just expand old region */
			if (user_range_ok(old_address, new_size)
				&& (!vma_next || vma_next->vm_start - old_address >= new_size)) {
				vma->vm_end = old_address + new_size;
				return old_address;
			}
	}

	/* unable to shrink or exapand the area : create a new one */
	if (flags & MREMAP_MAYMOVE) {
		if (!(flags & MREMAP_FIXED)) {
			map_flags = 0;
			if (vma->vm_flags & VM_SHARED)
				map_flags |= MAP_SHARED;

			ret = get_unmapped_area(&new_address, new_size, map_flags);
			if (ret)
				goto err;
		}

		return move_vma(vma, old_address, old_size, new_address, new_size);
	}

err:
	return ret;
}

/*
 * Change memory protection.
 */
static int mprotect_fixup_all(struct vm_area *vma, uint16_t newflags, uint32_t newprot)
{
	vma->vm_flags = newflags;
	vma->vm_page_prot = newprot;
	return 0;
}

/*
 * Change memory protection (start of vma).
 */
static int mprotect_fixup_start(struct vm_area *vma, unsigned long end, uint16_t newflags, uint32_t newprot)
{
	struct vm_area *vma_new;

	/* create new memory region */
	vma_new = (struct vm_area *) kmalloc(sizeof(struct vm_area));
	if (!vma_new)
		return -ENOMEM;

	/* set new memory region */
	*vma_new = *vma;
	if (vma_new->vm_file)
		vma_new->vm_file->f_count++;
	vma_new->vm_flags = newflags;
	vma_new->vm_page_prot = newprot;

	/* split region */
	vma_new->vm_end = end;
	vma->vm_start = end;
	vma->vm_offset += vma->vm_start - vma_new->vm_start;

	/* open new memory region */
	if (vma_new->vm_ops && vma_new->vm_ops->open)
		vma_new->vm_ops->open(vma_new);

	/* insert new memory region */
	insert_vma(vma_new);

	return 0;
}

/*
 * Change memory protection (end of vma).
 */
static int mprotect_fixup_end(struct vm_area *vma, unsigned long start, uint16_t newflags, uint32_t newprot)
{
	struct vm_area *vma_new;

	/* create new memory region */
	vma_new = (struct vm_area *) kmalloc(sizeof(struct vm_area));
	if (!vma_new)
		return -ENOMEM;

	/* set new memory region */
	*vma_new = *vma;
	if (vma_new->vm_file)
		vma_new->vm_file->f_count++;
	vma_new->vm_flags = newflags;
	vma_new->vm_page_prot = newprot;

	/* split region */
	vma->vm_end = start;
	vma_new->vm_start = start;
	vma_new->vm_offset += vma_new->vm_start - vma->vm_start;

	/* open new memory region */
	if (vma_new->vm_ops && vma_new->vm_ops->open)
		vma_new->vm_ops->open(vma_new);

	/* insert new memory region */
	insert_vma(vma_new);

	return 0;
}

/*
 * Change memory protection (middle of vma).
 */
static int mprotect_fixup_middle(struct vm_area *vma, unsigned long start, unsigned long end, uint16_t newflags, uint32_t newprot)
{
	struct vm_area *left, *right;

	/* allocate left memory area */
	left = (struct vm_area *) kmalloc(sizeof(struct vm_area));
	if (!left)
		return -ENOMEM;

	/* allocate right memory area */
	right = (struct vm_area *) kmalloc(sizeof(struct vm_area));
	if (!right) {
		kfree(left);
		return -ENOMEM;
	}

	/* set left memory area */
	*left = *vma;
	left->vm_end = start;

	/* set right memory area */
	*right = *vma;
	right->vm_start = end;
	right->vm_offset += right->vm_start - left->vm_start;

	/* set middle memory area */
	vma->vm_start = start;
	vma->vm_end = end;
	vma->vm_offset += vma->vm_start - left->vm_start;
	vma->vm_flags = newflags;
	vma->vm_page_prot = newprot;

	/* update file reference count */
	if (vma->vm_file)
		vma->vm_file->f_count += 2;

	/* open new memory areas */
	if (vma->vm_ops && vma->vm_ops->open) {
		vma->vm_ops->open(left);
		vma->vm_ops->open(right);
	}

	/* insert new memory regions */
	insert_vma(left);
	insert_vma(right);

	return 0;
}

/*
 * Change memory protection (split memory region if needed).
 */
static int mprotect_fixup(struct vm_area *vma, unsigned long start, unsigned long end, uint16_t newflags)
{
	uint32_t newprot;
	int ret;

	/* nothing to do */
	if (vma->vm_flags == newflags)
		return 0;

	/* a shared mapping can't be made writable if file is not opened for writing */
	if (vma->vm_file && (newflags & VM_SHARED) && (newflags & VM_WRITE) && !(vma->vm_file->f_mode & FMODE_WRITE))
		return -EACCES;

	/* get new protection */
	newprot = protection_map[newflags & 0x0F];

	/* fix and split */
	if (vma->vm_start == start && vma->vm_end == end)
		ret = mprotect_fixup_all(vma, newflags, newprot);
	else if (vma->vm_start == start)
		ret = mprotect_fixup_start(vma, end, newflags, newprot);
	else if (vma->vm_end == end)
		ret = mprotect_fixup_end(vma, start, newflags, newprot);
	else
		ret = mprotect_fixup_middle(vma, start, end, newflags, newprot);

	/* change protection of pages already present */
	if (!ret)
		change_protection(current->mm->pgd, start, end, newprot);

	return ret;
}

/*
 * Memory region protect system call.
 */
int do_mprotect(unsigned long start, size_t size, int prot)
{
	unsigned long nstart, end, tmp;
	struct vm_area *vma, *next;
	uint16_t newflags;
	int ret = 0;

	/* address must be page aligned */
	if (start & ~PAGE_MASK)
		return -EINVAL;

	/* page align length */
	size = PAGE_ALIGN_UP(size);

	/* check protocol */
	if (prot & ~(PROT_READ | PROT_WRITE | PROT_EXEC))
		return -EINVAL;

	/* compute end address */
	end = start + size;
	if (end < start)
		return -EINVAL;

	/* empty region */
	if (end == start)
		return 0;

	/* find first memory region */
	vma = find_vma(current->mm, start);
	if (!vma || vma->vm_start > start)
		return -EFAULT;

	/* change memory regions */
	for (nstart = start;;) {
		/* compute new flags */
		newflags = prot | (vma->vm_flags & ~(PROT_READ | PROT_WRITE | PROT_EXEC));

		/* last memory region */
		if (vma->vm_end >= end) {
			ret = mprotect_fixup(vma, nstart, end, newflags);
			break;
		}

		/* protect memory region */
		tmp = vma->vm_end;
		next = vma->vm_next;
		ret = mprotect_fixup(vma, nstart, tmp, newflags);
		if (ret)
			break;

		/* go to next memory region */
		nstart = tmp;
		vma = next;

		/* hole or no more regions */
		if (!vma || vma->vm_start != nstart) {
			ret = -EFAULT;
			break;
		}
	}

	/* merge segments */
	merge_segments(current->mm, start, end);

	return ret;
}

/*
 * Truncate memory regions.
 */
void vmtruncate(struct inode *inode, off_t offset)
{
	off_t first = PAGE_ALIGN_UP(offset);
	unsigned long start, end;
	struct vm_area *vma;
	size_t len, diff;

	/* unmap pages (last partial page stays mapped) */
	for (vma = inode->i_mmap; vma != NULL; vma = vma->vm_next_share) {
		start = vma->vm_start;
		end = vma->vm_end;
		len = end - start;

		/* area fully affected ? */
		if (vma->vm_offset >= first) {
			zap_page_range(vma->vm_mm->pgd, start, len);
			continue;
		}

		/* area unaffected ? */
		if (first - vma->vm_offset >= (off_t) len)
			continue;

		/* area partially affected */
		diff = first - vma->vm_offset;
		start += diff;
		len -= diff;
		zap_page_range(vma->vm_mm->pgd, start, len);
	}

	/* truncate inode pages */
	truncate_inode_pages(inode, offset);
}

/*
 * Old mmap system call.
 */
int old_mmap(struct mmap_arg_struct *arg)
{
	struct file *filp = NULL;
	int ret;

	/* offset must be page aligned */
	if (arg->offset & ~PAGE_MASK)
		return -EINVAL;

	/* get file */
	if (!(arg->flags & MAP_ANONYMOUS)) {
		filp = fget(arg->fd);
		if (!filp)
			return -EBADF;
	}

	/* do mmap */
	down(&current->mm->mmap_sem);
	ret = do_mmap(filp, arg->addr, arg->len, arg->prot, arg->flags, arg->offset);
	up(&current->mm->mmap_sem);

	/* release file */
	if (filp)
		fput(filp);

	return ret;
}

/*
 * Memory map 2 system call.
 */
long sys_mmap2(unsigned long addr, size_t length, int prot, int flags, int fd, uint32_t pgoffset)
{
	struct file *filp = NULL;
	int ret;

	/* get file (fd is ignored for anonymous mappings) */
	if (!(flags & MAP_ANONYMOUS)) {
		filp = fget(fd);
		if (!filp)
			return -EBADF;
	}

	/* do mmap */
	down(&current->mm->mmap_sem);
	ret = do_mmap(filp, addr, length, prot, flags, (off_t) pgoffset * PAGE_SIZE);
	up(&current->mm->mmap_sem);

	/* release file */
	if (filp)
		fput(filp);

	return ret;
}

/*
 * Memory unmap system call.
 */
long sys_munmap(unsigned long addr, size_t length)
{
	int ret;

	down(&current->mm->mmap_sem);
	ret = do_munmap(addr, length);
	up(&current->mm->mmap_sem);

	return ret;
}

/*
 * Memory region remap system call.
 */
long sys_mremap(unsigned long old_address, size_t old_size, size_t new_size, int flags, unsigned long new_address)
{
	int ret;

	down(&current->mm->mmap_sem);
	ret = do_mremap(old_address, old_size, new_size, flags, new_address);
	up(&current->mm->mmap_sem);

	return ret;
}

/*
 * Madvise system call.
 */
long sys_madvise(unsigned long addr, size_t length, int advice)
{
	UNUSED(addr);
	UNUSED(length);
	UNUSED(advice);
	return 0;
}

/*
 * Mprotect system call.
 */
long sys_mprotect(unsigned long addr, size_t len, int prot)
{
	int ret;

	down(&current->mm->mmap_sem);
	ret = do_mprotect(addr, len, prot);
	up(&current->mm->mmap_sem);

	return ret;
}

/*
 * Change data segment end address.
 */
unsigned long sys_brk(unsigned long brk)
{
	unsigned long newbrk, oldbrk, ret;

	down(&current->mm->mmap_sem);

	/* current brk is asked */
	if (brk < current->mm->end_code)
		goto out;

	/* grow brk, without new page */
	newbrk = PAGE_ALIGN_UP(brk);
	oldbrk = PAGE_ALIGN_UP(current->mm->end_brk);
	if (oldbrk == newbrk)
		goto set_brk;

	/* shrink brk */
	if (brk <= current->mm->end_brk) {
		if (do_munmap(newbrk, oldbrk - newbrk) == 0)
			goto set_brk;
		goto out;
	}

	/* check against existing mapping */
	if (find_vma_intersection(current->mm, oldbrk, newbrk + PAGE_SIZE))
		goto out;

	/* map new pages */
	if (do_mmap(NULL, oldbrk, newbrk - oldbrk, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_FIXED, 0) != oldbrk)
		goto out;
set_brk:
	current->mm->end_brk = brk;
out:
	ret = current->mm->end_brk;
	up(&current->mm->mmap_sem);
	return ret;
}

/*
 * Determine wether pages are resident in memory.
 */
long sys_mincore(unsigned long addr, size_t len, unsigned char *vec)
{
	UNUSED(addr);
	UNUSED(len);
	UNUSED(vec);
	return 0;
}
