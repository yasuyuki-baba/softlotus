"""Prepare the offline installation guide shared by archives and installers."""

from pathlib import Path
import sys


def offline_guide(source):
    title, body = source.read_text(encoding="utf-8").split("\n\n", 1)
    logo = '<img align="right" alt="VST® Compatible" src="licenses/vst-compatible.png" width="64">'
    return f"{title}\n\n{logo}\n\n{body}".encode("utf-8")


if __name__ == "__main__":
    source, destination = map(Path, sys.argv[1:])
    destination.write_bytes(offline_guide(source))
