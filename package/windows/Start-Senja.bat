@echo off
rem Senja Linux - portable launcher for Windows
title Senja Linux
cd /d "%~dp0"
set ISO=senja-linux.iso
if not exist "%ISO%" (
  echo Cannot find %ISO% next to this file.
  pause
  exit /b 1
)
echo Starting Senja Linux...
echo  - Uses Windows Hypervisor Platform if it is enabled (fast),
echo    otherwise falls back to software emulation (slower, still works).
echo  - Close the Senja window to shut it down.
start "" "qemu\qemu-system-x86_64w.exe" -L qemu\share -name "Senja Linux" ^
  -m 1024 -smp 2 ^
  -accel whpx,kernel-irqchip=off -accel tcg ^
  -vga std -display sdl ^
  -device qemu-xhci -device usb-tablet ^
  -netdev user,id=n0 -device virtio-net-pci,netdev=n0,romfile= ^
  -cdrom "%ISO%" -boot d
