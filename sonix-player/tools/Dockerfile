# Build environment for the simulator (make host), the device binary
# (make target) and the firmware packer, e.g. on macOS. From the repo root:
#   docker build -t sonix-build -f sonix-player/tools/Dockerfile .
#   docker run --rm -v "$PWD":/src -w /src/sonix-player sonix-build make host -j8
#   docker run --rm -e GNU_MIRROR=https://ftpmirror.gnu.org -v "$PWD":/src \
#       -v sonix-toolchain:/src/sonix-player/rockbox-toolchain \
#       -v sonix-rbdev-build:/src/sonix-player/tmp/rbdev-build \
#       -w /src/sonix-player sonix-build make target -j8
#   (volumes: glibc needs a case-sensitive file system, which macOS is not)
#   docker run --rm -v "$PWD":/src -w /src/sonix-packer sonix-build ./sonix_firmware_packer.sh
FROM debian:bookworm
RUN apt-get update -qq && DEBIAN_FRONTEND=noninteractive apt-get install -y -qq \
        build-essential git pkg-config python3 libsdl2-dev libfreetype-dev \
        libopusfile-dev libwavpack-dev libasound2-dev libwebp-dev \
        wget texinfo bison flex gawk gettext automake libtool libtool-bin autoconf xz-utils bzip2 libgmp-dev libmpfr-dev libmpc-dev gtk-doc-tools libglib2.0-dev-bin \
        p7zip-full squashfs-tools genisoimage perl >/dev/null \
    && rm -rf /var/lib/apt/lists/*
