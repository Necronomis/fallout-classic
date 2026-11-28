#!/bin/sh
# Fallout Classic: builds the installer (installer/, Go) for the Android app
# as OUT/<abi>/libfcsetup.so, a program the app runs from its native library
# folder. GOOS=android with the NDK's clang (cgo), so names are looked up
# through Android's resolver; a plain linux build has no /etc/resolv.conf to
# read on a phone.
#
# usage: build-setup.sh INSTALLER_DIR OUT NDK_DIR [LDFLAGS]
set -e
installer=$1
out=$2
ndk=$3
ldflags=$4
tools="$ndk/toolchains/llvm/prebuilt/linux-x86_64/bin"
cd "$installer"
# It carries the part list and file list in manifest/, which installer/build.sh
# puts there from the packed release.
for target in arm64-v8a:arm64:aarch64 x86_64:amd64:x86_64; do
	abi=${target%%:*}
	rest=${target#*:}
	goarch=${rest%%:*}
	clang=${rest#*:}
	mkdir -p "$out/$abi"
	CGO_ENABLED=1 GOOS=android GOARCH=$goarch CC="$tools/$clang-linux-android24-clang" \
		go build -trimpath -ldflags "-s -w $ldflags" -o "$out/$abi/libfcsetup.so" .
done
