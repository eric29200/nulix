#!/bin/bash

# must be in root directory
if [[ `basename $PWD` != "nulix" ]]; then
	echo "This script must be run from main/root directory"
	exit 1
fi

#################################
######### print an error ########
#################################
function die() {
	echo "Error : $*" >&2
	exit 1
}

################################
######### install musl #########
################################
function install_musl() {
	# check toolchain before removing the installed one
	if [[ ! -x "../musl/musl-build/output/bin/i386-linux-musl-gcc" ]]; then
		die "musl toolchain not found in musl/musl-build/output, run scripts/build_musl.sh first"
	fi

	# create musl install directory
	rm -rf ../musl/musl-install
	cp -R ../musl/musl-build/output ../musl/musl-install || die "cannot install musl toolchain"
	ln -svf libc.so ../musl/musl-install/i386-linux-musl/lib/ld-musl-i386.so.1

	# create base directories
	mkdir -p ../musl/musl-install/i386-linux-musl/usr/{bin,include,lib,share}
}

##############################################
######### check if port is available #########
##############################################
function check_port() {
	if [[ ! -f "$PORT/install" ]]; then
		die "port $PORT is not available"
	fi

	# load port environ
	DEPENDS=""
	URL_GIT=0
	source $PORT"/install"
}

##################################################
######### add a port after its dependencies ######
##################################################
function add_port() {
	local PORT=$1
	local DEP

	# already added
	if [[ " ${PORTS[*]} " == *" $PORT "* ]]; then
		return
	fi

	# currently adding this port = circular dependency
	if [[ " $2 " == *" $PORT "* ]]; then
		die "circular dependency :$2 $PORT"
	fi

	# get dependencies (all ports need pkgconf)
	local DEPS
	DEPS=`check_port && echo $DEPENDS` || exit 1
	if [[ $PORT != "pkgconf" ]]; then
		DEPS="pkgconf $DEPS"
	fi

	# add dependencies first
	for DEP in $DEPS; do
		add_port $DEP "$2 $PORT"
	done

	PORTS+=($PORT)
}

##################################################
############## get the key of a port #############
##################################################
function port_key() {
	local DEP

	# a port must be rebuilt if its files or one of its dependencies have changed
	(
		find $PORT -type f ! -name "*~" ! -name "*.swp" | LC_ALL=C sort | xargs cat
		for DEP in $DEPENDS; do
			cat $STAMPS_DIR/$DEP
		done
	) | sha256sum | cut -d ' ' -f 1
}

##################################################
########### check if a port is up to date ########
##################################################
function is_up_to_date() {
	check_port

	# always build ports given on command line
	if [[ " $ARGS " == *" $PORT "* ]]; then
		return 1
	fi

	[[ -f $STAMPS_DIR/$PORT && `cat $STAMPS_DIR/$PORT` == `port_key` ]]
}

##########################################################
####### Download a file to build/src and check it ########
##########################################################
function download_file() {
	local FILE=$BASE_DIR/build/src/$2
	local EXPECTED=`awk -v file=$2 '$2 == file { print $1 }' $BASE_DIR/checksums`
	local ACTUAL

	# download to a temporary file, so that a failed download is never taken for a valid archive
	mkdir -p $BASE_DIR/build/src
	if [[ ! -s $FILE ]]; then
		wget --tries=3 --timeout=30 $1 -O $FILE".part" || wget --tries=3 --timeout=30 ${1/ftp.gnu.org/ftpmirror.gnu.org} -O $FILE".part"
		mv $FILE".part" $FILE
	fi

	# check file
	ACTUAL=`sha256sum $FILE | cut -d ' ' -f 1`
	if [[ -z $EXPECTED ]]; then
		die "no checksum for $2, check it and add this line to ports/checksums : $ACTUAL  $2"
	fi
	if [[ $ACTUAL != $EXPECTED ]]; then
		die "bad checksum for ports/build/src/$2, remove it to download it again"
	fi
}

###############################
####### Download a port #######
###############################
function download_port() {
	if [[ $URL_GIT == 1 ]]; then
		rm -rf $BASE_DIR/build/$PORT
		mkdir -p $BASE_DIR/build/$PORT
		cd $BASE_DIR/build/$PORT
		git clone $URL $SRC_FILENAME
		git -C $SRC_FILENAME checkout $GIT_COMMIT
		SRC_DIR=$SRC_FILENAME
	else
		download_file $URL $SRC_FILENAME
	fi
}

##############################
####### Extract a port #######
##############################
function extract_port() {
	# git URL
	if [[ $URL_GIT == 1 ]]; then
		cd $BASE_DIR/build/$PORT
		return
	fi

	# create build directory
	rm -rf $BASE_DIR/build/$PORT
	mkdir -p $BASE_DIR/build/$PORT
	cd $BASE_DIR/build/$PORT

	# extract sources
	case $SRC_FILENAME in
		*.tar.gz|*.tgz|*.tar.bz2|*.tar.xz)
			tar -xf "../src/"$SRC_FILENAME
			;;
		*)
			die "cannot extract file $SRC_FILENAME"
			;;
	esac

	# archive must contain a single root directory
	SRC_DIR=`ls`
	if [[ ! -d $SRC_DIR ]]; then
		die "archive $SRC_FILENAME must contain a single root directory"
 	fi
}

##########################################
############## Patch a port ##############
##########################################
function patch_port() {
	for PATCH in `find ../../../$PORT -name "*.patch" | LC_ALL=C sort`; do
		patch -p1 < $PATCH
	done
}

#####################################################
### Fix paths in libtool (.la) and pkgconfig (.pc) ##
#####################################################
function fix_sysroot() {
	local FILE

	for FILE in $@; do
		sed -i "s|$SYSROOT/usr|/usr|g ; s|/usr|$SYSROOT/usr|g" $SYSROOT$FILE
	done
}

##########################################
############# Build a port ###############
##########################################
function make_port() {
	check_port

	# port is not installed until the end of this function
	mkdir -p $STAMPS_DIR
	rm -f $STAMPS_DIR/$PORT

	# download and extract
	download_port
	extract_port

	# build and install port
	cd $SRC_DIR
	patch_port
	configure_port
	build_port
	install_port

	# mark port as installed
	cd $BASE_DIR
	port_key > $STAMPS_DIR/$PORT
}

# check number of arguments
if [[ $# == 0 ]]; then
	echo "Usage : ports/install.sh port_name... | all | update"
	echo "  port_name : build this port, and its missing or outdated dependencies"
	echo "  all       : reset musl installation directory and build all ports"
	echo "  update    : build missing or outdated ports only (also resumes a failed \"all\")"
	exit 1
fi

# go to ports directory
cd `dirname $0`
BASE_DIR=`pwd`

# install musl directory
if [[ ! -d "../musl/musl-install" ]]; then
	install_musl
fi

# installed ports (removed with musl installation directory)
ARGS=$*
STAMPS_DIR=`realpath ../musl/musl-install`"/ports"

# global environ
export TARGET=i386-elf
export HOST=i386-linux-musl
export NJOBS=`nproc`
export SYSROOT=`realpath ../musl/musl-install/i386-linux-musl`
export CC=`realpath ../musl/musl-install/bin/i386-linux-musl-gcc`
export CXX=`realpath ../musl/musl-install/bin/i386-linux-musl-g++`
export LD=`realpath ../musl/musl-install/bin/i386-linux-musl-ld`
export AR=`realpath ../musl/musl-install/bin/i386-linux-musl-ar`
export AS=`realpath ../musl/musl-install/bin/i386-linux-musl-as`
export RANLIB=`realpath ../musl/musl-install/bin/i386-linux-musl-ranlib`
export READELF=`realpath ../musl/musl-install/bin/i386-linux-musl-readelf`
export PKG_CONFIG=$SYSROOT"/bin/pkgconf"
export PKG_CONFIG_PATH=$SYSROOT"/lib/pkgconfig:"$SYSROOT"/usr/lib/pkgconfig:"$SYSROOT"/usr/X11/lib/pkgconfig:"$SYSROOT"/usr/X11/share/pkgconfig"
export PKG_CONFIG_LIBDIR=$SYSROOT"/lib/pkgconfig:"$SYSROOT"/usr/lib/pkgconfig:"$SYSROOT"/usr/X11/lib"

# get ports list
PORTS=()
if [[ " $ARGS " == *" all "* || " $ARGS " == *" update "* ]]; then
	for INSTALL_FILE in */install; do
		add_port `dirname $INSTALL_FILE`
 	done
 
 	# reset musl installation directory
	if [[ " $ARGS " == *" all "* ]]; then
		install_musl
	fi
else
	for PORT in $@; do
		add_port $PORT
	done
fi

# create logs directory
mkdir -p build/log

# for each port
for PORT in ${PORTS[@]}; do
	# nothing to do if port is up to date
	if ( is_up_to_date ); then
		echo "********** $PORT is up to date **********"
		continue
	fi

	echo "********** $PORT **********"

	# use a subshell, so that a port can't modify environ of next ports, and stop on first error
	# (don't write "( ... ) || die" : bash would ignore "set -e")
	(
		set -e
		cd $BASE_DIR
		make_port
	) 2>&1 | tee build/log/$PORT.log

	if [[ ${PIPESTATUS[0]} != 0 ]]; then
		die "port $PORT failed (see ports/build/log/$PORT.log)"
	fi
done