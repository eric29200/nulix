#ifndef _WAIT_H_
#define _WAIT_H_

#include <stddef.h>
#include <lib/list.h>

#define WNOHANG					1
#define WUNTRACED				2
#define WSTOPPED				2
#define WEXITED					4
#define WCONTINUED				8
#define WNOWAIT					0x1000000

#define WAIT_QUEUE_HEAD_INITIALIZER(name)	{ .task_list = { &(name).task_list, &(name).task_list }, }
#define DECLARE_WAIT_QUEUE_HEAD(name)		struct wait_queue_head name = WAIT_QUEUE_HEAD_INITIALIZER(name)

/*
 * Wait queue callback.
 */
struct task;
struct wait_queue;
typedef int (*wait_queue_func_t)(struct wait_queue *);

/*
 * Wait queue head.
 */
struct wait_queue_head {
	struct list_head		task_list;
};

/*
 * Wait queue.
 */
struct wait_queue {
	struct task *			task;
	wait_queue_func_t		func;
	struct list_head		task_list;
};

void init_waitqueue_head(struct wait_queue_head *wq);
void init_waitqueue_entry(struct wait_queue *wait, struct task *task);
void init_waitqueue_func_entry(struct wait_queue *q, wait_queue_func_t func);
void add_wait_queue(struct wait_queue_head *head, struct wait_queue *wait);
void remove_wait_queue(struct wait_queue *wait);
void release_wait_queue(struct wait_queue_head *head);
void sleep_on(struct wait_queue_head *wq);
time_t sleep_on_timeout(struct wait_queue_head *wq, time_t timeout);
void wake_up(struct wait_queue_head *wq);

#endif
