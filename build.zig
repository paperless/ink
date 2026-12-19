// SPDX-License-Identifier: GPL-3.0-or-later
//! zig build         the Kobo binaries, in zig-out/bin
//! zig build test    the host tests (needs a system clang, for AddressSanitizer)
//! zig build uitest  render every screen on this machine: zig-out/bin is not involved, see tools/host.sh
const std = @import("std");

/// The one place the version is set is build.zig.zon.
const version = @import("build.zig.zon").version;

/// Mbed TLS 3.6.7, from gen/mbedtls. Move this with the pin in tools/mkdeps.py.
const mbedtls_sources = [_][]const u8{ "aes.c", "aesce.c", "aesni.c", "aria.c", "asn1parse.c", "asn1write.c", "base64.c", "bignum.c", "bignum_core.c", "bignum_mod.c", "bignum_mod_raw.c", "block_cipher.c", "camellia.c", "ccm.c", "chacha20.c", "chachapoly.c", "cipher.c", "cipher_wrap.c", "cmac.c", "constant_time.c", "ctr_drbg.c", "debug.c", "des.c", "dhm.c", "ecdh.c", "ecdsa.c", "ecjpake.c", "ecp.c", "ecp_curves.c", "ecp_curves_new.c", "entropy.c", "entropy_poll.c", "error.c", "gcm.c", "hkdf.c", "hmac_drbg.c", "lmots.c", "lms.c", "md.c", "md5.c", "memory_buffer_alloc.c", "mps_reader.c", "mps_trace.c", "net_sockets.c", "nist_kw.c", "oid.c", "padlock.c", "pem.c", "pk.c", "pk_ecc.c", "pk_wrap.c", "pkcs12.c", "pkcs5.c", "pkcs7.c", "pkparse.c", "pkwrite.c", "platform.c", "platform_util.c", "poly1305.c", "psa_crypto.c", "psa_crypto_aead.c", "psa_crypto_cipher.c", "psa_crypto_client.c", "psa_crypto_driver_wrappers_no_static.c", "psa_crypto_ecp.c", "psa_crypto_ffdh.c", "psa_crypto_hash.c", "psa_crypto_mac.c", "psa_crypto_pake.c", "psa_crypto_random.c", "psa_crypto_rsa.c", "psa_crypto_se.c", "psa_crypto_slot_management.c", "psa_crypto_storage.c", "psa_its_file.c", "psa_util.c", "ripemd160.c", "rsa.c", "rsa_alt_helpers.c", "sha1.c", "sha256.c", "sha3.c", "sha512.c", "ssl_cache.c", "ssl_ciphersuites.c", "ssl_client.c", "ssl_cookie.c", "ssl_debug_helpers_generated.c", "ssl_msg.c", "ssl_ticket.c", "ssl_tls.c", "ssl_tls12_client.c", "ssl_tls12_server.c", "ssl_tls13_client.c", "ssl_tls13_generic.c", "ssl_tls13_keys.c", "ssl_tls13_server.c", "threading.c", "timing.c", "version.c", "version_features.c", "x509.c", "x509_create.c", "x509_crl.c", "x509_crt.c", "x509_csr.c", "x509write.c", "x509write_crt.c", "x509write_csr.c" };

/// For ink's own C. Any warning stops the build: the Zig, and so the compiler, is pinned, so a warning only ever
/// comes from a change to the code. tools/host.sh uses the same list for the host tests.
const warnings = .{ "-Wall", "-Wextra", "-Wshadow", "-Wformat=2", "-Wmissing-prototypes", "-Wimplicit-fallthrough",
    "-Wno-unused-parameter", "-Wno-unused-result", "-Wno-misleading-indentation", "-Werror" };

/// Packages from build.zig.zon that tools/setup.py reads fonts, patterns or licences from.
const data_deps = [_][]const u8{ "harfbuzz", "sheenbidi", "stb", "inter", "font_awesome", "freefont", "tex_hyphen", "jieba", "pinyin_data", "phrase_pinyin_data", "opencc" };

pub fn build(b: *std.Build) void {
    const target = b.resolveTargetQuery(std.Build.parseTargetQuery(.{ .arch_os_abi = "arm-linux-musleabihf" }) catch @panic("target"));
    const hb = b.dependency("harfbuzz", .{});
    const sb = b.dependency("sheenbidi", .{});
    const stb = b.dependency("stb", .{});

    // fonts, atlases and tables, into gen/. It skips itself when nothing has changed.
    const setup = b.addSystemCommand(&.{ "python3", "-I", "tools/setup.py" });
    setup.addArg(b.fmt("zig={s}", .{b.graph.zig_exe}));
    for (data_deps) |name| setup.addPrefixedDirectoryArg(b.fmt("{s}=", .{name}), b.dependency(name, .{}).path(""));
    setup.has_side_effects = true;
    const setup_step = b.step("setup", "Download fonts and data, and generate what the build needs, into gen/");
    setup_step.dependOn(&setup.step);

    // The translations, into gen/include/i18n_data.h, on every build: they follow the source. It writes only on a change.
    const host = b.createModule(.{ .target = b.graph.host, .optimize = .ReleaseSafe, .link_libc = true });
    host.addCSourceFile(.{ .file = b.path("tools/mki18n.c"), .flags = &warnings });
    const mki18n = b.addExecutable(.{ .name = "mki18n", .root_module = host });
    const i18n = b.addRunArtifact(mki18n);
    i18n.setCwd(b.path(""));
    i18n.has_side_effects = true;
    i18n.step.dependOn(&setup.step);
    setup_step.dependOn(&i18n.step);
    // zig build i18n -- check <tag>: what that language lacks, and what's wrong in any of them
    const i18n_tool = b.addRunArtifact(mki18n);
    i18n_tool.setCwd(b.path(""));
    i18n_tool.has_side_effects = true;
    i18n_tool.addPassthruArgs();
    b.step("i18n", "Check the translations: zig build i18n -- check <tag>, or -- keys <file>").dependOn(&i18n_tool.step);

    const strip = b.option(bool, "strip", "Strip the binaries (default true)") orelse true;
    const mod = b.createModule(.{ .target = target, .optimize = .ReleaseFast, .link_libc = true, .strip = strip });
    mod.addIncludePath(b.path("src"));
    mod.addIncludePath(b.path("gen/include"));
    // Third-party headers as system headers: the warnings below are for ink's own code.
    for ([_]std.Build.LazyPath{ stb.path(""), hb.path("src"), sb.path("Headers"), sb.path("Source") }) |p| mod.addSystemIncludePath(p);
    mod.addIncludePath(b.path("gen/mbedtls/include"));
    mod.addIncludePath(b.path("gen/mbedtls/library"));
    mod.addCSourceFiles(.{ .root = b.path("gen/mbedtls/library"), .files = &mbedtls_sources, .flags = &.{ "-Os", "-ffunction-sections", "-fdata-sections" } });
    mod.addCSourceFiles(.{
        .files = &.{ "src/app.c", "src/document.c", "src/hyph.c", "src/kb.c", "src/ui.c", "src/ink.c", "src/input.c", "src/touch.c", "src/image.c", "src/opds.c", "src/opds_sync.c", "src/epub.c", "src/notes.c", "src/ai.c", "src/script.c", "src/eink.c", "src/net.c" },
        .flags = &(warnings ++ .{ "-O2", "-DINK_VERSION=\"" ++ version ++ "\"" }),
    });
    // HarfBuzz includes a few C++ headers, so it compiles as C++, on its own. Built this way it refers to nothing
    // in a C++ library, and the link stays plain C, so no C++ runtime ships. tools/check-binary.sh checks that.
    const hb_obj = b.addSystemCommand(&.{ b.graph.zig_exe, "c++", "-target", "arm-linux-musleabihf",
        "-std=c++17", "-Os", "-ffunction-sections", "-fdata-sections", "-fno-unwind-tables", "-fno-asynchronous-unwind-tables",
        "-DHB_NO_MT", "-DHB_NO_ATEXIT", "-DHB_NO_GETENV", "-DHB_NO_MMAP", "-DHB_NO_OPEN", "-DHAVE_ROUND",
        "-fno-exceptions", "-fno-rtti", "-fno-threadsafe-statics", "-fvisibility=hidden", "-g0", "-c" });
    hb_obj.addFileArg(hb.path("src/harfbuzz.cc"));
    hb_obj.addArg("-o");
    mod.addObjectFile(hb_obj.addOutputFileArg("harfbuzz.o"));
    mod.addCSourceFile(.{ .file = sb.path("Source/SheenBidi.c"), .flags = &.{ "-Os", "-DSB_CONFIG_UNITY" } });
    const ink = b.addExecutable(.{ .name = "ink", .root_module = mod, .linkage = .static });
    ink.link_gc_sections = true;
    ink.step.dependOn(&setup.step);
    ink.step.dependOn(&i18n.step);
    b.installArtifact(ink);

    const kel = b.createModule(.{ .target = target, .optimize = .ReleaseSmall, .link_libc = true, .strip = true });
    kel.addIncludePath(b.path("gen/include"));
    kel.addCSourceFile(.{ .file = b.path("src/inkeling.c"), .flags = &warnings });
    const inkeling = b.addExecutable(.{ .name = "inkeling", .root_module = kel, .linkage = .static });
    inkeling.step.dependOn(&setup.step);
    b.installArtifact(inkeling);

    const pages = b.addSystemCommand(&.{ "sh", "tools/pages.sh", b.graph.zig_exe, "arm" });
    pages.step.dependOn(&setup.step);
    pages.has_side_effects = true;
    const worker = pages.addOutputFileArg("ink-pages");
    b.getInstallStep().dependOn(&b.addInstallBinFile(worker, "ink-pages").step);

    // The update file for a stock Kobo.
    const pack = b.addSystemCommand(&.{ "python3", "-I", "tools/package.py" });
    pack.addArtifactArg(ink);
    pack.addArtifactArg(inkeling);
    pack.addFileArg(worker);
    pack.addArg("zig-out/KoboRoot.tgz");
    pack.has_side_effects = true;
    pack.step.dependOn(&setup.step);
    b.step("package", "Build zig-out/KoboRoot.tgz, to install on a stock Kobo").dependOn(&pack.step);

    // The host programs, built by tools/host.sh with the system's compiler.
    for ([_][2][]const u8{ .{ "test", "Run the host tests" }, .{ "uitest", "Build the renderer, then tools/host.sh uitest <dir>" } }) |s| {
        const run = b.addSystemCommand(&.{ "sh", "tools/host.sh", s[0] });
        run.addDirectoryArg(hb.path(""));
        run.addDirectoryArg(sb.path(""));
        run.addDirectoryArg(stb.path(""));
        run.has_side_effects = true;
        run.step.dependOn(&setup.step);
        run.step.dependOn(&i18n.step);
        b.step(s[0], s[1]).dependOn(&run.step);
    }
}
