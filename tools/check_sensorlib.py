#!/usr/bin/env python3
"""Refuses a build that was compiled against the wrong SensorLib.

SensorLib 0.5.x compiles fine but the firmware then crashes at boot inside
imuBegin(), and every board that installs it rolls back (this shipped once, as
5.3.4). Only 0.4.1 is known good (FORK.md). The compiler's dependency files (*.d)
in the build folder name the SensorLib it really used, so this reads those rather
than trusting whatever arduino-cli says it would use.

Usage: python3 -I tools/check_sensorlib.py <arduino-cli --build-path folder>
"""
import os
import re
import sys

GOOD = "0.4.1"
ROOT = re.compile(r"(/[^\s:\\]*?/SensorLib)/src/")


def libraries_used(build_dir):
    roots = set()
    for base, _dirs, files in os.walk(build_dir):
        for name in files:
            if not name.endswith(".d"):
                continue
            try:
                with open(os.path.join(base, name), errors="replace") as f:
                    for m in ROOT.finditer(f.read()):
                        roots.add(m.group(1))
            except OSError:
                pass
    return sorted(roots)


def version_of(root):
    try:
        with open(os.path.join(root, "library.properties")) as f:
            for line in f:
                if line.startswith("version="):
                    return line.split("=", 1)[1].strip()
    except OSError:
        pass
    return None


def main():
    if len(sys.argv) != 2 or not os.path.isdir(sys.argv[1]):
        print("usage: check_sensorlib.py <build folder>", file=sys.stderr)
        return 2
    roots = libraries_used(sys.argv[1])
    if not roots:
        print("ERROR: could not find which SensorLib this build used", file=sys.stderr)
        return 1
    bad = False
    for r in roots:
        v = version_of(r)
        ok = v == GOOD
        print("%s SensorLib %s (%s)" % ("ok " if ok else "BAD", v, r))
        bad = bad or not ok
    if bad:
        print("ERROR: SensorLib %s is required: newer ones crash at boot in imuBegin() (see FORK.md)." % GOOD,
              file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
