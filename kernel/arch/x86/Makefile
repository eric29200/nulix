# code shared by i386 and x86_64 is in arch/x86, specific one in arch/x86/$(ARCH) (and headers in include/arch/x86, include/arch/x86/$(ARCH))
ARCH_DIRS	= arch/x86 arch/x86/$(ARCH)

include arch/x86/$(ARCH)/Makefile

ARCH_CFLAGS	+= -DCONFIG_PCI
ARCH_DRIVERS	= $(PCI_DRIVERS) $(PC_DRIVERS)
