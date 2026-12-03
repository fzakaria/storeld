# Build the freestanding Linux ELF interpreter/loader `storeld-run` for x86_64 or aarch64.
# Static PIE (ET_DYN, zero relocations, zero libc, zero ld.so) so it can act both
# as a kernel PT_INTERP interpreter and as a standalone CLI runner.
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

    ld.lld -pie --no-dynamic-linker -nostdlib --build-id=none --gc-sections \
      -z max-page-size=4096 -e _start \
      -o storeld-run start.o sha256.o main.o

    # Verify the static PIE interpreter itself has zero dynamic relocations.
    if llvm-readelf --relocs storeld-run | grep -q 'R_'; then
      echo "ERROR: storeld-run must have zero load-time relocations" >&2
      llvm-readelf --relocs storeld-run >&2
      exit 1
    fi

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
