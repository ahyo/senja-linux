Senja Linux - portable package for Linux and macOS
==================================================

  tar xzf senja-linux-*-portable-linux.tar.gz
  cd senja-linux-*
  ./start-senja.sh

The script starts Senja in a QEMU window. If QEMU is not installed yet it
installs it for you (apt, dnf, pacman, zypper or Homebrew). On Linux it uses
KVM automatically when /dev/kvm is available, so Senja runs at full speed.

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

  SENJA_RAM=6144 ./start-senja.sh

To run Senja on real hardware, write the ISO to a USB stick:

  sudo dd if=senja-linux.iso of=/dev/sdX bs=4M conv=fsync

Website: https://senja-linux.online
