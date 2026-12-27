SYSROOT_PREPROCESS_FUNCS:append:class-target = " onekvm_rdp_stage_uriparser"

onekvm_rdp_stage_uriparser() {
    private="${SYSROOT_DESTDIR}/sysroot-only/onekvm-rdp"
    install -Dm0755 "${D}${libdir}/liburiparser.so.1" "$private/liburiparser.so.1"
    install -m 0644 "${S}/src/COPYING" "$private/uriparser-LICENSE"
}
