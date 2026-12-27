SUMMARY = "OneKVM RDP protocol extension"
HOMEPAGE = "https://github.com/onekvm/onekvm-extension-rdp"
LICENSE = "GPL-3.0-only & Apache-2.0 & BSD-3-Clause"
LIC_FILES_CHKSUM = "file://LICENSE;md5=1ebbd3e34237af26da5dc08a4e440464"
ONEKVM_COMPONENT_GIT_URI ??= "git://github.com/onekvm/onekvm-extension-rdp.git;protocol=https;branch=main"
ONEKVM_COMPONENT_SRCREV ??= ""
SRC_URI = "${ONEKVM_COMPONENT_GIT_URI}"
SRCREV = "${ONEKVM_COMPONENT_SRCREV}"
inherit cmake pkgconfig onekvm-extension
DEPENDS = "json-c openssl onekvm-freerdp uriparser patchelf-native"
ONEKVM_EXTENSION_ID = "rdp"
ONEKVM_EXTENSION_API_VERSION = "2"
ONEKVM_EXTENSION_MANIFEST_TEMPLATE = "${S}/manifest.json.in"
RDEPENDS:${PN} += "onekvm-core onekvm-extension-dedicated-account"
# The host installs a single data-only IPK. Keep the server libraries private
# to this version and outside ldconfig's system library directories.
PRIVATE_LIBS:${PN} = "libfreerdp-server3.so.3 libfreerdp3.so.3 libwinpr3.so.3 liburiparser.so.1"
FILES:${PN}-dbg += "${ONEKVM_EXTENSION_ROOT}/runtime/.debug"
EXTRA_OECMAKE += " \
    -DCMAKE_INSTALL_PREFIX=${ONEKVM_EXTENSION_ROOT} \
    -DONEKVM_RDP_RUNTIME=${RECIPE_SYSROOT}/sysroot-only/onekvm-rdp \
    -DONEKVM_EXTENSION_VERSION=${PV} \
    -DONEKVM_EXTENSION_ARCH=${TARGET_ARCH} \
    -DONEKVM_BUILD_TESTS=ON \
"

do_install:append() {
    # The executable's RUNPATH does not cover indirect dependencies.
    for lib in libfreerdp-server3.so.3 libfreerdp3.so.3 libwinpr3.so.3; do
        ${STAGING_BINDIR_NATIVE}/patchelf --set-rpath '$ORIGIN' "${D}${ONEKVM_EXTENSION_ROOT}/runtime/$lib"
    done
}
