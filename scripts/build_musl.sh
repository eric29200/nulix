#!/bin/bash

# must be in root directory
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

# sources have their own ARCH variable : don't give them ours
export -n ARCH
unset MAKEFLAGS MFLAGS MAKELEVEL

NJOBS=`nproc`
TARGET=$ARCH-linux-musl
BINUTILS=binutils-2.33.1
GCC=gcc-9.4.0
GMP=gmp-6.1.2
MPC=mpc-1.1.0
MPFR=mpfr-4.0.2
MUSL=musl-1.2.5
LINUX=linux-headers-4.19.88-1

PATCHES_DIR=$PWD/musl/patches
BUILD_DIR=$PWD/musl/musl-build/$ARCH
SOURCES_DIR=$PWD/musl/musl-build/sources
SYSROOT_DIR=$BUILD_DIR/obj_sysroot
OUTPUT_DIR=$BUILD_DIR/output

# stop on first error
set -e -o pipefail
trap 'echo "Error : musl toolchain build failed" >&2' ERR

#################################################################
####### Download, check, extract and patch a source archive #####
#################################################################
function get_sources() {
	local NAME=$1 ARCHIVE=$1.$2 SHA256=$3
	local URL PATCH
	shift 3

	echo "********** Get $NAME **********"

	# download archive, trying each URL (a bad archive is downloaded again)
	for URL in "" $@; do
		if [[ -n $URL ]]; then
			rm -f $SOURCES_DIR/$ARCHIVE
			wget --tries=3 --timeout=30 -O $SOURCES_DIR/$ARCHIVE $URL/$ARCHIVE || continue
		fi

		if [[ -f $SOURCES_DIR/$ARCHIVE ]] && echo "$SHA256  $SOURCES_DIR/$ARCHIVE" | sha256sum -c --quiet; then
			break
		fi
	done

	# final check
	echo "$SHA256  $SOURCES_DIR/$ARCHIVE" | sha256sum -c

	# extract and patch
	tar -xf $SOURCES_DIR/$ARCHIVE -C $BUILD_DIR
	if [[ -d $PATCHES_DIR/$NAME ]]; then
		for PATCH in $PATCHES_DIR/$NAME/*; do
			patch -p1 -d $BUILD_DIR/$NAME < $PATCH
		done
	fi
}

#################################################################
############################ Sources ############################
#################################################################

# clean build directory (downloaded archives are shared by all architectures)
rm -rf $BUILD_DIR
mkdir -p $BUILD_DIR $SOURCES_DIR

GNU=https://ftp.gnu.org/gnu
GNU_MIRROR=https://ftpmirror.gnu.org/gnu

get_sources $BINUTILS tar.xz ab66fc2d1c3ec0359b8e08843c9f33b63e8707efdff5e4cc5c200eae24722cbf $GNU/binutils $GNU_MIRROR/binutils
get_sources $GCC tar.xz c95da32f440378d7751dd95533186f7fc05ceb4fb65eb5b85234e6299eb9838e $GNU/gcc/$GCC $GNU_MIRROR/gcc/$GCC
get_sources $GMP tar.bz2 5275bb04f4863a13516b2f39392ac5e272f5e1bb8057b18aec1c9b79d73d8fb2 $GNU/gmp $GNU_MIRROR/gmp
get_sources $MPC tar.gz 6985c538143c1208dcb1ac42cedad6ff52e267b47e5f970183a3e75125b43c2e $GNU/mpc $GNU_MIRROR/mpc
get_sources $MPFR tar.bz2 c05e3f02d09e0e9019384cdd58e0f19c64e6db1fd6f5ecf77b4b1c61ca253acc $GNU/mpfr $GNU_MIRROR/mpfr
get_sources $MUSL tar.gz a9a118bbe84d8764da0ea0d28b3ab3fae8477fc7e4085d90102b8596fc7c75e4 https://musl.libc.org/releases https://sources.buildroot.net/musl
get_sources $LINUX tar.xz 995bc76ccf0c40d752b5ea67c022232a17eef6c9ec80ea74ea742e3c19992813 https://github.com/sabotage-linux/kernel-headers/releases/download/v4.19.88-1 https://ftp.barfooze.de/pub/sabotage/tarballs

# build gmp, mpc and mpfr with gcc
ln -s ../$GMP $BUILD_DIR/$GCC/gmp
ln -s ../$MPC $BUILD_DIR/$GCC/mpc
ln -s ../$MPFR $BUILD_DIR/$GCC/mpfr

#################################################################
############################# Build #############################
#################################################################

BUILD=`$BUILD_DIR/$GCC/config.guess`

# no documentation, and no multilib directories
MAKE_ARGS="MULTILIB_OSDIRNAMES= INFO_DEPS= infodir= ac_cv_prog_lex_root=lex.yy MAKEINFO=false"

# temporary sysroot, used to build gcc libraries
mkdir -p $SYSROOT_DIR/include $SYSROOT_DIR/lib
ln -s . $SYSROOT_DIR/usr
ln -s lib $SYSROOT_DIR/lib32
ln -s lib $SYSROOT_DIR/lib64

echo "********** Build $BINUTILS **********"
mkdir $BUILD_DIR/obj_binutils
cd $BUILD_DIR/obj_binutils
../$BINUTILS/configure								\
	--build=$BUILD								\
	--host=$BUILD								\
	--target=$TARGET							\
	--prefix=								\
	--libdir=/lib								\
	--with-sysroot=/$TARGET							\
	--disable-separate-code							\
	--disable-nls								\
	--disable-werror							\
	--disable-multilib							\
	--enable-deterministic-archives
make -j$NJOBS $MAKE_ARGS all

echo "********** Build $GCC (compiler) **********"
mkdir $BUILD_DIR/obj_gcc
cd $BUILD_DIR/obj_gcc
../$GCC/configure								\
	--build=$BUILD								\
	--host=$BUILD								\
	--target=$TARGET							\
	--prefix=								\
	--libdir=/lib								\
	--with-sysroot=/$TARGET							\
	--with-build-sysroot=$SYSROOT_DIR					\
	--enable-languages=c,c++						\
	--enable-tls								\
	--enable-initfini-array							\
	--enable-libstdcxx-time=rt						\
	--disable-nls								\
	--disable-werror							\
	--disable-multilib							\
	--disable-bootstrap							\
	--disable-assembly							\
	--disable-lto								\
	--disable-fixed-point							\
	--disable-decimal-float							\
	--disable-gnu-indirect-function						\
	--disable-libquadmath							\
	--disable-libitm							\
	--disable-libmudflap							\
	--disable-libsanitizer							\
	--disable-libmpx							\
	AR_FOR_TARGET=$BUILD_DIR/obj_binutils/binutils/ar			\
	AS_FOR_TARGET=$BUILD_DIR/obj_binutils/gas/as-new			\
	LD_FOR_TARGET=$BUILD_DIR/obj_binutils/ld/ld-new				\
	NM_FOR_TARGET=$BUILD_DIR/obj_binutils/binutils/nm-new			\
	OBJCOPY_FOR_TARGET=$BUILD_DIR/obj_binutils/binutils/objcopy		\
	OBJDUMP_FOR_TARGET=$BUILD_DIR/obj_binutils/binutils/objdump		\
	RANLIB_FOR_TARGET=$BUILD_DIR/obj_binutils/binutils/ranlib		\
	READELF_FOR_TARGET=$BUILD_DIR/obj_binutils/binutils/readelf		\
	STRIP_FOR_TARGET=$BUILD_DIR/obj_binutils/binutils/strip-new
make -j$NJOBS $MAKE_ARGS all-gcc

echo "********** Install $MUSL headers **********"
MUSL_ARGS="AR=$BUILD_DIR/obj_binutils/binutils/ar RANLIB=$BUILD_DIR/obj_binutils/binutils/ranlib"
mkdir $BUILD_DIR/obj_musl
cd $BUILD_DIR/obj_musl
../$MUSL/configure								\
	--prefix=								\
	--host=$TARGET								\
	CC="$BUILD_DIR/obj_gcc/gcc/xgcc -B $BUILD_DIR/obj_gcc/gcc"		\
	LIBCC="$BUILD_DIR/obj_gcc/$TARGET/libgcc/libgcc.a"
make DESTDIR=$SYSROOT_DIR install-headers

# musl needs a static libgcc, and shared libgcc needs musl
echo "********** Build $GCC (static libgcc) **********"
cd $BUILD_DIR/obj_gcc
# give enable_shared=no to sub makes only : otherwise libgcc would be configured without shared library
make -j$NJOBS $MAKE_ARGS MAKE="make $MAKE_ARGS enable_shared=no" all-target-libgcc

echo "********** Build $MUSL **********"
cd $BUILD_DIR/obj_musl
make -j$NJOBS $MUSL_ARGS CFLAGS="-DSYSCALL_NO_TLS=1"
make $MUSL_ARGS DESTDIR=$SYSROOT_DIR install

echo "********** Build $GCC (libraries) **********"
cd $BUILD_DIR/obj_gcc
make -j$NJOBS $MAKE_ARGS all

#################################################################
############################ Install ############################
#################################################################

# install to a temporary directory, so that output is always complete
echo "********** Install **********"
INSTALL_DIR=$OUTPUT_DIR.tmp

cd $BUILD_DIR/obj_musl
make $MUSL_ARGS DESTDIR=$INSTALL_DIR/$TARGET install

cd $BUILD_DIR/$LINUX
make ARCH=x86 O=$BUILD_DIR/obj_linux INSTALL_HDR_PATH=$BUILD_DIR/obj_linux/staged headers_install
find $BUILD_DIR/obj_linux/staged -name ".install" -o -name "..install.cmd" | xargs -r rm -f
cp -R $BUILD_DIR/obj_linux/staged/include/* $INSTALL_DIR/$TARGET/include/

cd $BUILD_DIR/obj_gcc
make $MAKE_ARGS DESTDIR=$INSTALL_DIR install
ln -sf $TARGET-gcc $INSTALL_DIR/bin/$TARGET-cc

cd $BUILD_DIR/obj_binutils
make $MAKE_ARGS DESTDIR=$INSTALL_DIR install

mv $INSTALL_DIR $OUTPUT_DIR
echo "********** Toolchain installed in $OUTPUT_DIR **********"
