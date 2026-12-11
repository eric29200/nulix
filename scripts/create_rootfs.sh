#!/bin/bash

DISK=hda.img
DISK_TMP=hda.new.img
DISK_SIZE=2500M

if [[ `basename $PWD` != "nulix" ]]; then
	echo "This script must be run from main/root directory"
	exit 1
fi

# stop on first error, and always unmount/detach the disk
set -e
LOOP_DEVICE=""
function cleanup() {
	if mountpoint -q tmp; then
		sudo umount tmp
	fi
	if [[ -n $LOOP_DEVICE ]]; then
		sudo losetup -d $LOOP_DEVICE
	fi
	rm -f $DISK_TMP
}
trap cleanup EXIT

# create disk (the current one is only replaced at the end)
rm -f $DISK_TMP
qemu-img create -f raw $DISK_TMP $DISK_SIZE

# mount device
LOOP_DEVICE=`sudo losetup -Pf --show $DISK_TMP`

# create partition table
sudo parted --script $LOOP_DEVICE mklabel msdos
sudo parted --script $LOOP_DEVICE mkpart primary ext2 1MiB 2GiB
sudo parted --script $LOOP_DEVICE mkpart primary linux-swap 2GiB 100%

# create file systems
sudo mkfs.ext2 ${LOOP_DEVICE}p1
sudo mkswap ${LOOP_DEVICE}p2

# mount disk
mkdir -p tmp
sudo mount ${LOOP_DEVICE}p1 tmp

# create root folders
sudo mkdir -p tmp/etc
sudo mkdir -p tmp/dev/pts tmp/dev/shm
sudo mkdir -p tmp/proc
sudo mkdir -p tmp/mnt/cdrom tmp/mnt/9p
sudo mkdir -p tmp/tmp
sudo mkdir -p tmp/run
sudo mkdir -p tmp/var/log tmp/var/empty
sudo mkdir -p tmp/srv/ftp
sudo ln -s /run tmp/var/run

# populate disk
sudo cp -R musl/musl-install/i386-linux-musl/lib tmp/
sudo cp -R musl/musl-install/i386-linux-musl/share tmp/
sudo cp -R musl/musl-install/i386-linux-musl/usr tmp/
sudo cp -R musl/musl-install/i386-linux-musl/include tmp/usr/
sudo rm -rf tmp/usr/include/c++
sudo cp -R musl/musl-install/i386-linux-musl/etc tmp/
sudo cp -R musl/musl-install/i386-linux-musl/bin tmp/
sudo cp -R musl/musl-install/i386-linux-musl/sbin tmp/
sudo cp -R rootbase/etc/* tmp/etc/
sudo cp -R rootbase/root tmp/
sudo cp -R rootbase/home tmp/

# remove x86_64 binaries
sudo rm -f tmp/bin/pkgconf tmp/bin/ar tmp/bin/as tmp/bin/ld tmp/bin/ld.bfd tmp/bin/objdump
sudo rm -f tmp/bin/objcopy tmp/bin/ranlib tmp/bin/nm tmp/bin/readelf tmp/bin/strip

# create links
mkdir -p tmp/bin
sudo ln -s /proc/mounts tmp/etc/mtab
sudo ln -s /usr/bin/dash tmp/bin/sh
sudo ln -s /usr/bin/bash tmp/bin/bash
sudo ln -s /usr/bin/mount tmp/bin/mount
sudo ln -s /usr/bin/umount tmp/bin/umount
sudo ln -s /usr/X11 tmp/usr/X11R6
sudo ln -s /usr/bin/busybox tmp/sbin/syslogd

# create devices
sudo mknod tmp/dev/null c 1 3
sudo mknod tmp/dev/zero c 1 5
sudo mknod tmp/dev/random c 1 8
sudo mknod tmp/dev/urandom c 1 9
sudo mknod tmp/dev/tty0 c 4 0
sudo mknod tmp/dev/tty1 c 4 1
sudo mknod tmp/dev/tty2 c 4 2
sudo mknod tmp/dev/tty3 c 4 3
sudo mknod tmp/dev/tty4 c 4 4
sudo mknod tmp/dev/tty5 c 4 5
sudo mknod tmp/dev/tty6 c 4 6
sudo mknod tmp/dev/tty7 c 4 7
sudo mknod tmp/dev/tty c 5 0
sudo mknod tmp/dev/console c 5 1
sudo mknod tmp/dev/ptmx c 5 2
sudo mknod tmp/dev/mouse c 13 0
sudo mknod tmp/dev/fb0 c 29 0
sudo mknod tmp/dev/hwrng c 10 183
sudo mknod tmp/dev/hda b 3 0
sudo mknod tmp/dev/hda1 b 3 1
sudo mknod tmp/dev/hda2 b 3 2
sudo mknod tmp/dev/hdb b 3 16
sudo mknod tmp/dev/hdb1 b 3 17
sudo mknod tmp/dev/hdc b 22 0
sudo mknod tmp/dev/loop0 b 7 0
sudo mknod tmp/dev/loop1 b 7 1
sudo mknod tmp/dev/loop2 b 7 2
sudo mknod tmp/dev/loop3 b 7 3
sudo mknod tmp/dev/fd0 b 2 0
sudo mknod tmp/dev/fd1 b 2 1
sudo ln -s /dev/hda1 tmp/dev/root
sudo mkdir tmp/dev/input
sudo ln -s ../mouse tmp/dev/input/mice

# permissions
sudo chown -R 0:0 tmp/
sudo chown -R 1000:1000 tmp/home/nulix

# unmount disk
sudo umount tmp
sudo rmdir tmp

# detach loop device
sudo losetup -d $LOOP_DEVICE
LOOP_DEVICE=""

# replace disk
mv $DISK_TMP $DISK