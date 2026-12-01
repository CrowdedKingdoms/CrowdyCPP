# Decision table for the libcurl ws/wss probe, and the Windows DLL search
# path derived from an import library. Run with cmake -P.
cmake_minimum_required(VERSION 3.22)

if(NOT DEFINED CROWDY_TEST_TMP OR CROWDY_TEST_TMP STREQUAL "")
  message(FATAL_ERROR "CROWDY_TEST_TMP is required")
endif()

include("${CMAKE_CURRENT_LIST_DIR}/../cmake/CrowdyCurlWebSockets.cmake")

function(expect actual expected label)
  if(NOT actual STREQUAL expected)
    message(FATAL_ERROR "${label}: got '${actual}', expected '${expected}'")
  endif()
endfunction()

function(expect_probe compiled exit_code available unverified label)
  crowdy_curl_ws_probe_result("${compiled}" "${exit_code}" avail unver)
  expect("${avail}" "${available}" "${label} available")
  expect("${unver}" "${unverified}" "${label} unverified")
endfunction()

expect_probe(TRUE 0 ON OFF "exit 0")
expect_probe(TRUE "0" ON OFF "exit string 0")
expect_probe(1 0 ON OFF "compiled 1")
expect_probe(TRUE 1 OFF OFF "exit 1")
expect_probe(TRUE 2 OFF OFF "exit 2")
expect_probe(TRUE "FAILED_TO_RUN" ON ON "FAILED_TO_RUN")
expect_probe(TRUE 127 ON ON "exit 127")
expect_probe(FALSE "FAILED_TO_RUN" OFF OFF "compile failed")
expect_probe(FALSE "" OFF OFF "compile failed empty exit")
expect_probe(TRUE "" OFF OFF "empty exit")

set(root "${CROWDY_TEST_TMP}/vcpkg")
file(REMOVE_RECURSE "${root}")
file(MAKE_DIRECTORY "${root}/debug/lib" "${root}/debug/bin" "${root}/lib" "${root}/bin")
file(WRITE "${root}/debug/lib/libcurl-d.lib" "")
file(WRITE "${root}/lib/libcurl.lib" "")
file(WRITE "${root}/bin/libcurl.dll" "")
file(WRITE "${root}/debug/bin/libcurl-d.dll" "")

crowdy_runtime_search_dirs(from_implib
  "${root}/debug/lib/libcurl-d.lib"
  "${root}/lib/libcurl.lib")
expect("${from_implib}" "${root}/debug/bin;${root}/bin" "import lib sibling bin")

crowdy_runtime_search_dirs(from_dll "${root}/bin/libcurl.dll" "${root}/debug/bin/libcurl-d.dll")
expect("${from_dll}" "${root}/bin;${root}/debug/bin" "dll directory")

crowdy_runtime_search_dirs(skipped
  ""
  "CURL_LIBRARY-NOTFOUND"
  "\$<CONFIG>/libcurl.lib"
  "${root}/missing/libcurl.lib")
expect("${skipped}" "" "skipped paths")

set(saved_path "$ENV{PATH}")
set(absent "${CROWDY_TEST_TMP}/does-not-exist")
crowdy_prepend_env_path("${absent}" "${root}/bin" "${root}/debug/bin")
if(WIN32)
  set(front "${root}/bin;${root}/debug/bin;")
else()
  set(front "${root}/bin:${root}/debug/bin:")
endif()
string(FIND "$ENV{PATH}" "${front}" path_at)
expect("${path_at}" "0" "PATH front")
if("$ENV{PATH}" MATCHES "${absent}")
  message(FATAL_ERROR "missing directory was added to PATH")
endif()
set(ENV{PATH} "${saved_path}")

message(STATUS "curl_ws_probe_result: ok")
