# Reuse the opaque iPad artwork for Finder and the Dock.
set(icon_set "${CMAKE_CURRENT_BINARY_DIR}/SoftLotus.iconset")
set(icon "${CMAKE_CURRENT_BINARY_DIR}/SoftLotus.icns")
set(artwork "${CMAKE_CURRENT_SOURCE_DIR}/apple/Assets.xcassets/AppIcon.appiconset/SoftLotus.png")
file(MAKE_DIRECTORY "${icon_set}")
set(images)
foreach(size IN ITEMS 16 32 128 256 512)
  foreach(scale IN ITEMS 1 2)
    set(suffix "")
    if(scale EQUAL 2)
      set(suffix "@2x")
    endif()
    math(EXPR pixels "${size} * ${scale}")
    set(image "${icon_set}/icon_${size}x${size}${suffix}.png")
    add_custom_command(OUTPUT "${image}"
      COMMAND /usr/bin/sips -z ${pixels} ${pixels} "${artwork}" --out "${image}"
      DEPENDS "${artwork}" VERBATIM)
    list(APPEND images "${image}")
  endforeach()
endforeach()
add_custom_command(OUTPUT "${icon}"
  COMMAND /usr/bin/iconutil -c icns -o "${icon}" "${icon_set}"
  DEPENDS ${images} VERBATIM)
