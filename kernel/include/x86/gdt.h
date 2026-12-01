#ifndef _GDT_H_
#define _GDT_H_

#include <x86/descriptor.h>
#include <x86/segment.h>

/* defined in x86/descriptor.s */
extern void gdt_flush(unsigned long);
extern void tss_flush(unsigned long);

void init_gdt();
void gdt_write_entry(size_t id, struct desc_struct *entry);
void gdt_read_entry(size_t id, struct desc_struct *entry);
void load_tss(unsigned long esp0);

#endif
