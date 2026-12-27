# Amatrix build: core library, tests, tools for one target.
#
#   make                    TARGET=native (Linux/macOS host, OpenSSL)
#   make TARGET=asan        host build with AddressSanitizer/UBSan
#   make TARGET=amiga       m68k-amigaos (libnix, 68020+FPU, bsdsocket, AmiSSL)
#
# Output in build/$(TARGET)/: libolm.a, libamatrix.a, tests/<feature>, tools/*
# Tests: tests/run.py (builds what it needs).

TARGET ?= native
B      := build/$(TARGET)
OLM    := third_party/libolm
CJSON  := third_party/cjson
AMISSL := third_party/amissl-sdk

OLM_DEFS := -DOLMLIB_VERSION_MAJOR=3 -DOLMLIB_VERSION_MINOR=2 -DOLMLIB_VERSION_PATCH=16 -DOLM_STATIC_DEFINE
INC      := -Icore/include -Icore/src -I$(CJSON) -I$(OLM)/include -Itests
CORE_SRC := client.c async.c media.c recovery.c storecrypt.c keys.c crypto_recv.c crypto_send.c sync.c rooms.c roomstate.c messages.c admin.c hcache.c notify.c \
            canonjson.c http_sock.c net.c

ifeq ($(TARGET),amiga)
  export PATH := /opt/amiga/bin:$(PATH)
  CC   := m68k-amigaos-gcc
  CXX  := m68k-amigaos-g++
  AR   := m68k-amigaos-ar
  ARCH := -mcrt=nix20 -m68020 -m68881 -O2 -fomit-frame-pointer
  CFLAGS   := $(ARCH) -std=gnu99 -Wall -DAMX_AMISSL -I$(AMISSL)/include
  CXXFLAGS := $(ARCH) -std=c++11
  PLATFORM := platform_amiga.c
  LIBS     := -L$(AMISSL)/lib/AmigaOS3 -lamisslstubs -lstdc++ -lm
  STRIP    := m68k-amigaos-strip
  GUILIBS  := -lamiga
else ifeq ($(TARGET),os4)
  export PATH := /opt/ppc-amigaos/bin:$(PATH)
  CC   := ppc-amigaos-gcc
  CXX  := ppc-amigaos-g++
  AR   := ppc-amigaos-ar
  ARCH := -O2 -mcrt=newlib -athread=native -D__USE_INLINE__ -Ilibolm-amiga/compat
  CFLAGS   := $(ARCH) -std=gnu99 -Wall -DAMX_AMISSL -I$(AMISSL)/include
  CXXFLAGS := $(ARCH) -std=c++11
  PLATFORM := platform_amiga.c
  LIBS     := -L$(AMISSL)/lib/AmigaOS4 -lamisslstubs -lauto -lstdc++ -lm
  STRIP    := true            # keep symbols: the Grim Reaper / crash log names the functions
  GUILIBS  := -lauto
else ifeq ($(TARGET),mos)
  export PATH := /gg/bin:$(PATH)
  CC   := ppc-morphos-gcc
  CXX  := ppc-morphos-g++
  AR   := ppc-morphos-ar
  ARCH := -O2 -noixemul -D__MORPHOS__
  CFLAGS   := $(ARCH) -std=gnu99 -Wall -DAMX_OPENSSL
  CXXFLAGS := $(ARCH) -std=c++11
  PLATFORM := platform_amiga.c
  LIBS     := -lssl -lcrypto -lpthread -latomic -lstdc++ -lm
  STRIP    := true            # ppc-morphos-strip corrupts the MorphOS ELF
  GUILIBS  :=
else
  CC   ?= cc
  CXX  ?= c++
  AR   ?= ar
  ifeq ($(TARGET),asan)
    SAN := -fsanitize=address,undefined -fno-omit-frame-pointer
  endif
  CFLAGS   := -O1 -g -std=gnu99 -Wall $(SAN)
  CXXFLAGS := -O1 -g -std=c++11 $(SAN)
  PLATFORM := platform_posix.c
  LIBS     := -lssl -lcrypto -lstdc++ -lpthread $(SAN)
  STRIP    := true
endif

OLM_CXX := $(wildcard $(OLM)/src/*.cpp)
OLM_C   := $(wildcard $(OLM)/src/*.c) $(OLM)/lib/crypto-algorithms/aes.c \
           $(OLM)/lib/crypto-algorithms/sha256.c $(OLM)/lib/curve25519-donna/curve25519-donna.c
OLM_OBJ := $(patsubst $(OLM)/%,$(B)/olm/%.o,$(OLM_CXX) $(OLM_C))
CORE_OBJ := $(patsubst %,$(B)/core/%.o,$(CORE_SRC) $(PLATFORM)) $(B)/core/cJSON.c.o

FEATURES := $(notdir $(wildcard tests/features/*))
TEST_BIN := $(patsubst %,$(B)/tests/%,$(FEATURES))
TOOL_BIN := $(B)/tools/amxdiag $(B)/tools/amx-cli $(B)/examples/minimal

all: $(B)/libamatrix.a $(TEST_BIN) $(TOOL_BIN)
tests: $(TEST_BIN)

$(B)/libolm.a: $(OLM_OBJ)
	$(AR) rcs $@ $^

$(B)/libamatrix.a: $(CORE_OBJ)
	$(AR) rcs $@ $^

$(B)/olm/%.cpp.o: $(OLM)/%.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) $(OLM_DEFS) -I$(OLM)/include -I$(OLM)/lib -c $< -o $@

$(B)/olm/%.c.o: $(OLM)/%.c
	@mkdir -p $(dir $@)
	$(CC) $(filter-out -Wall,$(CFLAGS)) -w $(OLM_DEFS) -I$(OLM)/include -I$(OLM)/lib -c $< -o $@

$(B)/core/%.c.o: core/src/%.c core/src/amx_internal.h core/include/amatrix.h core/include/amatrix_async.h
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(OLM_DEFS) $(INC) -c $< -o $@

$(B)/core/cJSON.c.o: $(CJSON)/cJSON.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

$(B)/tests/%: tests/features/%/test.c tests/mxtest.h $(B)/libamatrix.a $(B)/libolm.a
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(INC) $< $(B)/libamatrix.a $(B)/libolm.a $(LIBS) -o $@
	$(STRIP) $@

$(B)/tools/amxdiag: tools/amxdiag.c $(B)/libamatrix.a $(B)/libolm.a
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(OLM_DEFS) $(INC) $< $(B)/libamatrix.a $(B)/libolm.a $(LIBS) -o $@
	$(STRIP) $@

$(B)/tools/amx-cli: tools/amx-cli.c $(B)/libamatrix.a $(B)/libolm.a
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(INC) $< $(B)/libamatrix.a $(B)/libolm.a $(LIBS) -o $@
	$(STRIP) $@

# test runner inside the emulated AmigaOS 4 / MorphOS (tests/emu/remote.py)
$(B)/tools/amxrun: tests/emu/amxrun.c $(B)/libamatrix.a $(B)/libolm.a
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(INC) $< $(B)/libamatrix.a $(B)/libolm.a $(LIBS) -o $@
	$(STRIP) $@

$(B)/examples/%: examples/%.c $(B)/libamatrix.a $(B)/libolm.a
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -Icore/include $< $(B)/libamatrix.a $(B)/libolm.a $(LIBS) -o $@
	$(STRIP) $@

clean:
	rm -rf build

.PHONY: gui catalogs all tests clean richtext-test markdown-test

# unit test of the HTML converter of the GUI, on the build machine
richtext-test:
	cc -Wall -Wextra -g -fsanitize=address,undefined -Igui gui/richtext.c tests/gui/richtext_test.c -o build/richtext-test
	build/richtext-test

markdown-test:
	cc -Wall -Wextra -g -fsanitize=address,undefined -Igui gui/markdown.c tests/gui/markdown_test.c -o build/markdown-test
	build/markdown-test

# ---------------------------------------------------------------- MUI client
# (Amiga only; the MUI SDK comes from third_party/fetch-mui.sh)
MUI_INC := third_party/mui/include
GUI_SRC := gui/amatrix.c gui/mui_util.c gui/richtext.c gui/markdown.c
GUI_CFLAGS = $(CFLAGS) -Wno-attributes -Wno-pointer-sign -finput-charset=UTF-8 -fexec-charset=ISO-8859-1 \
             -I$(MUI_INC) -Icore/include -Igui -I$(CJSON)

gui: $(B)/gui/Amatrix $(B)/gui/muicheck catalogs

# languages: English is built in; catalogs/<language>.ct -> Catalogs/<language>/amatrix.catalog
CATALOG_LANGS := $(basename $(notdir $(wildcard catalogs/*.ct)))
catalogs: $(foreach l,$(CATALOG_LANGS),$(B)/catalogs/$(l)/amatrix.catalog)

$(B)/catalogs/%/amatrix.catalog: catalogs/%.ct catalogs/amatrix.cd tools/catalog.py
	@mkdir -p $(dir $@)
	python3 tools/catalog.py catalog catalogs/amatrix.cd $< $@

gui/amatrix_strings.h: catalogs/amatrix.cd tools/catalog.py
	python3 tools/catalog.py header catalogs/amatrix.cd $@

$(MUI_INC)/libraries/mui.h:
	third_party/fetch-mui.sh

$(B)/gui/Amatrix: $(GUI_SRC) gui/mui_util.h gui/amatrix_strings.h $(MUI_INC)/libraries/mui.h $(B)/libamatrix.a $(B)/libolm.a
	@mkdir -p $(dir $@)
	$(CC) $(GUI_CFLAGS) $(GUI_SRC) $(B)/libamatrix.a $(B)/libolm.a $(LIBS) $(GUILIBS) -o $@
	$(STRIP) $@

$(B)/gui/muicheck: gui/muicheck.c gui/mui_util.c gui/mui_util.h $(MUI_INC)/libraries/mui.h
	@mkdir -p $(dir $@)
	$(CC) $(GUI_CFLAGS) gui/muicheck.c gui/mui_util.c $(GUILIBS) -o $@
	$(STRIP) $@

# ---------------------------------------------------------------- GTK client
# (Linux, TARGET=native: make TARGET=native gtk -> build/native/gtk/amatrix-gtk)
GTK_MOD  := amatrix-gtk chat dialogs desktop icons testctl
GTK_OBJ  := $(GTK_MOD:%=$(B)/gtk/%.o) $(B)/gtk/richtext.o $(B)/gtk/markdown.o $(B)/gtk/strings.o
GTK_VER  := $(shell sed -n 's/.*$$VER: Amatrix \([0-9.]*\).*/\1/p' gui/amatrix.c)
GTK_CFLAGS = $(CFLAGS) $$(pkg-config --cflags gtk+-3.0 gio-unix-2.0 fontconfig) -Icore/include -Igui -I$(CJSON) -DAMX_GTK_VERSION='"$(GTK_VER) (GTK)"'
PREFIX  ?= /usr/local
gtk: $(B)/gtk/amatrix-gtk gtk-icons

$(B)/gtk/strings.c: catalogs/amatrix.cd $(wildcard catalogs/*.ct) tools/gtk_strings.py tools/catalog.py
	@mkdir -p $(dir $@)
	python3 tools/gtk_strings.py catalogs/amatrix.cd catalogs $@

# the program's icon, drawn by icons.c
GTK_ICONS := $(foreach n,48 128 256,$(B)/gtk/amatrix-$(n).png)
$(B)/gtk/mkicon: gui-gtk/mkicon.c gui-gtk/icons.c gui-gtk/icons.h
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $$(pkg-config --cflags cairo glib-2.0) gui-gtk/mkicon.c gui-gtk/icons.c $$(pkg-config --libs cairo glib-2.0) -lm -o $@
$(GTK_ICONS): $(B)/gtk/amatrix-%.png: $(B)/gtk/mkicon
	$< $* $@

$(B)/gtk/%.o: gui-gtk/%.c gui-gtk/app.h gui-gtk/icons.h gui/amatrix_strings.h core/include/amatrix.h core/include/amatrix_async.h
	@mkdir -p $(dir $@)
	$(CC) $(GTK_CFLAGS) -c $< -o $@

$(B)/gtk/richtext.o $(B)/gtk/markdown.o: $(B)/gtk/%.o: gui/%.c gui/%.h
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -Igui -c $< -o $@

$(B)/gtk/strings.o: %.o: %.c
	$(CC) $(CFLAGS) -c $< -o $@

$(B)/gtk/amatrix-gtk: $(GTK_OBJ) $(B)/libamatrix.a $(B)/libolm.a
	$(CC) $(CFLAGS) $(GTK_OBJ) $(B)/libamatrix.a $(B)/libolm.a $$(pkg-config --libs gtk+-3.0 gio-unix-2.0 fontconfig) $(LIBS) -lm -o $@

gtk-icons: $(GTK_ICONS)

install-gtk: gtk
	install -Dm755 $(B)/gtk/amatrix-gtk $(DESTDIR)$(PREFIX)/bin/amatrix-gtk
	install -Dm644 gui-gtk/amatrix.desktop $(DESTDIR)$(PREFIX)/share/applications/amatrix.desktop
	for n in 48 128 256; do install -Dm644 $(B)/gtk/amatrix-$$n.png $(DESTDIR)$(PREFIX)/share/icons/hicolor/$${n}x$$n/apps/amatrix.png; done
