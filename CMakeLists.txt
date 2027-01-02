cmake_minimum_required(VERSION 3.20)
project(ai-desktop CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(MSVC)
    add_compile_options(/W4)
else()
    add_compile_options(-Wall -Wextra)
endif()

# Header-only third-party deps, vendored into third_party/ (gitignored; scripts/setup.ps1 / setup.sh fetch them).
add_library(third_party_headers INTERFACE)
target_include_directories(third_party_headers INTERFACE third_party)

# Logic that needs no HTTP stack (settings store, secret store, model registry),
# kept in its own library so the unit tests can link it without OpenSSL or
# cpp-httplib.
add_library(ai_desktop_core STATIC
    src/agent.cpp
    src/catalog_parse.cpp
    src/cli.cpp
    src/ci_status.cpp
    src/local_time.cpp
    src/machines.cpp
    src/config.cpp
    src/control_secret.cpp
    src/fallback.cpp
    src/family.cpp
    src/jobs.cpp
    src/model_choice.cpp
    src/model_rule.cpp
    src/models.cpp
    src/parent.cpp
    src/paths.cpp
    src/process.cpp
    src/profile.cpp
    src/tray_text.cpp
    src/providers.cpp
    src/replace_file.cpp
    src/schedule.cpp
    src/review.cpp
    src/draft.cpp
    src/questions.cpp
    src/path_xp.cpp
    src/image.cpp
    src/summary.cpp
    src/secrets.cpp
    src/session.cpp
    src/usage.cpp
    src/git_run.cpp
    src/worktree.cpp
)
target_include_directories(ai_desktop_core PUBLIC src)
target_link_libraries(ai_desktop_core PUBLIC third_party_headers)
if(WIN32)
    # Credential Manager (secrets.cpp), the rights of control.secret (advapi32) and its random bytes (bcrypt)
    target_link_libraries(ai_desktop_core PUBLIC advapi32 bcrypt)
else()
    # process.cpp: the threads that feed and read a child
    find_package(Threads REQUIRED)
    target_link_libraries(ai_desktop_core PUBLIC Threads::Threads)
endif()

# The server and the commands of the terminal, everything but main(): one library for both programs, ai-desktop
# (the terminal's, a console program) and, on Windows, ai-desktop-tray (the same server in the GUI subsystem: no
# console window, a tray icon; src/tray.hpp).
add_library(ai_desktop_server STATIC
    src/api.cpp
    src/catalog.cpp
    src/cli_run.cpp
    src/foreground.cpp
    src/hub.cpp        # hashes with OpenSSL, so not in the core
    src/hub_api.cpp
    src/hub_archive.cpp
    src/hub_door.cpp
    src/hub_limits.cpp
    src/hub_local.cpp
    src/mobile_auth.cpp  # ES256 device login, in the server lib because it uses OpenSSL
    src/jobs_api.cpp
    src/mcp.cpp
    src/ollama_client.cpp
    src/openai_client.cpp
    src/anthropic_client.cpp
    src/gemini_client.cpp
    src/resolve.cpp
    src/schedule_api.cpp
)
target_include_directories(ai_desktop_server PUBLIC src)
target_link_libraries(ai_desktop_server PUBLIC ai_desktop_core third_party_headers)

add_executable(ai-desktop src/main.cpp)
# The version the server reports in hub.json: the release and the rolling build pass the number of the
# installer (scripts/setup.ps1 -Version), a build by hand says 0.0.0.
set(AI_DESKTOP_VERSION "0.0.0" CACHE STRING "The version of ai-desktop (X.Y.Z)")
target_compile_definitions(ai-desktop PRIVATE AI_DESKTOP_VERSION="${AI_DESKTOP_VERSION}")
target_link_libraries(ai-desktop PRIVATE ai_desktop_server)

# The cloud ModelRouter backends (openai/anthropic/gemini) talk to real
# HTTPS endpoints, unlike ollama_client's localhost-only HTTP -- cpp-httplib
# needs CPPHTTPLIB_OPENSSL_SUPPORT plus OpenSSL to dispatch an "https://"
# httplib::Client to its SSL-capable code path. Required, not optional: the
# router falls back to Ollama when a cloud model prefix's key is missing,
# but the binary must still link successfully regardless of which keys are
# set at runtime.
find_package(OpenSSL REQUIRED)
target_compile_definitions(ai_desktop_server PUBLIC CPPHTTPLIB_OPENSSL_SUPPORT)
target_link_libraries(ai_desktop_server PUBLIC OpenSSL::SSL OpenSSL::Crypto)

if(WIN32)
    target_link_libraries(ai_desktop_server PUBLIC ws2_32 crypt32 shell32 ole32) # shell32/ole32: foreground.cpp
else()
    find_package(Threads REQUIRED)
    target_link_libraries(ai_desktop_server PUBLIC Threads::Threads)
endif()

# ai-desktop-tray (Windows): main.cpp again with AI_DESKTOP_TRAY, in the GUI subsystem (-mwindows; MinGW keeps main()
# as the entry point), with the icon of the app as resource 1 (the tray, Explorer, the Start menu link).
if(WIN32)
    enable_language(RC)
    set(AI_DESKTOP_ICON "${CMAKE_CURRENT_SOURCE_DIR}/assets/ai-desktop.ico")
    configure_file(src/ai-desktop-tray.rc.in ${CMAKE_CURRENT_BINARY_DIR}/ai-desktop-tray.rc @ONLY)
    add_executable(ai-desktop-tray WIN32 src/main.cpp src/tray.cpp ${CMAKE_CURRENT_BINARY_DIR}/ai-desktop-tray.rc)
    target_compile_definitions(ai-desktop-tray PRIVATE AI_DESKTOP_TRAY AI_DESKTOP_VERSION="${AI_DESKTOP_VERSION}")
    target_link_libraries(ai-desktop-tray PRIVATE ai_desktop_server user32)
    if(MSVC)
        target_link_options(ai-desktop-tray PRIVATE /ENTRY:mainCRTStartup)
    endif()
endif()

# Unit tests (plain asserts, no framework): `ctest --test-dir build`. The HTTP
# API is covered separately by the Node tests under tests/.
option(AI_DESKTOP_BUILD_TESTS "Build the unit tests" ON)
if(AI_DESKTOP_BUILD_TESTS)
    enable_testing()
    add_executable(ai_desktop_tests
        tests/unit/test_main.cpp
        tests/unit/test_agent.cpp
        tests/unit/test_catalog_parse.cpp
        tests/unit/test_cli.cpp
        tests/unit/test_ci_status.cpp
        tests/unit/test_local_time.cpp
        tests/unit/test_machines.cpp
        tests/unit/test_config.cpp
        tests/unit/test_control_secret.cpp
        tests/unit/test_event_bus.cpp
        tests/unit/test_fallback.cpp
        tests/unit/test_family.cpp
        tests/unit/test_http_pool.cpp
        tests/unit/test_hub.cpp
        tests/unit/test_hub_archive.cpp
        tests/unit/test_hub_door.cpp
        tests/unit/test_hub_limits.cpp
        tests/unit/test_hub_local.cpp
        tests/unit/test_mobile_auth.cpp
        tests/unit/test_jobs.cpp
        tests/unit/test_model_choice.cpp
        tests/unit/test_model_rule.cpp
        tests/unit/test_models.cpp
        tests/unit/test_name_lookup.cpp
        tests/unit/test_parent.cpp
        tests/unit/test_paths.cpp
        tests/unit/test_process.cpp
        tests/unit/test_profile.cpp
        tests/unit/test_replace_file.cpp
        tests/unit/test_resolve.cpp
        tests/unit/test_settings_trouble.cpp
        tests/unit/test_review.cpp
        tests/unit/test_draft.cpp
        tests/unit/test_questions.cpp
        tests/unit/test_path_xp.cpp
        tests/unit/test_image.cpp
        tests/unit/test_image_run.cpp
        tests/unit/test_stop.cpp
        tests/unit/test_summary.cpp
        tests/unit/test_providers.cpp
        tests/unit/test_schedule.cpp
        tests/unit/test_secrets.cpp
        tests/unit/test_session.cpp
        tests/unit/test_tray_text.cpp
        tests/unit/test_usage.cpp
        tests/unit/test_worktree.cpp
    )
    # The server library too: test_resolve.cpp asks the clients of the models.
    target_link_libraries(ai_desktop_tests PRIVATE ai_desktop_server)
    add_test(NAME ai_desktop_unit COMMAND ai_desktop_tests)

    # Stand-ins for Claude Code and the tasks command (tests/doubles/): the API and browser tests run a job of the
    # agent model against them. Built next to ai-desktop; never installed.
    add_executable(fake_claude tests/doubles/fake_claude.cpp)
    target_link_libraries(fake_claude PRIVATE third_party_headers)
    add_executable(fake_tasks tests/doubles/fake_tasks.cpp)
    target_link_libraries(fake_tasks PRIVATE third_party_headers)
    # The unit tests start fake_tasks as a child (tests/unit/test_process.cpp).
    add_dependencies(ai_desktop_tests fake_tasks)
    target_compile_definitions(ai_desktop_tests PRIVATE AI_DESKTOP_FAKE_TASKS="$<TARGET_FILE:fake_tasks>"
        AI_DESKTOP_MODEL_RULE_CASES="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/model_rule_cases.json")
endif()

# The server serves the "dashboard" folder next to its own binary (src/paths.cpp;
# AI_DESKTOP_DASHBOARD_DIR goes first), whatever the working directory. The build
# copies it next to the built binary, so `build/ai-desktop` serves the dashboard of
# the last build (set AI_DESKTOP_DASHBOARD_DIR to the repo's folder to edit it live).
# A target of its own that runs on every build: a POST_BUILD step of ai-desktop ran
# only when the binary was linked again, so a build after a change of the dashboard
# alone left the old one next to the binary.
add_custom_target(ai-desktop-dashboard ALL
    COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_CURRENT_SOURCE_DIR}/dashboard $<TARGET_FILE_DIR:ai-desktop>/dashboard
    COMMENT "Copying the dashboard next to ai-desktop")
add_dependencies(ai-desktop-dashboard ai-desktop)

# Flat install layout: the binary and the dashboard folder side by side.
# scripts/setup.ps1 and scripts/setup.sh install into <prefix>/app and write a
# launcher that keeps <prefix>/app (on Windows with the runtime DLLs) off PATH.
install(TARGETS ai-desktop RUNTIME DESTINATION .)
if(WIN32)
    install(TARGETS ai-desktop-tray RUNTIME DESTINATION .)
endif()
install(DIRECTORY dashboard DESTINATION .)

if(AI_DESKTOP_BUILD_TESTS)
    # The copy next to the binary is the dashboard of the sources (also after a
    # build that changed only the dashboard).
    add_test(NAME dashboard_copy
        COMMAND ${CMAKE_COMMAND} -DSRC=${CMAKE_CURRENT_SOURCE_DIR}/dashboard
                -DDST=$<TARGET_FILE_DIR:ai-desktop>/dashboard
                -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/check-dashboard-copy.cmake)
endif()
