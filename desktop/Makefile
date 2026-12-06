# Senja Desktop (sde)
CC      ?= cc
BUILD   ?= build
CFLAGS  ?= -O2 -pipe
CFLAGS  += -std=gnu11 -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers -Wno-sign-compare -Wno-format-truncation
LDFLAGS += -static -s
LDLIBS  += -lm -lutil

SRC  := $(wildcard src/*.c)
OBJ  := $(SRC:src/%.c=$(BUILD)/%.o)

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
