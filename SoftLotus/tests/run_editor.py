"""Run the native editor on a private X server with a disposable preset library."""

import os
import subprocess
import sys
import tempfile


MESA_VERSIONS = {
    "--reject-gl31": ("3.1", "140"),
    "--reject-glsl140": ("3.2", "140"),
    "--accept-gl32": ("3.2", "150"),
}

SECOND_SCREEN = ["-screen", "1", "2048x1800x24"]
MIXED_DEPTHS = {"--reject-mixed-depth": 8, "--accept-mixed-depth": 16}
X11_CASES = {
    "--reject-indirect": ["-iglx"],
    "--reject-indirect-allowed": ["+iglx"],
    "--reject-indirect-multiscreen": ["-iglx", *SECOND_SCREEN],
    "--reject-indirect-multiscreen-allowed": ["+iglx", *SECOND_SCREEN],
    "--reject-glx-fallback": ["-iglx"],
    "--reject-glx-fallback-allowed": ["+iglx"],
    "--reject-glx-fallback-multiscreen": ["-iglx", *SECOND_SCREEN],
    "--reject-glx-fallback-multiscreen-allowed": ["+iglx", *SECOND_SCREEN],
    "--accept-multiscreen": SECOND_SCREEN,
    **{case: SECOND_SCREEN for case in MIXED_DEPTHS},
    "--reject-other-screen": SECOND_SCREEN,
    "--reject-no-glx": ["-extension", "GLX"],
}

PARENT_CASES = ("--reject-stale-parent", "--reject-zero-parent", "--destroy-parent", "--destroy-parent-tick",
                "--destroy-parent-scale", "--destroy-parent-size", "--reparent", "--floating",
                "--host-egl", "--host-gles", "--restore-size", "--deny-resize", "--hidden-size",
                "--text-entry", "--session", "--preset-names")


def main():
    xvfb, host, plugin, *options = sys.argv[1:]
    case, = options or [""]
    if case and case not in X11_CASES and case not in MESA_VERSIONS and case not in PARENT_CASES:
        raise ValueError(f"Unknown editor scenario: {case}")
    with tempfile.TemporaryDirectory() as home:
        env = dict(os.environ, HOME=home, XDG_CONFIG_HOME=home, XDG_CACHE_HOME=home,
                   LIBGL_ALWAYS_SOFTWARE="1", LC_ALL="C", GDK_BACKEND="x11")
        for key in ("SOFTLOTUS_TEST_PRESET_ROOT", "MESA_GL_VERSION_OVERRIDE", "MESA_GLSL_VERSION_OVERRIDE",
                    "LIBGL_ALWAYS_INDIRECT", "GALLIUM_DRIVER"):
            env.pop(key, None)
        depth = MIXED_DEPTHS.get(case, 24)
        server_args = [xvfb, "-displayfd", "1", "-screen", "0", f"2048x1800x{depth}",
                       "-nolisten", "tcp", *X11_CASES.get(case, [])]
        with subprocess.Popen(server_args, stdout=subprocess.PIPE, env=env) as server:
            try:
                display = int(server.stdout.readline())
                env["DISPLAY"] = env["SOFTLOTUS_TEST_DISPLAY"] = f":{display}"
                command = [host, plugin, home]
                if case in PARENT_CASES:
                    command.append(case)
                elif case.startswith("--reject-"):
                    command.append("--reject")
                if case in MESA_VERSIONS:
                    gl, glsl = MESA_VERSIONS[case]
                    env.update(MESA_GL_VERSION_OVERRIDE=gl, MESA_GLSL_VERSION_OVERRIDE=glsl)
                elif case.startswith("--reject-indirect"):
                    # Mesa also accepts single-letter true values.
                    env["LIBGL_ALWAYS_INDIRECT"] = "Y" if case.endswith("multiscreen-allowed") else "1"
                elif case.startswith("--reject-glx-fallback"):
                    # Deny Mesa a direct driver only in the client. Exercise
                    # fallback with servers that allow or deny indirect GLX.
                    env["GALLIUM_DRIVER"] = "disabled"
                elif case == "--reject-other-screen":
                    # The host embeds on screen 1. The plug-in opens its own display on screen 0.
                    env["SOFTLOTUS_TEST_DISPLAY"] += ".1"
                elif case in MIXED_DEPTHS:
                    # Both use the 24-bit screen. GLX may also initialize screen 0.
                    env["DISPLAY"] = env["SOFTLOTUS_TEST_DISPLAY"] = f":{display}.1"
                timeout = int(env.get("SOFTLOTUS_EDITOR_TIMEOUT", "25" if case else "180"))
                subprocess.run(command, env=env, check=True, timeout=timeout)
                if server.poll() is not None:
                    raise RuntimeError(f"Xvfb exited during {case or 'editor test'} with status {server.returncode}")
            finally:
                server.terminate()
                try:
                    server.wait(timeout=5)
                except subprocess.TimeoutExpired:
                    server.kill()
                    server.wait()


if __name__ == "__main__":
    main()
