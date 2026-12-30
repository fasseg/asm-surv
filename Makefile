ENGINE  := engine
CLIENT  := client/linux-x86_64
CC      ?= cc
NASM    ?= nasm
BUILD   := build
MAKEFLAGS += -j$(shell nproc)
WARN    := -Wall -Wextra -Wshadow -Wno-missing-field-initializers -Werror=implicit-function-declaration
CFLAGS  := -std=c23 -O2 -g -march=x86-64-v3 -ffp-contract=off $(WARN) -Icommon -I$(CLIENT) -Iserver -I$(ENGINE)/include -D_GNU_SOURCE
SAN     := -fsanitize=address,undefined -fno-sanitize-recover=undefined -fno-omit-frame-pointer
ASFLAGS := -f elf64 -g -F dwarf -w+all -w-reloc-rel-dword -w-reloc-abs-qword -I$(ENGINE)/src/inc/ -I$(ENGINE)/include/
PW_CFLAGS := $(shell pkg-config --cflags libpipewire-0.3 vorbisfile vorbis)
PW_LIBS := $(shell pkg-config --libs libpipewire-0.3 vorbisfile vorbis)
SODIUM_CFLAGS := $(shell pkg-config --cflags libsodium)
SODIUM_LIBS := $(shell pkg-config --libs libsodium)

# Engine-free code: everything the tests link
CORE_SRC := $(wildcard common/core/*.c common/world/*.c common/phys/*.c common/sim/*.c server/guard/*.c)
CORE_ASM := $(wildcard common/core/*.asm common/world/*.asm common/phys/*.asm common/sim/*.asm)
AUDIO_SRC := $(wildcard $(CLIENT)/audio/*.c)
AUDIO_ASM := $(wildcard $(CLIENT)/audio/*.asm)
APP_SRC := $(wildcard $(CLIENT)/ui/*.c $(CLIENT)/app/*.c)
# The network transport stands alone: it needs base.c and libsodium, nothing of the game
NET_ONLY := $(addprefix common/net/,bits.c channel.c host.c secure.c socket.c)
NET_SRC := $(NET_ONLY) common/core/base.c
# The game on top of it: messages, snapshots, server and client. Needs the simulation.
ONLINE_SRC := $(addprefix common/net/,proto.c) $(addprefix server/net/,interest.c snapshot.c things.c own.c admin.c folk.c server.c) $(addprefix $(CLIENT)/net/,client.c predict.c)
ASM_OBJ  = $(1:%.asm=$(BUILD)/%.o)
OBJ      = $(1:%.c=$(BUILD)/%.o)
SAN_OBJ  = $(1:%.c=$(BUILD)/san/%.o)
TESTS   := $(patsubst tests/test_%.c,%,$(wildcard tests/test_*.c))

.PHONY: install-client install-server all engine test-engine run install assets test $(TESTS:%=test-%) test-replay-plain check-data fuzz-net bench-net bench-sim load-test clean
all: $(BUILD)/asm-surv $(BUILD)/asm-surv-server

engine:
	$(MAKE) -C $(ENGINE) build/libengine.a
# Relinks the game only when the engine really changed
$(ENGINE)/build/libengine.a: engine
	@true

$(BUILD)/$(CLIENT)/audio/%.o: CFLAGS += $(PW_CFLAGS)
$(BUILD)/san/$(CLIENT)/audio/%.o: CFLAGS += $(PW_CFLAGS)
$(BUILD)/common/net/%.o $(BUILD)/san/common/net/%.o $(BUILD)/server/%.o $(BUILD)/san/server/%.o $(BUILD)/$(CLIENT)/net/%.o $(BUILD)/san/$(CLIENT)/net/%.o: CFLAGS += $(SODIUM_CFLAGS)
$(BUILD)/%.o: %.c
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) -MMD -MP -c -o $@ $<
$(BUILD)/san/%.o: %.c
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) -MMD -MP -c -o $@ $<
$(BUILD)/%.o: %.asm
	@mkdir -p $(@D)
	$(NASM) $(ASFLAGS) -o $@ $<

$(BUILD)/asm-surv: $(call OBJ,$(CORE_SRC) $(AUDIO_SRC) $(APP_SRC) $(NET_ONLY) $(ONLINE_SRC)) $(call ASM_OBJ,$(CORE_ASM) $(AUDIO_ASM)) $(ENGINE)/build/libengine.a
	$(CC) -o $@ $^ -lvulkan -lwayland-client -lxkbcommon -lxkbcommon-x11 -lxcb -lxcb-xinput -lxcb-xkb $(PW_LIBS) $(SODIUM_LIBS) -lpthread -lm
# The world without a window: no Vulkan, Wayland or sound
$(BUILD)/asm-surv-server: $(call OBJ,$(CORE_SRC) $(NET_ONLY) $(ONLINE_SRC) server/main.c) $(call ASM_OBJ,$(CORE_ASM))
	$(CC) -o $@ $^ $(SODIUM_LIBS) -lpthread -lm

# tests/test_X.c links all engine-free code, with sanitizers. While modules are missing,
# TEST_SRC="common/core/base.c ..." limits what is linked.
TEST_SRC ?= $(CORE_SRC) $(AUDIO_SRC)
$(BUILD)/tests/test_%: $(BUILD)/san/tests/test_%.o $(call SAN_OBJ,$(TEST_SRC)) $(call ASM_OBJ,$(CORE_ASM) $(AUDIO_ASM))
	@mkdir -p $(@D)
	$(CC) $(SAN) -o $@ $^ $(PW_LIBS) -lm
# tests/test_net_X.c link the transport only (the shorter stem wins over the rule above)
$(BUILD)/tests/test_net_%: $(BUILD)/san/tests/test_net_%.o $(call SAN_OBJ,$(NET_SRC))
	@mkdir -p $(@D)
	$(CC) $(SAN) -o $@ $^ $(SODIUM_LIBS) -lpthread -lm
# The multiplayer screens' part without graphics
UI_PLAIN := $(addprefix $(CLIENT)/ui/,textedit.c online_data.c)
$(BUILD)/tests/test_online_ui: $(BUILD)/san/tests/test_online_ui.o $(call SAN_OBJ,$(UI_PLAIN) common/core/base.c)
	@mkdir -p $(@D)
	$(CC) $(SAN) -o $@ $^ -lm
# The rest of what the screens work out without graphics
$(BUILD)/tests/test_autorun: $(BUILD)/san/tests/test_autorun.o $(call SAN_OBJ,$(CLIENT)/app/autorun.c)
	@mkdir -p $(@D)
	$(CC) $(SAN) -o $@ $^
$(BUILD)/tests/test_split: $(call SAN_OBJ,$(addprefix $(CLIENT)/ui/,split_math.c textedit.c))
# This one hears chat as the screens do
$(BUILD)/tests/test_online_doing: $(call SAN_OBJ,$(UI_PLAIN))
# tests/test_online_X.c link the simulation and the whole network code
# (naming the objects makes them files that ought to exist: without it, a source file that is new and not built yet
# lets make fall back on the rule for test_% above, which links without the network)
$(call SAN_OBJ,$(NET_ONLY) $(ONLINE_SRC)):
$(BUILD)/tests/test_online_%: $(BUILD)/san/tests/test_online_%.o $(call SAN_OBJ,$(CORE_SRC) $(NET_ONLY) $(ONLINE_SRC)) $(call ASM_OBJ,$(CORE_ASM))
	@mkdir -p $(@D)
	$(CC) $(SAN) -o $@ $^ $(SODIUM_LIBS) -lpthread -lm
# Longer runs of what test_net_fuzz does briefly: make fuzz-net FUZZ_TIME=600 [FUZZ_SEED=n]
FUZZ_TIME ?= 60
FUZZ_SEED ?= 0
$(BUILD)/tests/fuzz_net: $(BUILD)/san/tests/fuzz_net.o $(call SAN_OBJ,$(NET_SRC))
	@mkdir -p $(@D)
	$(CC) $(SAN) -o $@ $^ $(SODIUM_LIBS) -lpthread -lm
fuzz-net: $(BUILD)/tests/fuzz_net
	$< $(FUZZ_TIME) $(FUZZ_SEED)

# What a full server costs: 128 clients over real UDP on this machine, about 15 s. Built without sanitizers.
$(BUILD)/tests/bench_net: $(call OBJ,tests/bench_net.c $(NET_SRC))
	@mkdir -p $(@D)
	$(CC) -o $@ $^ $(SODIUM_LIBS) -lpthread -lm
bench-net: $(BUILD)/tests/bench_net
	$<

# A full house on the real server program over real UDP, cheats among them: LOAD_TIME seconds, a minute if not said
$(BUILD)/tests/load_test: $(call OBJ,tests/load_test.c $(CORE_SRC) $(NET_ONLY) $(ONLINE_SRC)) $(call ASM_OBJ,$(CORE_ASM))
	@mkdir -p $(@D)
	$(CC) -o $@ $^ $(SODIUM_LIBS) -lpthread -lm
load-test: $(BUILD)/tests/load_test $(BUILD)/asm-surv-server
	$< $(BUILD)/asm-surv-server $(LOAD_TIME)

$(TESTS:%=test-%): test-%: $(BUILD)/tests/test_%
	$<
test: $(TESTS:%=test-%) test-replay-plain
# The recorded game once more without sanitizers: both builds have to play the same game.
# build/plain/test_players with PLAYERS_TIME=1 says what a tick costs with 1 and with 128 players.
# ONLINE_TIME=1 build/plain/test_online_crowd says what a server tick costs with 128 players, without sanitizers
$(BUILD)/plain/test_online_%: $(BUILD)/tests/test_online_%.o $(call OBJ,$(CORE_SRC) $(NET_ONLY) $(ONLINE_SRC)) $(call ASM_OBJ,$(CORE_ASM))
	@mkdir -p $(@D)
	$(CC) -o $@ $^ $(SODIUM_LIBS) -lpthread -lm
$(BUILD)/plain/test_%: $(BUILD)/tests/test_%.o $(call OBJ,$(CORE_SRC)) $(call ASM_OBJ,$(CORE_ASM))
	@mkdir -p $(@D)
	$(CC) -o $@ $^ -lm
test-replay-plain: $(BUILD)/plain/test_replay
	$<
# What a tick costs with 128 players, 30,000 pieces and 500 creatures, and in the worst moments: about 4 minutes on one
# core. One scene alone: build/plain/bench_sim town|busy|fight|collapse|power|raid|load|join|online|full
$(BUILD)/plain/bench_sim: $(BUILD)/tests/bench_sim.o $(call OBJ,$(CORE_SRC) $(NET_ONLY) $(ONLINE_SRC)) $(call ASM_OBJ,$(CORE_ASM))
	@mkdir -p $(@D)
	$(CC) -o $@ $^ -lsodium -lpthread -lm
bench-sim: $(BUILD)/plain/bench_sim
	$<

# The engine's own suites, some need a Vulkan driver
test-engine:
	$(MAKE) -C $(ENGINE) test test-pak test-render test-fx test-demos test-validate

# Content checks alone: ids, cycles, unreachable things
check-data: test-content

# game.pak and the sounds, from common/data/models.def, generators and the CC0 downloads (fetch.sh asks the network once)
assets: $(BUILD)/assets/game.pak $(BUILD)/assets/sounds/.built
ASSET_TOOL := cargo run --release --locked --manifest-path tools/assets/Cargo.toml --
$(BUILD)/assets/sounds/.built: assets/sounds.def assets/sources.txt tools/assets/src/sounds.rs | $(BUILD)/assets/game.pak
	assets/fetch.sh
	rm -rf $(@D)
	$(ASSET_TOOL) sounds $(@D)
	touch $@
$(BUILD)/assets/game.pak: common/data/models.def assets/sources.txt $(shell find tools/assets/src $(ENGINE)/tools/cooker/src -name '*.rs' 2>/dev/null)
	assets/fetch.sh
	@mkdir -p $(@D)
	$(ASSET_TOOL) build $@

run: all
	$(BUILD)/asm-surv

PREFIX ?= /usr
# ASSETS_OUT: where game.pak and sounds/ lie, for packaging from a pak that is already built
ASSETS_OUT ?= $(BUILD)/assets
install: install-client install-server
install-client:
	install -Dm755 $(BUILD)/asm-surv $(DESTDIR)$(PREFIX)/bin/asm-surv
	install -Dm644 $(ASSETS_OUT)/game.pak -t $(DESTDIR)$(PREFIX)/share/asm-surv/
	install -Dm644 common/data/*.def -t $(DESTDIR)$(PREFIX)/share/asm-surv/data/
	install -Dm644 $(ASSETS_OUT)/sounds/*.wav $(ASSETS_OUT)/sounds/*.ogg -t $(DESTDIR)$(PREFIX)/share/asm-surv/sounds/
	install -Dm644 README.md -t $(DESTDIR)$(PREFIX)/share/doc/asm-surv/
	install -Dm644 assets/CREDITS.md -t $(DESTDIR)$(PREFIX)/share/doc/asm-surv/assets/
	install -Dm644 docs/*.md -t $(DESTDIR)$(PREFIX)/share/doc/asm-surv/docs/
	install -Dm644 docs/screenshots/*.jpg -t $(DESTDIR)$(PREFIX)/share/doc/asm-surv/docs/screenshots/
	install -Dm644 packaging/asm-surv.desktop -t $(DESTDIR)$(PREFIX)/share/applications/
# The server has its own copy of the data, so that it and the game can be installed without each other
install-server:
	install -Dm755 $(BUILD)/asm-surv-server $(DESTDIR)$(PREFIX)/bin/asm-surv-server
	install -Dm644 common/data/*.def -t $(DESTDIR)$(PREFIX)/share/asm-surv-server/data/
	install -Dm644 README.md docs/manual.md docs/net_protocol.md -t $(DESTDIR)$(PREFIX)/share/doc/asm-surv-server/
	install -Dm644 packaging/asm-surv-server.service -t $(DESTDIR)$(PREFIX)/lib/systemd/system/
	install -Dm644 packaging/server.conf -t $(DESTDIR)/etc/asm-surv/

clean:
	rm -rf $(BUILD)
.SECONDARY:
-include $(shell find $(BUILD) -name '*.d' 2>/dev/null)
