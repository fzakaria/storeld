# GNU binutils for bare-metal RISC-V with the Xnix mnemonics patched in:
# `as` assembles them, `objdump` prints them, and `-march=..._xnix`
# turns them on.
{ pkgs }:
pkgs.pkgsCross.riscv64-embedded.buildPackages.binutils-unwrapped.overrideAttrs (old: {
  pname = "binutils-xnix";
  patches = (old.patches or [ ]) ++ [ ../patches/binutils-2.46-xnix.patch ];
})
