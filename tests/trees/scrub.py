#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0 OR GPL-2.0+
"""
scrub.py - take what identifies one board out of a device tree dump (.dts text)
before the dump enters a repository.

    scrub.py < dump.dts > tree.dts

A value that names the board (serial numbers, MAC and Bluetooth addresses, ids,
the firmware's random seeds) keeps its shape and becomes zeros, so a reader of
the property still finds one. The lists of people in /emu68 go. Scrubbing a
scrubbed tree changes nothing, which is how the suite checks the trees it holds.
"""
from __future__ import annotations

import re
import sys

# The properties whose value names one board, or was random when it started.
IDENTIFYING = ("serial-number", "linux,serial", "rpi-serial64", "rpi-machine-id", "rpi-duid", "local-mac-address",
               "mac-address", "local-bd-address", "rng-seed", "kaslr-seed")
# The properties that go: people's names, of no use to a test.
DROPPED = ("contributors", "supporters")

_PROPERTY = re.compile(r"^(?P<head>\s*(?P<name>[^\s=]+) = )(?P<value>.*;)$")
_MAC = re.compile(r"\b[0-9A-Fa-f]{2}(?::[0-9A-Fa-f]{2}){5}\b")
_NO_MAC = "00:00:00:00:00:00"


def zeroed(value: str) -> str:
    """@value, a property's text from behind the '=', with every number in it zero and its shape kept."""
    if value.startswith("<"):
        return re.sub(r"0x[0-9a-fA-F]+", "0x00", value)
    return re.sub(r"[0-9a-zA-Z]", "0", value)


def scrub(text: str) -> str:
    """The tree @text without what identifies its board."""
    lines = []
    for line in text.splitlines():
        found = _PROPERTY.match(line)
        if found and found["name"] in DROPPED:
            continue
        if found and found["name"] in IDENTIFYING:
            line = found["head"] + zeroed(found["value"])
        lines.append(_MAC.sub(_NO_MAC, line))      # bootargs carries one
    return "\n".join(lines) + "\n"


if __name__ == "__main__":
    sys.stdout.write(scrub(sys.stdin.read()))
