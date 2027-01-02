"""Run the installed AUv3 and its host on a disposable iPad. Never use a live microphone."""
from pathlib import Path
import json
import os
import plistlib
import subprocess
import sys
import time


def report(level, message):
    if os.getenv("GITHUB_ACTIONS"):
        text = str(message).replace("%", "%25").replace("\r", "%0D").replace("\n", "%0A")
        print(f"::{level}::{text}", flush=True)
    else:
        print(message, flush=True)


def sim(*args, timeout=180):
    result = subprocess.run(["xcrun", "simctl", *args], check=True, timeout=timeout,
                            text=True, stdout=subprocess.PIPE)
    return result.stdout.strip()


def ipad():
    devices = json.loads(sim("list", "devices", "available", "--json"))["devices"]
    runtimes = [runtime for runtime in devices if ".iOS-" in runtime]
    for runtime in sorted(runtimes, key=lambda key: list(map(int, key.split("-")[1:])), reverse=True):
        for model in devices[runtime]:
            if model["name"].startswith("iPad") and model.get("deviceTypeIdentifier"):
                report("notice", f'Testing {model["name"]} on {runtime}')
                return model["deviceTypeIdentifier"], runtime
    raise RuntimeError("Install an iOS simulator runtime with an iPad device in Xcode.")


def wait_for(directory, filename):
    for _ in range(120):
        if (directory / "failure.txt").exists():
            raise RuntimeError((directory / "failure.txt").read_text())
        if (directory / filename).is_file():
            report("notice", (directory / filename).read_text())
            return
        time.sleep(1)
    raise TimeoutError(f"Timed out waiting for {filename}")


def check(app, build):
    bundle = plistlib.loads((app / "Info.plist").read_bytes())["CFBundleIdentifier"]
    device = sim("create", "Soft Lotus Test", *ipad())
    try:
        sim("bootstatus", device, "-b", timeout=600)
        sim("install", device, str(app), timeout=300)
        directory = Path(sim("get_app_container", device, bundle, "data")) / "Documents"
        directory.mkdir(exist_ok=True)
        # The extension can still be registering when simctl install returns.
        time.sleep(3)
        failures = []
        for mode, result in [("effect", "audio.ready"), ("editor", "editor.ready")]:
            (directory / "failure.txt").unlink(missing_ok=True)
            progress = directory / "progress.txt"
            progress.unlink(missing_ok=True)
            try:
                sim("launch", "--terminate-running-process", device, bundle, "--check-" + mode, timeout=240)
                wait_for(directory, result)
                if mode == "editor":
                    time.sleep(3)
                    sim("io", device, "screenshot", str(build / "iPad.png"))
            except Exception as error:
                step = progress.read_text() if progress.exists() else "launch"
                failures.append(f"{mode} ({step}) - {error}")
        if failures:
            raise RuntimeError("\n".join(failures))
    except Exception:
        # Keep the original exception if simulator diagnostics are unavailable.
        try:
            logs = sim("spawn", device, "log", "show", "--last", "5m", "--style", "compact",
                       "--predicate", 'process BEGINSWITH "SoftLotus" AND messageType >= error', timeout=45)
            if logs:
                report("warning", logs[-2000:])
        except subprocess.SubprocessError:
            pass
        raise
    finally:
        subprocess.run(["xcrun", "simctl", "shutdown", device], timeout=60)
        sim("delete", device)


if __name__ == "__main__":
    try:
        check(Path(sys.argv[1]), Path(sys.argv[2]))
    except Exception as error:
        report("error", error)
        raise
