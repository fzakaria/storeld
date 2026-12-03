{
  description = "Store-path linking for Nix on Linux (x86_64 & aarch64): O(symbols) -> O(store paths)";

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

      storeld = import ./nix/storeld.nix { inherit pkgs; };

      toolchainX86 = import ./nix/toolchain.nix {
        inherit pkgs;
        arch = "x86_64";
      };
      toolchainArm = import ./nix/toolchain.nix {
        inherit pkgs;
        arch = "aarch64";
      };

      loaderX86 = import ./nix/loader.nix {
        inherit pkgs;
        toolchain = toolchainX86;
      };
      loaderArm = import ./nix/loader.nix {
        inherit pkgs;
        toolchain = toolchainArm;
      };

      mkStorePathX86 = import ./nix/store-path.nix {
        inherit pkgs storeld;
        toolchain = toolchainX86;
        storeld-run = loaderX86;
      };
      mkStorePathArm = import ./nix/store-path.nix {
        inherit pkgs storeld;
        toolchain = toolchainArm;
        storeld-run = loaderArm;
      };

      demoX86 = import ./nix/demo.nix { mkStorePath = mkStorePathX86; };
      demoArm = import ./nix/demo.nix { mkStorePath = mkStorePathArm; };

      tradX86 = import ./nix/traditional.nix {
        inherit pkgs;
        toolchain = toolchainX86;
      };
      tradArm = import ./nix/traditional.nix {
        inherit pkgs;
        toolchain = toolchainArm;
      };

      bench = import ./nix/bench.nix {
        inherit pkgs;
        toolchain = toolchainX86;
        mkStorePath = mkStorePathX86;
        storeld-run = loaderX86;
        inherit (demoX86) libc;
      };

      scaleBench = import ./nix/scale-bench.nix {
        inherit pkgs;
        toolchain = toolchainX86;
        mkStorePath = mkStorePathX86;
        storeld-run = loaderX86;
        inherit (demoX86) libc;
      };

      storeldHook = import ./nix/hook.nix {
        inherit pkgs storeld;
        toolchain = toolchainX86;
        storeld-run = loaderX86;
      };

      # Ordinary pkgs.stdenv.mkDerivation builds driven transparently by storeldHook.
      libcStdenv = pkgs.stdenv.mkDerivation {
        name = "libc-stdenv-2.40";
        src = ./demo/libc;
        nativeBuildInputs = [ storeldHook ];
        buildPhase = "$CC -shared -o libc.so libc.c";
        installPhase = ''
          install -D libc.so $out/lib/libc.so
          install -D libc.h $out/include/libc.h
        '';
      };

      cowStdenv = pkgs.stdenv.mkDerivation {
        name = "cow-stdenv-1.0";
        src = ./demo/farm;
        nativeBuildInputs = [ storeldHook ];
        buildInputs = [ libcStdenv ];
        buildPhase = "$CC -shared -o libcow.so cow.c -lc";
        installPhase = ''
          install -D libcow.so $out/lib/libcow.so
          install -D cow.h $out/include/cow.h
        '';
      };

      farmStdenv = pkgs.stdenv.mkDerivation {
        name = "farm-stdenv-1.0";
        src = ./demo/farm;
        nativeBuildInputs = [ storeldHook ];
        buildInputs = [ cowStdenv ];
        buildPhase = "$CC -o farm farm.c -lcow";
        installPhase = "install -D -m755 farm $out/bin/farm";
      };

      mkRunX86 =
        {
          name,
          root,
          extraFlags ? "--verify --stats",
        }:
        pkgs.writeShellApplication {
          inherit name;
          text = ''
            exec ${lib.getExe loaderX86} ${extraFlags} ${root}/${root.image} "$@"
          '';
        };

      mkRunArm =
        {
          name,
          root,
          extraFlags ? "--verify --stats",
        }:
        pkgs.writeShellApplication {
          inherit name;
          text = ''
            exec ${pkgs.qemu-user}/bin/qemu-aarch64 ${lib.getExe loaderArm} ${extraFlags} ${root}/${root.image} "$@"
          '';
        };

      app = program: {
        type = "app";
        program = lib.getExe program;
      };

      runFarmX86 = mkRunX86 {
        name = "storeld-farm";
        root = demoX86.farm;
      };
      runFarmArm = mkRunArm {
        name = "storeld-farm-aarch64";
        root = demoArm.farm;
      };
      runSshdX86 = mkRunX86 {
        name = "storeld-sshd";
        root = demoX86.sshd;
      };
      runSshdArm = mkRunArm {
        name = "storeld-sshd-aarch64";
        root = demoArm.sshd;
      };

      auditApp = pkgs.writeShellApplication {
        name = "storeld-audit";
        text = ''
          exec ${lib.getExe storeld} audit \
            ${demoX86.sshd}/${demoX86.sshd.image} \
            ${demoX86.systemd}/${demoX86.systemd.image} \
            ${demoX86.libcrypto}/${demoX86.libcrypto.image} \
            ${demoX86.lzmaClean}/${demoX86.lzmaClean.image} \
            ${demoX86.libc}/${demoX86.libc.image}
        '';
      };

      diffApp = pkgs.writeShellApplication {
        name = "storeld-diff";
        text = ''
          exec ${lib.getExe storeld} diff \
            ${demoX86.lzmaClean}/${demoX86.lzmaClean.image} \
            ${demoX86.lzmaBackdoored}/${demoX86.lzmaBackdoored.image}
        '';
      };
    in
    {
      packages.${system} = {
        inherit storeld storeldHook;
        storeld-run = loaderX86;
        storeld-run-aarch64 = loaderArm;
        farm-x86_64 = demoX86.farm;
        farm-stdenv = farmStdenv;
        farm-aarch64 = demoArm.farm;
        farm-elf-x86_64 = tradX86.farm;
        farm-elf-aarch64 = tradArm.farm;
        sshd-x86_64 = demoX86.sshd;
        sshd-aarch64 = demoArm.sshd;
        bench = bench.runner;
        bench-scale = scaleBench.runner;
        default = bench.runner;
      };

      apps.${system} = {
        default = app runSshdX86;
        sshd = app runSshdX86;
        sshd-aarch64 = app runSshdArm;
        farm = app runFarmX86;
        farm-aarch64 = app runFarmArm;
        bench = app bench.runner;
        bench-scale = app scaleBench.runner;
        audit = app auditApp;
        diff = app diffApp;
      };

      formatter.${system} = import ./nix/formatter.nix { inherit pkgs; };

      devShells.${system}.default = pkgs.mkShell {
        packages = [
          storeld
          loaderX86
          toolchainX86.clang
          toolchainX86.lld
          toolchainX86.bintools
          pkgs.qemu-user
          pkgs.python3
        ];
      };

      checks.${system} = {
        farm-x86_64 =
          pkgs.runCommand "check-farm-x86_64" { nativeBuildInputs = [ toolchainX86.bintools ]; }
            ''
              # 1. Native Linux execve() via ELF PT_INTERP = storeld-run.
              native=$(${demoX86.farm}/${demoX86.farm.image})
              test "$native" = "moo"
              llvm-readelf -l ${demoX86.farm}/${demoX86.farm.image} | grep -F "storeld-run"
              # 2. Direct CLI invocation with --verify --stats.
              got=$(${lib.getExe runFarmX86} 2>err.txt)
              cat err.txt
              test "$got" = "moo"
              grep -F "3 store paths" err.txt
              grep -F "2 slot writes" err.txt
              touch $out
            '';

        farm-aarch64 = pkgs.runCommand "check-farm-aarch64" { } ''
          # 1. Native PT_INTERP execution under qemu-aarch64.
          native=$(${pkgs.qemu-user}/bin/qemu-aarch64 ${demoArm.farm}/${demoArm.farm.image})
          test "$native" = "moo"
          # 2. Direct CLI invocation with --verify --stats.
          got=$(${lib.getExe runFarmArm} 2>err.txt)
          cat err.txt
          test "$got" = "moo"
          grep -F "3 store paths" err.txt
          grep -F "2 slot writes" err.txt
          touch $out
        '';

        sshd-x86_64 = pkgs.runCommand "check-sshd-x86_64" { } ''
          ${lib.getExe runSshdX86} > out.txt 2> err.txt
          cat err.txt
          cat out.txt
          grep -F "sshd: alice from 198.51.100.7: accepted" out.txt
          grep -F "sshd: root from 203.0.113.66: denied" out.txt
          grep -F "systemd: READY=1" out.txt
          grep -F "root sha256:" err.txt
          touch $out
        '';

        sshd-aarch64 = pkgs.runCommand "check-sshd-aarch64" { } ''
          ${lib.getExe runSshdArm} > out.txt 2> err.txt
          cat err.txt
          cat out.txt
          grep -F "sshd: alice from 198.51.100.7: accepted" out.txt
          grep -F "sshd: root from 203.0.113.66: denied" out.txt
          grep -F "systemd: READY=1" out.txt
          touch $out
        '';

        # Flip 1 byte in a copied dependency ELF and verify --verify refuses to boot.
        tampered = pkgs.runCommand "check-tampered" { nativeBuildInputs = [ pkgs.python3 ]; } ''
          cp ${demoX86.farm}/${demoX86.farm.image} farm
          cp ${demoX86.cow}/${demoX86.cow.image} cow.so
          chmod +w farm cow.so
          python3 - <<'EOF'
          from pathlib import Path

          # Point farm's ref 0 at our local tampered cow.so while keeping the original hash.
          cow = bytearray(Path("cow.so").read_bytes())
          cow[-1] ^= 0xff
          Path("cow.so").write_bytes(cow)

          farm = bytearray(Path("farm").read_bytes())
          orig = b"${demoX86.cow}/${demoX86.cow.image}"
          repl = b"./cow.so" + b"\0" * (len(orig) - len(b"./cow.so"))
          idx = farm.index(orig)
          farm[idx:idx+len(orig)] = repl
          Path("farm").write_bytes(farm)
          EOF

          set +e
          ${lib.getExe loaderX86} --verify ./farm > out.txt 2> err.txt
          rc=$?
          set -e
          cat err.txt
          test "$rc" -eq 126
          grep -F "REFUSED" err.txt
          touch $out
        '';

        # Slot base table is mprotect'd PROT_READ before main(); writing to it must SIGSEGV.
        ro-slots = pkgs.runCommand "check-ro-slots" { } ''
          set +e
          ${demoX86.roSlots}/${demoX86.roSlots.image} > out.txt 2> err.txt
          rc=$?
          set -e
          grep -F "moo" out.txt
          # 139 = 128 + SIGSEGV (11)
          test "$rc" -eq 139
          touch $out
        '';

        # Packed DT_RELR relative relocations: global string tables, vtables, and cross-lib fn ptrs.
        relr-x86_64 =
          pkgs.runCommand "check-relr-x86_64" { nativeBuildInputs = [ toolchainX86.bintools ]; }
            ''
              STORELD_STATS=1 ${demoX86.relrTest}/${demoX86.relrTest.image} > out.txt 2> err.txt
              cat err.txt
              cat out.txt
              llvm-readelf --relocs ${demoX86.relrTest}/${demoX86.relrTest.image} | grep -F ".relr.dyn"
              grep -F "RELR" err.txt
              grep -F "relr: ok" out.txt
              grep -F "relr: relro" out.txt
              grep -F "relr: local_fn" out.txt
              grep -F "moo" out.txt
              grep -F "relr: rw mutated" out.txt
              touch $out
            '';

        relr-aarch64 = pkgs.runCommand "check-relr-aarch64" { } ''
          STORELD_STATS=1 ${pkgs.qemu-user}/bin/qemu-aarch64 ${demoArm.relrTest}/${demoArm.relrTest.image} > out.txt 2> err.txt
          cat err.txt
          cat out.txt
          grep -F "RELR" err.txt
          grep -F "relr: local_fn" out.txt
          grep -F "moo" out.txt
          grep -F "relr: rw mutated" out.txt
          touch $out
        '';

        # Diffing clean vs compromised xz flags the added libc ref and run_shell import.
        diff-xz = pkgs.runCommand "check-diff-xz" { } ''
          ${lib.getExe diffApp} > diff.txt
          cat diff.txt
          grep -F "+ ref" diff.txt
          grep -F "+ import run_shell" diff.txt
          touch $out
        '';

        # End-to-end verification of the 5,000-symbol ELF vs storeld benchmark.
        bench = pkgs.runCommand "check-bench" { } ''
          ${lib.getExe bench.runner} --spawns 20 --rounds 50 --json bench.json | tee bench.txt
          grep -F "storeld (storeld-run)" bench.txt
          touch $out
        '';

        # Ordinary stdenv.mkDerivation + storeldHook produces a standard Linux ELF with PT_INTERP = storeld-run.
        stdenv-farm =
          pkgs.runCommand "check-stdenv-farm" { nativeBuildInputs = [ toolchainX86.bintools ]; }
            ''
              got=$(${farmStdenv}/bin/farm)
              test "$got" = "moo"
              llvm-readelf -l ${farmStdenv}/bin/farm | grep -F "storeld-run"
              llvm-readelf --relocs ${farmStdenv}/bin/farm | grep -F "There are no relocations"
              ${lib.getExe storeld} audit ${farmStdenv}/bin/farm | tee audit.txt
              grep -F "libcow.so" audit.txt
              touch $out
            '';
      };
    };
}
