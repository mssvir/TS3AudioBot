cmake_minimum_required(VERSION 3.20)

project(mssv_native_process_supervision LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(MSSV_ENABLE_IMAGE_REFERENCE_TESTS "Build opt-in MagickWand raster source fixtures" OFF)
option(MSSV_ENABLE_REMOTE_MEDIA_TESTS "Build offline pinned HTTPS media admission fixtures (libcurl)" OFF)
option(MSSV_ENABLE_REMOTE_MEDIA_DAEMON "Enable one pinned finite HTTPS autoplay profile in the experimental daemon" OFF)
option(MSSV_ENABLE_NATIVE_OPUS "Build experimental native Opus stream (requires installed libopus development files)" OFF)
option(MSSV_ENABLE_TS_CRYPTO "Build experimental TeamSpeak cryptographic primitives (OpenSSL 3)" OFF)
option(MSSV_ENABLE_TS_ED25519 "Build experimental modern TeamSpeak point arithmetic (preinstalled libsodium)" OFF)
option(MSSV_BUILD_NATIVE_PLAYBACK_CLIENT "Build the experimental one-track native playback client" OFF)
if(MSSV_ENABLE_TS_ED25519 AND NOT MSSV_ENABLE_TS_CRYPTO)
    message(FATAL_ERROR "MSSV_ENABLE_TS_ED25519 requires MSSV_ENABLE_TS_CRYPTO")
endif()
option(MSSV_ENABLE_SANITIZERS "Enable AddressSanitizer and UndefinedBehaviorSanitizer" OFF)
set(MSSV_FFMPEG_EXECUTABLE "" CACHE FILEPATH "FFmpeg executable for native integration tests")

find_package(Threads REQUIRED)

set(MSSV_PROCESS_SUPERVISION_SOURCES
    src/process_spawn_error.cpp
    src/process_supervision_metrics.cpp
    src/process_supervisor.cpp
    src/spawn_admission_gate.cpp
)

if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    list(APPEND MSSV_PROCESS_SUPERVISION_SOURCES src/linux_process_backend.cpp)
    include(CheckCXXSymbolExists)
    check_cxx_symbol_exists(posix_spawn_file_actions_addchdir_np "spawn.h" MSSV_HAVE_SPAWN_CHDIR)
    check_cxx_symbol_exists(posix_spawn_file_actions_addclosefrom_np "spawn.h" MSSV_HAVE_SPAWN_CLOSEFROM)
endif()

add_library(mssv_process_supervision STATIC ${MSSV_PROCESS_SUPERVISION_SOURCES})

target_include_directories(mssv_process_supervision
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_link_libraries(mssv_process_supervision PUBLIC Threads::Threads)
if(MSSV_HAVE_SPAWN_CHDIR AND MSSV_HAVE_SPAWN_CLOSEFROM)
    target_compile_definitions(mssv_process_supervision PRIVATE MSSV_HAVE_RESTRICTED_SPAWN=1)
endif()

if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(mssv_process_supervision PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()

if(MSSV_ENABLE_SANITIZERS AND CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(mssv_process_supervision PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
    target_link_options(mssv_process_supervision PRIVATE -fsanitize=address,undefined)
endif()

enable_testing()

configure_file(
    ${CMAKE_CURRENT_SOURCE_DIR}/../conformance/process_supervision_v1.tsv
    ${CMAKE_CURRENT_BINARY_DIR}/process_supervision_v1.tsv
    COPYONLY
)

add_executable(mssv_process_supervision_tests
    tests/process_supervision_tests.cpp
)

target_link_libraries(mssv_process_supervision_tests PRIVATE mssv_process_supervision)

add_executable(mssv_process_supervision_conformance_tests
    tests/process_supervision_conformance_tests.cpp
)

target_link_libraries(mssv_process_supervision_conformance_tests PRIVATE mssv_process_supervision)

add_executable(mssv_process_supervisor_failure_injection_tests
    tests/process_supervisor_failure_injection_tests.cpp
)

target_link_libraries(mssv_process_supervisor_failure_injection_tests PRIVATE mssv_process_supervision)

add_executable(mssv_process_supervision_metrics_tests
    tests/process_supervision_metrics_tests.cpp
)

target_link_libraries(mssv_process_supervision_metrics_tests PRIVATE mssv_process_supervision)

add_executable(mssv_shared_worker_pool_tests tests/shared_worker_pool_tests.cpp)
target_include_directories(mssv_shared_worker_pool_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(mssv_shared_worker_pool_tests PRIVATE Threads::Threads)
add_test(NAME mssv_shared_worker_pool_tests COMMAND mssv_shared_worker_pool_tests)
set_tests_properties(mssv_shared_worker_pool_tests PROPERTIES TIMEOUT 20)

set(MSSV_TEST_TARGETS
    mssv_shared_worker_pool_tests
    mssv_process_supervision_tests
    mssv_process_supervision_conformance_tests
    mssv_process_supervisor_failure_injection_tests
    mssv_process_supervision_metrics_tests
)

if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    set_target_properties(mssv_process_supervision PROPERTIES
        POSITION_INDEPENDENT_CODE ON
        CXX_VISIBILITY_PRESET hidden
        VISIBILITY_INLINES_HIDDEN ON)
    add_library(mssv_process_session SHARED src/process_session.cpp src/pcm_processing.cpp src/ts_quicklz_abi.cpp)
    target_link_libraries(mssv_process_session PRIVATE mssv_process_supervision)
    target_include_directories(mssv_process_session PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
    set_target_properties(mssv_process_session PROPERTIES
        CXX_VISIBILITY_PRESET hidden
        VISIBILITY_INLINES_HIDDEN ON
        SOVERSION 1)
    if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
        target_compile_options(mssv_process_session PRIVATE -Wall -Wextra -Wpedantic -Werror)
        target_link_options(mssv_process_session PRIVATE -Wl,--exclude-libs,ALL)
        if(MSSV_ENABLE_SANITIZERS)
            target_compile_options(mssv_process_session PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
            target_link_options(mssv_process_session PRIVATE -fsanitize=address,undefined)
        endif()
    endif()
    add_executable(mssv_process_session_tests tests/process_session_tests.cpp)
    target_link_libraries(mssv_process_session_tests PRIVATE mssv_process_session)
    add_executable(mssv_native_ytdl_backend_tests tests/native_ytdl_backend_tests.cpp)
    target_link_libraries(mssv_native_ytdl_backend_tests PRIVATE mssv_process_session Threads::Threads)
    if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
        target_compile_options(mssv_native_ytdl_backend_tests PRIVATE -UNDEBUG)
    endif()
    list(APPEND MSSV_TEST_TARGETS mssv_native_ytdl_backend_tests)
    add_executable(mssv_pcm_processing_tests tests/pcm_processing_tests.cpp)
    target_link_libraries(mssv_pcm_processing_tests PRIVATE mssv_process_session Threads::Threads)
    add_executable(mssv_pcm_merge_abi_tests tests/pcm_merge_abi_tests.cpp)
    target_link_libraries(mssv_pcm_merge_abi_tests PRIVATE mssv_process_session)
    list(APPEND MSSV_TEST_TARGETS mssv_process_session_tests mssv_pcm_processing_tests mssv_pcm_merge_abi_tests)

    add_executable(mssv_pcm_frame_tests tests/pcm_frame_tests.cpp)
    target_include_directories(mssv_pcm_frame_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
    list(APPEND MSSV_TEST_TARGETS mssv_pcm_frame_tests)

    if(MSSV_ENABLE_NATIVE_OPUS)
        find_path(MSSV_OPUS_INCLUDE_DIR NAMES opus.h PATH_SUFFIXES opus REQUIRED)
        find_library(MSSV_OPUS_LIBRARY NAMES opus REQUIRED)
        target_sources(mssv_process_session PRIVATE src/opus_stream.cpp src/ts_voice_mix_abi.cpp)
        target_include_directories(mssv_process_session PRIVATE ${MSSV_OPUS_INCLUDE_DIR})
        target_link_libraries(mssv_process_session PRIVATE ${MSSV_OPUS_LIBRARY})
        add_executable(mssv_native_opus_boundary_benchmark tests/native_opus_boundary_benchmark.cpp)
        target_link_libraries(mssv_native_opus_boundary_benchmark PRIVATE mssv_process_session)
        list(APPEND MSSV_TEST_TARGETS mssv_native_opus_boundary_benchmark)
        add_test(NAME mssv_native_opus_boundary_benchmark COMMAND mssv_native_opus_boundary_benchmark)
        set_tests_properties(mssv_native_opus_boundary_benchmark PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 120)
        add_executable(mssv_opus_stream_tests tests/opus_stream_tests.cpp)
        target_include_directories(mssv_opus_stream_tests PRIVATE ${MSSV_OPUS_INCLUDE_DIR})
        target_link_libraries(mssv_opus_stream_tests PRIVATE mssv_process_session ${MSSV_OPUS_LIBRARY})
        add_executable(mssv_ts_voice_mix_policy_tests tests/ts_voice_mix_policy_tests.cpp)
        target_link_libraries(mssv_ts_voice_mix_policy_tests PRIVATE mssv_process_session)
        add_executable(mssv_ts_voice_mix_abi_tests tests/ts_voice_mix_abi_tests.cpp)
        target_link_libraries(mssv_ts_voice_mix_abi_tests PRIVATE mssv_process_session)
        list(APPEND MSSV_TEST_TARGETS mssv_ts_voice_mix_policy_tests mssv_ts_voice_mix_abi_tests)
        add_executable(mssv_native_audio_pipeline_tests tests/native_audio_pipeline_tests.cpp)
        target_link_libraries(mssv_native_audio_pipeline_tests PRIVATE mssv_process_session)
        add_executable(mssv_ffmpeg_audio_pipeline_tests tests/ffmpeg_audio_pipeline_tests.cpp)
        target_include_directories(mssv_ffmpeg_audio_pipeline_tests PRIVATE ${MSSV_OPUS_INCLUDE_DIR})
        target_link_libraries(mssv_ffmpeg_audio_pipeline_tests PRIVATE mssv_process_session ${MSSV_OPUS_LIBRARY})
        add_executable(mssv_native_playback_session_tests tests/native_playback_session_tests.cpp)
        target_link_libraries(mssv_native_playback_session_tests PRIVATE mssv_process_session)
        if(MSSV_FFMPEG_EXECUTABLE)
            add_executable(mssv_native_icy_decoder_input_tests tests/native_icy_decoder_input_tests.cpp)
            target_include_directories(mssv_native_icy_decoder_input_tests PRIVATE include ${MSSV_OPUS_INCLUDE_DIR})
            target_link_libraries(mssv_native_icy_decoder_input_tests PRIVATE mssv_process_session ${MSSV_OPUS_LIBRARY} Threads::Threads)
            target_compile_features(mssv_native_icy_decoder_input_tests PRIVATE cxx_std_20)
            list(APPEND MSSV_TEST_TARGETS mssv_native_icy_decoder_input_tests)
        endif()
        add_executable(mssv_playback_reactor_tests tests/playback_reactor_tests.cpp)
        target_link_libraries(mssv_playback_reactor_tests PRIVATE mssv_process_session)
        add_executable(mssv_playback_poll_driver_tests tests/playback_poll_driver_tests.cpp)
        target_link_libraries(mssv_playback_poll_driver_tests PRIVATE mssv_process_session)
        list(APPEND MSSV_TEST_TARGETS mssv_opus_stream_tests mssv_native_audio_pipeline_tests mssv_ffmpeg_audio_pipeline_tests mssv_native_playback_session_tests mssv_playback_reactor_tests mssv_playback_poll_driver_tests)
    endif()

    # Readiness tests use a fake player and require no codec library.
    add_executable(mssv_playback_poll_readiness_tests tests/playback_poll_readiness_tests.cpp)
    target_include_directories(mssv_playback_poll_readiness_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
    list(APPEND MSSV_TEST_TARGETS mssv_playback_poll_readiness_tests)
    add_test(NAME mssv_playback_poll_readiness_tests COMMAND mssv_playback_poll_readiness_tests)
    set_tests_properties(mssv_playback_poll_readiness_tests PROPERTIES TIMEOUT 15)

    add_executable(mssv_ts_udp_socket_tests tests/ts_udp_socket_tests.cpp)
    target_include_directories(mssv_ts_udp_socket_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
    list(APPEND MSSV_TEST_TARGETS mssv_ts_udp_socket_tests)

    add_executable(mssv_process_tree_fixture
        tests/process_tree_fixture.cpp
    )

    add_executable(mssv_linux_process_backend_integration_tests
        tests/linux_process_backend_integration_tests.cpp
    )
    target_link_libraries(mssv_linux_process_backend_integration_tests PRIVATE mssv_process_supervision)

    add_executable(mssv_ffmpeg_process_integration_tests
        tests/ffmpeg_process_integration_tests.cpp
    )
    target_link_libraries(mssv_ffmpeg_process_integration_tests PRIVATE mssv_process_supervision)

    add_executable(mssv_ffmpeg_resource_baseline
        tests/ffmpeg_resource_baseline.cpp
    )
    target_link_libraries(mssv_ffmpeg_resource_baseline PRIVATE mssv_process_supervision)

    list(APPEND MSSV_TEST_TARGETS
        mssv_process_tree_fixture
        mssv_linux_process_backend_integration_tests
        mssv_ffmpeg_process_integration_tests
        mssv_ffmpeg_resource_baseline
    )
endif()

add_executable(mssv_pcm_managed_mixdown_tests tests/pcm_managed_mixdown_tests.cpp)
target_include_directories(mssv_pcm_managed_mixdown_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
list(APPEND MSSV_TEST_TARGETS mssv_pcm_managed_mixdown_tests)
add_test(NAME mssv_pcm_managed_mixdown_tests COMMAND mssv_pcm_managed_mixdown_tests)
set_tests_properties(mssv_pcm_managed_mixdown_tests PROPERTIES TIMEOUT 20)

add_executable(mssv_pcm_client_mixer_tests tests/pcm_client_mixer_tests.cpp)
target_include_directories(mssv_pcm_client_mixer_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
list(APPEND MSSV_TEST_TARGETS mssv_pcm_client_mixer_tests)
add_test(NAME mssv_pcm_client_mixer_tests COMMAND mssv_pcm_client_mixer_tests)
set_tests_properties(mssv_pcm_client_mixer_tests PROPERTIES TIMEOUT 20)

add_executable(mssv_playback_reactor_clock_tests tests/playback_reactor_clock_tests.cpp)
target_include_directories(mssv_playback_reactor_clock_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
list(APPEND MSSV_TEST_TARGETS mssv_playback_reactor_clock_tests)
add_test(NAME mssv_playback_reactor_clock_tests COMMAND mssv_playback_reactor_clock_tests)
set_tests_properties(mssv_playback_reactor_clock_tests PROPERTIES TIMEOUT 15)

add_executable(mssv_audio_playout_clock_tests tests/audio_playout_clock_tests.cpp)
target_include_directories(mssv_audio_playout_clock_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
list(APPEND MSSV_TEST_TARGETS mssv_audio_playout_clock_tests)
add_test(NAME mssv_audio_playout_clock_tests COMMAND mssv_audio_playout_clock_tests)
set_tests_properties(mssv_audio_playout_clock_tests PROPERTIES TIMEOUT 15)

add_executable(mssv_pcm_mix_worker_sessions_tests tests/pcm_mix_worker_sessions_tests.cpp)
target_include_directories(mssv_pcm_mix_worker_sessions_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(mssv_pcm_mix_worker_sessions_tests PRIVATE Threads::Threads)
list(APPEND MSSV_TEST_TARGETS mssv_pcm_mix_worker_sessions_tests)
add_test(NAME mssv_pcm_mix_worker_sessions_tests COMMAND mssv_pcm_mix_worker_sessions_tests)
set_tests_properties(mssv_pcm_mix_worker_sessions_tests PROPERTIES TIMEOUT 20)

add_executable(mssv_pcm_worker_integration_tests tests/pcm_worker_integration_tests.cpp)
target_include_directories(mssv_pcm_worker_integration_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(mssv_pcm_worker_integration_tests PRIVATE Threads::Threads)
list(APPEND MSSV_TEST_TARGETS mssv_pcm_worker_integration_tests)
add_test(NAME mssv_pcm_worker_integration_tests COMMAND mssv_pcm_worker_integration_tests)
set_tests_properties(mssv_pcm_worker_integration_tests PROPERTIES TIMEOUT 20)

add_executable(mssv_audio_packet_scheduler_tests tests/audio_packet_scheduler_tests.cpp)
target_include_directories(mssv_audio_packet_scheduler_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
list(APPEND MSSV_TEST_TARGETS mssv_audio_packet_scheduler_tests)

add_executable(mssv_ts_packet_tests tests/ts_packet_tests.cpp)
target_include_directories(mssv_ts_packet_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
list(APPEND MSSV_TEST_TARGETS mssv_ts_packet_tests)

add_executable(mssv_ts_replay_window_tests tests/ts_replay_window_tests.cpp)
target_include_directories(mssv_ts_replay_window_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
list(APPEND MSSV_TEST_TARGETS mssv_ts_replay_window_tests)
add_test(NAME mssv_ts_replay_window_tests COMMAND mssv_ts_replay_window_tests)

add_executable(mssv_ts_receive_window_tests tests/ts_receive_window_tests.cpp)
target_include_directories(mssv_ts_receive_window_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
list(APPEND MSSV_TEST_TARGETS mssv_ts_receive_window_tests)

add_executable(mssv_ts_retransmit_tests tests/ts_retransmit_tests.cpp)
target_include_directories(mssv_ts_retransmit_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
list(APPEND MSSV_TEST_TARGETS mssv_ts_retransmit_tests)

add_executable(mssv_ts_command_text_tests tests/ts_command_text_tests.cpp)
target_include_directories(mssv_ts_command_text_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
list(APPEND MSSV_TEST_TARGETS mssv_ts_command_text_tests)
add_test(NAME mssv_ts_command_text_tests COMMAND mssv_ts_command_text_tests)

add_executable(mssv_ts_command_assembly_tests tests/ts_command_assembly_tests.cpp)
target_include_directories(mssv_ts_command_assembly_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
list(APPEND MSSV_TEST_TARGETS mssv_ts_command_assembly_tests)

add_executable(mssv_ts_quicklz_tests tests/ts_quicklz_tests.cpp)
target_include_directories(mssv_ts_quicklz_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
list(APPEND MSSV_TEST_TARGETS mssv_ts_quicklz_tests)

add_executable(mssv_ts_rtt_tests tests/ts_rtt_tests.cpp)
target_include_directories(mssv_ts_rtt_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
list(APPEND MSSV_TEST_TARGETS mssv_ts_rtt_tests)

if(MSSV_ENABLE_TS_CRYPTO)
    find_package(OpenSSL 3.0 REQUIRED COMPONENTS Crypto)
    add_library(mssv_ts_crypto STATIC src/ts_crypto.cpp src/ts_identity.cpp src/ts_license.cpp src/ts_init_challenge.cpp src/ts_init_state.cpp src/ts_session_receive.cpp src/ts_session_send.cpp)
    target_include_directories(mssv_ts_crypto PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
    target_link_libraries(mssv_ts_crypto PUBLIC OpenSSL::Crypto)
    if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
        target_compile_options(mssv_ts_crypto PRIVATE -Wall -Wextra -Wpedantic -Werror)
        if(MSSV_ENABLE_SANITIZERS)
            target_compile_options(mssv_ts_crypto PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
            target_link_options(mssv_ts_crypto INTERFACE -fsanitize=address,undefined)
        endif()
    endif()
    add_executable(mssv_ts_crypto_tests tests/ts_crypto_tests.cpp)
    target_link_libraries(mssv_ts_crypto_tests PRIVATE mssv_ts_crypto)
    list(APPEND MSSV_TEST_TARGETS mssv_ts_crypto_tests)
    add_test(NAME mssv_ts_crypto_tests COMMAND mssv_ts_crypto_tests)
    add_executable(mssv_ts_identity_tests tests/ts_identity_tests.cpp)
    target_link_libraries(mssv_ts_identity_tests PRIVATE mssv_ts_crypto)
    list(APPEND MSSV_TEST_TARGETS mssv_ts_identity_tests)
    add_test(NAME mssv_ts_identity_tests COMMAND mssv_ts_identity_tests)
    add_executable(mssv_ts_license_tests tests/ts_license_tests.cpp)
    target_link_libraries(mssv_ts_license_tests PRIVATE mssv_ts_crypto)
    list(APPEND MSSV_TEST_TARGETS mssv_ts_license_tests)
    add_test(NAME mssv_ts_license_tests COMMAND mssv_ts_license_tests)
    add_executable(mssv_ts_init_challenge_tests tests/ts_init_challenge_tests.cpp)
    target_link_libraries(mssv_ts_init_challenge_tests PRIVATE mssv_ts_crypto)
    list(APPEND MSSV_TEST_TARGETS mssv_ts_init_challenge_tests)
    add_test(NAME mssv_ts_init_challenge_tests COMMAND mssv_ts_init_challenge_tests)
    add_executable(mssv_ts_init_payload_tests tests/ts_init_payload_tests.cpp)
    target_link_libraries(mssv_ts_init_payload_tests PRIVATE mssv_ts_crypto)
    list(APPEND MSSV_TEST_TARGETS mssv_ts_init_payload_tests)
    add_test(NAME mssv_ts_init_payload_tests COMMAND mssv_ts_init_payload_tests)
    add_executable(mssv_ts_init_state_tests tests/ts_init_state_tests.cpp)
    target_link_libraries(mssv_ts_init_state_tests PRIVATE mssv_ts_crypto)
    list(APPEND MSSV_TEST_TARGETS mssv_ts_init_state_tests)
    add_test(NAME mssv_ts_init_state_tests COMMAND mssv_ts_init_state_tests)
    add_executable(mssv_ts_session_receive_tests tests/ts_session_receive_tests.cpp)
    target_link_libraries(mssv_ts_session_receive_tests PRIVATE mssv_ts_crypto)
    list(APPEND MSSV_TEST_TARGETS mssv_ts_session_receive_tests)
    add_test(NAME mssv_ts_session_receive_tests COMMAND mssv_ts_session_receive_tests)
    add_executable(mssv_ts_session_send_tests tests/ts_session_send_tests.cpp)
    target_link_libraries(mssv_ts_session_send_tests PRIVATE mssv_ts_crypto)
    list(APPEND MSSV_TEST_TARGETS mssv_ts_session_send_tests)
    add_test(NAME mssv_ts_session_send_tests COMMAND mssv_ts_session_send_tests)
    add_executable(mssv_ts_reliable_send_tests tests/ts_reliable_send_tests.cpp)
    target_link_libraries(mssv_ts_reliable_send_tests PRIVATE mssv_ts_crypto)
    list(APPEND MSSV_TEST_TARGETS mssv_ts_reliable_send_tests)
    add_test(NAME mssv_ts_reliable_send_tests COMMAND mssv_ts_reliable_send_tests)
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        add_executable(mssv_ts_udp_command_driver_tests tests/ts_udp_command_driver_tests.cpp)
        target_link_libraries(mssv_ts_udp_command_driver_tests PRIVATE mssv_ts_crypto Threads::Threads)
        list(APPEND MSSV_TEST_TARGETS mssv_ts_udp_command_driver_tests)
        if(MSSV_ENABLE_NATIVE_OPUS AND MSSV_FFMPEG_EXECUTABLE)
            target_compile_definitions(mssv_ts_udp_command_driver_tests PRIVATE MSSV_TEST_OWNED_FFMPEG)
            target_include_directories(mssv_ts_udp_command_driver_tests PRIVATE ${MSSV_OPUS_INCLUDE_DIR})
            target_link_libraries(mssv_ts_udp_command_driver_tests PRIVATE mssv_process_session ${MSSV_OPUS_LIBRARY})
            add_test(NAME mssv_ts_udp_command_driver_tests COMMAND mssv_ts_udp_command_driver_tests ${MSSV_FFMPEG_EXECUTABLE})
        else()
            add_test(NAME mssv_ts_udp_command_driver_tests COMMAND mssv_ts_udp_command_driver_tests)
        endif()
    endif()
    if(MSSV_ENABLE_TS_ED25519)
        find_package(PkgConfig REQUIRED)
        pkg_check_modules(MSSV_SODIUM REQUIRED IMPORTED_TARGET libsodium>=1.0.18)
        target_sources(mssv_ts_crypto PRIVATE src/ts_modern_key.cpp)
        target_link_libraries(mssv_ts_crypto PUBLIC PkgConfig::MSSV_SODIUM)
        add_executable(mssv_ts_modern_key_tests tests/ts_modern_key_tests.cpp)
        target_link_libraries(mssv_ts_modern_key_tests PRIVATE mssv_ts_crypto)
        list(APPEND MSSV_TEST_TARGETS mssv_ts_modern_key_tests)
        add_test(NAME mssv_ts_modern_key_tests COMMAND mssv_ts_modern_key_tests)
    else()
        target_sources(mssv_ts_crypto PRIVATE src/ts_modern_key_unavailable.cpp)
    endif()
endif()

if(MSSV_BUILD_NATIVE_PLAYBACK_CLIENT)
    if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux" OR NOT MSSV_ENABLE_TS_CRYPTO OR NOT MSSV_ENABLE_NATIVE_OPUS)
        message(FATAL_ERROR "The native playback client requires Linux, TeamSpeak crypto and native Opus")
    endif()
    # Reconciled experimental native daemon; inherited local socket only.
    add_executable(mssv_native_daemon src/native_daemon.cpp)
    target_link_libraries(mssv_native_daemon PRIVATE mssv_ts_crypto mssv_process_session Threads::Threads)
    if(MSSV_ENABLE_REMOTE_MEDIA_DAEMON)
        find_package(PkgConfig REQUIRED)
        pkg_check_modules(MSSV_DAEMON_CURL REQUIRED IMPORTED_TARGET libcurl)
        target_link_libraries(mssv_native_daemon PRIVATE PkgConfig::MSSV_DAEMON_CURL)
        target_compile_definitions(mssv_native_daemon PRIVATE MSSV_ENABLE_REMOTE_MEDIA_DAEMON=1)
    endif()
    list(APPEND MSSV_TEST_TARGETS mssv_native_daemon)
    add_test(NAME mssv_native_daemon_usage COMMAND mssv_native_daemon --help)
    find_package(Python3 COMPONENTS Interpreter)
    if(Python3_Interpreter_FOUND)
        add_test(NAME mssv_native_daemon_local COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tests/native_daemon_local_test.py $<TARGET_FILE:mssv_native_daemon>)
        set_tests_properties(mssv_native_daemon_local PROPERTIES TIMEOUT 20)
        add_test(NAME mssv_native_daemon_capacity COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tests/native_daemon_capacity_test.py $<TARGET_FILE:mssv_native_daemon>)
        set_tests_properties(mssv_native_daemon_capacity PROPERTIES TIMEOUT 20)
        add_test(NAME mssv_native_daemon_token_auth COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tests/native_daemon_token_auth_test.py $<TARGET_FILE:mssv_native_daemon>)
        set_tests_properties(mssv_native_daemon_token_auth PROPERTIES TIMEOUT 30)
        add_executable(mssv_native_token_store_transition tests/native_token_store_transition.cpp)
        target_include_directories(mssv_native_token_store_transition PRIVATE include)
        target_link_libraries(mssv_native_token_store_transition PRIVATE mssv_ts_crypto Threads::Threads)
        target_compile_features(mssv_native_token_store_transition PRIVATE cxx_std_20)
        list(APPEND MSSV_TEST_TARGETS mssv_native_token_store_transition)
        add_test(NAME mssv_native_daemon_token_store COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tests/native_daemon_token_store_test.py
            $<TARGET_FILE:mssv_native_daemon> $<TARGET_FILE:mssv_native_token_store_transition>)
        set_tests_properties(mssv_native_daemon_token_store PROPERTIES TIMEOUT 30)
    endif()
    add_executable(mssv_native_playback_client src/native_playback_client.cpp)
    target_link_libraries(mssv_native_playback_client PRIVATE mssv_ts_crypto mssv_process_session Threads::Threads)
    list(APPEND MSSV_TEST_TARGETS mssv_native_playback_client)
    add_test(NAME mssv_native_playback_client_usage COMMAND mssv_native_playback_client --help)
    add_executable(mssv_native_local_server_key src/native_local_server_key.cpp)
    target_link_libraries(mssv_native_local_server_key PRIVATE mssv_ts_crypto Threads::Threads)
    list(APPEND MSSV_TEST_TARGETS mssv_native_local_server_key)
    if(MSSV_FFMPEG_EXECUTABLE)
        add_executable(mssv_native_playback_client_tests tests/native_playback_client_tests.cpp)
        target_include_directories(mssv_native_playback_client_tests PRIVATE ${MSSV_OPUS_INCLUDE_DIR})
        target_link_libraries(mssv_native_playback_client_tests PRIVATE
            mssv_ts_crypto mssv_process_session ${MSSV_OPUS_LIBRARY} Threads::Threads)
        list(APPEND MSSV_TEST_TARGETS mssv_native_playback_client_tests)
        add_test(NAME mssv_native_playback_client_loopback COMMAND mssv_native_playback_client_tests
            $<TARGET_FILE:mssv_native_playback_client> ${MSSV_FFMPEG_EXECUTABLE})
        set_tests_properties(mssv_native_playback_client_loopback PROPERTIES TIMEOUT 20)
        add_test(NAME mssv_native_playback_client_endpoint_trust COMMAND mssv_native_playback_client_tests
            $<TARGET_FILE:mssv_native_playback_client> ${MSSV_FFMPEG_EXECUTABLE} --endpoint-trust)
        set_tests_properties(mssv_native_playback_client_endpoint_trust PROPERTIES TIMEOUT 25)
        add_test(NAME mssv_native_playback_client_sustained COMMAND mssv_native_playback_client_tests
            $<TARGET_FILE:mssv_native_playback_client> ${MSSV_FFMPEG_EXECUTABLE} --sustain)
        set_tests_properties(mssv_native_playback_client_sustained PROPERTIES TIMEOUT 60)
        add_test(NAME mssv_native_local_server_key_loopback COMMAND mssv_native_playback_client_tests
            $<TARGET_FILE:mssv_native_local_server_key> --observe-key)
        set_tests_properties(mssv_native_local_server_key_loopback PROPERTIES TIMEOUT 20)
    endif()
endif()

# Native application-domain migration boundaries (no service or network).
foreach(domain_target IN ITEMS icy_framer playlist_cursor token_expiry permission_match playlist_shuffle bot_registry config_value stream_generation native_rights_tree native_command_parser native_command_filter native_cache native_rights_compiler ranking_policy ranking_legacy_plugins ranking_channel_plugins ranking_external_status legacy_media_group ranking_onboarding_cycle managed_utility_reference managed_resource_reference managed_ffmpeg_reference managed_youtube_reference native_expression_commands native_rights_policy_reference)
    add_executable(mssv_${domain_target}_tests tests/${domain_target}_tests.cpp)
    target_include_directories(mssv_${domain_target}_tests PRIVATE include)
    target_compile_features(mssv_${domain_target}_tests PRIVATE cxx_std_20)
    if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
        target_compile_options(mssv_${domain_target}_tests PRIVATE -UNDEBUG)
    elseif(MSVC)
        target_compile_options(mssv_${domain_target}_tests PRIVATE /UNDEBUG)
    endif()
    list(APPEND MSSV_TEST_TARGETS mssv_${domain_target}_tests)
    add_test(NAME mssv_${domain_target}_tests COMMAND mssv_${domain_target}_tests)
endforeach()
target_link_libraries(mssv_native_cache_tests PRIVATE Threads::Threads)

if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    add_executable(mssv_native_utc_ticks_tests tests/native_utc_ticks_tests.cpp)
    target_include_directories(mssv_native_utc_ticks_tests PRIVATE include)
    target_compile_features(mssv_native_utc_ticks_tests PRIVATE cxx_std_20)
    if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
        target_compile_options(mssv_native_utc_ticks_tests PRIVATE -UNDEBUG)
    endif()
    list(APPEND MSSV_TEST_TARGETS mssv_native_utc_ticks_tests)
    add_test(NAME mssv_native_utc_ticks_tests COMMAND mssv_native_utc_ticks_tests)
endif()

if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND MSSV_ENABLE_TS_CRYPTO AND MSSV_ENABLE_NATIVE_OPUS)
    add_executable(mssv_native_playback_coordinator_tests tests/native_playback_coordinator_tests.cpp)
    target_link_libraries(mssv_native_playback_coordinator_tests PRIVATE mssv_ts_crypto mssv_process_session Threads::Threads)
    if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
        target_compile_options(mssv_native_playback_coordinator_tests PRIVATE -UNDEBUG)
    endif()
    list(APPEND MSSV_TEST_TARGETS mssv_native_playback_coordinator_tests)
    add_test(NAME mssv_native_playback_coordinator_tests COMMAND mssv_native_playback_coordinator_tests)

    add_executable(mssv_managed_playback_lifecycle_reference_tests tests/managed_playback_lifecycle_reference_tests.cpp)
    target_link_libraries(mssv_managed_playback_lifecycle_reference_tests PRIVATE mssv_ts_crypto mssv_process_session Threads::Threads)
    if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
        target_compile_options(mssv_managed_playback_lifecycle_reference_tests PRIVATE -UNDEBUG)
    endif()
    list(APPEND MSSV_TEST_TARGETS mssv_managed_playback_lifecycle_reference_tests)
    add_test(NAME mssv_managed_playback_lifecycle_reference_tests COMMAND mssv_managed_playback_lifecycle_reference_tests)
endif()
if(MSSV_ENABLE_IMAGE_REFERENCE_TESTS)
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(MSSV_MAGICKWAND REQUIRED IMPORTED_TARGET MagickWand)
    add_executable(mssv_managed_image_reference_tests tests/managed_image_reference_tests.cpp)
    target_include_directories(mssv_managed_image_reference_tests PRIVATE include)
    target_link_libraries(mssv_managed_image_reference_tests PRIVATE PkgConfig::MSSV_MAGICKWAND)
    if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
        target_compile_options(mssv_managed_image_reference_tests PRIVATE -UNDEBUG)
    elseif(MSVC)
        target_compile_options(mssv_managed_image_reference_tests PRIVATE /UNDEBUG)
    endif()
    list(APPEND MSSV_TEST_TARGETS mssv_managed_image_reference_tests)
    add_test(NAME mssv_managed_image_reference_tests COMMAND mssv_managed_image_reference_tests)
    set_tests_properties(mssv_managed_image_reference_tests PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 30)
endif()

if(MSSV_ENABLE_REMOTE_MEDIA_DAEMON AND NOT MSSV_BUILD_NATIVE_PLAYBACK_CLIENT)
    message(FATAL_ERROR "MSSV_ENABLE_REMOTE_MEDIA_DAEMON requires MSSV_BUILD_NATIVE_PLAYBACK_CLIENT")
endif()

if(MSSV_ENABLE_REMOTE_MEDIA_TESTS)
    if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux")
        message(FATAL_ERROR "Remote media descriptor fixtures currently require Linux")
    endif()
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(MSSV_REMOTE_CURL REQUIRED IMPORTED_TARGET libcurl)
    add_executable(mssv_native_remote_media_tests tests/native_remote_media_tests.cpp)
    target_include_directories(mssv_native_remote_media_tests PRIVATE include)
    target_link_libraries(mssv_native_remote_media_tests PRIVATE PkgConfig::MSSV_REMOTE_CURL Threads::Threads)
    if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
        target_compile_options(mssv_native_remote_media_tests PRIVATE -UNDEBUG)
    endif()
    list(APPEND MSSV_TEST_TARGETS mssv_native_remote_media_tests)
    add_test(NAME mssv_native_remote_media_tests COMMAND mssv_native_remote_media_tests)
    add_executable(mssv_native_icy_ingress_tests tests/native_icy_ingress_tests.cpp)
    target_include_directories(mssv_native_icy_ingress_tests PRIVATE include)
    target_link_libraries(mssv_native_icy_ingress_tests PRIVATE PkgConfig::MSSV_REMOTE_CURL Threads::Threads)
    if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
        target_compile_options(mssv_native_icy_ingress_tests PRIVATE -UNDEBUG)
    endif()
    list(APPEND MSSV_TEST_TARGETS mssv_native_icy_ingress_tests)
    add_test(NAME mssv_native_icy_ingress_tests COMMAND mssv_native_icy_ingress_tests)
    add_executable(mssv_native_hls_media_tests tests/native_hls_media_tests.cpp)
    target_include_directories(mssv_native_hls_media_tests PRIVATE include)
    target_link_libraries(mssv_native_hls_media_tests PRIVATE PkgConfig::MSSV_REMOTE_CURL Threads::Threads)
    if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
        target_compile_options(mssv_native_hls_media_tests PRIVATE -UNDEBUG)
    endif()
    list(APPEND MSSV_TEST_TARGETS mssv_native_hls_media_tests)
    add_test(NAME mssv_native_hls_media_tests COMMAND mssv_native_hls_media_tests)
endif()

# Consolidated local read API boundary; no network listener or service deployment.
if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND MSSV_ENABLE_TS_CRYPTO)
    add_executable(mssv_native_read_api_socket_tests tests/native_read_api_socket_tests.cpp)
    target_include_directories(mssv_native_read_api_socket_tests PRIVATE include)
    target_link_libraries(mssv_native_read_api_socket_tests PRIVATE mssv_ts_crypto Threads::Threads)
    target_compile_features(mssv_native_read_api_socket_tests PRIVATE cxx_std_20)
    if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
        target_compile_options(mssv_native_read_api_socket_tests PRIVATE -UNDEBUG)
    endif()
    list(APPEND MSSV_TEST_TARGETS mssv_native_read_api_socket_tests)
    add_test(NAME mssv_native_read_api_socket_tests COMMAND mssv_native_read_api_socket_tests)
    foreach(reference_target IN ITEMS managed_voice_admission_reference managed_storage_reference managed_service_reference managed_message_reference native_durable_history_credit native_library_commands native_resolver_jobs)
        add_executable(mssv_${reference_target}_tests tests/${reference_target}_tests.cpp)
        target_include_directories(mssv_${reference_target}_tests PRIVATE include)
        target_link_libraries(mssv_${reference_target}_tests PRIVATE mssv_ts_crypto Threads::Threads ${CMAKE_DL_LIBS})
        target_compile_features(mssv_${reference_target}_tests PRIVATE cxx_std_20)
        if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
            target_compile_options(mssv_${reference_target}_tests PRIVATE -UNDEBUG)
        endif()
        list(APPEND MSSV_TEST_TARGETS mssv_${reference_target}_tests)
        add_test(NAME mssv_${reference_target}_tests COMMAND mssv_${reference_target}_tests)
    endforeach()
    add_executable(mssv_native_token_snapshot_tests tests/native_token_snapshot_tests.cpp)
    target_include_directories(mssv_native_token_snapshot_tests PRIVATE include)
    target_link_libraries(mssv_native_token_snapshot_tests PRIVATE mssv_ts_crypto Threads::Threads)
    target_compile_features(mssv_native_token_snapshot_tests PRIVATE cxx_std_20)
    if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
        target_compile_options(mssv_native_token_snapshot_tests PRIVATE -UNDEBUG)
    endif()
    list(APPEND MSSV_TEST_TARGETS mssv_native_token_snapshot_tests)
    add_test(NAME mssv_native_token_snapshot_tests COMMAND mssv_native_token_snapshot_tests)
    add_executable(mssv_native_token_store_tests tests/native_token_store_tests.cpp)
    target_include_directories(mssv_native_token_store_tests PRIVATE include)
    target_link_libraries(mssv_native_token_store_tests PRIVATE mssv_ts_crypto Threads::Threads)
    target_compile_features(mssv_native_token_store_tests PRIVATE cxx_std_20)
    if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
        target_compile_options(mssv_native_token_store_tests PRIVATE -UNDEBUG)
    endif()
    list(APPEND MSSV_TEST_TARGETS mssv_native_token_store_tests)
    add_test(NAME mssv_native_token_store_tests COMMAND mssv_native_token_store_tests)
endif()

foreach(test_target IN LISTS MSSV_TEST_TARGETS)
    if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
        target_compile_options(${test_target} PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()

    if(MSSV_ENABLE_SANITIZERS AND CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
        target_compile_options(${test_target} PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
        target_link_options(${test_target} PRIVATE -fsanitize=address,undefined)
    endif()
endforeach()

add_test(NAME mssv_ts_receive_window_tests COMMAND mssv_ts_receive_window_tests)
add_test(NAME mssv_ts_retransmit_tests COMMAND mssv_ts_retransmit_tests)
add_test(NAME mssv_ts_command_assembly_tests COMMAND mssv_ts_command_assembly_tests)
add_test(NAME mssv_ts_quicklz_tests COMMAND mssv_ts_quicklz_tests)
add_test(NAME mssv_ts_rtt_tests COMMAND mssv_ts_rtt_tests)
add_test(NAME mssv_ts_packet_tests COMMAND mssv_ts_packet_tests)
add_test(NAME mssv_audio_packet_scheduler_tests COMMAND mssv_audio_packet_scheduler_tests)
add_test(NAME mssv_process_supervision_tests COMMAND mssv_process_supervision_tests)
add_test(NAME mssv_process_supervision_conformance_tests COMMAND mssv_process_supervision_conformance_tests)
add_test(NAME mssv_process_supervisor_failure_injection_tests COMMAND mssv_process_supervisor_failure_injection_tests)
add_test(NAME mssv_process_supervision_metrics_tests COMMAND mssv_process_supervision_metrics_tests)

if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    add_test(NAME mssv_ts_udp_socket_tests COMMAND mssv_ts_udp_socket_tests)
    add_test(NAME mssv_process_session_tests COMMAND mssv_process_session_tests)
    add_test(NAME mssv_native_ytdl_backend_tests COMMAND mssv_native_ytdl_backend_tests)
    set_tests_properties(mssv_native_ytdl_backend_tests PROPERTIES TIMEOUT 20)
    add_test(NAME mssv_pcm_processing_tests COMMAND mssv_pcm_processing_tests)
    add_test(NAME mssv_pcm_merge_abi_tests COMMAND mssv_pcm_merge_abi_tests)
    add_test(NAME mssv_pcm_frame_tests COMMAND mssv_pcm_frame_tests)
    if(MSSV_ENABLE_NATIVE_OPUS)
        add_test(NAME mssv_opus_stream_tests COMMAND mssv_opus_stream_tests)
        add_test(NAME mssv_ts_voice_mix_policy_tests COMMAND mssv_ts_voice_mix_policy_tests)
        set_tests_properties(mssv_ts_voice_mix_policy_tests PROPERTIES TIMEOUT 20)
        add_test(NAME mssv_ts_voice_mix_abi_tests COMMAND mssv_ts_voice_mix_abi_tests)
        set_tests_properties(mssv_ts_voice_mix_abi_tests PROPERTIES TIMEOUT 20)
        add_test(NAME mssv_native_audio_pipeline_tests COMMAND mssv_native_audio_pipeline_tests)
        add_test(NAME mssv_native_playback_session_tests COMMAND mssv_native_playback_session_tests)
        if(MSSV_FFMPEG_EXECUTABLE)
            add_test(NAME mssv_native_icy_decoder_input_tests COMMAND mssv_native_icy_decoder_input_tests ${MSSV_FFMPEG_EXECUTABLE})
            set_tests_properties(mssv_native_icy_decoder_input_tests PROPERTIES TIMEOUT 15)
        endif()
        add_test(NAME mssv_playback_reactor_tests COMMAND mssv_playback_reactor_tests)
        add_test(NAME mssv_playback_poll_driver_tests COMMAND mssv_playback_poll_driver_tests)
        if(MSSV_FFMPEG_EXECUTABLE)
            add_test(NAME mssv_ffmpeg_audio_pipeline_tests COMMAND mssv_ffmpeg_audio_pipeline_tests ${MSSV_FFMPEG_EXECUTABLE})
        endif()
    endif()
    add_test(
        NAME mssv_linux_process_backend_integration_tests
        COMMAND mssv_linux_process_backend_integration_tests $<TARGET_FILE:mssv_process_tree_fixture>
    )

    if(MSSV_FFMPEG_EXECUTABLE)
        add_test(
            NAME mssv_ffmpeg_process_integration_tests
            COMMAND mssv_ffmpeg_process_integration_tests ${MSSV_FFMPEG_EXECUTABLE}
        )
    endif()
endif()
