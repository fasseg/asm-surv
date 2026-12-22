NASM    ?= nasm
CC      ?= cc
BUILD   := build
ASFLAGS := -f elf64 -g -F dwarf -w+all -w-reloc-rel-dword -w-reloc-abs-qword -Isrc/inc/ -Iinclude/ -I$(BUILD)/shaders/
CFLAGS  := -O2 -g -Wall -Wextra -Iinclude
LIBS    := -lvulkan -lwayland-client -lc
LDFLAGS := -pie -z now -z noexecstack --gc-sections --dynamic-linker /lib64/ld-linux-x86-64.so.2

SRC     := $(sort $(wildcard src/*/*.asm))
OBJ     := $(SRC:%.asm=$(BUILD)/%.o)
SHADERS := $(wildcard shaders/*.vert shaders/*.frag shaders/*.comp)
SPV     := $(SHADERS:%=$(BUILD)/%.spv)
LIB     := $(BUILD)/libengine.a

.PHONY: all test test-window shaders run run-debug vk clean
all: $(BUILD)/bin/demo

# Regenerate Vulkan offsets after changing third_party/vulkan-headers
vk:
	tools/gen_vk.sh

shaders: $(SPV)

$(BUILD)/shaders/%.spv: shaders/%
	@mkdir -p $(@D)
	glslc --target-env=vulkan1.3 -O -o $@ $<
	spirv-val --target-env vulkan1.3 $@

$(BUILD)/%.o: %.asm | $(SPV)
	@mkdir -p $(@D)
	$(NASM) $(ASFLAGS) -MD $(@:.o=.d) -MP -o $@ $<

$(LIB): $(OBJ)
	rm -f $@ && ar rcs $@ $^

$(BUILD)/bin/demo: $(BUILD)/demo/demo.o $(LIB)
	@mkdir -p $(@D)
	ld $(LDFLAGS) -o $@ $^ $(LIBS)

$(BUILD)/bin/test_core: tests/test_core.c $(BUILD)/tests/abi_check.o $(LIB) include/engine.h
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) -o $@ $(filter-out %.h,$^) $(LIBS)

$(BUILD)/bin/test_window: tests/test_window.c $(LIB) include/engine.h
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) -o $@ $(filter-out %.h,$^) $(LIBS)

test: $(BUILD)/bin/test_core
	$<

# Opens a window on the current Wayland session
test-window: $(BUILD)/bin/test_window
	$<

run: $(BUILD)/bin/demo
	$<

# Exits non-zero if the validation layer reports any error
run-debug: $(BUILD)/bin/demo
	$< --validate

clean:
	rm -rf $(BUILD)

-include $(OBJ:.o=.d) $(BUILD)/demo/demo.d $(BUILD)/tests/abi_check.d
