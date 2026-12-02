# Boot a closure on QEMU's stock riscv64 `virt` machine. The monitor is
# the firmware and the closure is placed in memory by the loader device.
{ pkgs, monitor }:
{ name, closure }:
pkgs.writeShellApplication {
  inherit name;
  runtimeInputs = [ pkgs.qemu ];
  text = ''
    exec qemu-system-riscv64 \
      -machine virt -cpu rv64 -smp 1 -m 32M \
      -nographic -monitor none -serial stdio \
      -bios none -kernel ${monitor}/monitor.elf \
      -device loader,file=${closure},addr=0x80800000,force-raw=on \
      "$@"
  '';
}
