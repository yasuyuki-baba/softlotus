include("${CMAKE_CURRENT_LIST_DIR}/AdaptSource.cmake")

# The pinned CLAP adapter reads transport and decides whether the host can
# sleep inside a private process() method. Only adapt the build-tree copy.
function(softlotus_adapt_clap_processing variable)
  # A partial transport update must retain the last valid tempo (initially 120).
  set(adapted "${${variable}}")
  softlotus_replace_exact(adapted 1 [=[if (pTransport->flags & CLAP_TRANSPORT_HAS_TEMPO)
      timeInfo.mTempo = pTransport->tempo;]=]
    [=[if ((pTransport->flags & CLAP_TRANSPORT_HAS_TEMPO) &&
        std::isfinite(pTransport->tempo) && pTransport->tempo > 0.)
      timeInfo.mTempo = pTransport->tempo;
    else
      timeInfo.mTempo = GetTempo();]=])

  # A zero tail at block entry skips the input scan. If processing restores
  # the tail (e.g. Mix leaves zero), restart its countdown conservatively.
  softlotus_replace_exact(adapted 1 "mTailCount = insQuiet ?" "mTailCount = localTail && insQuiet ?")

  # Keep value_to_text aligned with CLAP's stepped event conversion.
  softlotus_replace_exact(adapted 1
    "isDoubleType ? pParam->FromNormalized(value) : pParam->Constrain(value)"
    "isDoubleType ? pParam->FromNormalized(value) : pParam->Constrain(std::trunc(value))")
  set(${variable} "#include <cmath>\n${adapted}" PARENT_SCOPE)
endfunction()
