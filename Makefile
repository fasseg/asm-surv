ENGINE  ?= ../engine-asm
CC      ?= cc
NASM    ?= nasm
BUILD   := build
MAKEFLAGS += -j$(shell nproc)
WARN    := -Wall -Wextra -Wshadow -Wno-missing-field-initializers -Werror=implicit-function-declaration
CFLAGS  := -std=c23 -O2 -g -march=x86-64-v3 -ffp-contract=off $(WARN) -Isrc -I$(ENGINE)/include -D_GNU_SOURCE
SAN     := -fsanitize=address,undefined -fno-sanitize-recover=undefined -fno-omit-frame-pointer
ASFLAGS := -f elf64 -g -F dwarf -w+all -w-reloc-rel-dword -w-reloc-abs-qword -I$(ENGINE)/src/inc/ -I$(ENGINE)/include/
PW_CFLAGS := $(shell pkg-config --cflags libpipewire-0.3)
PW_LIBS := $(shell pkg-config --libs libpipewire-0.3)

# Engine-free code: everything the tests link
CORE_SRC := $(wildcard src/core/*.c src/world/*.c src/phys/*.c src/sim/*.c)
CORE_ASM := $(wildcard src/core/*.asm src/world/*.asm src/phys/*.asm src/sim/*.asm)
AUDIO_SRC := $(wildcard src/audio/*.c)
AUDIO_ASM := $(wildcard src/audio/*.asm)
APP_SRC := $(wildcard src/ui/*.c src/app/*.c)
ASM_OBJ  = $(1:%.asm=$(BUILD)/%.o)
OBJ      = $(1:%.c=$(BUILD)/%.o)
SAN_OBJ  = $(1:%.c=$(BUILD)/san/%.o)
TESTS   := $(patsubst tests/test_%.c,%,$(wildcard tests/test_*.c))

.PHONY: all engine run assets test $(TESTS:%=test-%) check-data clean
all: $(BUILD)/asm-surv

engine:
	$(MAKE) -C $(ENGINE) build/libengine.a

$(BUILD)/src/audio/%.o: CFLAGS += $(PW_CFLAGS)
$(BUILD)/san/src/audio/%.o: CFLAGS += $(PW_CFLAGS)
$(BUILD)/%.o: %.c
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) -MMD -MP -c -o $@ $<
$(BUILD)/san/%.o: %.c
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) -MMD -MP -c -o $@ $<
$(BUILD)/%.o: %.asm
	@mkdir -p $(@D)
	$(NASM) $(ASFLAGS) -o $@ $<

$(BUILD)/asm-surv: $(call OBJ,$(CORE_SRC) $(AUDIO_SRC) $(APP_SRC)) $(call ASM_OBJ,$(CORE_ASM) $(AUDIO_ASM)) | engine
	$(CC) -o $@ $^ $(ENGINE)/build/libengine.a -lvulkan -lwayland-client -lxkbcommon $(PW_LIBS) -lm

# tests/test_X.c links all engine-free code, with sanitizers. While modules are missing,
# TEST_SRC="src/core/base.c ..." limits what is linked.
TEST_SRC ?= $(CORE_SRC) $(AUDIO_SRC)
$(BUILD)/tests/test_%: $(BUILD)/san/tests/test_%.o $(call SAN_OBJ,$(TEST_SRC)) $(call ASM_OBJ,$(CORE_ASM) $(AUDIO_ASM))
	@mkdir -p $(@D)
	$(CC) $(SAN) -o $@ $^ $(PW_LIBS) -lm
$(TESTS:%=test-%): test-%: $(BUILD)/tests/test_%
	$<
test: $(TESTS:%=test-%)

run: all
	$(BUILD)/asm-surv

clean:
	rm -rf $(BUILD)
.SECONDARY:
-include $(shell find $(BUILD) -name '*.d' 2>/dev/null)
