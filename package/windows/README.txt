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

Your files and packages
-----------------------
senja-data.qcow2 is Senja's own disk (grows as you use it, up to 16 GB).
Your home folder, projects and packages installed with "spk" are kept
there between restarts. Delete it to start fresh.

Installing software
-------------------
Open a terminal in Senja and use the package manager, for example:

  spk install git nodejs python vim

Web development (Next.js, Vite, ...)
------------------------------------
Ports 3000, 5173 and 8080 inside Senja are forwarded to this computer
(when they are not already in use here). Start your dev server in Senja
on 0.0.0.0, for example:

  npx create-next-app@latest myapp && cd myapp && npm run dev -- -H 0.0.0.0

then open http://localhost:3000 in your normal browser.

Senja gets half of this computer's RAM (1-4 GB). To choose yourself:

  set SENJA_RAM=6144
  Start-Senja.bat

Keys
----
  Alt+Space        Search apps, files, calculator, commands
  Win+Enter        New terminal
  F5 (in Code)     Save and run the current file
  Ctrl+Alt+G       Release the mouse from the QEMU window

Contents
--------
  senja-linux.iso   Senja Linux (also bootable from a USB stick or CD)
  senja-data.qcow2  Senja's disk for your files and packages
  qemu\             QEMU virtual machine, GPLv2 (https://www.qemu.org).
                    Windows build by Stefan Weil (https://qemu.weilnetz.de).
                    Source: https://download.qemu.org

Website: https://senja-linux.online
