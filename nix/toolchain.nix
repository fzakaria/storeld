# The compiler and the flags every RISC-V object in this repository is
# built with.
#
# clang compiles C to assembly and stops. The patched GNU assembler
# takes the assembly from there, so every instruction in an image went
# through the tool that knows the Xnix mnemonics.
{ pkgs, binutils }:
let
  llvm = pkgs.llvmPackages;
in
{
  inherit binutils;
  clang = llvm.clang-unwrapped;

  # Prefix of the binutils programs: riscv64-none-elf-as and friends.
  prefix = "riscv64-none-elf-";

  # The base ISA of everything here: no compressed instructions, so an
  # instruction is always four bytes.
  march = "rv64im_zicsr";

  cflags = [
    "--target=riscv64-unknown-elf"
    "-march=rv64im_zicsr"
    "-mabi=lp64"
    # PC-relative addressing for everything, so an image runs wherever
    # it is copied to without relocation.
    "-mcmodel=medany"
    "-mno-relax"
    # A jump table would be a table of absolute addresses.
    "-fno-jump-tables"
    "-ffreestanding"
    "-fno-builtin"
    "-fno-asynchronous-unwind-tables"
    "-resource-dir=${llvm.clang-unwrapped.lib}/lib/clang/${pkgs.lib.versions.major llvm.clang-unwrapped.version}"
    "-O1"
    "-g"
    "-Wall"
    "-Werror"
  ];
}
