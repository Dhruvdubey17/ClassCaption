cmake_minimum_required(VERSION 3.28)
project(ClassCaption LANGUAGES C CXX)
if(APPLE)
    # GLFW's macOS window code is Objective-C.
    enable_language(OBJC)
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# The Neural Engine and the window are Mac only, so both default to off on Linux.
option(CLASSCAPTION_COREML "Run the Whisper encoder on the Neural Engine" ${APPLE})
option(CLASSCAPTION_WINDOW "Build the floating caption window" ${APPLE})
option(CLASSCAPTION_TSAN "Build ClassCaption code with ThreadSanitizer" OFF)

set(WHISPER_COREML ${CLASSCAPTION_COREML} CACHE BOOL "" FORCE)
# Lets the same binary run when the Core ML encoder is missing, which is how cpu and metal modes work.
set(WHISPER_COREML_ALLOW_FALLBACK ON CACHE BOOL "" FORCE)
set(WHISPER_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(WHISPER_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(WHISPER_BUILD_SERVER OFF CACHE BOOL "" FORCE)
add_subdirectory(third_party/whisper.cpp EXCLUDE_FROM_ALL SYSTEM)

set(CLASSCAPTION_WARNINGS -Wall -Wextra -Wpedantic -Wshadow -Wconversion -Werror)
# Only our own code is instrumented. whisper.cpp's thread pool trips ThreadSanitizer on its own
# lock-free sync and makes every test many times slower.
if(CLASSCAPTION_TSAN)
    add_compile_options(-fsanitize=thread)
    add_link_options(-fsanitize=thread)
endif()

include(FetchContent)
# JSON for the control socket. An installed nlohmann_json (Buildroot ships one) wins over the
# download.
FetchContent_Declare(json
    URL https://github.com/nlohmann/json/releases/download/v3.12.0/json.tar.xz
    URL_HASH SHA256=42f6e95cad6ec532fd372391373363b62a14af6d771056dbfc86160e6dfff7aa
    SYSTEM FIND_PACKAGE_ARGS 3.11 NAMES nlohmann_json)
FetchContent_MakeAvailable(json)

add_library(miniaudio STATIC third_party/miniaudio/miniaudio.c)
target_include_directories(miniaudio SYSTEM PUBLIC third_party/miniaudio)
target_compile_definitions(miniaudio PUBLIC MA_NO_DECODING MA_NO_ENCODING MA_NO_GENERATION)
if(APPLE)
    target_link_libraries(miniaudio PRIVATE "-framework CoreFoundation" "-framework CoreAudio"
                                            "-framework AudioToolbox")
else()
    # miniaudio opens ALSA or PulseAudio with dlopen at runtime, so they are not linked here.
    target_link_libraries(miniaudio PRIVATE ${CMAKE_DL_LIBS} pthread m)
endif()

add_library(classcaption_core
    src/biquad.cpp
    src/caption_log.cpp
    src/config.cpp
    src/control_server.cpp
    src/event_log_sink.cpp
    src/file_source.cpp
    src/finalize.cpp
    src/mic_source.cpp
    src/pi_controller.cpp
    src/pipeline.cpp
    src/ppm.cpp
    src/ring_buffer.cpp
    src/rpc.cpp
    src/session.cpp
    src/session_files.cpp
    src/speech_gate.cpp
    src/stabilizer.cpp
    src/vtt_sink.cpp
    src/vtt_writer.cpp
    src/wav.cpp
    src/whisper_transcriber.cpp
    src/whisper_vad.cpp
)
target_link_libraries(classcaption_core PUBLIC nlohmann_json::nlohmann_json
                                         PRIVATE miniaudio whisper)
if(CLASSCAPTION_COREML)
    target_compile_definitions(classcaption_core PRIVATE CLASSCAPTION_COREML)
endif()
target_include_directories(classcaption_core PUBLIC include)
target_compile_options(classcaption_core PRIVATE ${CLASSCAPTION_WARNINGS})

add_executable(classcaption src/main.cpp)
target_include_directories(classcaption PRIVATE src)
target_link_libraries(classcaption PRIVATE classcaption_core)
target_compile_options(classcaption PRIVATE ${CLASSCAPTION_WARNINGS})
install(TARGETS classcaption RUNTIME DESTINATION bin)

if(CLASSCAPTION_WINDOW)
    set(GLFW_BUILD_DOCS OFF CACHE BOOL "" FORCE)
    set(GLFW_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
    set(GLFW_BUILD_TESTS OFF CACHE BOOL "" FORCE)
    set(GLFW_INSTALL OFF CACHE BOOL "" FORCE)
    FetchContent_Declare(glfw GIT_REPOSITORY https://github.com/glfw/glfw.git GIT_TAG 3.5.1
                         GIT_SHALLOW TRUE SYSTEM)
    FetchContent_Declare(imgui GIT_REPOSITORY https://github.com/ocornut/imgui.git GIT_TAG v1.93.0
                         GIT_SHALLOW TRUE SYSTEM)
    FetchContent_MakeAvailable(glfw imgui)

    add_library(imgui STATIC
        ${imgui_SOURCE_DIR}/imgui.cpp
        ${imgui_SOURCE_DIR}/imgui_draw.cpp
        ${imgui_SOURCE_DIR}/imgui_tables.cpp
        ${imgui_SOURCE_DIR}/imgui_widgets.cpp
        ${imgui_SOURCE_DIR}/backends/imgui_impl_glfw.cpp
        ${imgui_SOURCE_DIR}/backends/imgui_impl_opengl3.cpp
    )
    target_include_directories(imgui SYSTEM PUBLIC ${imgui_SOURCE_DIR} ${imgui_SOURCE_DIR}/backends)
    target_link_libraries(imgui PUBLIC glfw "-framework OpenGL")
    # Apple deprecated OpenGL but still ships it; it keeps the window code portable to Windows.
    target_compile_definitions(imgui PUBLIC GL_SILENCE_DEPRECATION)

    target_sources(classcaption PRIVATE src/window/caption_window.cpp)
    target_link_libraries(classcaption PRIVATE imgui)
    target_compile_definitions(classcaption PRIVATE CLASSCAPTION_WINDOW)
endif()

enable_testing()
add_executable(classcaption_tests
    tests/main.cpp
    tests/biquad_test.cpp
    tests/caption_log_test.cpp
    tests/config_test.cpp
    tests/control_server_test.cpp
    tests/event_log_sink_test.cpp
    tests/file_source_test.cpp
    tests/finalize_test.cpp
    tests/mic_source_test.cpp
    tests/pi_controller_test.cpp
    tests/pipeline_test.cpp
    tests/ppm_test.cpp
    tests/ring_buffer_test.cpp
    tests/rpc_test.cpp
    tests/session_files_test.cpp
    tests/speech_gate_test.cpp
    tests/stabilizer_test.cpp
    tests/transcriber_test.cpp
    tests/vad_test.cpp
    tests/vtt_sink_test.cpp
    tests/vtt_writer_test.cpp
    tests/wav_test.cpp
)
target_link_libraries(classcaption_tests PRIVATE classcaption_core)
target_include_directories(classcaption_tests SYSTEM PRIVATE third_party/doctest)
target_compile_options(classcaption_tests PRIVATE ${CLASSCAPTION_WARNINGS})
target_compile_definitions(classcaption_tests PRIVATE CLASSCAPTION_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
add_test(NAME classcaption_tests COMMAND classcaption_tests)
set_tests_properties(classcaption_tests PROPERTIES TIMEOUT 300)
if(CLASSCAPTION_TSAN)
    # Instrumented runs are several times slower, and hosted Linux runners have 4 cores.
    set_tests_properties(classcaption_tests PROPERTIES TIMEOUT 900
        ENVIRONMENT "TSAN_OPTIONS=suppressions=${CMAKE_SOURCE_DIR}/tests/tsan.supp")
endif()
