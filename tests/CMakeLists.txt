# Header-only media codec; no crypto, no network.
add_executable(video_frames_test video_frames_test.cpp)
target_link_libraries(video_frames_test PRIVATE crowdy_core)
add_test(NAME video_frames_test COMMAND video_frames_test)

# Header-only voice convention, replaying CrowdyJS's case set (the JSON parser is the only
# library it needs).
add_executable(voice_frames_test voice_frames_test.cpp)
target_link_libraries(voice_frames_test PRIVATE crowdy_graphql)
target_compile_definitions(voice_frames_test PRIVATE
  CROWDY_PARITY_FIXTURE_DIR="${PROJECT_SOURCE_DIR}/tools/parity/fixtures")
add_test(NAME voice_frames_test COMMAND voice_frames_test)

if(CROWDY_WITH_OPUS)
  add_executable(opus_test opus_test.cpp)
  target_link_libraries(opus_test PRIVATE crowdy_opus)
  add_test(NAME opus_test COMMAND opus_test)
endif()

if(CROWDY_WITH_OPENSSL)
  add_executable(wire_test wire_test.cpp)
  target_link_libraries(wire_test PRIVATE crowdy_wire crowdy_core crowdy_crypto_openssl)
  add_test(NAME wire_test COMMAND wire_test)

  add_executable(core_test core_test.cpp)
  target_link_libraries(core_test PRIVATE crowdy_core crowdy_crypto_openssl)
  add_test(NAME core_test COMMAND core_test)
endif()

add_executable(json_test json_test.cpp)
target_link_libraries(json_test PRIVATE crowdy_graphql)
add_test(NAME json_test COMMAND json_test)

add_executable(msgpack_test msgpack_test.cpp)
target_link_libraries(msgpack_test PRIVATE crowdy_graphql)
add_test(NAME msgpack_test COMMAND msgpack_test)

add_executable(exec_test exec_test.cpp)
target_link_libraries(exec_test PRIVATE crowdy Threads::Threads)
target_compile_definitions(exec_test PRIVATE
  CROWDY_PARITY_FIXTURE_DIR="${PROJECT_SOURCE_DIR}/tools/parity/fixtures")
add_test(NAME exec_test COMMAND exec_test)

add_executable(kit_runtime_test kit_runtime_test.cpp)
target_link_libraries(kit_runtime_test PRIVATE crowdy Threads::Threads)
target_compile_definitions(kit_runtime_test PRIVATE
  CROWDY_PARITY_FIXTURE_DIR="${PROJECT_SOURCE_DIR}/tools/parity/fixtures")
add_test(NAME kit_runtime_test COMMAND kit_runtime_test)

add_executable(datacenter_redirect_test datacenter_redirect_test.cpp)
target_link_libraries(datacenter_redirect_test PRIVATE crowdy_graphql)
add_test(NAME datacenter_redirect_test COMMAND datacenter_redirect_test)

add_executable(rediscover_test rediscover_test.cpp)
target_link_libraries(rediscover_test PRIVATE crowdy_graphql Threads::Threads)
add_test(NAME rediscover_test COMMAND rediscover_test)

# A client that only makes requests re-discovers when they stop reaching its endpoint
# (0.96.0), on a transport that answers by URL.
add_executable(request_rediscover_test request_rediscover_test.cpp)
target_link_libraries(request_rediscover_test PRIVATE crowdy Threads::Threads)
add_test(NAME request_rediscover_test COMMAND request_rediscover_test)

# A client uses the address its token refresh answers (0.96.0, Application API v2.95.1).
add_executable(refresh_address_test refresh_address_test.cpp)
target_link_libraries(refresh_address_test PRIVATE crowdy)
add_test(NAME refresh_address_test COMMAND refresh_address_test)

# A token refresh whose answer never arrives is sent again (0.96.0). The async cases wait
# on the dispatcher in real time: about four seconds.
add_executable(refresh_resend_test refresh_resend_test.cpp)
target_link_libraries(refresh_resend_test PRIVATE crowdy Threads::Threads)
add_test(NAME refresh_resend_test COMMAND refresh_resend_test)

# Every path that moves a client on a server's word asks graphql::whyNotFollow (0.96.0).
add_executable(server_named_address_test server_named_address_test.cpp)
target_link_libraries(server_named_address_test PRIVATE crowdy)
add_test(NAME server_named_address_test COMMAND server_named_address_test)

add_executable(default_origin_test default_origin_test.cpp)
target_link_libraries(default_origin_test PRIVATE crowdy)
add_test(NAME default_origin_test COMMAND default_origin_test)

add_executable(estate_test estate_test.cpp)
target_link_libraries(estate_test PRIVATE crowdy_graphql)
add_test(NAME estate_test COMMAND estate_test)

add_executable(graphql_client_test graphql_client_test.cpp)
target_link_libraries(graphql_client_test PRIVATE crowdy_graphql)
if(CROWDY_WITH_CURL)
  target_link_libraries(graphql_client_test PRIVATE crowdy_http_curl)
  target_compile_definitions(graphql_client_test PRIVATE
    CROWDY_TEST_WITH_CURL=1)
endif()
add_test(NAME graphql_client_test COMMAND graphql_client_test)

# The curl transport keeps its connections between calls (0.96.0): a loopback HTTP server
# counts the connections it accepts. POSIX sockets, so not on Windows.
if(CROWDY_WITH_CURL AND NOT WIN32)
  add_executable(http_curl_reuse_test http_curl_reuse_test.cpp)
  target_link_libraries(http_curl_reuse_test PRIVATE crowdy_graphql crowdy_http_curl Threads::Threads)
  add_test(NAME http_curl_reuse_test COMMAND http_curl_reuse_test)
endif()

# The balancer's affinity cookie in libcurl's jar: an expired cks_ga (a draining ck-api)
# must leave it. Only where the curl transport is built.
if(CROWDY_WITH_CURL)
  add_executable(lb_affinity_cookie_test lb_affinity_cookie_test.cpp)
  target_link_libraries(lb_affinity_cookie_test PRIVATE CURL::libcurl)
  add_test(NAME lb_affinity_cookie_test COMMAND lb_affinity_cookie_test)
endif()

add_executable(async_lifetime_test async_lifetime_test.cpp)
target_link_libraries(async_lifetime_test PRIVATE crowdy)
add_test(NAME async_lifetime_test COMMAND async_lifetime_test)

if(NOT CROWDY_NO_EXCEPTIONS)
  add_executable(graphql_subscription_test graphql_subscription_test.cpp)
  target_link_libraries(graphql_subscription_test PRIVATE crowdy)
  add_test(NAME graphql_subscription_test COMMAND graphql_subscription_test)
endif()

if(CROWDY_NO_EXCEPTIONS)
  add_executable(no_exceptions_umbrella_test no_exceptions_umbrella_test.cpp)
  target_link_libraries(no_exceptions_umbrella_test PRIVATE crowdy)
  add_test(NAME no_exceptions_umbrella_test COMMAND no_exceptions_umbrella_test)
  add_test(
    NAME no_exceptions_install_test
    COMMAND "${CMAKE_COMMAND}"
      "-DCROWDY_BUILD_DIR=${PROJECT_BINARY_DIR}"
      "-DCROWDY_CMAKE_COMMAND=${CMAKE_COMMAND}"
      "-DCROWDY_CONFIG=$<CONFIG>"
      "-DCROWDY_EXECUTABLE_SUFFIX=${CMAKE_EXECUTABLE_SUFFIX}"
      "-DCROWDY_TOOLCHAIN_FILE=${CMAKE_TOOLCHAIN_FILE}"
      -P "${PROJECT_SOURCE_DIR}/tests/no_exceptions_install_test.cmake")
  set_tests_properties(no_exceptions_install_test PROPERTIES TIMEOUT 300)
endif()

if(NOT CROWDY_NO_EXCEPTIONS)
  add_executable(player_runtime_surface_test player_runtime_surface_test.cpp)
  target_link_libraries(player_runtime_surface_test PRIVATE crowdy)
  add_test(NAME player_runtime_surface_test COMMAND player_runtime_surface_test)
endif()

add_executable(public_api_parity_test public_api_parity_test.cpp)
target_link_libraries(public_api_parity_test PRIVATE crowdy)
add_test(NAME public_api_parity_test COMMAND public_api_parity_test)

add_executable(studio_layout_test studio_layout_test.cpp)
target_include_directories(studio_layout_test PRIVATE
  "${PROJECT_BINARY_DIR}/generated")
target_link_libraries(studio_layout_test PRIVATE crowdy)
add_test(NAME studio_layout_test COMMAND studio_layout_test)

add_executable(client_portable_test client_portable_test.cpp)
target_link_libraries(client_portable_test PRIVATE crowdy)
add_test(NAME client_portable_test COMMAND client_portable_test)

add_executable(input_log_test input_log_test.cpp)
target_link_libraries(input_log_test PRIVATE crowdy)
add_test(NAME input_log_test COMMAND input_log_test)

add_executable(users_test users_test.cpp)
target_link_libraries(users_test PRIVATE crowdy)
add_test(NAME users_test COMMAND users_test)

# Counting and removing recorded voxel edits (0.96.0, Application API v2.95.0).
add_executable(voxel_edits_test voxel_edits_test.cpp)
target_link_libraries(voxel_edits_test PRIVATE crowdy)
add_test(NAME voxel_edits_test COMMAND voxel_edits_test)

# The player pass on the Application API's side (0.97.0, Application API v2.96.0): the
# pass query, the call-as policy, and since 0.97.1 the pass in every token answer.
# The rule the installed package config refuses a libcurl without WebSockets by (0.98.0).
add_test(NAME curl_websocket_check_test
         COMMAND ${CMAKE_COMMAND} -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/curl_websocket_check_test.cmake)

# Application API v2.97.0 and ck-exec 0.28.0 (0.98.0): playerChanges, readPlayer, the
# stored-edits fallback, the usage calls, the instance filter and a failed start.
add_executable(api_v297_test api_v297_test.cpp)
target_link_libraries(api_v297_test PRIVATE crowdy)
add_test(NAME api_v297_test COMMAND api_v297_test)

add_executable(player_pass_test player_pass_test.cpp)
target_link_libraries(player_pass_test PRIVATE crowdy)
add_test(NAME player_pass_test COMMAND player_pass_test)

add_executable(managed_players_test managed_players_test.cpp)
target_link_libraries(managed_players_test PRIVATE crowdy)
add_test(NAME managed_players_test COMMAND managed_players_test)

# The sign-in line (0.99.0): the refusal's reader, queueTicket on the two sign-ins,
# signInQueue, and the helper that waits, on a scripted transport and a fake clock.
# It catches what the blocking calls throw; the build without exceptions holds the polled
# form in no_exceptions_umbrella_test.
if(NOT CROWDY_NO_EXCEPTIONS)
  add_executable(sign_in_line_test sign_in_line_test.cpp)
  target_link_libraries(sign_in_line_test PRIVATE crowdy)
  add_test(NAME sign_in_line_test COMMAND sign_in_line_test)
endif()

# The Application API's part of a fleet session, on a stub transport. Where the build has
# OpenSSL and POSIX sockets it also runs one case against a loopback UDP server.
add_executable(fleet_sessions_api_test fleet_sessions_api_test.cpp)
target_link_libraries(fleet_sessions_api_test PRIVATE crowdy)
if(NOT WIN32 AND CROWDY_WITH_OPENSSL)
  target_compile_definitions(fleet_sessions_api_test PRIVATE CROWDY_TEST_FLEET_LOOPBACK=1)
endif()
add_test(NAME fleet_sessions_api_test COMMAND fleet_sessions_api_test)

add_executable(teen_safety_test teen_safety_test.cpp)
target_link_libraries(teen_safety_test PRIVATE crowdy)
add_test(NAME teen_safety_test COMMAND teen_safety_test)

# A Studio dock's calls (0.86.0): the live-modding check, the model list and the Studio
# origin in every build; the starter and the async runner where the Studio layer is built.
add_executable(studio_dock_test studio_dock_test.cpp)
target_link_libraries(studio_dock_test PRIVATE crowdy Threads::Threads)
target_compile_definitions(studio_dock_test PRIVATE
  CROWDY_PARITY_FIXTURE_DIR="${PROJECT_SOURCE_DIR}/tools/parity/fixtures")
add_test(NAME studio_dock_test COMMAND studio_dock_test)

add_executable(chunk_store_test chunk_store_test.cpp)
target_link_libraries(chunk_store_test PRIVATE crowdy)
target_compile_definitions(chunk_store_test PRIVATE
  CROWDY_TEST_FIXTURE_DIR="${PROJECT_SOURCE_DIR}/tests/fixtures")
add_test(NAME chunk_store_test COMMAND chunk_store_test)

add_executable(windows_macros_test windows_macros_test.cpp)
target_link_libraries(windows_macros_test PRIVATE crowdy)
add_test(NAME windows_macros_test COMMAND windows_macros_test)

# windows.h's max macro, restored after <limits> the way MSVC does it.
add_executable(windows_curl_max_test windows_curl_max_test.cpp)
target_include_directories(windows_curl_max_test PRIVATE
  "${PROJECT_SOURCE_DIR}/src/graphql")
add_test(NAME windows_curl_max_test COMMAND windows_curl_max_test)

add_test(NAME curl_ws_probe_result
  COMMAND ${CMAKE_COMMAND}
    -D CROWDY_TEST_TMP=${CMAKE_CURRENT_BINARY_DIR}/curl-ws-probe
    -P ${CMAKE_CURRENT_SOURCE_DIR}/curl_ws_probe_result.cmake)

if(NOT CROWDY_NO_EXCEPTIONS)
  if(CROWDY_WITH_OPENSSL)
    add_executable(crowdy_studio_test crowdy_studio_test.cpp)
    target_link_libraries(crowdy_studio_test PRIVATE crowdy)
    add_test(NAME crowdy_studio_test COMMAND crowdy_studio_test)

    add_executable(studio_github_test studio_github_test.cpp)
    target_link_libraries(studio_github_test PRIVATE crowdy)
    add_test(NAME studio_github_test COMMAND studio_github_test)


    add_executable(crowdy_studio_state_test crowdy_studio_state_test.cpp)
    target_link_libraries(crowdy_studio_state_test PRIVATE crowdy)
    target_compile_definitions(crowdy_studio_state_test PRIVATE
      CROWDY_STUDIO_FIXTURE_DIR="${PROJECT_SOURCE_DIR}/tools/parity/fixtures")
    add_test(NAME crowdy_studio_state_test COMMAND crowdy_studio_state_test)
  endif()

  add_executable(player_host_test player_host_test.cpp)
  target_link_libraries(player_host_test PRIVATE crowdy)
  add_test(NAME player_host_test COMMAND player_host_test)

  add_executable(studio_integration_test studio_integration_test.cpp)
  target_link_libraries(studio_integration_test PRIVATE crowdy)
  target_compile_definitions(studio_integration_test PRIVATE
    CROWDY_PARITY_FIXTURE_DIR="${PROJECT_SOURCE_DIR}/tools/parity/fixtures")
  add_test(NAME studio_integration_test COMMAND studio_integration_test)

endif()

add_executable(codec_struct_test codec_struct_test.cpp)
target_link_libraries(codec_struct_test PRIVATE crowdy_core)
add_test(NAME codec_struct_test COMMAND codec_struct_test)

# Deliberately not gated on WIN32: the send-error classification is the one
# part of the replication send path that can be tested on Windows, where
# replication_test is not built and where WSAEWOULDBLOCK actually occurs.
# Reaches into src/ for the internal (uninstalled) classification header.
add_executable(socket_send_test socket_send_test.cpp)
target_link_libraries(socket_send_test PRIVATE crowdy_core)
target_include_directories(socket_send_test PRIVATE "${PROJECT_SOURCE_DIR}/src")
add_test(NAME socket_send_test COMMAND socket_send_test)

if(NOT CROWDY_NO_EXCEPTIONS)

  add_executable(kit_wire_test kit_wire_test.cpp)
  target_link_libraries(kit_wire_test PRIVATE crowdy)
  add_test(NAME kit_wire_test COMMAND kit_wire_test)
endif()

if(NOT WIN32 AND CROWDY_WITH_OPENSSL)
  add_executable(replication_test replication_test.cpp)
  target_link_libraries(replication_test PRIVATE crowdy_replication crowdy_crypto_openssl)
  add_test(NAME replication_test COMMAND replication_test)

  # What a player's own Connection does with what it is sent (0.95.0): what it delivers,
  # what it drops and counts, an unverified TOKEN_EXPIRED, and a flood of datagrams.
  add_executable(player_connection_checks_test player_connection_checks_test.cpp)
  target_link_libraries(player_connection_checks_test PRIVATE crowdy_replication crowdy_crypto_openssl Threads::Threads)
  add_test(NAME player_connection_checks_test COMMAND player_connection_checks_test)

  # A fleet session (one realtime session of a game server, carrying its players) against
  # a loopback UDP server, as replication_test runs a Connection.
  add_executable(fleet_session_test fleet_session_test.cpp)
  target_link_libraries(fleet_session_test PRIVATE crowdy_replication crowdy_crypto_openssl Threads::Threads)
  add_test(NAME fleet_session_test COMMAND fleet_session_test)

  # Realtime servers v0.52.0 on a fleet session (0.98.0): the refusal that names its player
  # and the notice that a carried player changed. Every case of the shared fixture
  # (tools/parity/fixtures/fleet-v0.52-frames.json, CrowdyJS's byte for byte) against the
  # codec and through a session's own receive path.
  add_executable(fleet_v052_test fleet_v052_test.cpp)
  target_link_libraries(fleet_v052_test PRIVATE crowdy_replication crowdy_graphql crowdy_crypto_openssl Threads::Threads)
  target_compile_definitions(fleet_v052_test PRIVATE
    CROWDY_PARITY_FIXTURE_DIR="${PROJECT_SOURCE_DIR}/tools/parity/fixtures")
  add_test(NAME fleet_v052_test COMMAND fleet_v052_test)

  # Opens a UDP socket to a loopback assignment, as session_test does.
  add_executable(game_session_test game_session_test.cpp)
  target_link_libraries(game_session_test PRIVATE crowdy)
  add_test(NAME game_session_test COMMAND game_session_test)

  add_executable(session_test session_test.cpp)
  target_link_libraries(session_test PRIVATE crowdy)
  add_test(NAME session_test COMMAND session_test)
endif()

if(NOT CROWDY_WITH_OPENSSL)
  add_executable(crypto_off_test crypto_off_test.cpp)
  target_link_libraries(crypto_off_test PRIVATE crowdy)
  add_test(NAME crypto_off_test COMMAND crypto_off_test)
endif()

if(NOT CROWDY_NO_EXCEPTIONS)
  include("${PROJECT_SOURCE_DIR}/cmake/CheckPublicHeaders.cmake")
  crowdy_add_public_header_test(public_headers_test)
endif()

if(CROWDY_BUILD_E2E AND CROWDY_WITH_OPENSSL AND
   NOT CROWDY_NO_EXCEPTIONS)
  add_subdirectory(e2e)
endif()
