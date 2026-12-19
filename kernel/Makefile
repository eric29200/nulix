ARCH		?= i386
CROSS_COMPILE	?=
CC		= $(CROSS_COMPILE)gcc
LD		= $(CROSS_COMPILE)ld
OBJCOPY		= $(CROSS_COMPILE)objcopy
BUILD_DIR	= build/$(ARCH)
KERNEL		= $(BUILD_DIR)/kernel.bin

# directory of the architecture code (one directory can build several architectures)
ifeq ($(ARCH), i386)
SRCARCH		= x86
else ifeq ($(ARCH), x86_64)
SRCARCH		= x86
else
$(error Unknown architecture "$(ARCH)")
endif

# drivers only built if the architecture asks for them (in ARCH_DRIVERS)
PCI_DRIVERS	= drivers/pci/pci.c drivers/net/rtl8139.c drivers/virtio/virtio.c drivers/virtio/virtio_rng.c net/9p/trans_virtio.c	\
		  drivers/block/ide.c drivers/block/ide_hd.c drivers/block/ide_cd.c drivers/block/ide_dma.c
PC_DRIVERS	= drivers/block/floppy.c drivers/char/pc_keyboard.c drivers/char/pc_speaker.c drivers/char/mouse.c drivers/char/serial.c	\
		  drivers/video/fb_text.c

# defines ARCH_DIRS (directories of the architecture code, headers are in the same directories of include/), ARCH_CFLAGS, ARCH_LDFLAGS, ARCH_DRIVERS, OBJ_FORMAT and OBJ_ARCH (objcopy target)
include arch/$(SRCARCH)/Makefile

HEADER_PATH	= -Iinclude $(ARCH_DIRS:%=-I$(BUILD_DIR)/include/%)
CFLAGS		= -nostdlib -nostdinc -fno-builtin -fno-stack-protector -nostartfiles -nodefaultlibs -Wall -Wextra $(HEADER_PATH) -D__KERNEL__ -g -O3 $(ARCH_CFLAGS)
LDFLAGS		= -N $(ARCH_LDFLAGS)

SKIP_DRIVERS	= $(filter-out $(ARCH_DRIVERS), $(PCI_DRIVERS) $(PC_DRIVERS))
C_SOURCES 	= $(filter-out arch/% $(SKIP_DRIVERS), $(wildcard */*.c */*/*.c)) $(wildcard $(ARCH_DIRS:%=%/*.c))
AS_SOURCES 	= $(wildcard $(ARCH_DIRS:%=%/*.S))
PSF_SOURCES 	= $(wildcard */*.psf)
OBJS 		= $(addprefix $(BUILD_DIR)/, ${C_SOURCES:.c=.o} ${AS_SOURCES:.S=.o} ${PSF_SOURCES:.psf=.o})
LIBGCC		= -L$(shell dirname `$(CC) $(CFLAGS) -print-libgcc-file-name`) -lgcc

$(KERNEL): $(OBJS)
	$(LD) $(LDFLAGS) -o $@ $^ $(LIBGCC)

# <asm/...> = headers of the architecture : "asm" links to include/arch/... are created in build directory
ASM_LINKS	= $(ARCH_DIRS:%=$(BUILD_DIR)/include/%/asm)
$(OBJS): | $(ASM_LINKS)

$(ASM_LINKS): $(BUILD_DIR)/include/%/asm:
	@mkdir -p $(@D)
	ln -sfnr include/$* $@

$(BUILD_DIR)/%.o: %.psf
	@mkdir -p $(@D)
	$(OBJCOPY) -O $(OBJ_FORMAT) -B $(OBJ_ARCH) -I binary $< $@

$(BUILD_DIR)/%.o: %.c
	@mkdir -p $(@D)
	${CC} ${CFLAGS} -MMD -MP -c $< -o $@

$(BUILD_DIR)/%.o: %.S
	@mkdir -p $(@D)
	${CC} ${CFLAGS} -MMD -MP -c $< -o $@

# headers dependencies
-include $(OBJS:.o=.d)

clean:
	rm -rf build
	rm -f *.o */*.o */*/*.o kernel.bin
