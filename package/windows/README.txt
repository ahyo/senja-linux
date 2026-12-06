Senja Linux - portable package for Windows
==========================================

1. Extract this ZIP anywhere (for example to your Desktop).
2. Double-click "Start-Senja.bat".

Senja boots to its desktop in a window. Nothing is installed on your PC.

Faster startup (optional)
-------------------------
Senja runs much faster with hardware virtualization. Open
"Turn Windows features on or off", tick "Windows Hypervisor Platform",
restart, and run Start-Senja.bat again. Without it, Senja still works
using software emulation, only slower.

Keys
----
  Alt+Space        Search apps, files, calculator, commands
  Win+Enter        New terminal
  F5 (in Code)     Save and run the current file
  Ctrl+Alt+G       Release the mouse from the QEMU window

Contents
--------
  senja-linux.iso   Senja Linux (also bootable from a USB stick or CD)
  qemu\             QEMU virtual machine, GPLv2 (https://www.qemu.org).
                    Windows build by Stefan Weil (https://qemu.weilnetz.de).
                    Source: https://download.qemu.org

Website: https://senja-linux.online
