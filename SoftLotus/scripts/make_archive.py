"""Archive the staged release without the build account's user and group."""

import argparse
from pathlib import Path
import tarfile


def clear_owner(entry):
    entry.uid = entry.gid = 0
    entry.uname = entry.gname = ""
    return entry


def write_archive(payload, path):
    with tarfile.open(path, "w:gz", dereference=False) as archive:
        for item in sorted(payload.iterdir()):
            archive.add(item, arcname=item.name, filter=clear_owner)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("payload", type=Path)
    parser.add_argument("archive", type=Path)
    args = parser.parse_args()
    write_archive(args.payload, args.archive)
