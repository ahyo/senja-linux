# Senja Linux - perintah build dari host (macOS / Linux) via Docker.
#
#   make            build ISO lengkap  -> out/senja-*.iso
#   make run        jalankan ISO di QEMU (BIOS)
#   make run-uefi   jalankan ISO di QEMU (UEFI)
#   make desktop    build ulang desktop + ISO saja (cepat)
#   make drivers    build ulang modul GPU + firmware (drivers.sqfs) + ISO
#   make shell      masuk ke container build
#   make clean      hapus hasil build (cache unduhan tetap disimpan)

IMAGE   := senja-builder
VOLUME  := senja-work
DOCKER  ?= docker
RUNARGS := --rm --platform linux/amd64 -v $(CURDIR):/src -v $(VOLUME):/work
ISO      = $(firstword $(wildcard out/senja-*-x86_64.iso))

.PHONY: all image iso desktop drivers shell run run-uefi clean distclean

all: iso

image:
	$(DOCKER) build --platform linux/amd64 -t $(IMAGE) build

iso: image
	$(DOCKER) run $(RUNARGS) $(IMAGE) bash /src/build/build.sh all

desktop: image
	$(DOCKER) run $(RUNARGS) $(IMAGE) bash /src/build/build.sh desktop rootfs kernel iso

drivers: image
	$(DOCKER) run $(RUNARGS) $(IMAGE) bash /src/build/build.sh kernel drivers iso

stage-%: image
	$(DOCKER) run $(RUNARGS) $(IMAGE) bash /src/build/build.sh $*

shell: image
	$(DOCKER) run -it $(RUNARGS) $(IMAGE) bash

QEMU_COMMON = -m 1024 -smp 2 -vga std -device qemu-xhci -device usb-tablet \
              -netdev user,id=n0 -device virtio-net-pci,netdev=n0

run:
	qemu-system-x86_64 $(QEMU_COMMON) -cdrom $(ISO) -boot d

run-uefi:
	qemu-system-x86_64 $(QEMU_COMMON) -cdrom $(ISO) -boot d \
	  -bios $$(dirname $$(dirname $$(command -v qemu-system-x86_64)))/share/qemu/edk2-x86_64-code.fd

clean:
	$(DOCKER) run $(RUNARGS) $(IMAGE) bash /src/build/build.sh clean

distclean:
	-$(DOCKER) volume rm $(VOLUME)
