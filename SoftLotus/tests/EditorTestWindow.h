#pragma once

#include <X11/Xlib.h>
#include <cstdlib>
#include <string_view>

// Only run_editor.py provides an isolated X server and disposable preset folder.
struct EditorTestWindow
{
    const char* name = std::getenv ("SOFTLOTUS_TEST_DISPLAY");
    std::string_view mode;
    Display* display = nullptr;
    Window window = 0;
    bool reject = false;
    bool destroyBeforeCleanup = false;
    bool parentGone = false;

    bool open (int argc, char** argv)
    {
        const char* home = std::getenv ("XDG_CONFIG_HOME");
        mode = argc == 4 ? argv[3] : "";
        reject = mode == "--reject" || mode == "--reject-stale-parent" || mode == "--reject-zero-parent";
        destroyBeforeCleanup = mode == "--destroy-parent" || mode == "--destroy-parent-tick"
                               || mode == "--destroy-parent-scale" || mode == "--destroy-parent-size";
        if ((argc != 3 && !reject && !destroyBeforeCleanup && mode != "--reparent" && mode != "--floating"
             && mode != "--text-entry" && mode != "--session" && mode != "--preset-names"
             && mode != "--host-egl" && mode != "--host-gles" && mode != "--restore-size"
             && mode != "--hidden-size" && mode != "--deny-resize")
            || !name || !home || std::string_view (home) != argv[2])
            return false;
        if (!XInitThreads() || !(display = XOpenDisplay (name))) return false;
        if (mode == "--reject-zero-parent" || mode == "--floating") return true;
        window = XCreateSimpleWindow (display, DefaultRootWindow (display), 24, 24, 960, 552, 0, 0, 0);
        XStoreName (display, window, "Soft Lotus Reverb");
        XMapWindow (display, window);
        XSync (display, False);
        if (mode == "--reject-stale-parent") destroyParent();
        return true;
    }

    void destroyParent()
    {
        // Retain the original XID for the stale-parent attachment test.
        XDestroyWindow (display, window);
        XSync (display, False);
        parentGone = true;
    }

    // Without a live parent, check the isolated root for stray floating windows.
    bool hasChildren (unsigned expected, Window* first = nullptr) const
    {
        Window root, parent, *children = nullptr;
        unsigned count = 0;
        const Window container = window && !parentGone ? window : DefaultRootWindow (display);
        const bool ok = XQueryTree (display, container, &root, &parent, &children, &count);
        if (first && count) *first = children[0];
        if (children) XFree (children);
        return ok && count == expected;
    }

    bool empty() const { return hasChildren (0); }

    bool fitsParent (int width, int height) const
    {
        Window child = 0;
        XWindowAttributes parent {}, view {};
        return hasChildren (1, &child) && XGetWindowAttributes (display, window, &parent)
            && XGetWindowAttributes (display, child, &view) && view.map_state == IsViewable
            && parent.width == width && parent.height == height && view.width == width && view.height == height;
    }

    ~EditorTestWindow()
    {
        if (window && !parentGone) XDestroyWindow (display, window);
        if (display) XCloseDisplay (display);
    }
};
