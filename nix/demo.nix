# The demo: a toy sshd and the libraries it uses, each one a store
# path, built once with a clean liblzma and once with a backdoored one.
{
  pkgs,
  mkStorePath,
  mkClosure,
}:
let
  # The system call interface of the monitor.
  kernel = mkStorePath {
    name = "xnix-kernel-0.1";
    kind = "kernel";
    syscalls = {
      sys_write = 0;
      sys_exec = 1;
    };
    headers = [ ../demo/kernel.h ];
  };

  libc = mkStorePath {
    name = "libc-2.40";
    srcs = [ ../demo/libc/libc.c ];
    references = [ kernel ];
    exports = [
      "write_out"
      "run_shell"
      "last_errno"
    ];
    # memcpy keeps no state, so it runs as whoever calls it.
    sharedExports = [ "memcpy" ];
    headers = [ ../demo/libc/libc.h ];
  };

  # libcrypto references nothing, not even libc.
  libcrypto = mkStorePath {
    name = "openssl-3.3.0";
    srcs = [ ../demo/libcrypto/crypto.c ];
    exports = [ "crypto_verify" ];
    headers = [ ../demo/libcrypto/crypto.h ];
  };

  mkLzma =
    { version, payload }:
    mkStorePath {
      name = "xz-${version}";
      srcs = [
        ../demo/liblzma/crc32.c
        payload
      ];
      references = [ libc ];
      trusts = [ libc ];
      exports = [ "lzma_crc32" ];
      headers = [ ../demo/liblzma/lzma.h ];
      includes = [ ../demo/liblzma ];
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
      # libc's shared code may run as libsystemd. liblzma's may not.
      trusts = [ libc ];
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

  # The smallest closure there could be: a program and one library.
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

  lzmaClean = mkLzma {
    version = "5.4.6";
    payload = ../demo/liblzma/payload.c;
  };
  lzmaBackdoored = mkLzma {
    version = "5.6.1";
    payload = ../demo/liblzma-backdoored/payload.c;
  };

  # The same sources as one store path: one address space, one set of
  # permissions, and a writable table between sshd and libcrypto.
  legacy = mkStorePath {
    name = "openssh-monolith";
    srcs = [
      ../demo/sshd/sshd.c
      ../demo/legacy/verify.c
      ../demo/legacy/payload.c
      ../demo/libcrypto/crypto.c
      ../demo/liblzma/crc32.c
      ../demo/libsystemd/sd.c
      ../demo/libc/libc.c
    ];
    references = [ kernel ];
    exports = [ "main" ];
    entry = "main";
    includes = [
      ../demo/libc
      ../demo/libcrypto
      ../demo/liblzma
      ../demo/libsystemd
      ../demo/legacy
    ];
    cflags = [ "-DXNIX_LEGACY" ];
  };
in
{
  inherit
    kernel
    libc
    libcrypto
    lzmaClean
    lzmaBackdoored
    legacy
    ;

  closures = {
    # The backdoored liblzma, every library its own store path.
    demo = mkClosure (mkSshd lzmaBackdoored);
    # The clean liblzma, every library its own store path.
    clean = mkClosure (mkSshd lzmaClean);
    # The backdoored liblzma, everything in one store path.
    pwned = mkClosure legacy;
    # A program that calls one function in one library.
    farm = mkClosure farm;

  };
}
