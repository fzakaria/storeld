# Stock LLVM toolchain for x86_64 and aarch64 Linux.
# Zero custom patches, zero cross-GCC build: clang, lld, and llvm-bintools
# target both x86_64 and aarch64 natively out of the box.
{ pkgs, arch }:
let
  llvm = pkgs.llvmPackages;
  target =
    if arch == "x86_64" then
      "x86_64-unknown-linux-gnu"
    else if arch == "aarch64" then
      "aarch64-unknown-linux-gnu"
    else
      throw "unsupported storeld arch: ${arch}";
in
{
  inherit arch target;
  clang = llvm.clang-unwrapped;
  lld = llvm.lld;
  bintools = llvm.bintools-unwrapped;

  cflags = [
    "--target=${target}"
    "-fPIE"
    "-fvisibility=hidden"
    "-fno-jump-tables"
    "-ffreestanding"
    "-fno-builtin"
    "-fno-asynchronous-unwind-tables"
    "-fno-stack-protector"
    "-resource-dir=${llvm.clang-unwrapped.lib}/lib/clang/${pkgs.lib.versions.major llvm.clang-unwrapped.version}"
    "-O2"
    "-Wall"
    "-Werror"
  ];
}
