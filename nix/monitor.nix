# The machine-mode monitor: the firmware that emulates the Xnix
# instructions on a core that does not have them.
{
  pkgs,
  toolchain,
  # The kernel's image. A store path that references this image's hash
  # is asking for this monitor's system calls.
  kernel,
}:
let
  inherit (pkgs) lib;
  cflags = toolchain.cflags ++ [
    "-I${../include}"
    "-O2"
  ];
in
pkgs.stdenvNoCC.mkDerivation {
  name = "xnix-monitor";
  src = ../monitor;

  nativeBuildInputs = [
    toolchain.clang
    toolchain.binutils
  ];

  buildPhase = ''
    runHook preBuild

    objects=()
    for src in *.c boot.S; do
      clang ${lib.escapeShellArgs cflags} -c -o "$src.o" "$src"
      objects+=("$src.o")
    done
    clang ${lib.escapeShellArgs cflags} -DKERNEL_IMAGE='"${kernel}/${kernel.image}"' \
      -c -o kernel_image.o kernel_image.S

    ${toolchain.prefix}ld --no-relax --no-warn-rwx-segments -T monitor.ld -o monitor.elf "''${objects[@]}" kernel_image.o
    ${toolchain.prefix}objcopy -O binary monitor.elf monitor.bin

    runHook postBuild
  '';

  installPhase = ''
    runHook preInstall
    install -D -m644 -t $out monitor.elf monitor.bin
    runHook postInstall
  '';

  dontFixup = true;
}
