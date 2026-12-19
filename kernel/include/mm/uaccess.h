#ifndef _UACCESS_H_
#define _UACCESS_H_

#include <proc/sched.h>
#include <mm/mm.h>
#include <stderr.h>

#define VERIFY_READ		0
#define VERIFY_WRITE		1

#define KERNEL_DS		(~0UL)			/* kernel : whole address space */
#define USER_DS			UMAP_END		/* user : user ranges only */

#define USER_STACK_BOTTOM	(USTACK_START - USTACK_LIMIT)

#define get_fs()		(current->thread.addr_limit)
#define set_fs(limit)		(current->thread.addr_limit = (limit))
#define segment_eq(a, b)	((a) == (b))

/*
 * Copy from/to user space, defined by the architecture. Returns 0, or n if the copy failed.
 * On a bad address, page fault handler jumps to __copy_user_fault (which must follow __copy_user).
 */
extern char __copy_user_fault[];
unsigned long __copy_user(void *to, const void *from, unsigned long n);

/*
 * Is [addr, addr + size[ inside the user address space ?
 */
static inline int user_range_ok(unsigned long addr, size_t size)
{
	unsigned long end = addr + size;

	/* check overflow */
	if (end < addr)
		return 0;

	/* user code, data and heap : ok */
	if (addr >= USER_START && end <= UMAP_END)
		return 1;

	/* user stack : ok */
	if (addr >= USER_STACK_BOTTOM && end <= USTACK_START)
		return 1;

	return 0;
}

/*
 * Check if a pointer given by user space may be accessed by the kernel.
 */
static inline int access_ok(const void *addr, size_t size)
{
	unsigned long a = (unsigned long) addr;

	/* kernel pointers allowed : only check overflow */
	if (segment_eq(get_fs(), KERNEL_DS))
		return a + size >= a;

	return user_range_ok(a, size);
}

/*
 * Copy from user space.
 */
static inline unsigned long copy_from_user(void *to, const void *from, unsigned long n)
{
	if (!access_ok(from, n)) {
		memset(to, 0, n);
		return n;
	}

	return __copy_user(to, from, n);
}

/*
 * Copy to user space.
 */
static inline unsigned long copy_to_user(void *to, const void *from, unsigned long n)
{
	if (!access_ok(to, n))
		return n;

	return __copy_user(to, from, n);
}

/*
 * Zero a user buffer.
 */
static inline unsigned long clear_user(void *to, unsigned long n)
{
	if (!access_ok(to, n))
		return n;

	memset(to, 0, n);
	return 0;
}

/*
 * Copy a NULL terminated string from user space.
 */
static inline long strncpy_from_user(char *dst, const char *src, long count)
{
	long i;

	for (i = 0; i < count; i++) {
		if (!access_ok(src + i, 1))
			return -EFAULT;

		dst[i] = src[i];
		if (!dst[i])
			return i;
	}

	return count;
}

/*
 * Get the length of a user string.
 */
static inline long strnlen_user(const char *s, long n)
{
	long i;

	for (i = 0; i < n; i++) {
		if (!access_ok(s + i, 1))
			return 0;

		if (!s[i])
			return i + 1;
	}

	return n + 1;
}

/*
 * Get/put a single value.
 */
#define get_user(x, ptr)									\
	({											\
		__typeof__(*(ptr) + 0) __gu_val;						\
		int __gu_err = copy_from_user(&__gu_val, (ptr), sizeof(*(ptr))) ? -EFAULT : 0;	\
		(x) = __gu_val;									\
		__gu_err;									\
	})

#define put_user(x, ptr)									\
	({											\
		__typeof__(*(ptr)) __pu_val = (x);						\
		copy_to_user((ptr), &__pu_val, sizeof(*(ptr))) ? -EFAULT : 0;			\
	})


int verify_area(int type, const void *addr, size_t size);
char *getname(const char *filename);
void putname(char *name);

#endif
