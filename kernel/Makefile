ARCH		?= i386
CC		= gcc
LD		= ld
OBJCOPY		= objcopy
KERNEL		= kernel.bin
HEADER_PATH	= include

ifeq ($(ARCH), i386)
	ARCH_CFLAGS	= -m32
	LD_EMUL		= elf_i386
	OBJ_FORMAT	= elf32-i386
	OBJ_ARCH	= i386
else ifeq ($(ARCH), x86_64)
	ARCH_CFLAGS	= -m64 -mno-red-zone -mno-mmx -mno-sse -mno-sse2 -fno-pic -fno-pie
	LD_EMUL		= elf_x86_64
	OBJ_FORMAT	= elf64-x86-64
	OBJ_ARCH	= i386:x86-64
else
	$(error ARCH non supportee : $(ARCH) (i386 ou x86_64))
endif

LDSCRIPT	= $(if $(wildcard link-$(ARCH).ld), link-$(ARCH).ld, link.ld)
C_SOURCES 	= $(wildcard */*.c */*/*.c)
AS_SOURCES 	= $(wildcard */*.S)
PSF_SOURCES 	= $(wildcard */*.psf)
OBJS 		= ${C_SOURCES:.c=.o} ${AS_SOURCES:.S=.o} ${PSF_SOURCES:.psf=.o}
CFLAGS		= $(ARCH_CFLAGS) -nostdlib -nostdinc -fno-builtin -fno-stack-protector -nostartfiles -nodefaultlibs -Wall -Wextra -I$(HEADER_PATH) -D__KERNEL__ -g -O3
LDFLAGS		= -N -T $(LDSCRIPT) -m $(LD_EMUL) -z noexecstack
LIBGCC		= -L$(shell dirname `$(CC) $(CFLAGS) -print-libgcc-file-name`) -lgcc

.PHONY: all clean

all: $(KERNEL)

%.o: %.psf
	$(OBJCOPY) -O $(OBJ_FORMAT) -B $(OBJ_ARCH) -I binary $< $@

%.o: %.c
	${CC} ${CFLAGS} -c $< -o $@

%.o: %.S
	${CC} ${CFLAGS} -c $< -o $@

$(KERNEL): $(OBJS)
	$(LD) $(LDFLAGS) -o $@ $^ $(LIBGCC)

clean:
	rm -f *.o */*.o */*/*.o $(KERNEL)
