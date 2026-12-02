{
  description = "A RISC-V extension that keeps the Nix dependency graph alive at run time";

  inputs = {
    nixpkgs.url = "github:NixOS/nixpkgs/nixos-unstable";
  };

  outputs =
    {
      self,
      nixpkgs,
    }:
    let
      system = "x86_64-linux";
      pkgs = nixpkgs.legacyPackages.${system};
    in
    {
      packages.${system} = {
        # as, ld and objdump that know the Xnix instructions.
        binutils = import ./nix/binutils.nix { inherit pkgs; };
      };
    };
}
