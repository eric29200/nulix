#ifndef _SOFTIRQ_H_
#define _SOFTIRQ_H_

#include <x86/interrupt.h>
#include <x86/bitops.h>
#include <stddef.h>

#define NR_BHS		32

/*
 * Bottom halves numbers (= priority: lower runs first).
 */
enum {
	TIMER_BH = 0,
	CONSOLE_BH,
	TQUEUE_BH,
	SERIAL_BH,
	NET_BH,
	IMMEDIATE_BH,
	KEYBOARD_BH,
};

/* bottom halves state */
extern uint32_t bh_active;
extern uint32_t bh_mask;
extern void (*bh_base[NR_BHS])();

/* interrupt context state */
extern volatile int local_irq_count;
extern volatile int local_bh_count;
extern volatile int local_bh_running;

#define in_irq()		(local_irq_count != 0)
#define in_softirq()		(local_bh_running != 0)
#define in_interrupt()		(in_irq() || in_softirq())

void init_bh(int nr, void (*routine)());
void remove_bh(int nr);
void disable_bh(int nr);
void enable_bh(int nr);
void end_bh_atomic();
void do_bottom_half();

/*
 * Mark a bottom half : it will run asap.
 */
static inline void mark_bh(int nr)
{
	set_bit(&bh_active, nr);
}

/*
 * Are there active bottom halves ?
 */
static inline int bh_pending()
{
	return (bh_active & bh_mask) != 0;
}

/*
 * Disable bottom halves.
 */
static inline void start_bh_atomic()
{
	local_bh_count++;
	__asm__ __volatile__("": : :"memory");
}

#endif