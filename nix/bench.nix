# Apples-to-apples Linux benchmark: 10 libraries x 500 exported functions
# (5,000 cross-library symbols) built two ways from identical C sources:
#   1. Standard Linux ELF shared libraries + glibc ld.so (BIND_NOW and lazy)
#   2. storeld store-path images + storeld-run
{
  pkgs,
  toolchain,
  mkStorePath,
  storeld-run,
  libc,
  nlibs ? 10,
  symsPerLib ? 500,
}:
let
  inherit (pkgs) lib;
  totalSyms = nlibs * symsPerLib;

  sources =
    pkgs.runCommand "bench-sources-${toString totalSyms}" { nativeBuildInputs = [ pkgs.python3 ]; }
      ''
        python3 ${../tools/gen-bench.py} --libs ${toString nlibs} \
          --syms-per-lib ${toString symsPerLib} --out $out
      '';

  libIndices = lib.range 0 (nlibs - 1);

  # storeld build: 10 library store paths + 1 root app store path.
  storeldLibs = map (
    i:
    mkStorePath {
      name = "bench-mod${toString i}";
      srcs = [ "${sources}/mod${toString i}.c" ];
      headers = [ "${sources}/mod${toString i}.h" ];
      exportAll = true;
    }
  ) libIndices;

  storeldApp = mkStorePath {
    name = "bench-app";
    srcs = [ "${sources}/bench_main.c" ];
    references = [ libc ] ++ storeldLibs;
    exports = [ "main" ];
    entry = "main";
  };

  # Standard ELF build on x86_64-linux using the host glibc dynamic linker.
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
    "-I${sources}"
  ];

  elfLibc =
    pkgs.runCommand "bench-elf-libc"
      {
        nativeBuildInputs = [
          toolchain.clang
          toolchain.lld
        ];
      }
      ''
        clang ${lib.escapeShellArgs elfCflags} -c -o libc.o ${../demo/libc/libc.c}
        mkdir -p $out/lib
        ld.lld -shared -soname libstoreld_libc.so -z relro -z now -o $out/lib/libstoreld_libc.so libc.o
      '';

  elfLibs = map (
    i:
    pkgs.runCommand "bench-elf-mod${toString i}"
      {
        nativeBuildInputs = [
          toolchain.clang
          toolchain.lld
        ];
      }
      ''
        clang ${lib.escapeShellArgs elfCflags} -c -o mod.o ${sources}/mod${toString i}.c
        mkdir -p $out/lib
        ld.lld -shared -soname libmod${toString i}.so -z relro -z now \
          -o $out/lib/libmod${toString i}.so mod.o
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
      "-lmod${toString i}"
    ]
  ) libIndices;

  dynamicLinker = "${pkgs.glibc}/lib/ld-linux-x86-64.so.2";

  mkElfApp =
    { variant, extraLdFlags }:
    pkgs.runCommand "bench-elf-app-${variant}"
      {
        nativeBuildInputs = [
          toolchain.clang
          toolchain.lld
        ];
      }
      ''
        clang ${lib.escapeShellArgs elfCflags} -c -o main.o ${sources}/bench_main.c
        clang --target=${toolchain.target} -c -o start.o ${../tools/elf_start.S}
        mkdir -p $out/bin
        ld.lld -pie -e _start --dynamic-linker ${dynamicLinker} --enable-new-dtags \
          -rpath ${rpath} ${lib.escapeShellArgs extraLdFlags} \
          -o $out/bin/bench start.o main.o ${lib.escapeShellArgs linkFlags}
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

  allElfLibFiles = [
    "${elfLibc}/lib/libstoreld_libc.so"
  ]
  ++ map (i: "${builtins.elemAt elfLibs i}/lib/libmod${toString i}.so") libIndices;

  allStoreldImages = [ "${libc}/${libc.image}" ] ++ map (p: "${p}/${p.image}") storeldLibs;

  runner = pkgs.writeShellApplication {
    name = "storeld-bench";
    runtimeInputs = [
      pkgs.python3
      toolchain.bintools
    ];
    text = ''
      exec python3 ${../tools/run-bench.py} \
        --elf-now ${elfAppNow}/bin/bench \
        --elf-lazy ${elfAppLazy}/bin/bench \
        ${lib.concatMapStringsSep " " (f: "--elf-lib ${f}") allElfLibFiles} \
        --storeld-run ${lib.getExe storeld-run} \
        --storeld-root ${storeldApp}/${storeldApp.image} \
        ${lib.concatMapStringsSep " " (f: "--storeld-image ${f}") allStoreldImages} \
        --readelf llvm-readelf \
        --syms ${toString totalSyms} \
        "$@"
    '';
  };
in
{
  inherit
    sources
    storeldLibs
    storeldApp
    elfLibc
    elfLibs
    elfAppNow
    elfAppLazy
    runner
    totalSyms
    ;
}
