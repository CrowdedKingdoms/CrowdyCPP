# cmake -P: the rule the installed package config uses to refuse a libcurl that cannot carry
# the WebSocket transport CrowdyCPP was built with (cmake/CrowdyCurlWebSocketCheck.cmake).
include("${CMAKE_CURRENT_LIST_DIR}/../../cmake/CrowdyCurlWebSocketCheck.cmake")

function(expect version protocols refused)
  crowdy_curl_websocket_problem(problem "${version}" "${protocols}")
  if(refused AND NOT problem)
    message(FATAL_ERROR "libcurl '${version}' with '${protocols}' was taken, and must be refused")
  elseif(NOT refused AND problem)
    message(FATAL_ERROR "libcurl '${version}' with '${protocols}' was refused: ${problem}")
  endif()
endfunction()

# Older than 8.13: refused whatever it advertises (Ubuntu 24.04 ships 8.5.0).
expect("8.5.0" "" TRUE)
expect("8.12.1" "HTTP;HTTPS;WS;WSS" TRUE)
expect("7.88.1" "HTTP HTTPS" TRUE)
# New enough, and it says it has no WebSockets.
expect("8.13.0" "DICT;FILE;HTTP;HTTPS" TRUE)
expect("8.14.1" "HTTP HTTPS WS" TRUE)
expect("8.14.1" "http\nhttps\nwss" TRUE)
# New enough, with both, in each form FindCURL hands the list over in.
expect("8.13.0" "DICT;FILE;HTTP;HTTPS;WS;WSS" FALSE)
expect("8.14.1" "DICT FILE HTTP HTTPS WS WSS" FALSE)
expect("8.14.1" "http\nhttps\nws\nwss" FALSE)
expect("8.13.0-DEV" "HTTP;HTTPS;WS;WSS" FALSE)
# Not known is not a problem: the run-time check decides.
expect("8.13.0" "" FALSE)
expect("" "" FALSE)
expect("" "HTTP;HTTPS;WS;WSS" FALSE)
message(STATUS "curl_websocket_check_test OK")
