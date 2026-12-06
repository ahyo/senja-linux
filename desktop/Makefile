# Senja Desktop (sde)
CC      ?= cc
BUILD   ?= build
CFLAGS  ?= -O2 -pipe
CFLAGS  += -std=gnu11 -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers -Wno-sign-compare -Wno-format-truncation
LDFLAGS += -static -s
LDLIBS  += -lm -lutil

SRC  := $(wildcard src/*.c)
OBJ  := $(SRC:src/%.c=$(BUILD)/%.o)

# Wayland (WL = keluaran stage wayland: dep/ + gen/). Tanpa WL, sde dibangun tanpa compositor.
ifneq ($(WL),)
CFLAGS += -DSDE_WAYLAND -I$(WL)/gen -I$(WL)/dep/usr/include
OBJ    += $(BUILD)/xdg-shell-protocol.o $(BUILD)/xdg-decoration-unstable-v1-protocol.o
LDLIBS := $(WL)/dep/usr/lib/libwayland-server.a $(WL)/dep/usr/lib/libffi.a $(LDLIBS)

$(BUILD)/%-protocol.o: $(WL)/gen/%-protocol.c | $(BUILD)
	$(CC) $(CFLAGS) -c -o $@ $<
endif

$(BUILD)/sde: $(OBJ)
	$(CC) $(LDFLAGS) -o $@ $^ $(LDLIBS)
	@ls -la $@

$(BUILD)/%.o: src/%.c src/sde.h | $(BUILD)
	$(CC) $(CFLAGS) -c -o $@ $<

$(BUILD)/font.o: CFLAGS += -Wno-unused-function

$(BUILD):
	mkdir -p $@

clean:
	rm -f $(BUILD)/*.o $(BUILD)/sde

.PHONY: clean
