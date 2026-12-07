#!/bin/sh
# Installs, updates or removes SpeedTest (built from source).
#   curl -fsSL https://raw.githubusercontent.com/cherrywheel/speedtest/main/install.sh | sh
# Without arguments it shows a menu. Non-interactive:
#   curl -fsSL .../install.sh | sh -s -- install|update|uninstall
# Env: REF (branch/tag, default main), PREFIX (default /usr/local).
set -eu

REPO="https://github.com/cherrywheel/speedtest"
REF="${REF:-main}"
PREFIX="${PREFIX:-/usr/local}"

say() { printf '\033[1;36m==>\033[0m %s\n' "$*"; }
die() { printf '\033[1;31merror:\033[0m %s\n' "$*" >&2; exit 1; }

if [ "$(id -u)" -eq 0 ]; then
    SUDO=""
elif command -v sudo >/dev/null 2>&1; then
    SUDO="sudo"
elif command -v doas >/dev/null 2>&1; then
    SUDO="doas"
else
    die "run as root or install sudo"
fi

install_deps() {
    if [ "$(uname -s)" = "Darwin" ]; then
        command -v brew >/dev/null 2>&1 || die "Homebrew is required on macOS: https://brew.sh"
        brew install cmake pkg-config libxml2 openssl curl git
        return
    fi
    if command -v apt-get >/dev/null 2>&1; then
        $SUDO apt-get update
        $SUDO env DEBIAN_FRONTEND=noninteractive apt-get install -y \
            build-essential cmake pkg-config libcurl4-openssl-dev libxml2-dev libssl-dev git ca-certificates
    elif command -v dnf >/dev/null 2>&1; then
        $SUDO dnf install -y gcc-c++ make cmake libcurl-devel libxml2-devel openssl-devel git
    elif command -v yum >/dev/null 2>&1; then
        $SUDO yum install -y gcc-c++ make cmake3 libcurl-devel libxml2-devel openssl-devel git
    elif command -v pacman >/dev/null 2>&1; then
        $SUDO pacman -S --needed --noconfirm base-devel cmake curl libxml2 openssl git
    elif command -v zypper >/dev/null 2>&1; then
        $SUDO zypper install -y cmake gcc-c++ make libcurl-devel libxml2-devel libopenssl-devel git
    elif command -v apk >/dev/null 2>&1; then
        $SUDO apk add --no-cache build-base cmake pkgconf curl-dev libxml2-dev openssl-dev git linux-headers
    elif command -v xbps-install >/dev/null 2>&1; then
        $SUDO xbps-install -Sy base-devel cmake libcurl-devel libxml2-devel openssl-devel git
    else
        die "unknown package manager; install a C++ compiler, cmake, libcurl, libxml2, openssl headers and git, then rerun"
    fi
}

have_build_tools() {
    command -v git >/dev/null 2>&1 &&
    { command -v cmake >/dev/null 2>&1 || command -v cmake3 >/dev/null 2>&1; } &&
    { command -v c++ >/dev/null 2>&1 || command -v g++ >/dev/null 2>&1 || command -v clang++ >/dev/null 2>&1; }
}

remove_files() {
    for f in "$PREFIX/bin/SpeedTest" \
             "$PREFIX/share/fish/vendor_completions.d/SpeedTest.fish" \
             "$PREFIX/share/zsh/site-functions/_SpeedTest"; do
        if [ -e "$f" ]; then $SUDO rm -f "$f"; fi
    done
}

build_and_install() {
    CMAKE=cmake
    command -v cmake >/dev/null 2>&1 || CMAKE=cmake3

    WORK="$(mktemp -d)"
    trap 'rm -rf "$WORK"' EXIT INT TERM

    say "Fetching $REPO ($REF)"
    git clone --depth 1 --branch "$REF" "$REPO" "$WORK/src"

    say "Building"
    $CMAKE -S "$WORK/src" -B "$WORK/build" -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$PREFIX"
    JOBS="$(getconf _NPROCESSORS_ONLN 2>/dev/null || echo 2)"
    $CMAKE --build "$WORK/build" -j "$JOBS"

    say "Installing to $PREFIX/bin"
    remove_files
    $SUDO $CMAKE --install "$WORK/build"
}

do_install() {
    say "Installing build dependencies"
    install_deps
    build_and_install
    say "Installed. Run: SpeedTest"
}

do_update() {
    if ! have_build_tools; then
        say "Build tools missing, installing them"
        install_deps
    fi
    build_and_install
    say "Updated to the latest $REF"
}

do_uninstall() {
    say "Removing SpeedTest"
    remove_files
    say "Removed. Run history is kept in ${XDG_STATE_HOME:-$HOME/.local/state}/speedtest++/"
}

menu() {
    # Under `curl | sh` stdin is the script itself, so read the answer from the terminal.
    [ -r /dev/tty ] || die "no terminal for the menu; pass install, update or uninstall"
    if command -v SpeedTest >/dev/null 2>&1; then
        echo "SpeedTest is installed at $(command -v SpeedTest)"
    else
        echo "SpeedTest is not installed"
    fi
    echo
    echo "  1) Install"
    echo "  2) Update"
    echo "  3) Uninstall"
    echo "  0) Exit"
    printf 'Choose [1-3, 0]: '
    read -r choice </dev/tty
    case "$choice" in
        1) do_install ;;
        2) do_update ;;
        3) do_uninstall ;;
        *) echo "Bye" ;;
    esac
}

case "${1:-}" in
    install)   do_install ;;
    update)    do_update ;;
    uninstall|remove) do_uninstall ;;
    "")        menu ;;
    *)         die "unknown action '$1'; use install, update or uninstall" ;;
esac
