#ifndef _TQUEUE_H_
#define _TQUEUE_H_

#include <lib/list.h>
#include <stddef.h>

/*
 * Task queues : a task queue is a list of routines to run later.
 */
typedef struct list_head task_queue;

#define DECLARE_TASK_QUEUE(q)		LIST_HEAD(q)

/*
 * Task queue element.
 */
struct tqueue {
	uint32_t		sync;
	void			(*routine)(void *);
	void *			data;
	struct list_head	list;
};

extern task_queue tq_timer;
extern task_queue tq_immediate;

int queue_task(struct tqueue *tqueue, task_queue *list);
int unqueue_task(struct tqueue *tqueue);
void run_task_queue(task_queue *list);
void init_task_queues();

/*
 * Init a task queue element.
 */
static inline void INIT_TQUEUE(struct tqueue *tqueue, void (*routine)(void *), void *data)
{
	tqueue->sync = 0;
	tqueue->routine = routine;
	tqueue->data = data;
	INIT_LIST_HEAD(&tqueue->list);
}

#endif