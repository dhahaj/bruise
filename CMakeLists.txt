cmake_minimum_required(VERSION 3.22)

project(Bruise VERSION 1.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Static MSVC runtime so the .vst3 does not need the VC++ redistributable.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

option(BRUISE_BUILD_TESTS "Build the offline test runner and the VST3 host check" ON)
option(BRUISE_STANDALONE "Also build a standalone app (handy for plugging a guitar straight in)" ON)
option(BRUISE_VST3_MANIFEST "Generate the VST3 moduleinfo.json (needs to run the plug-in at build time)" ON)
option(BRUISE_COPY_AFTER_BUILD "Copy the built plug-ins into the system plug-in folders (may need admin rights)" OFF)
set(BRUISE_JUCE_DIR "" CACHE PATH "Optional path to a local JUCE checkout (otherwise JUCE is downloaded)")

if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    set(bruise_lv2_default ON)
else()
    set(bruise_lv2_default OFF)
endif()
option(BRUISE_LV2 "Also build the LV2 plug-in (PiPedal, Carla, Ardour and other Linux hosts)" ${bruise_lv2_default})
option(BRUISE_LV2_ONLY "Build only the LV2 plug-in and its check, which need no GUI libraries (Raspberry Pi, cross builds)" OFF)

if(BRUISE_LV2_ONLY)
    # Configure just the JUCE modules: no juceaide, no VST3 or GUI dependencies.
    set(JUCE_MODULES_ONLY ON)
endif()

# The circuit solver is also built for AVX2 with fused multiply-add and picked at run time when
# the processor has them (about a third quicker). x86-64 only, and not in macOS universal builds,
# where one compile serves both architectures.
set(BRUISE_AVX2_DEFAULT OFF)
if(NOT APPLE AND CMAKE_SIZEOF_VOID_P EQUAL 8)
    if(MSVC)
        if(CMAKE_CXX_COMPILER_ARCHITECTURE_ID STREQUAL "x64")
            set(BRUISE_AVX2_DEFAULT ON)
        endif()
    elseif(CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|AMD64|amd64)$")
        set(BRUISE_AVX2_DEFAULT ON)
    endif()
endif()
option(BRUISE_AVX2_KERNEL "Also build the AVX2/FMA circuit kernel, chosen at run time" ${BRUISE_AVX2_DEFAULT})

# ------------------------------------------------------------------------------
# JUCE
if(BRUISE_JUCE_DIR)
    add_subdirectory(${BRUISE_JUCE_DIR} ${CMAKE_BINARY_DIR}/JUCE EXCLUDE_FROM_ALL)
else()
    # Downloads the JUCE 9.0.6 release archive once (no Git needed) into the build folder.
    if(POLICY CMP0135)
        cmake_policy(SET CMP0135 NEW)
    endif()
    include(FetchContent)
    FetchContent_Declare(JUCE
        URL https://github.com/juce-framework/JUCE/archive/refs/tags/9.0.6.zip)
    FetchContent_MakeAvailable(JUCE)
endif()

set(BRUISE_DEFINES
    BRUISE_VERSION="${PROJECT_VERSION}"
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0
    JUCE_DISPLAY_SPLASH_SCREEN=0
    JUCE_REPORT_APP_USAGE=0)

# The audio engine and the circuit solver, shared by every format.
set(BRUISE_DSP_SOURCES Source/dsp/Engine.cpp)
if(BRUISE_AVX2_KERNEL)
    list(APPEND BRUISE_DSP_SOURCES Source/dsp/KernelAvx2.cpp)
    list(APPEND BRUISE_DEFINES BRU_HAS_AVX2_KERNEL=1)
    if(MSVC)
        set_source_files_properties(Source/dsp/KernelAvx2.cpp PROPERTIES COMPILE_OPTIONS "/arch:AVX2;/fp:contract")
    else()
        set_source_files_properties(Source/dsp/KernelAvx2.cpp PROPERTIES COMPILE_OPTIONS "-mavx2;-mfma;-ffp-contract=fast")
    endif()
endif()

enable_testing()

# ------------------------------------------------------------------------------
# LV2 plug-in: the same circuit model behind a plain LV2 wrapper with no GUI of its own (hosts such
# as PiPedal draw the controls). The bundle is built in <build>/lv2/bruise.lv2.
if(BRUISE_LV2 OR BRUISE_LV2_ONLY)
    set(BRUISE_LV2_BUNDLE "${CMAKE_BINARY_DIR}/lv2/bruise.lv2")

    add_library(Bruise_LV2 MODULE Source/lv2plugin/BruiseLV2.cpp ${BRUISE_DSP_SOURCES})
    target_include_directories(Bruise_LV2 PRIVATE Source third_party/lv2/include)
    target_compile_definitions(Bruise_LV2 PRIVATE ${BRUISE_DEFINES} JUCE_STANDALONE_APPLICATION=0)
    target_link_libraries(Bruise_LV2
        PRIVATE
            juce::juce_dsp
            juce::juce_recommended_config_flags
            juce::juce_recommended_lto_flags
            juce::juce_recommended_warning_flags)
    set_target_properties(Bruise_LV2 PROPERTIES
        PREFIX ""
        OUTPUT_NAME bruise
        LIBRARY_OUTPUT_DIRECTORY "$<1:${BRUISE_LV2_BUNDLE}>"
        C_VISIBILITY_PRESET hidden
        CXX_VISIBILITY_PRESET hidden
        VISIBILITY_INLINES_HIDDEN ON)

    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        # Self-contained: the C++ runtime is linked in, every symbol is resolved now, and only
        # lv2_descriptor is exported, so it cannot clash with the host or with other plug-ins.
        target_link_options(Bruise_LV2 PRIVATE
            -static-libstdc++
            -static-libgcc
            -Wl,--as-needed
            -Wl,--no-undefined
            -Wl,-z,relro,-z,now
            "-Wl,--version-script=${CMAKE_CURRENT_SOURCE_DIR}/lv2/bruise.map")
        set_property(TARGET Bruise_LV2 APPEND PROPERTY LINK_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/lv2/bruise.map")
    endif()

    configure_file(lv2/manifest.ttl.in "${BRUISE_LV2_BUNDLE}/manifest.ttl" @ONLY)
    configure_file(lv2/bruise.ttl.in "${BRUISE_LV2_BUNDLE}/bruise.ttl" @ONLY)
    configure_file(lv2/presets.ttl "${BRUISE_LV2_BUNDLE}/presets.ttl" COPYONLY)

    # 'cmake --install build --prefix /usr' puts the bundle in /usr/lib/lv2, where PiPedal finds it.
    set(BRUISE_LV2_INSTALL_DIR "lib/lv2" CACHE STRING "Where 'cmake --install' puts bruise.lv2, relative to the prefix")
    install(TARGETS Bruise_LV2 LIBRARY DESTINATION "${BRUISE_LV2_INSTALL_DIR}/bruise.lv2" COMPONENT lv2)
    install(FILES
            "${BRUISE_LV2_BUNDLE}/manifest.ttl"
            "${BRUISE_LV2_BUNDLE}/bruise.ttl"
            "${BRUISE_LV2_BUNDLE}/presets.ttl"
        DESTINATION "${BRUISE_LV2_INSTALL_DIR}/bruise.lv2" COMPONENT lv2)

    if(BRUISE_BUILD_TESTS)
        # Loads the bundle like an LV2 host and checks it. No JUCE, so it also runs on a Pi
        # (or under qemu when cross-compiling: 'ctest' uses CMAKE_CROSSCOMPILING_EMULATOR).
        add_executable(BruiseLV2Check tests/LV2Check.cpp)
        target_include_directories(BruiseLV2Check PRIVATE Source tests third_party/lv2/include)
        target_link_libraries(BruiseLV2Check
            PRIVATE
                ${CMAKE_DL_LIBS}
                juce::juce_recommended_config_flags
                juce::juce_recommended_warning_flags)
        if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
            target_link_options(BruiseLV2Check PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        add_dependencies(BruiseLV2Check Bruise_LV2)
        add_test(NAME lv2-check COMMAND BruiseLV2Check "${BRUISE_LV2_BUNDLE}")
    endif()
endif()

if(BRUISE_LV2_ONLY)
    return()
endif()

# ------------------------------------------------------------------------------
# Plug-in
set(BRUISE_FORMATS VST3)
if(APPLE)
    list(APPEND BRUISE_FORMATS AU)
endif()
if(BRUISE_STANDALONE)
    list(APPEND BRUISE_FORMATS Standalone)
endif()

juce_add_plugin(Bruise
    COMPANY_NAME                "Stray Voltage"
    BUNDLE_ID                   com.strayvoltage.bruise
    PLUGIN_MANUFACTURER_CODE    StVo
    PLUGIN_CODE                 Brus
    FORMATS                     ${BRUISE_FORMATS}
    PRODUCT_NAME                "Bruise"
    DESCRIPTION                 "Blues overdrive pedal"
    IS_SYNTH                    FALSE
    NEEDS_MIDI_INPUT            FALSE
    NEEDS_MIDI_OUTPUT           FALSE
    IS_MIDI_EFFECT              FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS FALSE
    COPY_PLUGIN_AFTER_BUILD     ${BRUISE_COPY_AFTER_BUILD}
    VST3_CATEGORIES             Fx Distortion
    VST3_AUTO_MANIFEST          ${BRUISE_VST3_MANIFEST}
    AU_MAIN_TYPE                kAudioUnitType_Effect)

set(BRUISE_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp
    Source/Parameters.cpp
    Source/Presets.cpp
    Source/gui/Lettering.cpp
    Source/gui/LookAndFeel.cpp
    Source/gui/PedalArt.cpp
    Source/gui/Widgets.cpp
    ${BRUISE_DSP_SOURCES})

target_sources(Bruise PRIVATE ${BRUISE_SOURCES})
target_include_directories(Bruise PRIVATE Source)
target_compile_definitions(Bruise PUBLIC ${BRUISE_DEFINES})

target_link_libraries(Bruise
    PRIVATE
        juce::juce_audio_utils
        juce::juce_dsp
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags
        juce::juce_recommended_warning_flags)

# ------------------------------------------------------------------------------
# Offline tests: renders test signals through the real processor and editor, and checks the
# circuit against the independent reference analysis (tests/reference).
if(BRUISE_BUILD_TESTS AND NOT CMAKE_CROSSCOMPILING)
    juce_add_console_app(BruiseTests PRODUCT_NAME "BruiseTests")
    target_sources(BruiseTests PRIVATE tests/TestMain.cpp ${BRUISE_SOURCES})
    target_include_directories(BruiseTests PRIVATE Source tests)
    target_compile_definitions(BruiseTests PRIVATE ${BRUISE_DEFINES} BRUISE_TESTS=1 JUCE_MODAL_LOOPS_PERMITTED=1
        BRUISE_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
    target_link_libraries(BruiseTests
        PRIVATE
            juce::juce_audio_utils
            juce::juce_dsp
        PUBLIC
            juce::juce_recommended_config_flags
            juce::juce_recommended_warning_flags)

    # Loads the built .vst3 through JUCE's VST3 hosting code, like a DAW would.
    juce_add_console_app(BruiseHostCheck PRODUCT_NAME "BruiseHostCheck")
    target_sources(BruiseHostCheck PRIVATE tests/HostCheck.cpp)
    target_compile_definitions(BruiseHostCheck PRIVATE
        JUCE_PLUGINHOST_VST3=1 JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_MODAL_LOOPS_PERMITTED=1)
    target_link_libraries(BruiseHostCheck
        PRIVATE
            juce::juce_audio_utils
        PUBLIC
            juce::juce_recommended_config_flags
            juce::juce_recommended_warning_flags)
    add_dependencies(BruiseHostCheck Bruise_VST3)
endif()
