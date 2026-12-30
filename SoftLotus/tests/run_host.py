"""Run a host test or validator with a fresh factory and user library."""

import os
from pathlib import Path
import subprocess
import sys
import tempfile


def main():
    with tempfile.TemporaryDirectory(prefix="softlotus-host-") as folder:
        root = Path(folder).resolve() / "Presets"
        env = dict(os.environ, SOFTLOTUS_TEST_PRESET_ROOT=str(root))
        result = subprocess.run(sys.argv[1:], env=env)
        if result.returncode:
            raise SystemExit(result.returncode)
        if not (root / "Factory" / "Soft Lotus.xml").is_file():
            raise SystemExit("The host did not use the temporary preset library")


if __name__ == "__main__":
    main()
