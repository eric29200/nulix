#include <proc/softirq.h>
#include <proc/sched.h>
#include <stdio.h>

#define MAX_BH_LOOPS		10

/* bottom halves */
uint32_t bh_active = 0;
uint32_t bh_mask = 0;
void (*bh_base[NR_BHS])();
static int bh_mask_count[NR_BHS];

/* interrupt context state */
volatile int local_irq_count = 0;
volatile int local_bh_count = 0;
volatile int local_bh_running = 0;

/*
 * Install a bottom half.
 */
void init_bh(int nr, void (*routine)())
{
	unsigned long flags;

	irq_save(flags);
	bh_base[nr] = routine;
	bh_mask_count[nr] = 0;
	set_bit(&bh_mask, nr);
	irq_restore(flags);
}

/*
 * Remove a bottom half.
 */
void remove_bh(int nr)
{
	unsigned long flags;

	irq_save(flags);
	clear_bit(&bh_mask, nr);
	clear_bit(&bh_active, nr);
	bh_base[nr] = NULL;
	irq_restore(flags);
}

/*
 * Disable a bottom half. It is still marked, but won't run until enabled again.
 */
void disable_bh(int nr)
{
	unsigned long flags;

	irq_save(flags);
	clear_bit(&bh_mask, nr);
	bh_mask_count[nr]++;
	irq_restore(flags);
}

/*
 * Enable a bottom half.
 */
void enable_bh(int nr)
{
	unsigned long flags;

	irq_save(flags);
	if (bh_mask_count[nr] > 0 && !--bh_mask_count[nr])
		set_bit(&bh_mask, nr);
	irq_restore(flags);
}

/*
 * Enable bottom halves (disabled by start_bh_atomic()) and run the pending ones if possible.
 */
void end_bh_atomic()
{
	unsigned long flags;

	__asm__ __volatile__("": : :"memory");
	local_bh_count--;

	/* run pending bottom halves now (only if the caller has interrupts enabled) */
	if (!local_bh_count && !local_irq_count && bh_pending()) {
		__save_flags(flags);
		if (flags & EFLAGS_IF) {
			irq_disable();
			do_bottom_half();
			irq_enable();
		}
	}
}

/*
 * Run active bottom halves.
 *
 * Must be called with interrupts disabled, at a point where it's safe to enable them :
 * bottom halves run with interrupts enabled. Returns with interrupts disabled.
 */
void do_bottom_half()
{
	uint32_t active;
	int nr, loops;

	/* in interrupt handler, bottom half already running or bottom halves disabled */
	if (local_irq_count || local_bh_count)
		return;

	/* bottom halves are serialized */
	local_bh_count++;
	local_bh_running = 1;

	/* run bottom halves (a bottom half can mark another one, so loop) */
	for (loops = 0; loops < MAX_BH_LOOPS; loops++) {
		/* get and clear active bottom halves (interrupts are disabled) */
		active = bh_active & bh_mask;
		if (!active)
			break;
		bh_active &= ~active;

		/* run bottom halves with interrupts enabled */
		irq_enable();
		for (nr = 0; active; nr++, active >>= 1)
			if ((active & 1) && bh_base[nr])
				bh_base[nr]();
		irq_disable();
	}

	local_bh_running = 0;
	local_bh_count--;
}