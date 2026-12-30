cmake_minimum_required(VERSION 3.25)
include("${CMAKE_CURRENT_LIST_DIR}/../ClapEditor.cmake")

# Exercise upstream drift without a plug-in SDK. Sends in another function
# must be left alone, even when their spelling is identical.
set(send "pOutputParamChanges->try_push(pOutputParamChanges, &event.header);")
set(unrelated "void Other() { ${send} }")
if(NOT DEFINED count)
  set(count 2)
endif()
string(REPEAT "    ${send}\n" ${count} sends)
set(source "${unrelated}
void IPlugCLAP::ProcessOutputParams(const clap_output_events* pOutputParamChanges) noexcept
{
  while (mParamValuesToHost.Pop(change))
  {
${sends}  }
}
${unrelated}
")
softlotus_adapt_clap_editor(source)
if(NOT count EQUAL 2)
  message(FATAL_ERROR "The adaptation accepted an unexpected number of sends")
endif()
softlotus_replace_exact(source 2 "${unrelated}" "")
softlotus_replace_exact(source 2 "if (!mParamValuesToHost.SendToHost(pOutputParamChanges, &event.header)) return;" "")
softlotus_replace_exact(source 1 "while (mParamValuesToHost.Next(change))" "")

foreach(unexpected IN ITEMS 1 3)
  execute_process(COMMAND "${CMAKE_COMMAND}" "-Dcount=${unexpected}" -P "${CMAKE_CURRENT_LIST_FILE}"
    RESULT_VARIABLE status ERROR_VARIABLE message)
  if(status EQUAL 0 OR NOT message MATCHES "Expected 2 occurrence.*try_push")
    message(FATAL_ERROR "Expected the CLAP adaptation to reject ${unexpected} send(s). ${message}")
  endif()
endforeach()
