#include <drivers/char/keyboard.h>
#include <interrupt.h>
#include <asm/io.h>

#define KEYBOARD_IRQ			1
#define KEYBOARD_PORT			0x60
#define KEYBOARD_ACK			0x61

/*
 * Scan keyboard key.
 */
static uint8_t scan_key()
{
	uint8_t code, value;

	/* get code and value */
	code = inb(KEYBOARD_PORT);
	value = inb(KEYBOARD_ACK);

	/* ack keyboard value */
	outb(KEYBOARD_ACK, value | 0x80);
	outb(KEYBOARD_ACK, value);

	return code;
}

/*
 * Keyboard interrupt handler.
 */
static void keyboard_handler(struct registers *regs)
{
	/* unused registers */
	UNUSED(regs);

	/* queue scan code : it will be handled later */
	keyboard_queue_scancode(scan_key());
}

/*
 * Init PC keyboard.
 */
int init_pc_keyboard()
{
	return request_irq(KEYBOARD_IRQ, keyboard_handler, 0, "keyboard", NULL);
}
