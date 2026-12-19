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

# defines ARCH_DIRS (directories of the architecture code), ARCH_CFLAGS, ARCH_LDFLAGS, OBJ_FORMAT and OBJ_ARCH (objcopy target)
include arch/$(SRCARCH)/Makefile

HEADER_PATH	= -Iinclude $(ARCH_DIRS:%=-I%/include)
CFLAGS		= -nostdlib -nostdinc -fno-builtin -fno-stack-protector -nostartfiles -nodefaultlibs -Wall -Wextra $(HEADER_PATH) -D__KERNEL__ -g -O3 $(ARCH_CFLAGS)
LDFLAGS		= -N $(ARCH_LDFLAGS)

C_SOURCES 	= $(filter-out arch/%, $(wildcard */*.c */*/*.c)) $(wildcard $(ARCH_DIRS:%=%/*.c))
AS_SOURCES 	= $(wildcard $(ARCH_DIRS:%=%/*.S))
PSF_SOURCES 	= $(wildcard */*.psf)
OBJS 		= $(addprefix $(BUILD_DIR)/, ${C_SOURCES:.c=.o} ${AS_SOURCES:.S=.o} ${PSF_SOURCES:.psf=.o})
LIBGCC		= -L$(shell dirname `$(CC) $(CFLAGS) -print-libgcc-file-name`) -lgcc

$(KERNEL): $(OBJS)
	$(LD) $(LDFLAGS) -o $@ $^ $(LIBGCC)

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
