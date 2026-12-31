include("${CMAKE_CURRENT_LIST_DIR}/AdaptSource.cmake")

# The Linux platform unity-builds NanoVG. Its framebuffer and image helpers
# can bind GL outside the platform's render loop (for example on host resize).
function(softlotus_adapt_linux_gl variable)
  set(source "${${variable}}")
  set(scope "softlotus::ui::EditorGL<ScopedGLContext> scopedGLCtx{this};")
  softlotus_replace_exact(source 3 "ScopedGLContext scopedGLCtx{this};" "${scope}")
  softlotus_replace_exact(source 2 "if (glXGetCurrentContext() == mGLContext && glXGetCurrentDrawable() == mPlugWnd)"
    "if (scopedGLCtx && glXGetCurrentContext() == mGLContext)")
  softlotus_replace_exact(source 1 "    Draw(rects);" [=[    if (!scopedGLCtx || glXGetCurrentContext() != mGLContext)
    {
      mNeedsRedraw = true;
      return;
    }
    Draw(rects);]=])

  set(path "IGraphics/Drawing/IGraphicsNanoVG.cpp")
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${IPLUG2_DIR}/${path}")
  file(READ "${IPLUG2_DIR}/${path}" renderer)
  softlotus_replace_exact(renderer 1 [=[void IGraphicsNanoVG::DrawResize()
{
  ScopedGLContext scopedGLCtx {this};]=]
    "void IGraphicsNanoVG::DrawResize()\n{\n  if (!mVG) return;\n  ${scope}\n  if (!scopedGLCtx) return;")
  softlotus_replace_exact(renderer 3 "ScopedGLContext scopedGLCtx {this};"
    "${scope}\n    if (!scopedGLCtx) return nullptr;")
  file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/SoftLotusNanoVG.cpp"
    CONTENT "// Adapted by Soft Lotus from iPlug2 @path@.\n@renderer@" @ONLY)
  softlotus_replace_exact(source 1 "#include \"IGraphicsNanoVG.cpp\"" "#include \"SoftLotusNanoVG.cpp\"")
  set(${variable} "${source}" PARENT_SCOPE)
endfunction()

# Do not cache an unapplied scale for the next editor or report success to
# the host if the window was lost or the host refused its new size.
function(softlotus_adapt_linux_scale variable)
  set(source "${${variable}}")
  softlotus_replace_exact(source 1 [=[  mHostScreenScale = scale;
  static_cast<IGraphicsLinux*>(mGraphics.get())->SetScreenScaleFromHost(scale);]=]
    [=[  static_cast<IGraphicsLinux*>(mGraphics.get())->SetScreenScaleFromHost(scale);
  if (!mGraphics || mGraphics->GetScreenScale() != scale ||
      static_cast<IGraphicsLinux*>(mGraphics.get())->WindowCloseRequested())
    return false;
  mHostScreenScale = scale;]=])
  set(${variable} "${source}" PARENT_SCOPE)
endfunction()

function(softlotus_adapt_linux_editor variable)
  set(source "${${variable}}")
  softlotus_replace_exact(source 1 "#include <GL/glx.h>\n#endif"
    "#include \"ui/LinuxEditor.h\"\n#endif")

  # VST3 always embeds. CLAP validates its embedded parent separately so
  # that an explicit floating request can still open without a parent.
  softlotus_replace_exact(source 1 [=[void* IGraphicsLinux::OpenWindow(void* pParent)
{]=] [=[void* IGraphicsLinux::OpenWindow(void* pParent)
{
#if defined VST3_API || defined VST3C_API
  if (!pParent)
    return nullptr;
#endif]=])
  softlotus_replace_exact(source 1 [=[    auto* connection = XGetXCBConnection(mDisplay);
    if (!connection)
    {
      fprintf(stderr, "Could not access the XCB connection to validate the editor parent\n");
      XCloseDisplay(mDisplay);
      mDisplay = nullptr;
      return nullptr;
    }
    const uintptr_t parent = reinterpret_cast<uintptr_t>(pParent);
    xcb_generic_error_t* error = nullptr;
    xcb_get_window_attributes_reply_t* attributes = nullptr;
    if (parent <= UINT32_MAX)
      attributes = xcb_get_window_attributes_reply(connection, xcb_get_window_attributes(connection, static_cast<xcb_window_t>(parent)), &error);
    if (attributes && !error)
      mParentWnd = static_cast<Window>(parent);
    else
      fprintf(stderr, "Invalid X11 editor parent 0x%lx; using a top-level window\n", static_cast<unsigned long>(parent));
    free(attributes);
    free(error);
    if (xcb_connection_has_error(connection))
    {
      fprintf(stderr, "The XCB connection failed while validating the editor parent\n");]=]
    [=[    mParentWnd = reinterpret_cast<uintptr_t>(pParent);
    if (!softlotus::ui::editorWindowExists(mDisplay, mParentWnd))
    {
      fprintf(stderr, "Could not validate the X11 editor parent\n");]=])

  softlotus_replace_exact(source 1 [=[  int screen = DefaultScreen(mDisplay);

  int attribs[] = {
    GLX_RGBA, GLX_DOUBLEBUFFER, GLX_RED_SIZE, 8, GLX_GREEN_SIZE, 8, GLX_BLUE_SIZE, 8, GLX_DEPTH_SIZE, 24, 0 /* None */
  };

  XVisualInfo* pVisualInfo = glXChooseVisual(mDisplay, screen, attribs);]=]
    "  XVisualInfo* pVisualInfo = softlotus::ui::chooseEditorVisual(mDisplay);")
  softlotus_replace_exact(source 1 "glXCreateContext(mDisplay, pVisualInfo, nullptr, GL_TRUE)"
    "softlotus::ui::createEditorContext(mDisplay, pVisualInfo)")
  softlotus_replace_exact(source 1
    "XCreateWindow(mDisplay, mParentWnd, 0, clientOffY, physW, physH, 0, pVisualInfo->depth, InputOutput, pVisualInfo->visual, CWColormap | CWBorderPixel | CWEventMask, &attrs)"
    "softlotus::ui::createEditorWindow(mDisplay, mParentWnd, clientOffY, physW, physH, *pVisualInfo, attrs)")

  # Size and scale callbacks can arrive after the parent has gone but before
  # the next event dispatch. Hosts may also configure a view before attachment.
  foreach(callback IN ITEMS "SetScreenScaleFromHost(float scale)" "ResizeFromHost(int width, int height)")
    set(entry "void IGraphicsLinux::${callback}\n{")
    softlotus_replace_exact(source 1 "${entry}" "${entry}
  if (mPlugWnd && (mCloseRequested || !softlotus::ui::editorWindowExists(mDisplay, mPlugWnd)))
  {
    RequestWindowClose();
    return;
  }")
  endforeach()
  # ConfigureNotify can try to reconcile the size again after ResizeFromHost.
  softlotus_replace_exact(source 1 "if (mInConfigureNotify)" "if (mInConfigureNotify || mCloseRequested)")

  # The host can destroy the parent between callbacks or during dispatch.
  # Stop before processing stale events or drawing to the destroyed child.
  softlotus_replace_exact(source 1 [=[  while (!mCloseRequested && XPending(mDisplay))
  {
    XEvent ev;
    XNextEvent(mDisplay, &ev);]=]
    [=[  XEvent ev;
  if (XCheckTypedWindowEvent(mDisplay, mPlugWnd, DestroyNotify, &ev))
  {
    RequestWindowClose();
    return;
  }
  while (!mCloseRequested && XPending(mDisplay))
  {
    XNextEvent(mDisplay, &ev);
    if (ev.type == DestroyNotify && ev.xdestroywindow.window == mPlugWnd)
    {
      RequestWindowClose();
      return;
    }]=])
  softlotus_replace_exact(source 1 [=[    ScopedGLContext scopedGLCtx{this};
    OnViewDestroyed();]=]
    [=[    mPlugWnd = softlotus::ui::editorCleanupWindow(mDisplay, mPlugWnd, mGLColormap);
    if (mPlugWnd && mGLContext)
    {
      ScopedGLContext scopedGLCtx{this};
      if (glXGetCurrentContext() == mGLContext && glXGetCurrentDrawable() == mPlugWnd)
        OnViewDestroyed();
    }]=])

  softlotus_replace_exact(source 1 [=[      gladLoadGL();
      OnViewInitialized(nullptr);
      GetDelegate()->LayoutUI(this);
      SetAllControlsDirty();
      DrawResize();
      initialized = true;]=]
    [=[      if (gladLoadGL() && GLAD_GL_VERSION_3_2)
      {
        OnViewInitialized(nullptr);
        if (GetDrawContext())
        {
          GetDelegate()->LayoutUI(this);
          SetAllControlsDirty();
          DrawResize();
          initialized = true;
        }
      }
      if (!initialized)
        fprintf(stderr, "Soft Lotus editor requires OpenGL 3.2 and GLSL 1.50. Could not initialize NanoVG.\n");]=])
  softlotus_adapt_linux_gl(source)
  set(${variable} "${source}" PARENT_SCOPE)
endfunction()
