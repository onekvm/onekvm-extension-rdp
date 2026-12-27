SUMMARY = "FreeRDP server libraries for OneKVM RDP"
HOMEPAGE = "https://www.freerdp.com"
LICENSE = "Apache-2.0"
LIC_FILES_CHKSUM = "file://LICENSE;md5=3b83ef96387f14655fc854ddc3c6bd57"
SRC_URI = "git://github.com/FreeRDP/FreeRDP.git;protocol=https;nobranch=1;destsuffix=FreeRDP-${PV} \
           file://0001-cmake-omit-build-path-flags-from-build-metadata.patch"
SRCREV = "3028b706908f81767d9b9c744a90778c28f57d61"
S = "${UNPACKDIR}/FreeRDP-${PV}"
inherit cmake pkgconfig
DEPENDS = "openssl zlib json-c uriparser"
EXTRA_OECMAKE = " \
    -DWITH_SERVER=ON -DWITH_SERVER_CHANNELS=ON -DWITH_CHANNELS=ON \
    -DWITH_CLIENT=OFF -DWITH_CLIENT_COMMON=OFF -DWITH_CLIENT_CHANNELS=OFF \
    -DWITH_SHADOW=OFF -DWITH_PROXY=OFF -DWITH_SAMPLE=OFF \
    -DWITH_X11=OFF -DWITH_WAYLAND=OFF -DWITH_CLIENT_SDL=OFF \
    -DWITH_FFMPEG=OFF -DWITH_SWSCALE=OFF -DWITH_OPENH264=OFF \
    -DWITH_FDK_AAC=OFF \
    -DWITH_CAIRO=OFF -DWITH_JPEG=OFF -DWITH_AAD=OFF -DWITH_PCSC=OFF \
    -DWITH_PKCS11=OFF -DWITH_SMARTCARD_EMULATE=OFF -DWITH_URIPARSER=ON \
    -DWITH_CUPS=OFF -DWITH_FUSE=OFF -DWITH_PAM=OFF -DWITH_KRB5=OFF \
    -DWITH_ALSA=OFF -DWITH_PULSE=OFF -DWITH_OSS=OFF -DWITH_OPUS=OFF \
    -DWITH_LIBSYSTEMD=OFF -DWITH_WINPR_TOOLS=OFF -DWITH_MANPAGES=OFF \
    -DWITH_UNICODE_BUILTIN=ON -DWITH_INTERNAL_RC4=ON -DWITH_INTERNAL_MD4=ON \
    -DBUILD_TESTING=OFF -DWITH_CCACHE=OFF -DWITH_BINARY_VERSIONING=ON \
    -DPKG_CONFIG_RELOCATABLE=OFF \
"
do_install:append() {
    install -Dm0644 ${S}/LICENSE ${D}${datadir}/licenses/${BPN}/LICENSE
}

FILES:${PN} += "${datadir}/FreeRDP* ${datadir}/WinPR* ${datadir}/licenses/${BPN}"

# Preserve symbols for the extension recipe's own debug split.
SYSROOT_PREPROCESS_FUNCS:append:class-target = " onekvm_rdp_stage_freerdp"

onekvm_rdp_stage_freerdp() {
    private="${SYSROOT_DESTDIR}/sysroot-only/onekvm-rdp"
    for lib in libfreerdp-server3.so.3 libfreerdp3.so.3 libwinpr3.so.3; do
        install -Dm0755 "${D}${libdir}/$lib" "$private/$lib"
    done
    install -m 0644 "${S}/LICENSE" "$private/FreeRDP-LICENSE"
}
