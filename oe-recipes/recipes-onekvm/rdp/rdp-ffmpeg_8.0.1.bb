SUMMARY = "FFmpeg AAC-LC encoder for OneKVM RDP"
HOMEPAGE = "https://ffmpeg.org/"
LICENSE = "LGPL-2.1-or-later"
LICENSE_FLAGS = "commercial"
LIC_FILES_CHKSUM = "file://COPYING.LGPLv2.1;md5=eed22b3456132611e3d4aa7a7ec64dac"

SRC_URI = "https://www.ffmpeg.org/releases/ffmpeg-${PV}.tar.xz"
SRC_URI[sha256sum] = "05ee0b03119b45c0bdb4df654b96802e909e0a752f72e4fe3794f487229e5a41"
S = "${UNPACKDIR}/ffmpeg-${PV}"

DEPENDS:append:x86-64 = " nasm-native"

def rdp_ffmpeg_cpu(d):
    for arg in (d.getVar('TUNE_CCARGS') or '').split():
        if arg.startswith('-mcpu='):
            return arg[6:]
    return 'generic'

# Cross settings as OE-core's ffmpeg; no LGPL-incompatible or external parts.
EXTRA_OECONF = " \
    --prefix=${prefix} \
    --libdir=${libdir} \
    --incdir=${includedir}/rdp-ffmpeg \
    --build-suffix=-rdp \
    --disable-everything \
    --disable-programs \
    --disable-doc \
    --disable-network \
    --disable-autodetect \
    --disable-avdevice \
    --disable-avformat \
    --disable-avfilter \
    --disable-swresample \
    --disable-swscale \
    --enable-encoder=aac \
    --enable-static \
    --disable-shared \
    --enable-pic \
    --enable-pthreads \
    --disable-stripping \
    --cross-prefix=${TARGET_PREFIX} \
    --ld='${CCLD}' \
    --cc='${CC}' \
    --cxx='${CXX}' \
    --arch=${TARGET_ARCH} \
    --target-os='linux' \
    --enable-cross-compile \
    --extra-cflags='${CFLAGS} ${HOST_CC_ARCH}${TOOLCHAIN_OPTIONS}' \
    --extra-ldflags='${LDFLAGS}' \
    --sysroot='${STAGING_DIR_TARGET}' \
    --cpu=${@rdp_ffmpeg_cpu(d)} \
    --pkg-config=false \
"
# Static only: OE's global --disable-static would leave nothing to build.
DISABLE_STATIC = ""
EXTRA_OECONF:append:x86 = " --disable-asm"
EXTRA_OECONF:append:armv7a = "${@bb.utils.contains('TUNE_FEATURES','neon','',' --disable-neon',d)}"
EXTRA_OECONF:append:armv7ve = "${@bb.utils.contains('TUNE_FEATURES','neon','',' --disable-neon',d)}"
EXTRA_OEMAKE = "V=1"

do_configure() {
    export TMPDIR="${B}/tmp"
    mkdir -p ${B}/tmp
    ${S}/configure ${EXTRA_OECONF}
}

do_configure:append:x86-64() {
    sed -i -e "s,^X86ASMFLAGS=.*,& --debug-prefix-map=${S}=${TARGET_DBGSRC_DIR} --debug-prefix-map=${B}=${TARGET_DBGSRC_DIR},g" ${B}/ffbuild/config.mak
}

# Keep build host paths out of the objects.
do_compile:prepend() {
    sed -i -e "s,${WORKDIR},,g" ${B}/config.h
}

do_compile() {
    oe_runmake
}

do_install() {
    oe_runmake install DESTDIR=${D}
    rm -rf ${D}${datadir}
}

# Only the static libraries and headers, for the RDP build.
FILES:${PN}-staticdev += "${libdir}/libavcodec-rdp.a ${libdir}/libavutil-rdp.a"
FILES:${PN}-dev = "${includedir} ${libdir}/pkgconfig"
