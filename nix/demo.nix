# Demo store-path closures (plain unmodified C) for x86_64 and aarch64.
{
  mkStorePath,
}:
let
  libc = mkStorePath {
    name = "libc-2.40";
    srcs = [ ../demo/libc/libc.c ];
    exports = [
      "write_out"
      "run_shell"
      "last_errno"
      "memcpy"
      "strlen"
      "puts"
      "print_file"
      "now_ns"
    ];
    headers = [ ../demo/libc/libc.h ];
  };

  libcrypto = mkStorePath {
    name = "openssl-3.3.0";
    srcs = [ ../demo/libcrypto/crypto.c ];
    exports = [ "crypto_verify" ];
    headers = [ ../demo/libcrypto/crypto.h ];
  };

  mkLzma =
    {
      version,
      payload,
      refs ? [ ],
    }:
    mkStorePath {
      name = "xz-${version}";
      srcs = [
        ../demo/liblzma/crc32.c
        payload
      ];
      references = refs;
      exports = [ "lzma_crc32" ];
      headers = [ ../demo/liblzma/lzma.h ];
      includes = [ ../demo/liblzma ];
    };

  lzmaClean = mkLzma {
    version = "5.4.6";
    payload = ../demo/liblzma/payload.c;
  };

  lzmaBackdoored = mkLzma {
    version = "5.6.1";
    payload = ../demo/liblzma-backdoored/payload.c;
    refs = [ libc ];
  };

  mkSystemd =
    liblzma:
    mkStorePath {
      name = "systemd-255";
      srcs = [ ../demo/libsystemd/sd.c ];
      references = [
        libc
        liblzma
      ];
      exports = [ "sd_notify" ];
      headers = [ ../demo/libsystemd/sd.h ];
    };

  mkSshd =
    liblzma:
    mkStorePath {
      name = "openssh-9.7p1";
      srcs = [
        ../demo/sshd/sshd.c
        ../demo/sshd/verify.c
      ];
      references = [
        libc
        libcrypto
        (mkSystemd liblzma)
      ];
      exports = [ "main" ];
      entry = "main";
    };

  cow = mkStorePath {
    name = "cow-1.0";
    srcs = [ ../demo/farm/cow.c ];
    references = [ libc ];
    exports = [ "moo" ];
    headers = [ ../demo/farm/cow.h ];
  };

  farm = mkStorePath {
    name = "farm-1.0";
    srcs = [ ../demo/farm/farm.c ];
    references = [ cow ];
    exports = [ "main" ];
    entry = "main";
  };

  roSlots = mkStorePath {
    name = "ro-slots-test";
    srcs = [ ../tests/ro_slots.c ];
    references = [ cow ];
    exports = [ "main" ];
    entry = "main";
  };

  relrTest = mkStorePath {
    name = "relr-test";
    srcs = [ ../tests/relr.c ];
    references = [
      libc
      cow
    ];
    exports = [ "main" ];
    entry = "main";
  };

  sshd = mkSshd lzmaClean;
  sshdBackdoored = mkSshd lzmaBackdoored;
in
{
  inherit
    libc
    libcrypto
    lzmaClean
    lzmaBackdoored
    cow
    farm
    sshd
    sshdBackdoored
    roSlots
    relrTest
    ;
  systemd = mkSystemd lzmaClean;
}
