ARCH		?= i386
KERNEL		= kernel/build/$(ARCH)/kernel.bin
ISO		= nulix.iso
NJOBS		= $(shell nproc)
MEM_SIZE	= 3G
DISK1		= hda-$(ARCH).img
QEMU		= kvm
BOCHS_CONF	= bochs.conf
args		= `arg="$(filter-out $@,$(MAKECMDGOALS))" && echo $${arg:-${1}}`

export ARCH

.PHONY: all kernel_compile run bochs toolchain port clean

all: run

kernel_compile:
	make -j$(NJOBS) -C kernel ARCH=$(ARCH)
	cp $(KERNEL) iso/boot/
	grub-mkrescue -o $(ISO) iso

run: kernel_compile
	$(QEMU)											\
		-m $(MEM_SIZE)									\
		-serial stdio 									\
		-boot order=d 									\
		-drive file=$(DISK1),if=none,format=raw,id=disk1				\
		-device ide-hd,drive=disk1,bus=ide.0,unit=0					\
		-drive file=$(ISO),if=none,format=raw,id=cdrom1					\
		-device ide-cd,drive=cdrom1,bus=ide.1,unit=0					\
		-netdev user,id=nulix_net,net=192.168.1.0/24,host=192.168.1.2,dns=192.168.1.1	\
		-device rtl8139,netdev=nulix_net,id=nulix_nic					\
		-object filter-dump,id=f1,netdev=nulix_net,file=./traffic.pcap			\
		-object rng-random,filename=/dev/urandom,id=rng0				\
		-device virtio-rng-pci,rng=rng0,vectors=2					\
		-fsdev local,id=hostshare,path=/home/eric/tmp,security_model=passthrough	\
		-device virtio-9p-pci,fsdev=hostshare,mount_tag=hostshare			\
		-audiodev pa,id=audio0								\
		-machine pcspk-audiodev=audio0

bochs: kernel_compile
	bochs -q -f $(BOCHS_CONF) 'ata0-master: type=disk, path="$(DISK1)", mode=flat'

%:
	@:

toolchain:
	./scripts/build_toolchain.sh

port:
	./ports/install.sh $(call args)
	./scripts/create_rootfs.sh

clean:
	make clean -C kernel
	rm -f $(ISO)
