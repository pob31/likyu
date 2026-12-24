#!/usr/bin/env bash
# This file is part of Likyu — https://github.com/pob31/likyu
#
# Copyright (C) 2026 Pierre-Olivier Boulant
#
# Likyu is free software: you can redistribute it and/or modify it under the
# terms of the GNU General Public License as published by the Free Software
# Foundation, either version 3 of the License, or (at your option) any later
# version. Likyu is distributed in the hope that it will be useful, but
# WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY
# or FITNESS FOR A PARTICULAR PURPOSE. See the GNU General Public License
# (LICENSE, at the repository root) for more details.
#
# SPDX-License-Identifier: GPL-3.0-or-later

# pluginval, downloaded, held to its hash and unpacked; prints the path of its executable.
# For ci.yml, release.yml and farm-check.sh, so that the version and the hashes are here
# and nowhere else.
#
#   Usage: PV="$(scripts/get-pluginval.sh <directory>)"
#
# The release page gives no checksums: these are of the files as downloaded on 2026-12-24,
# which that page dates 2024-12-04. A file that differs is not run.

set -euo pipefail

VERSION=1.0.4
DIR="${1:?usage: get-pluginval.sh <directory>}"

case "$(uname -s)" in
    Darwin) NAME=macOS;   SHA=3c4c533bda0c5059eea3ddaea752d757ee2025041f0f47e6bcb0e87f6082b29f; EXE=pluginval.app/Contents/MacOS/pluginval ;;
    Linux)  NAME=Linux;   SHA=c01c49d8063965c4c2dea8324468336768f5c9139e0b1caebde14c2400b55352; EXE=pluginval ;;
    *)      NAME=Windows; SHA=c08e61ce3b96db41636f8ec7e76f4c7e2c13ebdac7fa1b5a1f52b4f32ec715ab; EXE=pluginval.exe ;;
esac

mkdir -p "$DIR"
ZIP="$DIR/pluginval.zip"
curl -fsSL --retry 3 -o "$ZIP" "https://github.com/Tracktion/pluginval/releases/download/v$VERSION/pluginval_$NAME.zip"

if command -v sha256sum >/dev/null; then ACTUAL="$(sha256sum < "$ZIP")"; else ACTUAL="$(shasum -a 256 < "$ZIP")"; fi
ACTUAL="${ACTUAL%% *}"
if [ "$ACTUAL" != "$SHA" ]; then
    echo "error: pluginval_$NAME.zip is $ACTUAL, not $SHA: not run" >&2
    rm -f "$ZIP"
    exit 1
fi

# Windows has its own tar, which reads zip; GitHub's image has lost unzip (2026-12-24).
if [ "$NAME" = Windows ]; then
    "$(cygpath -u "$SYSTEMROOT")/System32/tar.exe" -xf "$(cygpath -w "$ZIP")" -C "$(cygpath -w "$DIR")"
else
    unzip -q -o "$ZIP" -d "$DIR"
fi
rm "$ZIP"
chmod +x "$DIR/$EXE"
echo "$DIR/$EXE"
