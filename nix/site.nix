# The static site: the pitch, and a playground that boots the monitor
# and each scenario's closure on the WebAssembly build of emu/.
{
  pkgs,
  toolchain,
  xnix-ld,
  emu-wasm,
  monitor,
  # Scenario name -> { closure = <file to boot>; storePaths = [ ... ]; }.
  scenarios,
}:
let
  inherit (pkgs) lib;

  # What the page says about each scenario, in the order of the buttons.
  text = [
    {
      id = "demo";
      title = "xz 5.6.1, on Xnix";
      summary = "The backdoored liblzma, with every library its own store path. The payload gets seven calls and tries seven things. Five are its own doing: read sshd's memory, write sshd's stack, jump into sshd's code, call an import it never declared, and make a system call. Two go through libc, which it is allowed to call: have memcpy overwrite libc's data, and have write_out print libc's memory.";
    }
    {
      id = "pwned";
      title = "xz 5.6.1, the 2024 way";
      summary = "The same C, linked the way a process is today: one store path, one address space, and a writable table between sshd and libcrypto. The payload rewrites one pointer in that table, and from then on sshd asks the attacker whether the attacker may log in.";
    }
    {
      id = "clean";
      title = "xz 5.4.6, on Xnix";
      summary = "The clean liblzma, with every library its own store path. Nothing is denied. Honest code pays for compartments with one xlend per pointer it passes across a boundary and one xcheck per pointer it is handed.";
    }
    {
      id = "farm";
      title = "moo: two packages";
      summary = "The smallest closure: a program, farm, that calls one function, moo, in one library, cow. cow prints through libc. There is one xtail from farm into cow, one lend, one xtail from cow into libc, one system call, and the returns.";
    }
    {
      id = "tampered";

      title = "One byte flipped";
      summary = "The first scenario's closure, with a single byte of libcrypto changed after the build. sshd names libcrypto by the SHA-256 of its image, so the closure no longer contains what sshd asked for, and nothing runs.";
    }
  ];

  # What tools/site-data.py needs to know about one store path.
  storePathInput = path: {
    image = "${path}/${path.image}";
    elf = "${path.dev}/share/xnix/image.elf";
    sources = map (file: "${file}") (path.srcs ++ path.headers);
  };

  manifest = pkgs.writeText "site-manifest.json" (
    builtins.toJSON {
      scenarios = map (
        entry:
        entry
        // {
          closure = "closures/${entry.id}.img";
          storePathInputs = map storePathInput scenarios.${entry.id}.storePaths;
        }
      ) text;
    }
  );
in
pkgs.runCommand "xnix-site"
  {
    nativeBuildInputs = [
      pkgs.python3
      xnix-ld
      toolchain.binutils
    ];
    XNIX_LD = "xnix-ld";
    OBJDUMP = "${toolchain.prefix}objdump";
  }
  ''
    mkdir -p $out/closures
    cp ${../site}/* $out/
    cp ${../docs/img/mark.svg} $out/mark.svg
    cp ${emu-wasm}/emu.wasm ${monitor}/monitor.bin $out/
    ${lib.concatMapStringsSep "\n" (
      entry: "cp ${scenarios.${entry.id}.closure} $out/closures/${entry.id}.img"
    ) text}

    python3 ${../tools/site-data.py} ${manifest} $out/data.json

    # GitHub Pages runs Jekyll over a site unless told not to.
    touch $out/.nojekyll
  ''
