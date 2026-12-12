
#ifndef _SEMAPHORE_H_
#define _SEMAPHORE_H_

#include <proc/sched.h>
#include <x86/interrupt.h>

/*
 * Semaphore structure.
 */
struct semaphore {
	int 			count;
	struct wait_queue_head	wait;
};

/*
 * Init a semaphore.
 */
static inline void init_semaphore(struct semaphore *sem, int count)
{
	sem->count = count;
	init_waitqueue_head(&sem->wait);
}

/*
 * Release a semaphore.
 */
static inline void up(struct semaphore *sem)
{
	unsigned long flags;

	if (!sem)
		return;

	irq_save(flags);
	sem->count++;
	wake_up(&sem->wait);
	irq_restore(flags);
}

/*
 * Acquire a semaphore.
 */
static inline void down(struct semaphore *sem)
{
	unsigned long flags;

	if (!sem)
		return;

	irq_save(flags);
	while (sem->count <= 0)
		sleep_on(&sem->wait);
	sem->count--;
	irq_restore(flags);
}

#endif
