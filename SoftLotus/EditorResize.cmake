include("${CMAKE_CURRENT_LIST_DIR}/AdaptSource.cmake")

# After a host-driven resize, getSize must report the new dimensions. Otherwise
# a tab switch back to the previous size can skip the request to the host.
function(softlotus_adapt_host_resize variable)
  set(source "${${variable}}")
  softlotus_replace_exact(source 1 "#ifdef OS_LINUX\n  // Keep mEditorWidth/mEditorHeight in sync"
    "#if defined OS_LINUX || defined CLAP_API || defined VST3_API\n  // Keep mEditorWidth/mEditorHeight in sync")
  set(${variable} "${source}" PARENT_SCOPE)
endfunction()

# iPlug stages the new geometry before asking the host. VST3 can call back
# into onSize synchronously, so keep that order. On refusal, restore the
# old geometry before PlatformResize can change the embedded view.
function(softlotus_adapt_editor_resize variable)
  set(source "${${variable}}")
  if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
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
  endif()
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
      if (mCornerResizer)
        mCornerResizer->OnRescale();
      return;
    }
#endif
  }]=])
  set(${variable} "${source}" PARENT_SCOPE)
endfunction()

function(softlotus_adapt_clap_resize variable)
  set(source "${${variable}}")
  # The separate floating-window path never needs approval from a parent.
  softlotus_replace_exact(source 1 [=[    if ((viewWidth != GetEditorWidth() || viewHeight != GetEditorHeight()) && GetClapHost().canUseGui())
    {
      GetClapHost().guiRequestResize(viewWidth, viewHeight);
    }]=] [=[    if ((viewWidth != GetEditorWidth() || viewHeight != GetEditorHeight()) &&
        (!GetClapHost().canUseGui() || !GetClapHost().guiRequestResize(viewWidth, viewHeight)))
      return false;]=])
  if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    # hide() releases the embedded view. Prepare the model without showing it
    # so adjust_size and set_size still use the host's saved display scale.
    softlotus_replace_exact(source 1 "if (HasUI())\n  {\n    int w = *pWidth;"
      "if (HasUI() && PrepareGraphics())\n  {\n    int w = *pWidth;")
    softlotus_replace_exact(source 1 "if (HasUI())\n  {\n    OnParentWindowResize(width, height);"
      "if (HasUI() && PrepareGraphics())\n  {\n    OnParentWindowResize(width, height);")
  endif()
  set(${variable} "${source}" PARENT_SCOPE)
endfunction()

function(softlotus_adapt_vst3_resize variable)
  # Keep the template beside the including header for every translation unit.
  set(dir "${IPLUG2_DIR}/IPlug/VST3")
  configure_file("${dir}/IPlugVST3.h" "${CMAKE_CURRENT_BINARY_DIR}/IPlugVST3.h" COPYONLY)
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${dir}/IPlugVST3_View.h")
  file(READ "${dir}/IPlugVST3_View.h" view)
  if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    # A host can send onSize before either setContentScaleFactor or attached.
    softlotus_replace_exact(view 1 "if (pSize && (mOwner.GetHostResizeEnabled()"
      "if (pSize && mOwner.PrepareGraphics() && (mOwner.GetHostResizeEnabled()")
  endif()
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
