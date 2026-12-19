#include <drivers/char/console.h>
#include <asm/io.h>

#define PIT_FREQUENCY			1193180

/*
 * Make a sound, or stop it if hz = 0.
 */
static void pc_speaker_sound(uint32_t hz)
{
	uint32_t count;

	/* stop sound */
	if (!hz) {
		outb(0x61, inb(0x61) & 0xFC);
		return;
	}

	/* enable counter 2 */
	outb(0x61, inb(0x61) | 3);

	/* set command for counter 2, 2 byte write */
	outb(0x43, 0xB6);

	/* select desired HZ */
	count = PIT_FREQUENCY / hz;
	outb(0x42, count & 0xFF);
	outb(0x42, (count >> 8) & 0xFF);
}

/*
 * Init PC speaker.
 */
void init_pc_speaker()
{
	speaker_sound = pc_speaker_sound;
}
