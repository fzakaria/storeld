# xnix-ld, the link step that makes a store path an Xnix image.
{ pkgs }:
pkgs.runCommand "xnix-ld"
  {
    buildInputs = [ pkgs.python3 ];
    meta.mainProgram = "xnix-ld";
  }
  ''
    install -D -m755 ${../tools/xnix-ld} $out/bin/xnix-ld
    install -D -m644 ${../tools/image.ld} $out/share/xnix/image.ld
    patchShebangs $out/bin
  ''
