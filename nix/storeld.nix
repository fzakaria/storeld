# storeld, the link step that makes a store path a store-path-linked ELF image.
{ pkgs }:
pkgs.runCommand "storeld"
  {
    buildInputs = [ pkgs.python3 ];
    meta.mainProgram = "storeld";
  }
  ''
    install -D -m755 ${../tools/storeld} $out/bin/storeld
    install -D -m755 ${../tools/storeld-cc} $out/bin/storeld-cc
    install -D -m644 ${../tools/image.ld} $out/share/storeld/image.ld
    install -D -m644 ${../tools/exec.ld} $out/share/storeld/exec.ld
    patchShebangs $out/bin
  ''
