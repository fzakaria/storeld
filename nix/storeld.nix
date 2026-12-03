# storeld, the link step that makes a store path an storeld image.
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
    patchShebangs $out/bin
  ''
