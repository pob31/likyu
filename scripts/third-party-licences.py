#!/usr/bin/env python3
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

"""The licence texts of what is compiled into Likyu's binaries, in one file.

Produces: THIRD_PARTY_LICENCES.txt at the repository root, which every installer
         carries beside THIRD_PARTY_NOTICES.md.
Usage:   python3 scripts/third-party-licences.py            write the file
         python3 scripts/third-party-licences.py --check    fail when it is not
                                                            what would be written
Needs:   python3 and the JUCE submodule (so not the `pins` CI job, which has no
         submodule: the Linux build job runs --check).

What there is, and at which version, is read from ThirdParty/JUCE/JUCE.spdx.json:
every package vendored inside a JUCE module that Likyu links (MODULES) is either
in TEXTS, with the file its licence is in, or in LEFT_OUT, with the reason. One in
neither fails the run, so a JUCE update that brings a library cannot leave it out
unseen. THIRD_PARTY_NOTICES.md must name each one that is in.
"""

import json
import sys
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[1]
JUCE = REPO_ROOT / "ThirdParty" / "JUCE"
OUT = REPO_ROOT / "THIRD_PARTY_LICENCES.txt"
NOTICES = REPO_ROOT / "THIRD_PARTY_NOTICES.md"

# The JUCE modules in a Likyu binary: juce_audio_plugin_client and what it depends on.
MODULES = {"juce-core", "juce-events", "juce-data-structures", "juce-graphics", "juce-gui-basics", "juce-gui-extra",
           "juce-audio-basics", "juce-audio-processors", "juce-audio-processors-headless", "juce-audio-plugin-client"}

GRAPHICS = "modules/juce_graphics"
FORMATS = "modules/juce_audio_processors_headless/format_types"

# JUCE.spdx.json's name -> its licence, below ThirdParty/JUCE. One that is part of a
# longer file is (file, first line, the line after the last).
TEXTS = {
    "zlib": "modules/juce_core/zip/zlib/LICENSE",
    "HarfBuzz": f"{GRAPHICS}/fonts/harfbuzz/COPYING",
    "SheenBidi": f"{GRAPHICS}/unicode/sheenbidi/LICENSE",
    "LunaSVG": f"{GRAPHICS}/drawables/lunasvg/LICENSE",
    "PlutoVG": f"{GRAPHICS}/drawables/lunasvg/plutovg/LICENSE",
    "libpng": f"{GRAPHICS}/image_formats/pnglib/LICENSE",
    "jpeglib": (f"{GRAPHICS}/image_formats/jpglib/README", "LEGAL ISSUES", "The Unix configuration script"),
    "libwebp": f"{GRAPHICS}/image_formats/libwebp/COPYING",
    "VST3 SDK": f"{FORMATS}/VST3_SDK/LICENSE.txt",
    "LV2": f"{FORMATS}/LV2_SDK/lv2/COPYING",
    "lilv": f"{FORMATS}/LV2_SDK/lilv/COPYING",
    "serd": f"{FORMATS}/LV2_SDK/serd/COPYING",
    "sord": f"{FORMATS}/LV2_SDK/sord/COPYING",
    "sratom": f"{FORMATS}/LV2_SDK/sratom/COPYING",
    "AudioUnitSDK": "modules/juce_audio_plugin_client/AU/AudioUnitSDK/LICENSE.txt",
}

LEFT_OUT = {
    "pslextensions": "public domain",
    "AAX SDK": "no AAX is built",
    "@juce-framework/webview": "JUCE_WEB_BROWSER=0",
}

AGPL = "modules/juce_gui_extra/native/typescript/webview-interop/LICENSE-AGPL.md"

HEADER = """\
THIRD-PARTY LICENCES

The licence texts of the third-party code compiled into Likyu's plugins, as each
project states them. Likyu itself is GPLv3: see LICENSE. THIRD_PARTY_NOTICES.md says
what each component is and where it comes from.

This software is based in part on the work of the Independent JPEG Group.

Written by scripts/third-party-licences.py from the JUCE submodule: do not edit.
"""


def read(relative: str) -> str:
    text = (JUCE / relative).read_text(encoding="utf-8", errors="replace")
    return "\n".join(line.rstrip() for line in text.replace("\r\n", "\n").split("\n")).strip("\n") + "\n"


def licence(entry) -> str:
    if isinstance(entry, str):
        return read(entry)
    file, first, after = entry
    text = read(file)
    start = text.index(first)
    return text[start:text.index(after, start)].rstrip() + "\n"


def section(title: str, body: str) -> str:
    rule = "=" * 80
    return f"\n{rule}\n{title}\n{rule}\n\n{body}"


def build(failures: list[str]) -> str:
    packages = json.loads((JUCE / "JUCE.spdx.json").read_text(encoding="utf-8"))["packages"]
    notices = NOTICES.read_text(encoding="utf-8")
    juce = next(p for p in packages if p["name"] == "JUCE")
    text = HEADER + section(f"JUCE {juce['versionInfo']} (AGPL-3.0, one of its two licences)\n"
                            "Copyright (c) Raw Material Software Limited", read(AGPL))
    seen = set()

    for package in packages:
        # "SPDXRef-juce-graphics.harfbuzz": the module, then what is vendored in it.
        module, dot, _ = package["SPDXID"].removeprefix("SPDXRef-").partition(".")
        name = package["name"]
        if not dot or module not in MODULES or name in LEFT_OUT:
            continue
        if name not in TEXTS:
            failures.append(f"{name} ({module}) is in JUCE.spdx.json and in neither TEXTS nor LEFT_OUT")
            continue
        seen.add(name)
        if name not in notices:
            failures.append(f"THIRD_PARTY_NOTICES.md does not name {name}")
        text += section(f"{name} {package['versionInfo']} ({package['licenseDeclared']})", licence(TEXTS[name]))

    for name in sorted(set(TEXTS) - seen):
        failures.append(f"{name} is in TEXTS and not in JUCE.spdx.json's packages of the linked modules")

    return text


def main() -> int:
    sys.stdout.reconfigure(encoding="utf-8", errors="replace")
    failures: list[str] = []
    text = build(failures)

    if "--check" in sys.argv[1:]:
        if not OUT.is_file() or OUT.read_text(encoding="utf-8") != text:
            failures.append(f"{OUT.name} is not what this script writes: run it and commit the file")
    elif not failures:
        OUT.write_text(text, encoding="utf-8", newline="\n")

    if failures:
        print("third-party-licences: FAILED\n")
        for i, f in enumerate(failures, start=1):
            print(f"  {i}. {f}")
        return 1

    print(f"third-party-licences: ok, {len(TEXTS)} components and JUCE")
    return 0


if __name__ == "__main__":
    sys.exit(main())
