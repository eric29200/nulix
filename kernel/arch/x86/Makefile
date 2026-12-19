# code and headers shared by i386 and x86_64 are in arch/x86, specific ones in arch/x86/$(ARCH)
ARCH_DIRS	= arch/x86 arch/x86/$(ARCH)

include arch/x86/$(ARCH)/Makefile

ARCH_CFLAGS	+= -DCONFIG_PCI
ARCH_DRIVERS	= $(PCI_DRIVERS) $(PC_DRIVERS)
