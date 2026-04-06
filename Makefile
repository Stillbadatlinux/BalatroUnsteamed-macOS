# BalatroUnsteamed macOS - Makefile
# Builds a universal (arm64 + x86_64) luasteam.so replacement

CC       ?= clang
CFLAGS   := -O2 -Wall -Wextra -Wno-unused-parameter -fPIC -std=c11
LDFLAGS  := -shared -undefined dynamic_lookup

SRC      := luasteam_macos.c
OUTPUT   := luasteam.so

# Detect architecture
UNAME_M  := $(shell uname -m)

.PHONY: all clean universal arm64 x86_64 help

# Default: build for current architecture
all: $(OUTPUT)
	@echo ""
	@echo "  ✅ Built $(OUTPUT) for $(UNAME_M)"
	@echo "  Run 'make universal' for a fat binary (arm64 + x86_64)"
	@echo ""

$(OUTPUT): $(SRC)
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $<

# Universal binary (both Apple Silicon and Intel)
universal: luasteam_arm64.so luasteam_x86_64.so
	lipo -create -output $(OUTPUT) luasteam_arm64.so luasteam_x86_64.so
	@rm -f luasteam_arm64.so luasteam_x86_64.so
	@echo ""
	@echo "  ✅ Built universal $(OUTPUT) (arm64 + x86_64)"
	@echo ""

luasteam_arm64.so: $(SRC)
	$(CC) $(CFLAGS) $(LDFLAGS) -arch arm64 -o $@ $<

luasteam_x86_64.so: $(SRC)
	$(CC) $(CFLAGS) $(LDFLAGS) -arch x86_64 -o $@ $<

# Single-arch targets
arm64: $(SRC)
	$(CC) $(CFLAGS) $(LDFLAGS) -arch arm64 -o $(OUTPUT) $<
	@echo "  ✅ Built $(OUTPUT) for arm64 (Apple Silicon)"

x86_64: $(SRC)
	$(CC) $(CFLAGS) $(LDFLAGS) -arch x86_64 -o $(OUTPUT) $<
	@echo "  ✅ Built $(OUTPUT) for x86_64 (Intel)"

clean:
	rm -f $(OUTPUT) luasteam_arm64.so luasteam_x86_64.so

help:
	@echo ""
	@echo "  BalatroUnsteamed macOS - Build Targets"
	@echo "  ======================================="
	@echo "  make            Build for current architecture"
	@echo "  make universal  Build universal binary (arm64 + x86_64)"
	@echo "  make arm64      Build for Apple Silicon only"
	@echo "  make x86_64     Build for Intel only"
	@echo "  make clean      Remove build artifacts"
	@echo ""
