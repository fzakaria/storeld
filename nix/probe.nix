# The probe: a root store path and a library that test the rules the
# demo never trips over. See tests/probe/probe.c.
{
  mkStorePath,
  mkClosure,
  # The demo's libc, for writing to the console.
  libc,
}:
let
  keeper = mkStorePath {
    name = "probe-keeper";
    srcs = [ ../tests/probe/keeper.c ];
    references = [ libc ];
    exports = [
      "keeper_leave_mark"
      "keeper_dig"
      "keeper_find_marks"
      "keeper_read_s1"
      "keeper_climb"
    ];
    sharedExports = [ "keeper_call_from_shared" ];
    headers = [ ../tests/probe/keeper.h ];
  };

  # The root, which imports shared code from the keeper. Whether the
  # root says it trusts the keeper is the difference between a build
  # and a refusal.
  mkProbe =
    { name, trusts }:
    mkStorePath {
      inherit name trusts;
      srcs = [ ../tests/probe/probe.c ];
      references = [
        libc
        keeper
      ];
      exports = [ "main" ];
      entry = "main";
    };
in
{
  closure = mkClosure (mkProbe {
    name = "probe";
    trusts = [ keeper ];
  });

  # xnix-ld has to refuse this one: the keeper's shared code would run
  # as a store path that never said the keeper may.
  untrusting = mkProbe {
    name = "probe-untrusting";
    trusts = [ ];
  };
}
