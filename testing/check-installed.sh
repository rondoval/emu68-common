#!/bin/sh
# SPDX-License-Identifier: MPL-2.0 OR GPL-2.0+
# Is the test harness that a build installed the one in this checkout?
#
#   check-installed.sh HARNESS [BUILD]
#
# HARNESS is <install>/share/emu68-testing, BUILD the command that installs it, for the message
# (scripts/docker-build.sh unless given).
#
# The suites run on the installed harness and its device trees. After a change here without a build
# they would judge the code by old ones. Every file that testing/CMakeLists.txt installs there is
# compared by its contents. A file that is only in the install tree does not count: CMake leaves it
# there when its source goes.
#
# Returns 0 when they are the same, 10 when a file differs or is missing, 20 for a usage error.
# It is run from the sources and is not installed: an old install tree would hold an old check.
set -e
if [ $# -lt 1 ] || [ $# -gt 2 ]; then
    echo "usage: check-installed.sh HARNESS [BUILD]" >&2
    exit 20
fi
harness=$1
build=${2:-scripts/docker-build.sh}
testing=$(cd "$(dirname "$0")" && pwd)

# Prints the files below $1/$2 with the ending $3 that are missing or different below $harness/$2.
changed() {
    (cd "$1" && find "$2" -name "*$3" ! -path "*/__pycache__/*") | sort | while read -r file; do
        cmp -s "$1/$file" "$harness/$file" || echo "    $file"
    done
}

found=$(changed "$testing" emu68test .py
        changed "$testing/../tests" trees .dts
        changed "$testing" requirements.txt "")
[ -z "$found" ] && exit 0
{
    echo "The test harness in $harness is not the one in emu68-common's sources. These files differ or are missing:"
    echo "$found"
    echo "Build first ($build)."
} >&2
exit 10
