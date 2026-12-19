#ifndef _KERNEL_H_
#define _KERNEL_H_

/* defined in init/kmain.c, called by the architecture at boot */
void set_command_line(const char *command_line);
void kmain();

#endif
