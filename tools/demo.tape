# A recording of the 2024 scenario and then the Xnix one, for a terminal
# that is 1180 pixels wide. Run from the top of the repository:
#
#   nix run nixpkgs#vhs -- tools/demo.tape
#
# The grep only colours lines. `|$` matches every line, so none is dropped.
Output demo.mp4
Set Shell "bash"
Set FontSize 15
Set Width 1180
Set Height 860
Set Padding 18
Set Theme { "name": "xnix", "black": "#0a2540", "red": "#ff8f85", "green": "#7ed9a0", "yellow": "#fdb515", "blue": "#9db0c6", "magenta": "#c9a0ff", "cyan": "#8fd3e8", "white": "#f1ecdc", "brightBlack": "#5a6a7e", "brightRed": "#ff8f85", "brightGreen": "#7ed9a0", "brightYellow": "#fdb515", "brightBlue": "#9db0c6", "brightMagenta": "#c9a0ff", "brightCyan": "#8fd3e8", "brightWhite": "#ffffff", "background": "#061727", "foreground": "#f1ecdc", "cursor": "#fdb515", "selection": "#1d3a58" }
Set TypingSpeed 45ms

Hide
Type "export PS1='\[\e[33m\]$\[\e[0m\] ' && clear"
Enter
Sleep 1s
Show

Type "# 2024: every library in one address space"
Enter
Sleep 600ms
Type "nix run .#pwned | grep --color -E 'kernel: exec.*|$'"
Enter
Sleep 8s

Type "clear"
Enter
Type "# the same libraries, each one a store path the CPU knows about"
Enter
Sleep 600ms
Type "nix run .#demo | grep --color -E 'DENIED.*|$'"
Enter
Sleep 11s
