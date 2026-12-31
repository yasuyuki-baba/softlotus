#pragma once

#include <GL/glx.h>
#include <EGL/egl.h>
#include <optional>

namespace softlotus::ui
{
// GLX cannot bind while the host has an EGL context current on this thread.
// Keep the host's read and draw surfaces separate, including surfaceless EGL.
class ScopedHostEGL
{
public:
    ScopedHostEGL();
    ~ScopedHostEGL();
    ScopedHostEGL (const ScopedHostEGL&) = delete;
    ScopedHostEGL& operator= (const ScopedHostEGL&) = delete;

    bool canBindGLX() const { return released; }

private:
    EGLDisplay display = EGL_NO_DISPLAY;
    EGLContext context = EGL_NO_CONTEXT;
    EGLSurface draw = EGL_NO_SURFACE, read = EGL_NO_SURFACE;
    bool released = true;
};

// Scope is iPlug's ScopedGLContext. Its destructor restores GLX before the
// EGL binding is restored. NanoVG can enter this scope recursively on resize.
template<class Scope>
class EditorGL
{
public:
    explicit EditorGL (auto* graphics)
    {
        const auto window = reinterpret_cast<GLXDrawable> (graphics->GetWindow());
        if (!window || !host.canBindGLX()) return;
        scope.emplace (graphics);
        active = glXGetCurrentContext() && glXGetCurrentDrawable() == window;
    }

    explicit operator bool() const { return active; }

private:
    ScopedHostEGL host;
    std::optional<Scope> scope;
    bool active = false;
};

bool editorWindowExists (Display* display, Window window);
XVisualInfo* chooseEditorVisual (Display* display);
GLXContext createEditorContext (Display* display, XVisualInfo* visual);
Window createEditorWindow (Display* display, Window parent, int y, unsigned width, unsigned height,
                           const XVisualInfo& visual, const XSetWindowAttributes& attributes);
Window editorCleanupWindow (Display* display, Window window, Colormap colormap);
}
