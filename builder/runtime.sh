# Optional private copy of CPython for computers without a suitable interpreter.
# Sourced by Build MSR.sh. Only extract an archive with a known release digest.
os=${os:-$(uname -s)}

runtime_message() {
    printf '%s\n' "$1" >&2
    if [ "$os" = Darwin ]; then
        /usr/bin/osascript -e "display alert \"MSR-3DS\" message \"$1\"" || :
    elif command -v zenity >/dev/null 2>&1; then
        zenity --error --title=MSR-3DS --text="$1" || :
    elif command -v kdialog >/dev/null 2>&1; then
        kdialog --error "$1" || :
    elif command -v xmessage >/dev/null 2>&1; then
        xmessage -center "$1" || :
    fi
    exit 1
}

ask_runtime() {
    message='The builder needs Python 3.11 or newer. Download a verified portable copy from Astral on GitHub (up to 31 MiB)? It stays in your user cache and does not change system Python.'
    if [ "$os" = Darwin ]; then
        /usr/bin/osascript -e "display dialog \"$message\" with title \"MSR-3DS\" buttons {\"Cancel\", \"Download\"} default button \"Download\" cancel button \"Cancel\"" >/dev/null
    elif command -v zenity >/dev/null 2>&1; then
        zenity --question --title=MSR-3DS --text="$message" --ok-label=Download
    elif command -v kdialog >/dev/null 2>&1; then
        kdialog --yesno "$message" --title MSR-3DS
    elif command -v xmessage >/dev/null 2>&1; then
        xmessage -center -buttons 'Cancel:1,Download:0' "$message"
    else
        printf '%s [y/N] ' "$message" >&2
        read -r answer && { [ "$answer" = y ] || [ "$answer" = Y ]; }
    fi
}

fetch_runtime() (
    umask 077
    mkdir -p "$cache/MSR-3DS" || exit 1
    stage=$(mktemp -d "$cache/MSR-3DS/.setup-XXXXXXXX") || exit 1
    [ -d "$stage" ] && [ -n "$stage" ] || exit 1
    archive="$stage/runtime.tar.gz"
    trap 'rm -f "$archive"; rmdir "$stage" 2>/dev/null || :' EXIT
    url="https://github.com/astral-sh/python-build-standalone/releases/download/$tag/cpython-$version%2B$tag-$target-install_only_stripped.tar.gz"
    printf '%s\n' 'Downloading portable Python for MSR-3DS…' >&2
    if command -v curl >/dev/null 2>&1; then
        curl -fLS --proto '=https' --proto-redir '=https' --max-filesize 33554432 --connect-timeout 20 --max-time 420 -o "$archive" "$url" || exit 1
    else
        wget --https-only --timeout=60 --tries=2 -O "$archive" "$url" || exit 1
    fi
    if command -v sha256sum >/dev/null 2>&1; then
        actual=$(sha256sum <"$archive") || exit 1
    else
        actual=$(shasum -a 256 <"$archive") || exit 1
    fi
    [ "${actual%% *}" = "$digest" ] || exit 1
    tar -xzf "$archive" -C "$stage" || exit 1
    works "$stage/python/bin/python3" || exit 1
    [ ! -e "$runtime" ] || exit 1
    mv "$stage/python" "$runtime" || exit 1
)

prepare_runtime() {
    version=3.13.18
    tag=20261215
    cache=${XDG_CACHE_HOME:-"$HOME/.cache"}
    if [ "$os" = Darwin ]; then
        cache="$HOME/Library/Caches"
        if [ -z "${SSL_CERT_FILE:-}" ] && [ -r /etc/ssl/cert.pem ]; then
            export SSL_CERT_FILE=/etc/ssl/cert.pem
        fi
    fi
    case "$os-$(uname -m)" in
        Darwin-arm64) target=aarch64-apple-darwin; digest=d48c41b0e03bb060c3a87e18b00e4b1947671fb0286fa6c9066e1637f40c82c8 ;;
        Darwin-x86_64) target=x86_64-apple-darwin; digest=f42a1c210e73a27dcbecb5bafc0ef6733b5d9f2606c73fc714ecef3e3428cfc0 ;;
        Linux-x86_64) target=x86_64-unknown-linux-gnu; digest=ff74eb4cbfedf13968cb04545b4626bbcd1c05bf976f7dbaa625cb5143ef44b7 ;;
        Linux-aarch64|Linux-arm64) target=aarch64-unknown-linux-gnu; digest=6ba18019c976442543df14609e3c8d32943a85dff417900cea3fc9290a61748d ;;
        *) runtime_message 'Install 64-bit Python 3.11 or newer. See README.md for setup.' ;;
    esac
    runtime="$cache/MSR-3DS/python-$version-$tag-$target"
    if [ ! -e "$runtime" ]; then
        ask_runtime || exit 0
        fetch_runtime || runtime_message 'Could not download or verify Python. Check your connection or install Python 3.11 or newer.'
    fi
    works "$runtime/bin/python3" || runtime_message 'The portable runtime could not start. Install Python 3.11 or newer and try again.'
}
