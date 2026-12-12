#include <proc/tqueue.h>
#include <proc/softirq.h>
#include <x86/interrupt.h>
#include <x86/bitops.h>

/* predefined task queues */
DECLARE_TASK_QUEUE(tq_timer);
DECLARE_TASK_QUEUE(tq_immediate);

/*
 * Queue a task.
 */
int queue_task(struct tqueue *tqueue, task_queue *list)
{
	unsigned long flags;
	int ret = 0;

	irq_save(flags);

	if (!test_and_set_bit(&tqueue->sync, 0)) {
		list_add_tail(&tqueue->list, list);
		ret = 1;
	}

	irq_restore(flags);

	return ret;
}

/*
 * Unqueue a task.
 */
int unqueue_task(struct tqueue *tqueue)
{
	unsigned long flags;
	int ret = 0;

	irq_save(flags);

	if (test_and_clear_bit(&tqueue->sync, 0)) {
		list_del(&tqueue->list);
		ret = 1;
	}

	irq_restore(flags);

	return ret;
}

 /*
 * Run a task queue.
  */
void run_task_queue(task_queue *list)
{
	void (*routine)(void *);
 	struct tqueue *tqueue;
	unsigned long flags;
	LIST_HEAD(run_list);
	void *data;

	irq_save(flags);

	/* nothing to do */
	if (list_empty(list))
		goto out;

	/* move all queued tasks to a private list : tasks queued while running will run next time */
	run_list.next = list->next;
	run_list.prev = list->prev;
	run_list.next->prev = &run_list;
	run_list.prev->next = &run_list;
	INIT_LIST_HEAD(list);

	/* run tasks (with interrupts enabled) */
	while (!list_empty(&run_list)) {
		tqueue = list_first_entry(&run_list, struct tqueue, list);
 		list_del(&tqueue->list);
		routine = tqueue->routine;
		data = tqueue->data;
		tqueue->sync = 0;

		irq_restore(flags);
		if (routine)
			routine(data);
		irq_save(flags);
 	}

out:
	irq_restore(flags);
}

/*
 * Timer task queue bottom half.
 */
static void tqueue_bh()
{
	run_task_queue(&tq_timer);
}

/*
 * Immediate task queue bottom half.
 */
static void immediate_bh()
{
	run_task_queue(&tq_immediate);
}

/*
 * Init task queues.
 */
void init_task_queues()
{
	init_bh(TQUEUE_BH, tqueue_bh);
	init_bh(IMMEDIATE_BH, immediate_bh);
}