#pragma once

#include <EGL/egl.h>
#include <GL/gl.h>
#include <X11/Xlib.h>
#include <string_view>

// A host may enter a plug-in GUI callback with its own EGL binding current.
// Use two different surfaces so swapping read and draw cannot pass the test.
class HostEGL
{
public:
    HostEGL() = default;
    HostEGL (const HostEGL&) = delete;
    HostEGL& operator= (const HostEGL&) = delete;

    bool start (Display* display, std::string_view mode)
    {
        if (mode != "--host-egl" && mode != "--host-gles") return true;
        const bool es = mode == "--host-gles";
        api = es ? EGL_OPENGL_ES_API : EGL_OPENGL_API;
        device = eglGetDisplay (display);
        if (!eglInitialize (device, nullptr, nullptr) || !eglBindAPI (api)) return false;

        const EGLint attrs[] { EGL_SURFACE_TYPE, EGL_PBUFFER_BIT, EGL_RENDERABLE_TYPE,
                              es ? EGL_OPENGL_ES2_BIT : EGL_OPENGL_BIT, EGL_NONE };
        EGLConfig config {};
        EGLint count = 0;
        if (!eglChooseConfig (device, attrs, &config, 1, &count) || count != 1) return false;
        const EGLint size[] { EGL_WIDTH, 48, EGL_HEIGHT, 48, EGL_NONE };
        const EGLint version[] { EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE };
        draw = eglCreatePbufferSurface (device, config, size);
        read = eglCreatePbufferSurface (device, config, size);
        context = eglCreateContext (device, config, EGL_NO_CONTEXT, es ? version : nullptr);
        if (!draw || !read || !context || !eglMakeCurrent (device, draw, read, context)) return false;
        glViewport (3, 4, 42, 43);
        return preserved();
    }

    bool enabled() const { return context != EGL_NO_CONTEXT; }

    bool preserved() const
    {
        if (!enabled()) return true;
        if (eglQueryAPI() != api || eglGetCurrentDisplay() != device || eglGetCurrentContext() != context ||
            eglGetCurrentSurface (EGL_DRAW) != draw || eglGetCurrentSurface (EGL_READ) != read)
            return false;
        GLint viewport[4] {};
        glGetIntegerv (GL_VIEWPORT, viewport);
        return viewport[0] == 3 && viewport[1] == 4 && viewport[2] == 42 && viewport[3] == 43 &&
               glGetError() == GL_NO_ERROR;
    }

    ~HostEGL()
    {
        if (!device) return;
        eglMakeCurrent (device, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
        if (context) eglDestroyContext (device, context);
        if (draw) eglDestroySurface (device, draw);
        if (read) eglDestroySurface (device, read);
        eglTerminate (device);
    }

private:
    EGLenum api = EGL_NONE;
    EGLDisplay device = EGL_NO_DISPLAY;
    EGLContext context = EGL_NO_CONTEXT;
    EGLSurface draw = EGL_NO_SURFACE, read = EGL_NO_SURFACE;
};
