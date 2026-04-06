#!/bin/bash
#
# BalatroUnsteamed macOS - Install Script
# ========================================
# Finds your Balatro installation and installs the replacement luasteam.so.
#
# Usage:
#   ./install.sh              Auto-detect Balatro location
#   ./install.sh /path/to    Specify Balatro directory manually
#   ./install.sh --uninstall  Restore the original luasteam
#

set -e

GREEN='\033[32m'
YELLOW='\033[33m'
RED='\033[31m'
CYAN='\033[36m'
RESET='\033[0m'

info()  { echo -e "${GREEN}[INFO]${RESET} $1"; }
warn()  { echo -e "${YELLOW}[WARN]${RESET} $1"; }
error() { echo -e "${RED}[ERROR]${RESET} $1"; }
header(){ echo -e "${CYAN}$1${RESET}"; }

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
BUILT_SO="${SCRIPT_DIR}/luasteam.so"

# ─── Find Balatro ──────────────────────────────────────────────────

find_balatro() {
    local search_paths=(
        "$HOME/Library/Application Support/Steam/steamapps/common/Balatro"
        "$HOME/Library/Application Support/Steam/steamapps/common/Balatro/Balatro.app/Contents/MacOS"
        "$HOME/Library/Application Support/Steam/steamapps/common/Balatro/Balatro.app/Contents/Resources"
        "$HOME/Library/Application Support/Steam/steamapps/common/Balatro/Balatro.app/Contents/Frameworks"
        "/Applications/Balatro.app/Contents/MacOS"
        "/Applications/Balatro.app/Contents/Resources"
        "/Applications/Balatro.app/Contents/Frameworks"
    )

    for dir in "${search_paths[@]}"; do
        if [ -f "${dir}/luasteam.so" ] || [ -f "${dir}/luasteam.dylib" ]; then
            echo "${dir}"
            return 0
        fi
    done

    # Try mdfind (Spotlight) as fallback
    local spotlight_result
    spotlight_result=$(mdfind "kMDItemFSName == 'luasteam.so' || kMDItemFSName == 'luasteam.dylib'" 2>/dev/null | head -1)
    if [ -n "$spotlight_result" ]; then
        dirname "$spotlight_result"
        return 0
    fi

    return 1
}

# ─── Build if needed ───────────────────────────────────────────────

build_if_needed() {
    if [ ! -f "$BUILT_SO" ]; then
        header "Building luasteam.so..."
        cd "$SCRIPT_DIR"

        if ! command -v clang &>/dev/null; then
            error "clang not found. Install Xcode Command Line Tools:"
            error "  xcode-select --install"
            exit 1
        fi

        make universal 2>/dev/null || make all
        cd - >/dev/null
    fi

    if [ ! -f "$BUILT_SO" ]; then
        error "Build failed! luasteam.so not found."
        exit 1
    fi
}

# ─── Install ───────────────────────────────────────────────────────

install() {
    local game_dir="$1"

    # Detect original file extension
    local orig_name=""
    if [ -f "${game_dir}/luasteam.so" ]; then
        orig_name="luasteam.so"
    elif [ -f "${game_dir}/luasteam.dylib" ]; then
        orig_name="luasteam.dylib"
    else
        error "Cannot find luasteam.so or luasteam.dylib in ${game_dir}"
        error "Is this the correct Balatro directory?"
        exit 1
    fi

    # Check if already installed
    if [ -f "${game_dir}/Original.so" ] || [ -f "${game_dir}/Original.dylib" ]; then
        warn "Looks like BalatroUnsteamed is already installed (Original.* exists)."
        read -p "Reinstall? [y/N] " -n 1 -r
        echo
        if [[ ! $REPLY =~ ^[Yy]$ ]]; then
            info "Cancelled."
            exit 0
        fi
        # Remove old proxy, restore original for clean reinstall
        if [ -f "${game_dir}/Original.so" ]; then
            cp "${game_dir}/Original.so" "${game_dir}/${orig_name}"
        elif [ -f "${game_dir}/Original.dylib" ]; then
            cp "${game_dir}/Original.dylib" "${game_dir}/${orig_name}"
        fi
    fi

    info "Backing up original ${orig_name} -> Original${orig_name#luasteam}"
    cp "${game_dir}/${orig_name}" "${game_dir}/Original${orig_name#luasteam}"

    info "Installing replacement ${orig_name}"
    cp "$BUILT_SO" "${game_dir}/${orig_name}"

    echo ""
    header "═══════════════════════════════════════"
    header "  BalatroUnsteamed installed!"
    header "═══════════════════════════════════════"
    echo ""
    info "Game directory: ${game_dir}"
    info "Original saved as: Original${orig_name#luasteam}"
    echo ""
    info "To uninstall: $0 --uninstall"
    echo ""
}

# ─── Uninstall ─────────────────────────────────────────────────────

uninstall() {
    local game_dir="$1"

    local restored=0

    for ext in so dylib; do
        if [ -f "${game_dir}/Original.${ext}" ]; then
            info "Restoring Original.${ext} -> luasteam.${ext}"
            mv "${game_dir}/Original.${ext}" "${game_dir}/luasteam.${ext}"
            restored=1
        fi
    done

    if [ $restored -eq 0 ]; then
        error "No Original.so or Original.dylib found. Nothing to restore."
        exit 1
    fi

    header "BalatroUnsteamed has been uninstalled."
}

# ─── Main ──────────────────────────────────────────────────────────

header ""
header "  BalatroUnsteamed macOS Installer"
header "  ================================="
header ""

UNINSTALL=0
GAME_DIR=""

for arg in "$@"; do
    case "$arg" in
        --uninstall|-u)
            UNINSTALL=1
            ;;
        *)
            GAME_DIR="$arg"
            ;;
    esac
done

# Find game directory
if [ -z "$GAME_DIR" ]; then
    info "Searching for Balatro installation..."
    if GAME_DIR=$(find_balatro); then
        info "Found Balatro at: ${GAME_DIR}"
    else
        error "Could not find Balatro automatically."
        echo ""
        echo "  Please specify the path manually:"
        echo "  $0 /path/to/Balatro.app/Contents/MacOS"
        echo ""
        echo "  Or, if you have a standalone (non-.app) build:"
        echo "  $0 /path/to/balatro/directory"
        echo ""
        exit 1
    fi
fi

if [ ! -d "$GAME_DIR" ]; then
    error "Directory does not exist: ${GAME_DIR}"
    exit 1
fi

if [ $UNINSTALL -eq 1 ]; then
    uninstall "$GAME_DIR"
else
    build_if_needed
    install "$GAME_DIR"
fi
