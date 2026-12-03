# Build one Nix store path as a store-path-linked Linux ELF64 PIE/DSO (x86_64 or aarch64).
#
# References are already built in /nix/store, so every imported symbol
# resolves at build time to a constant (slot, offset) pair and its stock-ISA
# stub loads from __storeld_slot_bases[slot].
#
# Executables (entry != null) carry PT_INTERP = storeld-run so Linux execs them
# directly via the kernel ELF loader; libraries are standard ET_DYN .so files
# carrying a .storeld section (PT_STORELD) and zero .dynsym/.rela.*/.got/.plt.
{
  pkgs,
  toolchain,
  storeld,
  storeld-run,
}:
{
  name,
  srcs ? [ ],
  references ? [ ],
  exports ? [ ],
  exportAll ? false,
  entry ? null,
  headers ? [ ],
  includes ? [ ],
  cflags ? [ ],
}:
let
  inherit (pkgs) lib;
  isExec = entry != null;
  image = if isExec then "bin/${name}" else "lib/${name}.so";
  linkerScript =
    if isExec then "${storeld}/share/storeld/exec.ld" else "${storeld}/share/storeld/image.ld";
  includeFlags = map (dir: "-I${dir}") (
    [ ../include ] ++ includes ++ map (ref: "${ref.dev}/include") references
  );
in
pkgs.stdenvNoCC.mkDerivation {
  name = "${name}-${toolchain.arch}";
  dontUnpack = true;

  # `out` contains ONLY the ELF file so `nix-store --query --references`
  # reflects the exact reference graph embedded in .storeld (plus PT_INTERP).
  outputs = [
    "out"
    "dev"
  ];

  nativeBuildInputs = [
    toolchain.clang
    toolchain.lld
    toolchain.bintools
    storeld
  ];

  buildPhase = ''
    runHook preBuild

    mkdir -p self
    ${lib.concatMapStringsSep "\n" (header: "cp ${header} self/${baseNameOf header}") headers}

    objects=()
    ${lib.concatMapStringsSep "\n" (src: "cp ${src} ${baseNameOf src}") srcs}
    for src in ${lib.escapeShellArgs (map baseNameOf srcs)}; do
      case "$src" in
        *.S|*.s)
          base=$(basename "$src" | sed 's/\.[Ss]$//')
          clang --target=${toolchain.target} -c -o "$base.o" "$src"
          ;;
        *)
          base=$(basename "$src" .c)
          clang ${lib.escapeShellArgs (toolchain.cflags ++ cflags ++ includeFlags)} -Iself \
            -c -o "$base.o" "$src"
          ;;
      esac
      objects+=("$base.o")
    done

    # Reject any load-time absolute relocations.
    if [ ''${#objects[@]} -gt 0 ]; then
      storeld check --readelf llvm-readelf "''${objects[@]}"
    fi

    # Emit .interp (for executables), .storeld metadata, slot table, and stubs.
    storeld glue \
      --arch ${toolchain.arch} \
      --name "$out/${image}" \
      --nm llvm-nm \
      ${lib.concatMapStringsSep " " (ref: "--ref ${ref}/${ref.image}") references} \
      ${lib.concatMapStringsSep " " (symbol: "--export ${symbol}") exports} \
      ${lib.optionalString exportAll "--export-all"} \
      ${lib.optionalString isExec "--entry ${entry} --interp ${storeld-run}/bin/storeld-run"} \
      -o glue.s "''${objects[@]}"
    clang --target=${toolchain.target} -fPIE -c -o glue.o glue.s

    # Link directly into a standard Linux ELF64 PIE/DSO with packed RELR relative relocations.
    ld.lld -pie -nostdlib --no-dynamic-linker --pack-dyn-relocs=relr --build-id=none \
      -z max-page-size=4096 \
      -e ${if isExec then entry else "0"} \
      -T ${linkerScript} \
      -o image.elf glue.o "''${objects[@]}"

    runHook postBuild
  '';

  installPhase = ''
    runHook preInstall

    mkdir -p $out/$(dirname ${image}) $dev/include $dev/share/storeld
    install -m ${if isExec then "755" else "644"} image.elf $out/${image}
    cp glue.s $dev/share/storeld/glue.s
    cp -r self/. $dev/include/

    runHook postInstall
  '';

  dontFixup = true;

  passthru = {
    inherit
      image
      references
      srcs
      headers
      ;
    inherit (toolchain) arch;
  };
}
