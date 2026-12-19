#include <interrupt.h>
#include <asm/io.h>
#include <kernel.h>

#define KEYBOARD_STATUS			0x64
#define KEYBOARD_RESET			0xFE

/*
 * Restart the machine.
 */
void machine_restart()
{
	uint8_t out;

	/* disable interrupts */
	irq_disable();

	/* clear keyboard buffer */
	out = 0x02;
	while (out & 0x02)
		out = inb(KEYBOARD_STATUS);

	/* pulse CPU reset line */
	outb(KEYBOARD_STATUS, KEYBOARD_RESET);
	halt();
}
