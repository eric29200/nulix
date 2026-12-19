#include <asm/uaccess.h>

/*
 * Check if a user memory range can be accessed.
 */
int verify_area(int type, const void *addr, size_t size)
{
	unsigned long start = (unsigned long) addr, end;
	struct vm_area *vma, *next;

	/* nothing to check */
	if (!size)
		return 0;

	/* check address limit */
	if (!access_ok(addr, size))
		return -EFAULT;

	/* kernel pointer : no memory region to check */
	if (!user_range_ok(start, size))
		return 0;

	/* find first memory region */
	vma = find_vma(current->mm, start);
	if (!vma)
		return -EFAULT;

	/* start is below the region : only allowed for the stack */
	if (vma->vm_start > start) {
		if (!(vma->vm_flags & VM_GROWSDOWN))
			return -EFAULT;
		if (vma->vm_end - (start & PAGE_MASK) > USTACK_LIMIT)
			return -EFAULT;
	}

	/* check all regions */
	end = start + size;
	for (;;) {
		/* check permissions */
		if (type == VERIFY_WRITE && !(vma->vm_flags & VM_WRITE))
			return -EFAULT;
		if (type == VERIFY_READ && !(vma->vm_flags & (VM_READ | VM_EXEC)))
			return -EFAULT;

		/* end of range */
		if (vma->vm_end >= end)
			return 0;

		/* next region must be contiguous */
		next = vma->vm_next;
		if (!next || next->vm_start != vma->vm_end)
			return -EFAULT;

		vma = next;
	}
}

/*
 * Copy a path name from user space into kernel space.
 */
char *getname(const char *filename)
{
	char *name;
	long len;

	/* allocate a buffer */
	name = (char *) kmalloc(PATH_MAX);
	if (!name)
		return ERR_PTR(-ENOMEM);

	/* copy path */
	len = strncpy_from_user(name, filename, PATH_MAX);
	if (len < 0) {
		kfree(name);
		return ERR_PTR(len);
	}

	/* path too long */
	if (len >= PATH_MAX) {
		kfree(name);
		return ERR_PTR(-ENAMETOOLONG);
	}

	return name;
}

/*
 * Release a pathname allocated by getname().
 */
void putname(char *name)
{
	kfree(name);
}
