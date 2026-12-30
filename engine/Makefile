NASM    ?= nasm
SPIRV_VAL ?= spirv-val
CC      ?= cc
BUILD   := build
MAKEFLAGS += -j$(shell nproc)
ASFLAGS := -f elf64 -g -F dwarf -w+all -w-reloc-rel-dword -w-reloc-abs-qword -Isrc/inc/ -Iinclude/ -I$(BUILD)/shaders/
CFLAGS  := -O2 -g -Wall -Wextra -Iinclude
LIBS    := -lvulkan -lwayland-client -lxkbcommon -lxkbcommon-x11 -lxcb -lxcb-xinput -lxcb-xkb -lc
LDFLAGS := -pie -z now -z noexecstack --gc-sections --dynamic-linker /lib64/ld-linux-x86-64.so.2

SRC     := $(sort $(wildcard src/*/*.asm))
OBJ     := $(SRC:%.asm=$(BUILD)/%.o)
SHADERS := $(wildcard shaders/*.vert shaders/*.frag shaders/*.comp)
SPV     := $(SHADERS:%=$(BUILD)/%.spv)
LIB     := $(BUILD)/libengine.a

SUITES  := core math jobs
.PHONY: all assets test test-window test-x11 test-render test-fx test-demos test-validate test-pak $(SUITES:%=test-%) bench shaders run run-debug vk clean
all: $(BUILD)/bin/demo $(BUILD)/bin/demo_c

# Regenerate Vulkan offsets after changing third_party/vulkan-headers
vk:
	tools/gen_vk.sh

shaders: $(SPV)

$(BUILD)/shaders/%.spv: shaders/% $(wildcard shaders/*.glsl)
	@mkdir -p $(@D)
	glslc --target-env=vulkan1.3 -Werror -O -o $@ $<
	$(SPIRV_VAL) --target-env vulkan1.3 $@

$(BUILD)/%.o: %.asm | $(SPV)
	@mkdir -p $(@D)
	$(NASM) $(ASFLAGS) -MD $(@:.o=.d) -MP -o $@ $<

$(LIB): $(OBJ)
	rm -f $@ && ar rcs $@ $^

$(BUILD)/bin/demo: $(BUILD)/demo/demo.o $(LIB)
	@mkdir -p $(@D)
	ld $(LDFLAGS) -o $@ $^ $(LIBS)

$(BUILD)/bin/test_core: $(wildcard tests/test_[cmj]o*.c tests/test_math.c) $(BUILD)/tests/ref.o $(BUILD)/tests/abi_check.o $(LIB) include/engine.h tests/check.h tests/ref.h
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) -o $@ $(filter-out %.h,$^) $(LIBS) -lm

# Compiler baseline for the hot kernels
$(BUILD)/tests/ref.o: tests/ref.c tests/ref.h include/engine.h
	@mkdir -p $(@D)
	$(CC) -O3 -march=x86-64-v3 -Wall -Wextra -Iinclude -c -o $@ $<

$(BUILD)/bin/bench: bench/bench.c $(BUILD)/tests/ref.o $(LIB) include/engine.h tests/ref.h
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) -Itests -o $@ $(filter-out %.h,$^) $(LIBS) -lm

# Run alone: anything else on the machine skews the numbers
bench: $(BUILD)/bin/bench
	$<

$(BUILD)/bin/test_window: tests/test_window.c $(LIB) include/engine.h
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) -o $@ $(filter-out %.h,$^) $(LIBS)

$(BUILD)/bin/test_x11: tests/test_x11.c $(LIB) include/engine.h
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) -o $@ $(filter-out %.h,$^) $(LIBS) -lxcb-xtest -lm

COOKER := $(BUILD)/cooker/release/cooker
$(COOKER): $(wildcard tools/cooker/src/*.rs) tools/cooker/Cargo.toml
	cd tools/cooker && cargo build --release --locked
	touch $@

assets: $(BUILD)/assets/demo.pak
$(BUILD)/assets/demo.pak: $(COOKER)
	@mkdir -p $(@D)
	$< --procedural $@
	$< --check $@

test: $(SUITES:%=test-%)
$(SUITES:%=test-%): test-%: $(BUILD)/bin/test_core
	$< $*

$(BUILD)/bin/test_render: tests/test_render.c $(LIB) include/engine.h
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) -o $@ $(filter-out %.h,$^) $(LIBS) -lm

$(BUILD)/bin/test_textures: tests/test_textures.c $(LIB) include/engine.h
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) -o $@ $(filter-out %.h,$^) $(LIBS) -lm

$(BUILD)/bin/test_big_pak: tests/test_big_pak.c
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) -o $@ $<

$(BUILD)/bin/test_fx: tests/test_fx.c $(LIB) include/engine.h
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) -o $@ $(filter-out %.h,$^) $(LIBS) -lm

$(BUILD)/bin/test_indoor: tests/test_indoor.c $(LIB) include/engine.h
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) -o $@ $(filter-out %.h,$^) $(LIBS) -lm

$(BUILD)/bin/test_hollow: tests/test_hollow.c $(LIB) include/engine.h
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) -o $@ $(filter-out %.h,$^) $(LIBS) -lm

$(BUILD)/bin/test_skin: tests/test_skin.c $(LIB) include/engine.h
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) -o $@ $(filter-out %.h,$^) $(LIBS) -lm

$(BUILD)/bin/demo_c: demo/demo.c $(LIB) include/engine.h
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) -mfma -ffp-contract=off -o $@ $(filter-out %.h,$^) $(LIBS) -lm

# The assembly and C demos must render identical frames.
test-demos: $(BUILD)/bin/demo $(BUILD)/bin/demo_c $(BUILD)/assets/demo.pak
	tests/same_frames.sh $(BUILD)/shots

# Damaged scene files must be refused, large ones load in portions
test-pak: $(BUILD)/bin/demo $(BUILD)/bin/test_textures $(BUILD)/bin/test_big_pak $(BUILD)/assets/demo.pak
	tests/bad_paks.sh $(BUILD)/assets/demo.pak $(BUILD)/bad_paks
	$(BUILD)/bin/test_big_pak $(BUILD)/assets/demo.pak $(BUILD)/big_pak

# Must report no Vulkan errors. Needs vulkan-validation-layers.
test-validate: all $(BUILD)/assets/demo.pak
	tests/validate.sh $(BUILD)/validate $(wildcard $(BUILD)/assets/sponza.pak)

# Culled and unculled frames must be identical.
PAK ?= $(BUILD)/assets/demo.pak
test-render: $(BUILD)/bin/test_render $(PAK)
	@mkdir -p $(BUILD)/shots
	$< $(PAK) $(BUILD)/shots

# The ENG_FX renderer: every pass and preset under the validation layer, and skinned copies coming and going
# with its synchronization checks as well
# test_indoor has no ground: the layer looks at every address its shaders read, a null one loses the device on AMD
test-fx: $(BUILD)/bin/test_fx $(BUILD)/bin/test_indoor $(BUILD)/bin/test_hollow $(BUILD)/bin/test_skin $(PAK)
	@mkdir -p $(BUILD)/shots
	$< $(PAK) $(BUILD)/shots --validate
	VK_LAYER_GPUAV_ENABLE=1 $(BUILD)/bin/test_indoor $(PAK) $(BUILD)/shots --validate
	$(BUILD)/bin/test_hollow $(PAK) $(BUILD)/shots --validate
	VK_LAYER_VALIDATE_SYNC=1 VK_LAYER_SYNCVAL_SHADER_ACCESSES_HEURISTIC=1 $(BUILD)/bin/test_skin $(PAK) $(BUILD)/shots --validate

# Opens a window on the current Wayland session
test-window: $(BUILD)/bin/test_window
	tests/on_display.sh $<

# The same on X11, then input on an X server of its own, in a window of the session
test-x11: $(BUILD)/bin/test_window $(BUILD)/bin/test_x11
	WAYLAND_DISPLAY=none tests/on_display.sh $<
	tests/on_xwayland.sh $(BUILD)/bin/test_x11

run: $(BUILD)/bin/demo $(BUILD)/assets/demo.pak
	$<

# Exits non-zero if the validation layer reports any error
run-debug: $(BUILD)/bin/demo $(BUILD)/assets/demo.pak
	$< --validate

clean:
	rm -rf $(BUILD)

-include $(OBJ:.o=.d) $(BUILD)/demo/demo.d $(BUILD)/tests/abi_check.d
