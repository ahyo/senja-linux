Senja Linux - portable package for Linux and macOS
==================================================

  tar xzf senja-linux-*-portable-linux.tar.gz
  cd senja-linux-*
  ./start-senja.sh

The script starts Senja in a QEMU window. If QEMU is not installed yet it
installs it for you (apt, dnf, pacman, zypper or Homebrew). On Linux it uses
KVM automatically when /dev/kvm is available, so Senja runs at full speed.

To run Senja on real hardware, write the ISO to a USB stick:

  sudo dd if=senja-linux.iso of=/dev/sdX bs=4M conv=fsync

Website: https://senja-linux.online
