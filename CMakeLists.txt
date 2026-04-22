cmake_minimum_required(VERSION 3.16)
project(simple-voice-typer VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(WHISPER_HIP "Enable HIP/ROCm support for AMD GPU" ON)
option(USE_PULSEAUDIO "Use PulseAudio for audio capture" ON)
option(USE_ALSA "Use ALSA for audio capture" ON)
option(USE_NOTIFICATIONS "Enable desktop notifications" ON)

include(FetchContent)
find_package(PkgConfig REQUIRED)

pkg_check_modules(X11 REQUIRED x11 xtst)

if(USE_PULSEAUDIO)
    pkg_check_modules(PULSE libpulse)
endif()

if(USE_ALSA)
    pkg_check_modules(ALSA alsa)
endif()

if(USE_NOTIFICATIONS)
    pkg_check_modules(NOTIFY libnotify)
endif()

if(NOT PULSE_FOUND AND NOT ALSA_FOUND)
    message(FATAL_ERROR "Either PulseAudio or ALSA is required")
endif()

FetchContent_Declare(
    whisper
    GIT_REPOSITORY https://github.com/ggerganov/whisper.cpp.git
    GIT_TAG v1.7.4
)

FetchContent_MakeAvailable(whisper)

add_executable(simple-voice-typer src/main.cpp)

target_include_directories(simple-voice-typer PRIVATE
    ${X11_INCLUDE_DIRS}
)

if(PULSE_FOUND)
    target_include_directories(simple-voice-typer PRIVATE ${PULSE_INCLUDE_DIRS})
    target_link_directories(simple-voice-typer PRIVATE ${PULSE_LIBRARY_DIRS})
    target_compile_definitions(simple-voice-typer PRIVATE USE_PULSEAUDIO)
endif()

if(ALSA_FOUND)
    target_include_directories(simple-voice-typer PRIVATE ${ALSA_INCLUDE_DIRS})
    target_link_directories(simple-voice-typer PRIVATE ${ALSA_LIBRARY_DIRS})
    target_compile_definitions(simple-voice-typer PRIVATE USE_ALSA)
endif()

if(NOTIFY_FOUND)
    target_include_directories(simple-voice-typer PRIVATE ${NOTIFY_INCLUDE_DIRS})
    target_link_directories(simple-voice-typer PRIVATE ${NOTIFY_LIBRARY_DIRS})
    target_compile_definitions(simple-voice-typer PRIVATE USE_NOTIFICATIONS)
endif()

target_link_libraries(simple-voice-typer PRIVATE
    whisper
    ${X11_LIBRARIES}
)

if(PULSE_FOUND)
    target_link_libraries(simple-voice-typer PRIVATE ${PULSE_LIBRARIES})
endif()

if(ALSA_FOUND)
    target_link_libraries(simple-voice-typer PRIVATE ${ALSA_LIBRARIES})
endif()

if(NOTIFY_FOUND)
    target_link_libraries(simple-voice-typer PRIVATE ${NOTIFY_LIBRARIES})
endif()

if(WHISPER_HIP)
    find_package(HIP REQUIRED)
    target_compile_definitions(simple-voice-typer PRIVATE WHISPER_USE_HIP)
    target_link_libraries(simple-voice-typer PRIVATE HIP::hiprt)
endif()

install(TARGETS simple-voice-typer RUNTIME DESTINATION bin)
