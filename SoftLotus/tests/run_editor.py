"""Run the native editor on a private X server with a disposable preset library."""

import os
import subprocess
import sys
import tempfile


def main():
    xvfb, host, plugin = sys.argv[1:]
    with tempfile.TemporaryDirectory() as home:
        env = dict(os.environ, HOME=home, XDG_CONFIG_HOME=home, XDG_CACHE_HOME=home,
                   LIBGL_ALWAYS_SOFTWARE="1", LC_ALL="C", GDK_BACKEND="x11")
        env.pop("SOFTLOTUS_TEST_PRESET_ROOT", None)
        with subprocess.Popen([xvfb, "-displayfd", "1", "-screen", "0", "2048x1800x24",
                               "-nolisten", "tcp"], stdout=subprocess.PIPE, env=env) as server:
            try:
                display = int(server.stdout.readline())
                env["DISPLAY"] = env["SOFTLOTUS_TEST_DISPLAY"] = f":{display}"
                timeout = int(env.get("SOFTLOTUS_EDITOR_TIMEOUT", "100"))
                subprocess.run([host, plugin, home], env=env, check=True, timeout=timeout)
            finally:
                server.terminate()
                try:
                    server.wait(timeout=5)
                except subprocess.TimeoutExpired:
                    server.kill()
                    server.wait()


if __name__ == "__main__":
    main()
