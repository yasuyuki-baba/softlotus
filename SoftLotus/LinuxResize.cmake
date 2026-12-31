include("${CMAKE_CURRENT_LIST_DIR}/AdaptSource.cmake")

# iPlug stages the new geometry before asking the host. VST3 can call back
# into onSize synchronously, so keep that order. On refusal, restore the
# old geometry before PlatformResize can change the X11 child.
function(softlotus_adapt_linux_resize variable)
  set(source "${${variable}}")
  softlotus_replace_exact(source 1 [=[void IGraphics::SetScreenScale(float scale)
{]=] [=[void IGraphics::SetScreenScale(float scale)
{
#if defined CLAP_API || defined VST3_API
  const float previousScale = mScreenScale;
#endif]=])
  softlotus_replace_exact(source 1 [=[    parentResized = GetDelegate()->EditorResizeFromUI(windowWidth, windowHeight, true);]=]
    [=[  {
    parentResized = GetDelegate()->EditorResizeFromUI(windowWidth, windowHeight, true);
#if defined CLAP_API || defined VST3_API
    if (!parentResized)
    {
      mScreenScale = previousScale;
      return;
    }
#endif
  }]=])
  softlotus_replace_exact(source 1 "  mDrawScale = scale;"
    [=[#if defined CLAP_API || defined VST3_API
  const float previousScale = mDrawScale;
  const int previousWidth = mWidth, previousHeight = mHeight;
#endif
  mDrawScale = scale;]=])
  softlotus_replace_exact(source 1 "    parentResized = GetDelegate()->EditorResizeFromUI(windowWidth, windowHeight, needsPlatformResize);"
    [=[  {
    parentResized = GetDelegate()->EditorResizeFromUI(windowWidth, windowHeight, needsPlatformResize);
#if defined CLAP_API || defined VST3_API
    if (!parentResized)
    {
      mDrawScale = previousScale;
      mWidth = previousWidth;
      mHeight = previousHeight;
      return;
    }
#endif
  }]=])
  set(${variable} "${source}" PARENT_SCOPE)
endfunction()

function(softlotus_adapt_linux_clap_resize variable)
  set(source "${${variable}}")
  # The separate floating-window path never needs approval from a parent.
  softlotus_replace_exact(source 1 [=[    if ((viewWidth != GetEditorWidth() || viewHeight != GetEditorHeight()) && GetClapHost().canUseGui())
    {
      GetClapHost().guiRequestResize(viewWidth, viewHeight);
    }]=] [=[    if ((viewWidth != GetEditorWidth() || viewHeight != GetEditorHeight()) &&
        (!GetClapHost().canUseGui() || !GetClapHost().guiRequestResize(viewWidth, viewHeight)))
      return false;]=])
  # hide() releases the embedded view. Prepare the model without showing it
  # so adjust_size and set_size still use the host's saved display scale.
  softlotus_replace_exact(source 1 "if (HasUI())\n  {\n    int w = *pWidth;"
    "if (HasUI() && PrepareGraphics())\n  {\n    int w = *pWidth;")
  softlotus_replace_exact(source 1 "if (HasUI())\n  {\n    OnParentWindowResize(width, height);"
    "if (HasUI() && PrepareGraphics())\n  {\n    OnParentWindowResize(width, height);")
  set(${variable} "${source}" PARENT_SCOPE)
endfunction()

function(softlotus_adapt_linux_vst3_resize variable)
  # Keep the template beside the including header for every translation unit.
  set(dir "${IPLUG2_DIR}/IPlug/VST3")
  configure_file("${dir}/IPlugVST3.h" "${CMAKE_CURRENT_BINARY_DIR}/IPlugVST3.h" COPYONLY)
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${dir}/IPlugVST3_View.h")
  file(READ "${dir}/IPlugVST3_View.h" view)
  # A host can send onSize before either setContentScaleFactor or attached.
  softlotus_replace_exact(view 1 "if (pSize && (mOwner.GetHostResizeEnabled()"
    "if (pSize && mOwner.PrepareGraphics() && (mOwner.GetHostResizeEnabled()")
  softlotus_replace_exact(view 1 "void Resize(int w, int h)" "bool Resize(int w, int h)")
  softlotus_replace_exact(view 1 "if (plugFrame)\n      plugFrame->resizeView(this, &newSize);"
    "return plugFrame && plugFrame->resizeView(this, &newSize) == Steinberg::kResultOk;")
  file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/IPlugVST3_View.h"
    CONTENT "// Adapted by Soft Lotus from iPlug2 IPlug/VST3/IPlugVST3_View.h.\n@view@" @ONLY)

  set(source "${${variable}}")
  softlotus_replace_exact(source 1 [=[    if (viewWidth != GetEditorWidth() || viewHeight != GetEditorHeight())
      mView->Resize(viewWidth, viewHeight);]=]
    [=[    if ((viewWidth != GetEditorWidth() || viewHeight != GetEditorHeight()) &&
        (!mView || !mView->Resize(viewWidth, viewHeight)))
      return false;]=])
  set(${variable} "${source}" PARENT_SCOPE)
endfunction()
