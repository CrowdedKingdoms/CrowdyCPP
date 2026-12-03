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

# Which protocol list is this libcurl's. FindCURL takes it from pkg-config, which answers for
# the libcurl it knows: a list for another libcurl must not be used (it refused a build
# that linked the right libcurl, with the system's list).
function(expect_known label expected)
  crowdy_curl_known_protocols(known)
  if(NOT "${known}" STREQUAL "${expected}")
    message(FATAL_ERROR "${label}: the protocols taken were '${known}', expected '${expected}'")
  endif()
endfunction()

set(CURL_SUPPORTED_PROTOCOLS "HTTP;HTTPS")
set(CURL_VERSION_STRING "8.13.0")
# Nothing says whose list it is.
expect_known("no source" "")
# pkg-config describes the system's 8.5.0 and the library found is another, 8.13.0.
set(PC_CURL_VERSION "8.5.0")
set(PC_CURL_LIBDIR "/usr/lib/x86_64-linux-gnu")
set(CURL_LIBRARIES "/opt/curl-ws/lib/libcurl.so")
expect_known("another version, another directory" "")
# The same version in another directory is still another libcurl.
set(PC_CURL_VERSION "8.13.0")
expect_known("the same version, another directory" "")
# pkg-config's libcurl is the one found.
set(CURL_LIBRARIES "/usr/lib/x86_64-linux-gnu/libcurl.so")
expect_known("pkg-config's own libcurl" "HTTP;HTTPS")
# A target name in place of a path says nothing about where the library is.
set(CURL_LIBRARIES "CURL::libcurl")
expect_known("a target, no path" "")
# curl's own CMake package: the list is that libcurl's.
unset(PC_CURL_VERSION)
unset(PC_CURL_LIBDIR)
set(CURL_CONFIG "/opt/curl/lib/cmake/CURL/CURLConfig.cmake")
expect_known("curl's own package" "HTTP;HTTPS")
message(STATUS "curl_websocket_check_test OK")
