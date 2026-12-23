#!/usr/bin/env bash
# Completes an archive of TuxAPE built on GitHub (.github/workflows/build.yml:
# the program and its Qt, for x86_64 or ARM64) with what the project's dist/
# folder holds, as tools/linux-release.sh puts it in the archive it makes:
# the ROMs, the profiles, the Library and its programs, the assembler
# sources, the Gotek's USB key and the C4CPC's card. None of them is in the
# sources on GitHub.
#
#   tools/linux-complete.sh ARCHIVE [OUT]
#
# ARCHIVE: tuxape-<version>-linux-<arch>.tar.gz, as the build left it (in
# the zip of its artifact); OUT: where the completed archive goes, the
# project's release/ folder if not given. tools/linux-deb.sh then makes its
# package from it.
set -euo pipefail

[ $# -ge 1 ] && [ $# -le 2 ] || { echo "usage: $0 ARCHIVE [OUT]" >&2; exit 2; }
root=$(cd "$(dirname "$0")/.." && pwd)
archive=$(realpath "$1")
out=$(realpath -m "${2:-$root/release}")
name=$(basename "$archive" .tar.gz)
dist=$root/dist
[ -d "$dist/roms" ] && [ -d "$dist/profile" ] && [ -d "$dist/library" ] \
    || { echo "dist/ of the project lacks roms, profile or library" >&2; exit 1; }

work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
tar -xzf "$archive" -C "$work"
[ -f "$work/$name/tuxape" ] || { echo "$archive does not hold $name/tuxape" >&2; exit 1; }

for folder in roms library assembly gotek c4cpc; do
    [ -d "$dist/$folder" ] && rsync -a --delete "$dist/$folder/" "$work/$name/$folder/"
done
# The profiles as dist/ has them, without the files of this machine's cards.
rsync -a --delete "$dist/profile/" "$work/$name/profile/"
sed -i -E '/^(X-MEM Flash|X-MASS Disc|C4CPC Card)=/d' "$work/$name"/profile/*.tpf
[ -f "$dist/plugins/README.md" ] && cp "$dist/plugins/README.md" "$work/$name/plugins/"

mkdir -p "$out"
tar -C "$work" --owner=0 --group=0 --numeric-owner -czf "$out/$name.tar.gz" "$name"
echo "$out/$name.tar.gz: $(du -h "$out/$name.tar.gz" | cut -f1)"
