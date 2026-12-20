#!/bin/sh
# Vita-Wind Converter: run this (sh Linux.sh)
# The first time it fetches uv (https://github.com/astral-sh/uv), a small program that brings a Python of its own and what
# the converter needs. All of it stays in the folder .python beside this file; nothing is installed on the computer.
cd "$(dirname "$0")" || exit 1
home="$PWD/.python"
uv="$home/uv-0.12.17"
export UV_CACHE_DIR="$home/cache" UV_PYTHON_INSTALL_DIR="$home/python" UV_PYTHON_PREFERENCE=only-managed UV_NO_CONFIG=1

fail() {
	echo "$1"
	exit 1
}

if [ ! -x "$uv" ]; then
	case "$(uname -s)-$(uname -m)" in
	Darwin-arm64) kind=aarch64-apple-darwin sum=85f00cbdc6dd3e97eba4c31b4d014375a9fdfe8f570023b84e5102fc3456896b ;;
	Darwin-x86_64) kind=x86_64-apple-darwin sum=8dcf05a8c809bb3c471d2b614788ba27a6e41298fc8c31ac84b5f4339fd468e5 ;;
	Linux-x86_64) kind=x86_64-unknown-linux-musl sum=6401c4665d8fa2a9893e087c91f585430738e3170f5398a1141483efb4a93310 ;;
	Linux-aarch64) kind=aarch64-unknown-linux-musl sum=a6096da273d548cb9f277d237a01ac7344a39ef0f455c0e148e4dc9737c1596b ;;
	*) fail "This computer ($(uname -s) $(uname -m)) isn't one the converter knows." ;;
	esac
	echo "Getting the converter ready (once, about 100 MB to download)..."
	mkdir -p "$home" || fail "This folder can't be written to: move the converter somewhere else, such as the Desktop."
	curl -fL --progress-bar -o "$home/uv.tar.gz" "https://github.com/astral-sh/uv/releases/download/0.12.17/uv-$kind.tar.gz" ||
		fail "It couldn't be fetched: is this computer online? Open this again to try once more."
	got=$( (shasum -a 256 "$home/uv.tar.gz" 2>/dev/null || sha256sum "$home/uv.tar.gz") | cut -c1-64)
	[ "$got" = "$sum" ] || fail "What was fetched isn't what it should be. Open this again to try once more."
	tar -xzf "$home/uv.tar.gz" -C "$home" && mv "$home/uv-$kind/uv" "$uv" || fail "It couldn't be unpacked."
	rm -rf "$home/uv-$kind" "$home/uv.tar.gz"
fi
exec "$uv" run --no-project --quiet --python 3.13 --with-requirements tools/converter/requirements.txt tools/converter/app.py "$@"
