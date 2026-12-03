# Nixpkgs stdenv setup hook for building storeld packages inside ordinary
# `pkgs.stdenv.mkDerivation` builds (`nativeBuildInputs = [ storeldHook ];`).
{
  pkgs,
  toolchain,
  storeld,
  storeld-run,
}:
let
  resourceDir = "${toolchain.clang.lib}/lib/clang/${pkgs.lib.versions.major toolchain.clang.version}";
in
pkgs.makeSetupHook
  {
    name = "storeld-hook-${toolchain.arch}";
    propagatedBuildInputs = [
      storeld
      storeld-run
      toolchain.clang
      toolchain.lld
      toolchain.bintools
    ];
    substitutions = {
      arch = toolchain.arch;
      target = toolchain.target;
      inherit resourceDir;
      imageLd = "${storeld}/share/storeld/image.ld";
      execLd = "${storeld}/share/storeld/exec.ld";
      interp = "${storeld-run}/bin/storeld-run";
    };
  }
  (
    pkgs.writeText "storeld-setup-hook.sh" ''
      export STORELD_ARCH="@arch@"
      export STORELD_TARGET="@target@"
      export STORELD_RESOURCE_DIR="@resourceDir@"
      export STORELD_IMAGE_LD="@imageLd@"
      export STORELD_EXEC_LD="@execLd@"
      export STORELD_INTERP="@interp@"
      export dontFixup=1

      useStoreldCC() {
        export CC=storeld-cc
      }
      preConfigureHooks+=(useStoreldCC)
      preBuildHooks+=(useStoreldCC)
      useStoreldCC

      addStoreldFlags() {
        if [ -d "$1/include" ]; then
          export STORELD_INCLUDE_DIRS="''${STORELD_INCLUDE_DIRS:+$STORELD_INCLUDE_DIRS:}$1/include"
        fi
        if [ -d "$1/lib" ]; then
          export STORELD_LIB_DIRS="''${STORELD_LIB_DIRS:+$STORELD_LIB_DIRS:}$1/lib"
        fi
      }

      addEnvHooks "$targetOffset" addStoreldFlags
    ''
  )
