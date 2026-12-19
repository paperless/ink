#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Fails if any C++ runtime code reached the Kobo binary. Needs llvm-nm.
# __aeabi_unwind_cpp_pr0-2 are expected: empty functions in Zig's compiler_rt, which the ARM ABI asks for.
set -e
NM=${NM:-llvm-nm}
command -v "$NM" >/dev/null || { echo "$NM not found. Install LLVM, or set NM to its llvm-nm." >&2; exit 1; }
zig build -Dstrip=false --prefix .zig-cache/unstripped >/dev/null
n=$("$NM" .zig-cache/unstripped/bin/ink | grep -cE '__cxa|__gxx|_Unwind|itanium_demangle|_ZSt|__cxxabiv1|_Znw' || true)
echo "C++ runtime symbols in ink: $n"
[ "$n" = 0 ]
