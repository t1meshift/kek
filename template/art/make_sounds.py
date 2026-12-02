#!/usr/bin/env python3
"""Generates the template's sound bank assets/sounds.ksb from art/sounds.json.

    python3 art/make_sounds.py [--kek DIR] [--dump-wav DIR]

DIR is kek's source tree, with scripts/ in it; the default is the one this
directory sits in, or $KEK_DIR. Needs Python 3 standard library only.
"""
import argparse
import os
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent


def kek_scripts(arg):
    for d in (arg, os.environ.get("KEK_DIR"), HERE.parent.parent):
        if d and (Path(d) / "scripts" / "wav_to_ksb.py").exists():
            return Path(d) / "scripts"
    raise SystemExit("cannot find kek's scripts/: pass --kek DIR or set KEK_DIR")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--kek", help="kek's source tree")
    ap.add_argument("--dump-wav", help="optional directory to write audition WAVs")
    args = ap.parse_args()
    scripts = kek_scripts(args.kek)
    out = HERE.parent / "assets" / "sounds.ksb"
    cmd = [sys.executable, str(scripts / "wav_to_ksb.py"), str(HERE / "sounds.json"), str(out)]
    if args.dump_wav:
        cmd.extend(["--dump-wav", args.dump_wav])
    subprocess.run(cmd, check=True)


if __name__ == "__main__":
    main()
