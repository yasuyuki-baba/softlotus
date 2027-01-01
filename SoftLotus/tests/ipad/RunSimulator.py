"""Run the installed AUv3 and its host on a disposable iPad. Never use a live microphone."""
from pathlib import Path
import json
import plistlib
import subprocess
import sys
import time


def sim(*args, timeout=180):
    result = subprocess.run(["xcrun", "simctl", *args], check=True, timeout=timeout,
                            text=True, stdout=subprocess.PIPE)
    return result.stdout.strip()


def ipad():
    devices = json.loads(sim("list", "devices", "available", "--json"))["devices"]
    for runtime, models in reversed(list(devices.items())):
        if ".iOS-" not in runtime:
            continue
        for model in models:
            if model["name"].startswith("iPad") and model.get("deviceTypeIdentifier"):
                return model["deviceTypeIdentifier"], runtime
    raise RuntimeError("Install an iOS simulator runtime with an iPad device in Xcode.")


def wait_for(directory, filename):
    for _ in range(120):
        if (directory / "failure.txt").exists():
            raise RuntimeError((directory / "failure.txt").read_text())
        if (directory / filename).is_file():
            print(f"Verified {filename}")
            return
        time.sleep(1)
    raise TimeoutError(f"Timed out waiting for {filename}")


def check(app, build):
    bundle = plistlib.loads((app / "Info.plist").read_bytes())["CFBundleIdentifier"]
    device = sim("create", "Soft Lotus Test", *ipad())
    try:
        sim("bootstatus", device, "-b", timeout=420)
        sim("install", device, str(app), timeout=300)
        directory = Path(sim("get_app_container", device, bundle, "data")) / "Documents"
        sim("launch", device, bundle, "--check-effect")
        wait_for(directory, "audio.ready")
        sim("launch", "--terminate-running-process", device, bundle, "--check-editor")
        wait_for(directory, "editor.ready")
        # Allow the extension's remote view to complete layout before capture.
        time.sleep(3)
        sim("io", device, "screenshot", str(build / "iPad.png"))
    finally:
        subprocess.run(["xcrun", "simctl", "shutdown", device], timeout=60)
        sim("delete", device)


if __name__ == "__main__":
    check(Path(sys.argv[1]), Path(sys.argv[2]))
