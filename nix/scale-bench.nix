# Scaling benchmark sweep across 40 libraries: 1,000 -> 10,000 -> 50,000 -> 200,000
# cross-library C++-mangled symbols, demonstrating O(N * M) ELF/ld.so growth vs.
# O(store paths) flat startup and private RAM for storeld.
{
  pkgs,
  toolchain,
  mkStorePath,
  storeld-run,
  libc,
}:
let
  inherit (pkgs) lib;
  dynamicLinker = "${pkgs.glibc}/lib/ld-linux-x86-64.so.2";

  mkCase =
    {
      nlibs,
      symsPerLib,
    }:
    let
      totalSyms = nlibs * symsPerLib;
      tag = "${toString nlibs}x${toString symsPerLib}";
      libIndices = lib.range 0 (nlibs - 1);
      pad2 = i: if i < 10 then "0${toString i}" else toString i;

      sources = pkgs.runCommand "scale-sources-${tag}" { nativeBuildInputs = [ pkgs.python3 ]; } ''
        python3 ${../tools/gen-scale-bench.py} \
          --libs ${toString nlibs} \
          --syms-per-lib ${toString symsPerLib} \
          --out $out
      '';

      # storeld build: nlibs library store paths + 1 root app store path.
      storeldLibs = map (
        i:
        mkStorePath {
          name = "scale-${tag}-mod${pad2 i}";
          srcs = [ "${sources}/mod${pad2 i}.S" ];
          exportAll = true;
        }
      ) libIndices;

      storeldApp = mkStorePath {
        name = "scale-${tag}-app";
        srcs = [
          "${sources}/scale_main.c"
          "${sources}/scale_calls.S"
        ];
        references = [ libc ] ++ storeldLibs;
        exports = [ "main" ];
        entry = "main";
      };

      # Standard ELF build using stock clang, lld, and host glibc ld.so.
      elfCflags = [
        "--target=${toolchain.target}"
        "-fPIC"
        "-O2"
        "-ffreestanding"
        "-fno-builtin"
        "-fno-asynchronous-unwind-tables"
        "-fno-stack-protector"
        "-resource-dir=${toolchain.clang.lib}/lib/clang/${lib.versions.major toolchain.clang.version}"
        "-I${../demo/libc}"
      ];

      elfLibc =
        pkgs.runCommand "scale-${tag}-elf-libc"
          {
            nativeBuildInputs = [
              toolchain.clang
              toolchain.lld
            ];
          }
          ''
            clang ${lib.escapeShellArgs elfCflags} -c -o libc.o ${../demo/libc/libc.c}
            mkdir -p $out/lib
            ld.lld -shared -soname libstoreld_libc.so -z relro -z now \
              -o $out/lib/libstoreld_libc.so libc.o
          '';

      elfLibs = map (
        i:
        pkgs.runCommand "scale-${tag}-elf-mod${pad2 i}"
          {
            nativeBuildInputs = [
              toolchain.clang
              toolchain.lld
            ];
          }
          ''
            clang --target=${toolchain.target} -c -o mod.o ${sources}/mod${pad2 i}.S
            mkdir -p $out/lib
            ld.lld -shared -soname libmod${pad2 i}.so -z relro -z now \
              -o $out/lib/libmod${pad2 i}.so mod.o
          ''
      ) libIndices;

      rpath = lib.concatStringsSep ":" ([ "${elfLibc}/lib" ] ++ map (d: "${d}/lib") elfLibs);
      linkFlags = [
        "-L${elfLibc}/lib"
        "-lstoreld_libc"
      ]
      ++ lib.concatMap (
        i:
        let
          d = builtins.elemAt elfLibs i;
        in
        [
          "-L${d}/lib"
          "-lmod${pad2 i}"
        ]
      ) libIndices;

      mkElfApp =
        { variant, extraLdFlags }:
        pkgs.runCommand "scale-${tag}-elf-app-${variant}"
          {
            nativeBuildInputs = [
              toolchain.clang
              toolchain.lld
            ];
          }
          ''
            clang ${lib.escapeShellArgs elfCflags} -c -o main.o ${sources}/scale_main.c
            clang --target=${toolchain.target} -c -o calls.o ${sources}/scale_calls.S
            clang --target=${toolchain.target} -c -o start.o ${../tools/elf_start.S}
            mkdir -p $out/bin
            ld.lld -pie -e _start --dynamic-linker ${dynamicLinker} --enable-new-dtags \
              -rpath ${rpath} ${lib.escapeShellArgs extraLdFlags} \
              -o $out/bin/scale start.o main.o calls.o ${lib.escapeShellArgs linkFlags}
          '';

      elfAppNow = mkElfApp {
        variant = "now";
        extraLdFlags = [
          "-z"
          "relro"
          "-z"
          "now"
        ];
      };

      elfAppLazy = mkElfApp {
        variant = "lazy";
        extraLdFlags = [
          "-z"
          "lazy"
        ];
      };

      elfFiles = [
        "${elfAppNow}/bin/scale"
        "${elfLibc}/lib/libstoreld_libc.so"
      ]
      ++ map (i: "${builtins.elemAt elfLibs i}/lib/libmod${pad2 i}.so") libIndices;

      storeldFiles = [
        "${storeldApp}/${storeldApp.image}"
        "${libc}/${libc.image}"
      ]
      ++ map (p: "${p}/${p.image}") storeldLibs;
    in
    {
      symbols = totalSyms;
      libs = nlibs;
      elfNow = "${elfAppNow}/bin/scale";
      elfLazy = "${elfAppLazy}/bin/scale";
      storeldRun = lib.getExe storeld-run;
      storeldRoot = "${storeldApp}/${storeldApp.image}";
      inherit elfFiles storeldFiles;
    };

  cases = [
    (mkCase {
      nlibs = 40;
      symsPerLib = 25;
    }) # 1,000 symbols
    (mkCase {
      nlibs = 40;
      symsPerLib = 250;
    }) # 10,000 symbols
    (mkCase {
      nlibs = 40;
      symsPerLib = 1250;
    }) # 50,000 symbols
    (mkCase {
      nlibs = 40;
      symsPerLib = 5000;
    }) # 200,000 symbols
  ];

  manifest = pkgs.writeText "scale-bench-manifest.json" (builtins.toJSON cases);

  runner = pkgs.writeShellApplication {
    name = "storeld-bench-scale";
    runtimeInputs = [ pkgs.python3 ];
    text = ''
      exec python3 ${../tools/run-scale-bench.py} --manifest ${manifest} "$@"
    '';
  };
in
{
  inherit cases manifest runner;
}
