SUMMARY = "OneKVM RDP protocol extension"
HOMEPAGE = "https://github.com/onekvm/onekvm-extension-rdp"
LICENSE = "GPL-3.0-only & LGPL-2.1-or-later"
LIC_FILES_CHKSUM = "file://LICENSE;md5=1ebbd3e34237af26da5dc08a4e440464"
ONEKVM_COMPONENT_GIT_URI ??= "git://github.com/onekvm/onekvm-extension-rdp.git;protocol=https;branch=main"
ONEKVM_COMPONENT_SRCREV ??= ""
SRC_URI = "${ONEKVM_COMPONENT_GIT_URI}"
SRCREV = "${ONEKVM_COMPONENT_SRCREV}"
inherit cmake pkgconfig onekvm-extension
DEPENDS = "json-c openssl onekvm-freerdp rdp-ffmpeg"
ONEKVM_EXTENSION_ID = "rdp"
ONEKVM_EXTENSION_API_VERSION = "2"
ONEKVM_EXTENSION_MANIFEST_TEMPLATE = "${S}/manifest.json.in"
RDEPENDS:${PN} += "onekvm-core"
EXTRA_OECMAKE += " \
    -DCMAKE_INSTALL_PREFIX=${ONEKVM_EXTENSION_ROOT} \
    -DONEKVM_EXTENSION_VERSION=${PV} \
    -DONEKVM_EXTENSION_ARCH=${TARGET_ARCH} \
    -DONEKVM_BUILD_TESTS=ON \
"

do_install:append() {
    install -m 0644 ${COMMON_LICENSE_DIR}/LGPL-2.1-or-later ${D}${ONEKVM_EXTENSION_ROOT}/LICENSE.FFmpeg
}
