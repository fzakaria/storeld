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
      inherit (pkgs) lib;

      # as, ld and objdump that know the Xnix instructions.
      binutils = import ./nix/binutils.nix { inherit pkgs; };
      toolchain = import ./nix/toolchain.nix { inherit pkgs binutils; };
      xnix-ld = import ./nix/xnix-ld.nix { inherit pkgs; };

      # Builders: one store path as an image, and a root with its closure.
      mkStorePath = import ./nix/store-path.nix { inherit pkgs toolchain xnix-ld; };
      mkClosure = import ./nix/closure.nix { inherit pkgs xnix-ld; };

      demo = import ./nix/demo.nix { inherit pkgs mkStorePath mkClosure; };
      monitor = import ./nix/monitor.nix {
        inherit pkgs toolchain;
        inherit (demo) kernel;
      };

      # The demo closure with one byte of libcrypto changed after the build.
      tampered = pkgs.runCommand "tampered-closure" { nativeBuildInputs = [ pkgs.python3 ]; } ''
        mkdir -p $out
        python3 ${./tests/tamper.py} ${demo.closures.demo}/closure.img \
          ${demo.libcrypto}/${demo.libcrypto.image} $out/closure.img
      '';

      # A closure that tests the rules the demo never trips over.
      probe = import ./nix/probe.nix {
        inherit mkStorePath mkClosure;
        inherit (demo) libc;
      };

      # The file to boot for each scenario.
      scenarios = lib.mapAttrs (_: closure: "${closure}/closure.img") demo.closures // {
        tampered = "${tampered}/closure.img";
        probe = "${probe.closure}/closure.img";
      };

      run = import ./nix/run.nix { inherit pkgs monitor; };
      runners = lib.mapAttrs (name: closure: run { inherit name closure; }) scenarios;

      # The farm example as an ordinary RISC-V Linux executable and shared library.
      traditional = import ./nix/traditional.nix { inherit pkgs toolchain; };

      # A second, much smaller machine than QEMU, which also runs in a browser.
      emu = import ./nix/emu.nix { inherit pkgs; };

      # The static site, with a playground that boots every scenario in the page.
      site = import ./nix/site.nix {
        inherit
          pkgs
          toolchain
          xnix-ld
          monitor
          ;
        emu-wasm = emu.wasm;
        scenarios =
          lib.mapAttrs (name: closure: {
            closure = scenarios.${name};
            inherit (closure) storePaths;
          }) demo.closures
          // {
            tampered = {
              closure = scenarios.tampered;
              inherit (demo.closures.demo) storePaths;
            };
          };
      };

      # Wrap a derivation as a `nix run` app.
      app = program: {
        type = "app";
        program = lib.getExe program;
      };
    in
    {
      packages.${system} = {
        inherit
          binutils
          xnix-ld
          monitor
          site
          ;
        emu = emu.native;
        emu-wasm = emu.wasm;
        farm-elf = traditional.farm;
        cow-elf = traditional.cow;

        default = runners.demo;
      }
      // lib.mapAttrs' (name: closure: lib.nameValuePair "closure-${name}" closure) demo.closures;

      # `nix run .#demo`, `.#clean`, `.#pwned`, `.#farm`, `.#tampered` and `.#probe` boot a scenario on QEMU.
      apps.${system} = lib.mapAttrs (_: app) runners // {
        default = app runners.demo;

        # Print what every store path of the demo references and imports (`nix run .#audit`).
        audit = app (
          pkgs.writeShellApplication {
            name = "audit";
            text = ''
              exec ${lib.getExe xnix-ld} audit ${
                lib.concatMapStringsSep " " (path: "${path}/${path.image}") demo.closures.demo.storePaths
              }
            '';
          }
        );

        # Serve the site at http://localhost:8000 (`nix run .#serve`).
        serve = app (import ./nix/serve.nix { inherit pkgs site; });
      };

      formatter.${system} = import ./nix/formatter.nix { inherit pkgs; };

      devShells.${system}.default = pkgs.mkShell {
        packages = [
          binutils
          toolchain.clang
          xnix-ld
          emu.native
          pkgs.qemu
          pkgs.python3
        ];
      };

      # Each scenario boots on QEMU and prints what tests/<name>.expect says.
      # The small machine then has to print the same bytes QEMU did.
      checks.${system} =
        lib.mapAttrs (
          name: runner:
          pkgs.runCommand "check-${name}" { } ''
            ${lib.getExe runner} > qemu.txt || true
            cat qemu.txt
            ${pkgs.runtimeShell} ${./tests/check.sh} qemu.txt ${./tests + "/${name}.expect"}

            ${lib.getExe emu.native} ${monitor}/monitor.bin ${scenarios.${name}} > emu.txt || true
            diff qemu.txt emu.txt
            touch $out
          ''
        ) runners
        // {
          # Importing shared code from a reference that is not trusted fails the build.
          untrusted =
            pkgs.runCommand "check-untrusted" { failed = pkgs.testers.testBuildFailure probe.untrusting; }
              ''
                grep -F "their reference is not trusted" $failed/testBuildFailure.log
                touch $out
              '';
        };

    };
}
