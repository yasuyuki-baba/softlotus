#include "LinuxEditor.h"

#include <array>
#include <cstdio>
#include <cstdlib>
#include <dlfcn.h>
#include <string_view>
#include <strings.h>
#include <EGL/eglext.h>
#include <X11/Xlib-xcb.h>
// Keep Xlib's extension hooks and macros local to this translation unit.
#include <X11/Xlibint.h>
#include <GL/glxproto.h>

namespace softlotus::ui
{
namespace
{
// Only resolve EGL on the UI thread when the editor needs it. Loading the
// plug-in and drawing with GLX on a single screen do not require libEGL.
struct EGLFunctions
{
    void* library = dlopen ("libEGL.so.1", RTLD_NOW | RTLD_LOCAL);
    template<typename T> T resolve (const char* name) const
    {
        return library ? reinterpret_cast<T> (dlsym (library, name)) : nullptr;
    }
    PFNEGLGETCURRENTCONTEXTPROC currentContext = resolve<PFNEGLGETCURRENTCONTEXTPROC> ("eglGetCurrentContext");
    PFNEGLGETCURRENTDISPLAYPROC currentDisplay = resolve<PFNEGLGETCURRENTDISPLAYPROC> ("eglGetCurrentDisplay");
    PFNEGLGETCURRENTSURFACEPROC currentSurface = resolve<PFNEGLGETCURRENTSURFACEPROC> ("eglGetCurrentSurface");
    PFNEGLMAKECURRENTPROC makeCurrent = resolve<PFNEGLMAKECURRENTPROC> ("eglMakeCurrent");

    ~EGLFunctions() { if (library) dlclose (library); }
};

const EGLFunctions& egl()
{
    static const EGLFunctions functions;
    return functions;
}

// Mesa can initialize every X screen on the first GLX visual or extension
// query. With several screens and no direct driver, that query can crash.
// Probe each screen on the editor's private connection without binding any
// contexts. Keep EGL optional for discovery and single-screen editors.
bool canInitializeScreens (Display* display)
{
    // EGL may succeed for both screens even when Mesa's GLX query crashes
    // on an indexed-color screen. Inspect the X11 setup before either API.
    for (int screen = 0; screen < ScreenCount (display); ++screen)
    {
        const auto* visual = DefaultVisual (display, screen);
        if (DefaultDepth (display, screen) < 15 || !visual ||
            (visual->c_class != TrueColor && visual->c_class != DirectColor))
            return false;
    }

    auto getDisplay = egl().resolve<PFNEGLGETPLATFORMDISPLAYPROC> ("eglGetPlatformDisplay");
    auto initialize = egl().resolve<PFNEGLINITIALIZEPROC> ("eglInitialize");
    auto terminate = egl().resolve<PFNEGLTERMINATEPROC> ("eglTerminate");
    bool ok = getDisplay && initialize && terminate;
    for (int screen = 0; ok && screen < ScreenCount (display); ++screen)
    {
        const EGLAttrib attributes[] { EGL_PLATFORM_X11_SCREEN_EXT, screen, EGL_NONE };
        const auto device = getDisplay (EGL_PLATFORM_X11_EXT, display, attributes);
        ok = device != EGL_NO_DISPLAY && initialize (device, nullptr, nullptr);
        if (ok) terminate (device);
    }
    return ok;
}

XVisualInfo* chooseVisual (Display* display)
{
    // Keep the pinned GLX 1.2 visual selection for Xwayland and llvmpipe.
    int attributes[] { GLX_RGBA, GLX_DOUBLEBUFFER, GLX_RED_SIZE, 8, GLX_GREEN_SIZE, 8, GLX_BLUE_SIZE, 8,
                       GLX_DEPTH_SIZE, 24, None };
    return glXChooseVisual (display, DefaultScreen (display), attributes);
}

// OpenWindow owns a fresh Display and does not start dispatch until the editor
// is ready. XSync delivers pending errors on the opening thread before return.
thread_local bool contextFailed = false;

Bool contextError (Display*, XErrorEvent*, xError*)
{
    contextFailed = true;
    return False;
}

Bool windowGone (Display*, XErrorEvent*, xError*)
{
    return False;
}
}

ScopedHostEGL::ScopedHostEGL()
{
    if (glXGetCurrentContext()) return;
    const auto& api = egl();
    if (!api.library) return;
    if (!api.currentContext || !api.currentDisplay || !api.currentSurface || !api.makeCurrent)
    {
        released = false;
        return;
    }
    context = api.currentContext();
    if (context == EGL_NO_CONTEXT) return;

    display = api.currentDisplay();
    draw = api.currentSurface (EGL_DRAW);
    read = api.currentSurface (EGL_READ);
    released = display != EGL_NO_DISPLAY &&
               api.makeCurrent (display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
}

ScopedHostEGL::~ScopedHostEGL()
{
    if (released && context != EGL_NO_CONTEXT && !egl().makeCurrent (display, draw, read, context))
        std::fprintf (stderr, "Could not restore the host EGL context\n");
}

bool editorWindowExists (Display* display, Window window)
{
    auto* connection = XGetXCBConnection (display);
    if (!connection || window == None || window > UINT32_MAX) return false;
    XFlush (display);
    const auto request = xcb_get_window_attributes (connection, static_cast<xcb_window_t> (window));
    auto* reply = xcb_get_window_attributes_reply (connection, request, nullptr);
    if (!reply) return false;
    std::free (reply);
    return !xcb_connection_has_error (connection);
}

XVisualInfo* chooseEditorVisual (Display* display)
{
    // Check all Mesa true values before the first GLX call.
    if (const char* indirect = std::getenv ("LIBGL_ALWAYS_INDIRECT"))
        for (auto value : { "1", "true", "yes", "t", "y" })
            if (!strcasecmp (indirect, value)) return nullptr;
    if (ScreenCount (display) > 1 && !canInitializeScreens (display))
        return nullptr;

    // An indirect fallback can succeed on +iglx servers, then take down the
    // server on destruction. Require GL 3.2 profile support on this screen
    // before creating a context, even when the server advertises it globally.
    const char* list = glXQueryExtensionsString (display, DefaultScreen (display));
    if (!list) return nullptr;
    std::string_view extensions (list);
    while (!extensions.empty())
    {
        const auto end = extensions.find (' ');
        if (extensions.substr (0, end) == "GLX_ARB_create_context_profile")
            return chooseVisual (display);
        if (end == std::string_view::npos) break;
        extensions.remove_prefix (end + 1);
    }
    return nullptr;
}

GLXContext createEditorContext (Display* display, XVisualInfo* visual)
{
    if (!visual)
        return nullptr;

    // GLX may fall back to indirect rendering and raise BadValue if the server
    // disallows it. Intercept only on this Display. XSetErrorHandler would
    // replace the host's error handler for every X11 connection in the process.
    int errorBase, eventBase;
    if (!glXQueryExtension (display, &errorBase, &eventBase)) return nullptr;
    const std::array codes { BadValue, BadMatch, BadAlloc, BadAccess, errorBase + GLXBadContext };
    std::array<decltype (&contextError), codes.size()> previous {};
    size_t installed = 0;
    for (int code : codes)
    {
        auto handler = XESetWireToError (display, code, contextError);
        if (!handler) break;
        previous[installed++] = handler;
    }

    GLXContext context = nullptr;
    if (installed == codes.size())
    {
        contextFailed = false;
        context = glXCreateContext (display, visual, nullptr, True);
        XSync (display, False);
        if (context && (contextFailed || !glXIsDirect (display, context)))
        {
            glXDestroyContext (display, context);
            XSync (display, False);
            context = nullptr;
        }
    }
    for (size_t i = 0; i < installed; ++i)
        XESetWireToError (display, codes[i], previous[i]);
    return context;
}

Window createEditorWindow (Display* display, Window parent, int y, unsigned width, unsigned height,
                           const XVisualInfo& visual, const XSetWindowAttributes& attributes)
{
    // A parent on another X screen cannot accept this visual. Use a checked
    // request so BadMatch (or a disappearing parent) takes the normal cleanup
    // path without an asynchronous Xlib error. Flush the Xlib colormap first.
    auto* connection = XGetXCBConnection (display);
    if (!connection || xcb_connection_has_error (connection)) return None;
    XFlush (display);
    const auto window = xcb_generate_id (connection);
    if (window == UINT32_MAX) return None;
    constexpr uint32_t mask = XCB_CW_BORDER_PIXEL | XCB_CW_EVENT_MASK | XCB_CW_COLORMAP;
    const uint32_t values[] { static_cast<uint32_t> (attributes.border_pixel),
                              static_cast<uint32_t> (attributes.event_mask),
                              static_cast<uint32_t> (attributes.colormap) };
    const auto request = xcb_create_window_checked (connection, visual.depth, window, parent, 0, y, width,
        height, 0, XCB_WINDOW_CLASS_INPUT_OUTPUT, visual.visualid, mask, values);
    if (auto* error = xcb_request_check (connection, request))
    {
        std::fprintf (stderr, "Could not create the Soft Lotus editor window (X11 error %u)\n", error->error_code);
        std::free (error);
        return None;
    }
    return xcb_connection_has_error (connection) ? None : window;
}

Window editorCleanupWindow (Display* display, Window window, Colormap colormap)
{
    // This private Display is about to close. XIM may still select events
    // on a child already destroyed by its parent during XDestroyIC.
    XESetWireToError (display, BadWindow, windowGone);
    // Also works when the host closes without a final event dispatch.
    if (editorWindowExists (display, window)) return window;

    // NanoVG must delete its GL objects in the editor's own context. Use a
    // compatible unmapped drawable just for teardown, then let CloseWindow
    // destroy it and the original colormap in the usual order.
    auto* visual = chooseVisual (display);
    if (!visual) return None;
    XSetWindowAttributes attributes {};
    attributes.colormap = colormap;
    const auto drawable = createEditorWindow (display, DefaultRootWindow (display), 0, 1, 1, *visual, attributes);
    XFree (visual);
    return drawable;
}
}
