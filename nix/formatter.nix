# `nix fmt`: tree-wide formatter (nixfmt, clang-format, ruff, and prettier for web/markdown).
{ pkgs }:
pkgs.nixfmt-tree.override {
  runtimeInputs = [
    pkgs.clang-tools
    pkgs.prettier
    pkgs.ruff
  ];
  settings = {
    formatter.clang-format = {
      command = "clang-format";
      options = [ "-i" ];
      includes = [
        "*.c"
        "*.h"
      ];
    };
    formatter.ruff = {
      command = "ruff";
      options = [
        "format"
        "--line-length"
        "100"
      ];
      includes = [
        "*.py"
        "tools/storeld"
        "tools/storeld-cc"
      ];
    };
    formatter.prettier = {
      command = "prettier";
      options = [
        "--write"
        "--print-width"
        "100"
      ];
      includes = [
        "*.js"
        "*.html"
        "*.css"
      ];
    };
    # Keep default proseWrap=preserve so hand-wrapped markdown doesn't reflow on every edit.
    formatter.prettier-markdown = {
      command = "prettier";
      options = [
        "--write"
        "--print-width"
        "80"
      ];
      includes = [ "*.md" ];
    };
  };
}
