# Build one store path as an Xnix image.
#
# The references are built first, as they are for any Nix derivation.
# Their images are finished bytes, so this build reads the offset of
# every symbol it imports straight out of them, and their hashes go
# into the image as its references.
{
  pkgs,
  toolchain,
  xnix-ld,
}:
{
  name,
  # C sources.
  srcs ? [ ],
  # Store paths this one may call. The position in the list is the slot.
  references ? [ ],
  # Functions other store paths may call. The code runs as this store path.
  exports ? [ ],
  # Functions other store paths may borrow. The code runs as its caller,
  # with the caller's memory and none of this store path's data.
  sharedExports ? [ ],
  # References whose shared code may run as this store path.
  trusts ? [ ],
  # The exported function a machine starts in, for a root.
  entry ? null,
  # Headers for the store paths built against this one.
  headers ? [ ],
  # Extra include directories and flags for this build only.
  includes ? [ ],
  cflags ? [ ],
  # "store-path", or "kernel" for the system call interface.
  kind ? "store-path",
  # For a kernel: system call names and their numbers.
  syscalls ? { },
}:
let
  inherit (pkgs) lib;
  image = "lib/${name}.xnix";
  as = "${toolchain.prefix}as";

  includeFlags = map (dir: "-I${dir}") (
    [ ../include ] ++ includes ++ map (ref: "${ref.dev}/include") references
  );
in
pkgs.stdenvNoCC.mkDerivation {
  inherit name;
  dontUnpack = true;

  # `out` is the image and nothing else, so the references Nix records
  # for `out` are exactly the references in the image's header. Headers,
  # the ELF and the generated assembly are for builds and for people.
  outputs = [
    "out"
    "dev"
  ];

  nativeBuildInputs = [
    toolchain.clang
    toolchain.binutils
    xnix-ld
  ];

  buildPhase = ''
    runHook preBuild

    # The store path's own headers, under the names its sources include.
    mkdir -p self
    ${lib.concatMapStringsSep "\n" (header: "cp ${header} self/${baseNameOf header}") headers}

    # C to assembly with clang, assembly to objects with the patched as.
    objects=()
    ${lib.concatMapStringsSep "\n" (src: "cp ${src} ${baseNameOf src}") srcs}
    for src in ${lib.escapeShellArgs (map baseNameOf srcs)}; do
      base=$(basename "$src" .c)
      clang ${lib.escapeShellArgs (toolchain.cflags ++ cflags ++ includeFlags)} -Iself \
        -S -fno-integrated-as -o "$base.s" "$src"
      ${as} -march=${toolchain.march}_xnix -mno-relax -o "$base.o" "$base.s"
      objects+=("$base.o")
    done

    # An image is never patched at load time, so no object may ask for that.
    if [ ''${#objects[@]} -gt 0 ]; then
      xnix-ld check --readelf ${toolchain.prefix}readelf "''${objects[@]}"
    fi

    # The header, one stub per import and one thunk per export.
    xnix-ld glue \
      --name "$out" \
      --kind ${kind} \
      --nm ${toolchain.prefix}nm \
      ${lib.concatMapStringsSep " " (ref: "--ref ${ref}/${ref.image}") references} \
      ${lib.concatMapStringsSep " " (symbol: "--export ${symbol}") exports} \
      ${lib.concatMapStringsSep " " (symbol: "--share ${symbol}") sharedExports} \
      ${lib.concatMapStringsSep " " (ref: "--trust ${ref}/${ref.image}") trusts} \
      ${lib.concatStringsSep " " (lib.mapAttrsToList (n: v: "--syscall ${n}=${toString v}") syscalls)} \
      ${lib.optionalString (entry != null) "--entry ${entry}"} \
      -o glue.s "''${objects[@]}"
    ${as} -march=${toolchain.march}_xnix -mno-relax -o glue.o glue.s

    # Link at address 0, then keep only the bytes.
    ${toolchain.prefix}ld --no-relax -T ${xnix-ld}/share/xnix/image.ld \
      -o image.elf glue.o "''${objects[@]}"
    ${toolchain.prefix}objcopy -O binary image.elf image.bin

    runHook postBuild
  '';

  installPhase = ''
    runHook preInstall

    mkdir -p $out/lib $dev/include $dev/share/xnix
    xnix-ld seal image.bin -o $out/${image}

    # objdump reads the ELF, and glue.s shows what the link step wrote.
    cp image.elf $dev/share/xnix/image.elf
    cp glue.s $dev/share/xnix/glue.s
    cp -r self/. $dev/include/

    runHook postInstall
  '';

  # stdenv's fixup would strip and patch files that have to stay as built.
  dontFixup = true;

  passthru = {
    inherit
      image
      references
      srcs
      headers
      kind
      ;
  };
}
