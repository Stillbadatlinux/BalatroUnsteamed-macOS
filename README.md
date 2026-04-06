# BalatroUnsteamed — macOS Port

macOS port of [BalatroUnsteamed](https://github.com/sam-k0/BalatroUnsteamed) by sam-k0.

Enables you to play Balatro without Steam running on macOS (Apple Silicon & Intel).

**I do not condone pirating the game!**

## How It Works

Instead of DLL hijacking + Microsoft Detours (the Windows approach), the macOS version creates a **standalone replacement `luasteam.so`** that provides the same Lua API as the real luasteam library, but with all Steam calls stubbed to return success.

Two operating modes:

- **Hybrid mode** (recommended): Rename original `luasteam.so` to `Original.so`; the proxy loads it and overrides only the Steam-dependent functions.
- **Standalone mode**: If `Original.so` is not present, creates a complete stub module from scratch.

## Requirements

- macOS 11+ (Big Sur or later)
- Xcode Command Line Tools (`xcode-select --install`)
- Balatro (purchased from Steam or other source)

## Quick Install

```bash
git clone https://github.com/Stillbadatlinux/BalatroUnsteamed-macOS.git
cd BalatroUnsteamed-macOS
chmod +x install.sh
./install.sh
```

## Manual Install

```bash
make universal
cd /path/to/Balatro.app/Contents/MacOS
mv luasteam.so Original.so
cp /path/to/BalatroUnsteamed-macOS/luasteam.so .
```

Common Balatro location (Steam): `~/Library/Application Support/Steam/steamapps/common/Balatro/Balatro.app/Contents/MacOS/`

## Uninstall

```bash
./install.sh --uninstall
```

## Build Targets

| Command | Description |
|---------|-------------|
| `make` | Build for current architecture |
| `make universal` | Build fat binary (arm64 + x86_64) |
| `make arm64` | Apple Silicon only |
| `make x86_64` | Intel only |
| `make clean` | Remove build artifacts |

## Troubleshooting

**Gatekeeper blocks the library:** `xattr -d com.apple.quarantine /path/to/luasteam.so`

**Game crashes on launch:** Run `file luasteam.so` to check architecture, try `make universal`.

**Lua errors (nil value):** Open an issue with the error message.

## Credits

- Original Windows version: [sam-k0/BalatroUnsteamed](https://github.com/sam-k0/BalatroUnsteamed)
- macOS port: POSIX/dylib standalone stub approach
