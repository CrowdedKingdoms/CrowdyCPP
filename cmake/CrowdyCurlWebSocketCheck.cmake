# Whether a libcurl a consumer found can carry the WebSocket transport CrowdyCPP was built
# with (0.98.0). The package config asks this after find_dependency(CURL): a consumer that
# finds another libcurl than the build's (the system's, when CURL_INCLUDE_DIR and
# CURL_LIBRARY were not passed on) used to configure and link without a word, and the
# program then had no transport for hub connections and GraphQL subscriptions at run time.
#
#   crowdy_curl_websocket_problem(<out> <version> <protocols>)
#
# Sets <out> to why a libcurl of <version> that advertises <protocols> cannot carry the
# transport, or to "" when nothing known says so. An empty version or an empty protocol
# list means "not known" and is not a problem: FindCURL knows the protocols only when
# pkg-config, curl-config or curl's own package told it. The run-time check
# (graphql::curlWebSocketTransportAvailable) is the one that always knows.
function(crowdy_curl_websocket_problem out version protocols)
  set(problem "")
  if(version AND "${version}" VERSION_LESS "8.13.0")
    set(problem "libcurl ${version} is older than 8.13.0")
  elseif(protocols)
    string(TOUPPER "${protocols}" upper)
    string(REGEX REPLACE "[ \t\r\n,]+" ";" upper "${upper}")
    list(FIND upper "WS" ws)
    list(FIND upper "WSS" wss)
    if(ws EQUAL -1 OR wss EQUAL -1)
      set(problem "libcurl ${version} was built without the ws and wss protocols")
    endif()
  endif()
  set(${out} "${problem}" PARENT_SCOPE)
endfunction()
