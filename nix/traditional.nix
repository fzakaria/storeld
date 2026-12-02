# The farm example built the way a RISC-V Linux program is built today:
# a shared library, and an executable that finds the library by a
# search path and a file name and calls into it through a PLT and a GOT.
#
# Nothing here runs: there is no C library and no dynamic linker to run
# with. The two files exist so that `readelf` and `objdump` can show
# what the same source looks like without Xnix.
{
  pkgs,
  toolchain,
}:
let
  inherit (pkgs) lib;
  lld = pkgs.llvmPackages.lld;

  cflags = [
    "--target=riscv64-unknown-linux-gnu"
    "-fPIC"
    "-O1"
    "-ffreestanding"
    "-fno-builtin"
    "-fno-asynchronous-unwind-tables"
    "-resource-dir=${toolchain.clang.lib}/lib/clang/${lib.versions.major toolchain.clang.version}"
    # One address space, so there is nobody to lend to.
    "-DXNIX_LEGACY"
    "-I${../include}"
    "-I${../demo/libc}"
    "-I${../demo/farm}"
  ];

  compile = src: ''
    clang ${lib.escapeShellArgs cflags} -c -o ${baseNameOf src}.o ${src}
  '';

  cow =
    pkgs.runCommand "cow-elf"
      {
        nativeBuildInputs = [
          toolchain.clang
          lld
        ];
      }
      ''
        ${compile ../demo/farm/cow.c}
        mkdir -p $out/lib
        ld.lld -shared -soname libcow.so -o $out/lib/libcow.so cow.c.o
      '';

  farm =
    pkgs.runCommand "farm-elf"
      {
        nativeBuildInputs = [
          toolchain.clang
          lld
        ];
      }
      ''
        ${compile ../demo/farm/farm.c}
        mkdir -p $out/bin

        # libcow prints through a libc that is not here, so its undefined
        # symbols are allowed to stay undefined.
        ld.lld -pie -e main --allow-shlib-undefined --enable-new-dtags \
          -rpath ${cow}/lib -L${cow}/lib -lcow -o $out/bin/farm farm.c.o
      '';
in
{
  inherit cow farm;
}
