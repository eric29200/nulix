#!/bin/bash

DISK_SIZE=2500
ROOT_START=1
SWAP_START=2048

if [[ `basename $PWD` != "nulix" ]]; then
	echo "This script must be run from main/root directory"
	exit 1
fi

# target architecture : i386 (default) or x86_64
ARCH=${ARCH:-i386}
if [[ $ARCH != "i386" && $ARCH != "x86_64" ]]; then
	echo "Unknown architecture \"$ARCH\""
	exit 1
fi

DISK=hda-$ARCH.img
DISK_TMP=hda-$ARCH.new.img
MUSL_DIR=musl/musl-install/$ARCH/$ARCH-linux-musl

# sfdisk, mke2fs and mkswap are not always in user's path
export PATH=$PATH:/sbin:/usr/sbin

# run the whole script in a single fakeroot session (owners and devices only exist there)
if [[ -z $FAKEROOTKEY ]]; then
	exec fakeroot "$0" "$@"
fi

# stop on first error, and always remove temporary files
set -e
umask 022
ROOT=""
function cleanup() {
	if [[ -n $ROOT ]]; then
		rm -rf $ROOT
	fi
	rm -f $DISK_TMP
}
trap cleanup EXIT

# create root directory
ROOT=`mktemp -d ./rootfs.XXXXXX`
chmod 755 $ROOT

# create root folders
mkdir -p $ROOT/etc
mkdir -p $ROOT/dev/pts $ROOT/dev/shm
mkdir -p $ROOT/proc
mkdir -p $ROOT/mnt/cdrom $ROOT/mnt/9p
mkdir -p $ROOT/tmp
mkdir -p $ROOT/run
mkdir -p $ROOT/var/log $ROOT/var/empty
mkdir -p $ROOT/srv/ftp
ln -s /run $ROOT/var/run

# populate disk
cp -R $MUSL_DIR/lib $ROOT/
cp -R $MUSL_DIR/share $ROOT/
cp -R $MUSL_DIR/usr $ROOT/
cp -R $MUSL_DIR/include $ROOT/usr/
rm -rf $ROOT/usr/include/c++
cp -R $MUSL_DIR/etc $ROOT/
cp -R $MUSL_DIR/bin $ROOT/
cp -R $MUSL_DIR/sbin $ROOT/
cp -R rootbase/etc/* $ROOT/etc/
cp -R rootbase/root $ROOT/
cp -R rootbase/home $ROOT/

# remove host binaries
rm -f $ROOT/bin/pkgconf $ROOT/bin/ar $ROOT/bin/as $ROOT/bin/ld $ROOT/bin/ld.bfd $ROOT/bin/objdump
rm -f $ROOT/bin/objcopy $ROOT/bin/ranlib $ROOT/bin/nm $ROOT/bin/readelf $ROOT/bin/strip

# create links
mkdir -p $ROOT/bin
ln -s /proc/mounts $ROOT/etc/mtab
ln -s /usr/bin/dash $ROOT/bin/sh
ln -s /usr/bin/bash $ROOT/bin/bash
ln -s /usr/bin/mount $ROOT/bin/mount
ln -s /usr/bin/umount $ROOT/bin/umount
ln -s /usr/X11 $ROOT/usr/X11R6
ln -s /usr/bin/busybox $ROOT/sbin/syslogd

# create devices
mknod $ROOT/dev/null c 1 3
mknod $ROOT/dev/zero c 1 5
mknod $ROOT/dev/random c 1 8
mknod $ROOT/dev/urandom c 1 9
mknod $ROOT/dev/tty0 c 4 0
mknod $ROOT/dev/tty1 c 4 1
mknod $ROOT/dev/tty2 c 4 2
mknod $ROOT/dev/tty3 c 4 3
mknod $ROOT/dev/tty4 c 4 4
mknod $ROOT/dev/tty5 c 4 5
mknod $ROOT/dev/tty6 c 4 6
mknod $ROOT/dev/tty7 c 4 7
mknod $ROOT/dev/tty c 5 0
mknod $ROOT/dev/console c 5 1
mknod $ROOT/dev/ptmx c 5 2
mknod $ROOT/dev/mouse c 13 0
mknod $ROOT/dev/fb0 c 29 0
mknod $ROOT/dev/hwrng c 10 183
mknod $ROOT/dev/hda b 3 0
mknod $ROOT/dev/hda1 b 3 1
mknod $ROOT/dev/hda2 b 3 2
mknod $ROOT/dev/hdb b 3 16
mknod $ROOT/dev/hdb1 b 3 17
mknod $ROOT/dev/hdc b 22 0
mknod $ROOT/dev/loop0 b 7 0
mknod $ROOT/dev/loop1 b 7 1
mknod $ROOT/dev/loop2 b 7 2
mknod $ROOT/dev/loop3 b 7 3
mknod $ROOT/dev/fd0 b 2 0
mknod $ROOT/dev/fd1 b 2 1
ln -s /dev/hda1 $ROOT/dev/root
mkdir $ROOT/dev/input
ln -s ../mouse $ROOT/dev/input/mice

# permissions
chown -R 0:0 $ROOT/
chown -R 1000:1000 $ROOT/home/nulix

# create disk (the current one is only replaced at the end)
rm -f $DISK_TMP
qemu-img create -f raw $DISK_TMP ${DISK_SIZE}M

# create partition table
sfdisk -q $DISK_TMP << EOF
label: dos
start=${ROOT_START}MiB, size=$((SWAP_START - ROOT_START))MiB, type=83
start=${SWAP_START}MiB, type=82
EOF

# create file systems
mke2fs -F -t ext2 -d $ROOT -E offset=$((ROOT_START * 1024 * 1024)) $DISK_TMP $((SWAP_START - ROOT_START))M
mkswap -q --offset $((SWAP_START * 1024 * 1024)) $DISK_TMP $(((DISK_SIZE - SWAP_START) * 1024))

# replace disk
mv $DISK_TMP $DISK