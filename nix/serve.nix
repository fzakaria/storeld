# Serve the site on localhost (`nix run .#serve`).
{ pkgs, site }:
pkgs.writeShellApplication {
  name = "serve";
  runtimeInputs = [ pkgs.python3 ];
  text = ''
    port=''${1:-8000}
    echo "http://localhost:$port"
    exec python3 -m http.server "$port" --bind 127.0.0.1 --directory ${site}
  '';
}
