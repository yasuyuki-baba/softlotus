include("${CMAKE_CURRENT_LIST_DIR}/AdaptSource.cmake")

# Keep iPlug's event encoding and modify only the queue drain. Other CLAP
# functions may send unrelated events through the same output list.
function(softlotus_adapt_clap_editor variable)
  set(signature "void IPlugCLAP::ProcessOutputParams(const clap_output_events* pOutputParamChanges) noexcept")
  string(FIND "${${variable}}" "${signature}" start)
  if(start EQUAL -1)
    message(FATAL_ERROR "Review the CLAP ProcessOutputParams signature")
  endif()
  string(SUBSTRING "${${variable}}" 0 ${start} prefix)
  string(SUBSTRING "${${variable}}" ${start} -1 tail)
  string(FIND "${tail}" "\n}\n" stop)
  if(stop EQUAL -1)
    message(FATAL_ERROR "Review the CLAP ProcessOutputParams body")
  endif()
  string(SUBSTRING "${tail}" 0 ${stop} body)
  string(SUBSTRING "${tail}" ${stop} -1 suffix)
  softlotus_replace_exact(body 1 "while (mParamValuesToHost.Pop(change))"
                                "while (mParamValuesToHost.Next(change))")
  softlotus_replace_exact(body 2 "pOutputParamChanges->try_push(pOutputParamChanges, &event.header);"
    "if (!mParamValuesToHost.SendToHost(pOutputParamChanges, &event.header)) return;")
  set(${variable} "${prefix}${body}${suffix}" PARENT_SCOPE)
endfunction()
