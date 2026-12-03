# Build the `farm` example as standard Linux ELF shared libraries + executable
# on x86_64 or aarch64 for side-by-side readelf/objdump comparison against storeld.
{
  pkgs,
  toolchain,
}:
let
  inherit (pkgs) lib;
  cflags = [
    "--target=${toolchain.target}"
    "-fPIC"
    "-O2"
    "-ffreestanding"
    "-fno-builtin"
    "-fno-asynchronous-unwind-tables"
    "-fno-stack-protector"
    "-resource-dir=${toolchain.clang.lib}/lib/clang/${lib.versions.major toolchain.clang.version}"
    "-I${../demo/libc}"
    "-I${../demo/farm}"
  ];

  libc =
    pkgs.runCommand "libc-elf-${toolchain.arch}"
      {
        nativeBuildInputs = [
          toolchain.clang
          toolchain.lld
        ];
      }
      ''
        clang ${lib.escapeShellArgs cflags} -c -o libc.o ${../demo/libc/libc.c}
        mkdir -p $out/lib
        ld.lld -shared -soname libstoreld_libc.so -o $out/lib/libstoreld_libc.so libc.o
      '';

  cow =
    pkgs.runCommand "cow-elf-${toolchain.arch}"
      {
        nativeBuildInputs = [
          toolchain.clang
          toolchain.lld
        ];
      }
      ''
        clang ${lib.escapeShellArgs cflags} -c -o cow.o ${../demo/farm/cow.c}
        mkdir -p $out/lib
        ld.lld -shared -soname libcow.so --enable-new-dtags \
          -rpath ${libc}/lib -L${libc}/lib -lstoreld_libc \
          -o $out/lib/libcow.so cow.o
      '';

  farm =
    pkgs.runCommand "farm-elf-${toolchain.arch}"
      {
        nativeBuildInputs = [
          toolchain.clang
          toolchain.lld
        ];
      }
      ''
        clang ${lib.escapeShellArgs cflags} -c -o farm.o ${../demo/farm/farm.c}
        clang --target=${toolchain.target} -c -o start.o ${../tools/elf_start.S}
        mkdir -p $out/bin
        ld.lld -pie -e _start --enable-new-dtags \
          -rpath ${cow}/lib -L${cow}/lib -lcow \
          -o $out/bin/farm start.o farm.o
      '';
in
{
  inherit libc cow farm;
}
