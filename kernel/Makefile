ARCH		?= i386
CC		= gcc
LD		= ld
OBJCOPY		= objcopy
BUILD_DIR	= build/$(ARCH)
KERNEL		= $(BUILD_DIR)/kernel.bin
HEADER_PATH	= include
CFLAGS		= -nostdlib -nostdinc -fno-builtin -fno-stack-protector -mgeneral-regs-only -nostartfiles -nodefaultlibs -Wall -Wextra -I$(HEADER_PATH) -D__KERNEL__ -g -O3
LDFLAGS		= -N

ifeq ($(ARCH), i386)
	CFLAGS		+= -m32
	LDFLAGS		+= -T link_32.ld -m elf_i386
	PSF_FORMAT	= elf32-i386
	OTHER_ARCH	= %_64.c %_64.S
else ifeq ($(ARCH), x86_64)
	CFLAGS		+= -m64 -fno-pie -mcmodel=kernel -mno-red-zone -fno-asynchronous-unwind-tables
	LDFLAGS		+= -T link_64.ld -m elf_x86_64 -z max-page-size=4096
	PSF_FORMAT	= elf64-x86-64
	OTHER_ARCH	= %_32.c %_32.S
else
	$(error Unknown architecture "$(ARCH)")
endif


C_SOURCES 	= $(filter-out $(OTHER_ARCH), $(wildcard */*.c */*/*.c))
AS_SOURCES 	= $(filter-out $(OTHER_ARCH), $(wildcard */*.S))
PSF_SOURCES 	= $(wildcard */*.psf)
OBJS 		= $(addprefix $(BUILD_DIR)/, ${C_SOURCES:.c=.o} ${AS_SOURCES:.S=.o} ${PSF_SOURCES:.psf=.o})
LIBGCC		= -L$(shell dirname `$(CC) $(CFLAGS) -print-libgcc-file-name`) -lgcc

$(KERNEL): $(OBJS)
	$(LD) $(LDFLAGS) -o $@ $^ $(LIBGCC)

$(BUILD_DIR)/%.o: %.psf
	@mkdir -p $(@D)
	$(OBJCOPY) -O $(PSF_FORMAT) -B i386 -I binary $< $@

$(BUILD_DIR)/%.o: %.c
	@mkdir -p $(@D)
	${CC} ${CFLAGS} -MMD -c $< -o $@

$(BUILD_DIR)/%.o: %.S
	@mkdir -p $(@D)
	${CC} ${CFLAGS} -MMD -c $< -o $@

# headers dependencies
-include $(OBJS:.o=.d)

clean:
	rm -rf build
	rm -f *.o */*.o */*/*.o kernel.bin
