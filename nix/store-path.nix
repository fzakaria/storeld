# Build one Nix store path as an storeld image (x86_64 or aarch64).
#
# References are already built in /nix/store, so every imported symbol
# resolves at build time to a constant (slot, offset) pair and its stock-ISA
# stub loads from __storeld_slot_bases[slot].
{
  pkgs,
  toolchain,
  storeld,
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
  image = "lib/${name}.sld";
  includeFlags = map (dir: "-I${dir}") (
    [ ../include ] ++ includes ++ map (ref: "${ref.dev}/include") references
  );
in
pkgs.stdenvNoCC.mkDerivation {
  name = "${name}-${toolchain.arch}";
  dontUnpack = true;

  # `out` contains ONLY the image file so `nix-store --query --references`
  # reflects the exact reference graph embedded in the image header.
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

    # Emit header, slot base table, and stock-ISA import stubs.
    storeld glue \
      --arch ${toolchain.arch} \
      --name "$out/${image}" \
      --nm llvm-nm \
      ${lib.concatMapStringsSep " " (ref: "--ref ${ref}/${ref.image}") references} \
      ${lib.concatMapStringsSep " " (symbol: "--export ${symbol}") exports} \
      ${lib.optionalString exportAll "--export-all"} \
      ${lib.optionalString (entry != null) "--entry ${entry}"} \
      -o glue.s "''${objects[@]}"
    clang --target=${toolchain.target} -c -o glue.o glue.s

    # Link at address 0, then extract flat binary bytes.
    ld.lld -static -nostdlib --build-id=none -e __storeld_header -T ${storeld}/share/storeld/image.ld \
      -o image.elf glue.o "''${objects[@]}"
    llvm-objcopy -O binary image.elf image.bin

    runHook postBuild
  '';

  installPhase = ''
    runHook preInstall

    mkdir -p $out/lib $dev/include $dev/share/storeld
    storeld seal image.bin -o $out/${image}

    cp image.elf $dev/share/storeld/image.elf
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
