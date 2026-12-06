@echo off
rem Senja Linux - portable launcher for Windows
setlocal EnableDelayedExpansion
title Senja Linux
cd /d "%~dp0"
set ISO=senja-linux.iso
set DATA=senja-data.qcow2
if not exist "%ISO%" (
  echo Cannot find %ISO% next to this file.
  pause
  exit /b 1
)

rem memory: half of this PC's RAM, between 1 and 4 GB (override: set SENJA_RAM=6144)
set MEM=2048
for /f %%m in ('powershell -NoProfile -Command "[math]::Min(4096,[math]::Max(1024,[int]((Get-CimInstance Win32_ComputerSystem).TotalPhysicalMemory/2MB)))" 2^>nul') do set MEM=%%m
if defined SENJA_RAM set MEM=%SENJA_RAM%

rem web development: forward ports from Senja to this PC (only if they are free here)
set FWD=
set PORTS=
for %%p in (3000 5173 8080) do (
  netstat -an | findstr /c:":%%p " | findstr LISTENING >nul
  if errorlevel 1 (
    set FWD=!FWD!,hostfwd=tcp:127.0.0.1:%%p-:%%p
    set PORTS=!PORTS! %%p
  )
)

set DISK=
if exist "%DATA%" set DISK=-drive file=%DATA%,if=virtio,format=qcow2

rem -cpu Nehalem: SSE4.2/POPCNT (x86-64-v2) for tools like Next.js/SWC; safe on any
rem PC from 2008 on, both with WHPX and with software emulation
echo Starting Senja Linux with %MEM% MB RAM...
echo  - Uses Windows Hypervisor Platform if it is enabled (fast),
echo    otherwise falls back to software emulation (slower, still works).
if defined DISK echo  - Your files and installed packages are kept in %DATA%.
if defined PORTS echo  - Web apps in Senja on port%PORTS%: open http://localhost:PORT in your browser.
echo  - Close the Senja window to shut it down.
start "" "qemu\qemu-system-x86_64w.exe" -L qemu\share -name "Senja Linux" ^
  -m %MEM% -smp 2 ^
  -accel whpx,kernel-irqchip=off -accel tcg -cpu Nehalem ^
  -vga std -display sdl ^
  -device qemu-xhci -device usb-tablet ^
  -netdev user,id=n0!FWD! -device virtio-net-pci,netdev=n0,romfile= ^
  %DISK% -cdrom "%ISO%" -boot d
