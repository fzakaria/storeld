# Pack a root store path and everything it references into one file a
# machine can boot. The kernel is left out: the kernel comes with the
# machine.
{ pkgs, xnix-ld }:
root:
let
  inherit (pkgs) lib;

  # Every store path reachable from the root through references.
  closure =
    path: [ path ] ++ lib.concatMap closure path.references;
  images = lib.unique (map (path: "${path}/${path.image}") (closure root));
in
pkgs.runCommand "${root.name}-closure"
  {
    nativeBuildInputs = [ xnix-ld ];
    passthru = {
      inherit root;
      storePaths = lib.unique (closure root);
    };
  }
  ''
    mkdir -p $out
    xnix-ld closure --root ${root}/${root.image} \
      ${lib.concatMapStringsSep " " (image: "--image ${image}") images} \
      -o $out/closure.img
  ''
