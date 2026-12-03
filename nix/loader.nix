# Build the freestanding Linux userspace loader `storeld-run` for x86_64 or aarch64.
# Zero libc, zero ld.so dependency (~15 KB static binary).
{ pkgs, toolchain }:
let
  inherit (pkgs) lib;
  cflags = toolchain.cflags ++ [
    "-I${../include}"
  ];
in
pkgs.stdenvNoCC.mkDerivation {
  name = "storeld-run-${toolchain.arch}";
  src = ../loader;

  nativeBuildInputs = [
    toolchain.clang
    toolchain.lld
    toolchain.bintools
  ];

  buildPhase = ''
    runHook preBuild

    clang ${lib.escapeShellArgs cflags} -c -o start.o start.S
    clang ${lib.escapeShellArgs cflags} -c -o sha256.o sha256.c
    clang ${lib.escapeShellArgs cflags} -c -o main.o main.c

    ld.lld -static -nostdlib --build-id=none --gc-sections -e _start \
      -o storeld-run start.o sha256.o main.o
    llvm-strip --strip-all storeld-run

    runHook postBuild
  '';

  installPhase = ''
    runHook preInstall
    install -D -m755 storeld-run $out/bin/storeld-run
    runHook postInstall
  '';

  dontFixup = true;
  meta.mainProgram = "storeld-run";
}
