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

  probe = mkStorePath {
    name = "probe";
    srcs = [ ../tests/probe/probe.c ];
    references = [
      libc
      keeper
    ];
    trusts = [ keeper ];
    exports = [ "main" ];
    entry = "main";
  };
in
mkClosure probe
