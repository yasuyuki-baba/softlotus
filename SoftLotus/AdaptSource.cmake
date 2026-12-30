include_guard(GLOBAL)

# Each adaptation is tied to the pinned source. Fail configuration when an
# upstream edit removes an anchor or creates another matching site.
function(softlotus_replace_exact variable expected needle replacement)
  string(LENGTH "${${variable}}" before)
  string(REPLACE "${needle}" "" stripped "${${variable}}")
  string(LENGTH "${stripped}" after)
  string(LENGTH "${needle}" length)
  math(EXPR removed "${before} - ${after}")
  math(EXPR required "${expected} * ${length}")
  if(NOT length OR NOT removed EQUAL required)
    message(FATAL_ERROR "Review iPlug2 adaptation. Expected ${expected} occurrence(s) of '${needle}'")
  endif()
  string(REPLACE "${needle}" "${replacement}" result "${${variable}}")
  set(${variable} "${result}" PARENT_SCOPE)
endfunction()
