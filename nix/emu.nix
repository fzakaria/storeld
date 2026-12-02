# The small RV64 machine in emu/, built twice: as a host program for
# tests, and as WebAssembly for the site.
{ pkgs }:
let
  llvm = pkgs.llvmPackages;

  # What the page calls. emu_host_putchar is the one function the page provides.
  exports = [
    "emu_reset"
    "emu_ram"
    "emu_run"
    "emu_last_report"
    "emu_regs"
  ];
in
{
  native = pkgs.stdenv.mkDerivation {
    name = "xnix-emu";
    src = ../emu;
    buildPhase = ''
      $CC -O2 -Wall -Wextra -Werror -o xnix-emu rv64.c main.c
    '';
    installPhase = ''
      install -D -m755 -t $out/bin xnix-emu
    '';
    meta.mainProgram = "xnix-emu";
  };

  wasm = pkgs.stdenvNoCC.mkDerivation {
    name = "xnix-emu.wasm";
    src = ../emu;
    nativeBuildInputs = [
      llvm.clang-unwrapped
      llvm.lld
    ];
    buildPhase = ''
      clang --target=wasm32 -O2 -Wall -Wextra -Werror -ffreestanding -nostdlib \
        -resource-dir=${llvm.clang-unwrapped.lib}/lib/clang/${pkgs.lib.versions.major llvm.clang-unwrapped.version} \
        -c -o rv64.o rv64.c
      wasm-ld --no-entry --import-undefined \
        ${pkgs.lib.concatMapStringsSep " " (name: "--export=${name}") exports} \
        -o emu.wasm rv64.o
    '';
    installPhase = ''
      install -D -m644 emu.wasm $out/emu.wasm
    '';
    dontFixup = true;
  };
}
