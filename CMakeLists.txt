cmake_minimum_required(VERSION 3.22)

# The version number lives in src/app/Version.h (shown in the app, names the package, tags the release).
file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/src/app/Version.h" neoul_version_line REGEX "^#define NEOUL_VERSION ")
string(REGEX MATCH "[0-9]+\\.[0-9]+\\.[0-9]+" neoul_version "${neoul_version_line}")

project(EG_ENGINE VERSION ${neoul_version} LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Sources are UTF-8; without this MSVC on a Korean (CP949) system misreads JUCE's headers.
if(MSVC)
    add_compile_options(/utf-8)
endif()

# JUCE is pinned to 9.0.4 (external/JUCE, tag 9.0.4). Used under AGPLv3 for private, non-distributed use.
add_subdirectory(external/JUCE)

# NeuralAmpModelerCore (MIT, external/NeuralAmpModelerCore with Eigen (MPL2) and nlohmann/json (MIT)).
# It needs C++20, so it is built as its own library behind the plain wrapper src/nam/NamModel.h;
# the rest of the project stays C++17. An OBJECT library, because NAM registers its model
# architectures from static initialisers that a static library's linker would drop.
set(NAM_DIR ${CMAKE_CURRENT_SOURCE_DIR}/external/NeuralAmpModelerCore)
file(GLOB NAM_SOURCES ${NAM_DIR}/NAM/*.cpp ${NAM_DIR}/NAM/*/*.cpp)
add_library(eg_nam OBJECT ${NAM_SOURCES} ${CMAKE_CURRENT_SOURCE_DIR}/src/nam/NamModel.cpp)
target_compile_features(eg_nam PRIVATE cxx_std_20)
set_target_properties(eg_nam PROPERTIES CXX_STANDARD 20)
target_include_directories(eg_nam
    PRIVATE ${NAM_DIR} ${NAM_DIR}/NAM ${NAM_DIR}/Dependencies/nlohmann
    SYSTEM PRIVATE ${NAM_DIR}/Dependencies/eigen
    PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_compile_definitions(eg_nam PRIVATE NAM_SAMPLE_FLOAT NAM_ENABLE_A2_FAST NOMINMAX WIN32_LEAN_AND_MEAN)
if(MSVC)
    target_compile_options(eg_nam PRIVATE /bigobj /W0 "$<$<CONFIG:Release>:/O2>")
endif()

# Platform-independent engine code. Compiled into every executable target, because JUCE
# modules are INTERFACE libraries and must be compiled exactly once per binary.
set(EG_CORE_SOURCES
    ${CMAKE_CURRENT_SOURCE_DIR}/src/core/AmbientReverb.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/core/AmpSection.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/core/AudioEngine.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/core/BuiltInEffects.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/core/NeoulSpatial.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/core/CabinetIR.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/core/ChainBlock.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/core/HostedPluginSlot.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/core/InputRecorder.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/core/NamSlot.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/core/PedalModels.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/core/PluginLibrary.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/core/PluginStateRestorer.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/core/PracticeTools.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/core/PresetStore.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/core/ReampCapture.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/core/SetlistStore.cpp)

# Session control (plug-in slots, presets, scenes, commands, key bindings): no UI of its own,
# shared by the app and the test tool.
set(EG_RIG_SOURCES
    ${CMAKE_CURRENT_SOURCE_DIR}/src/app/KeyBindings.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/app/MidiMap.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/app/PluginSlotController.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/app/Rig.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/app/TakeLog.cpp)

set(EG_COMMON_DEFINITIONS
    JUCE_USE_CURL=0
    JUCE_PLUGINHOST_VST3=1
    JUCE_PLUGINHOST_AU=0
    JUCE_PLUGINHOST_LADSPA=0
    JUCE_PLUGINHOST_LV2=0)

# The only Windows-specific switch: enable the ASIO backend (headers ship with JUCE).
if(WIN32)
    list(APPEND EG_COMMON_DEFINITIONS JUCE_ASIO=1 JUCE_WASAPI=1 JUCE_DIRECTSOUND=1)
endif()

set(EG_JUCE_MODULES
    juce::juce_audio_utils
    juce::juce_audio_processors
    juce::juce_audio_devices
    juce::juce_dsp
    eg_nam)

#==================================================================================
# Main application
file(GLOB eg_personal_skins RELATIVE "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_CURRENT_SOURCE_DIR}/assets/skins/personal/*.webp")
juce_add_binary_data(EGPedalArt SOURCES
    assets/skins/pedal-faces.png
    assets/engine/engine.html
    assets/branding/neoul-icon.png
    assets/branding/neoul-wordmark.png
    assets/skins/sai.webp
    assets/skins/gyeol.webp
    assets/skins/narae.webp
    # Drawn pedal skins for the one-screen window: -b the chain block, -p the settings panel.
    assets/skins/gate-b.webp assets/skins/gate-p.webp
    assets/skins/compressor-b.webp assets/skins/compressor-p.webp
    assets/skins/str-b.webp assets/skins/str-p.webp
    assets/skins/kst-b.webp assets/skins/kst-p.webp
    assets/skins/dbd-b.webp assets/skins/dbd-p.webp
    assets/skins/cpd-b.webp assets/skins/cpd-p.webp
    assets/skins/klt-b.webp assets/skins/klt-p.webp
    assets/skins/modulation-b.webp assets/skins/modulation-p.webp
    assets/skins/delay-b.webp assets/skins/delay-p.webp
    assets/skins/reverb-b.webp assets/skins/reverb-p.webp
    assets/skins/jry-b.webp assets/skins/jry-p.webp
    assets/skins/kot-b.webp assets/skins/kot-p.webp
    assets/skins/amp-b.webp assets/skins/amp-p.webp
    assets/skins/sai-b.webp assets/skins/sai-p.webp
    assets/skins/gyeol-b.webp assets/skins/gyeol-p.webp
    assets/skins/narae-b.webp assets/skins/narae-p.webp
    # Slots running a NAM capture or any VST3 plug-in.
    assets/skins/nam-b.webp assets/skins/nam-p.webp
    assets/skins/vst-b.webp assets/skins/vst-p.webp
    # On/off toggle and lamp without a plate (lever down and up).
    assets/skins/toggle-bare-off.webp assets/skins/toggle-bare-on.webp
    # Looks the player gives particular plug-ins (named in the settings file's pluginLooks), when present.
    ${eg_personal_skins})

set(EG_TRAINER_DIR "${CMAKE_CURRENT_SOURCE_DIR}/trainer" CACHE PATH "EG Trainer source directory")
set(EG_COMBINED_OUTPUT "" CACHE PATH "Optional output directory for the combined Windows app")
option(EG_WITH_ENGINE_WEB "Build the Windows HTML interface for neoul" ${WIN32})
option(EG_PUBLIC_EDITION "Public release: one-screen window only, no 마디, the usage guide at the first start" OFF)
set(EG_WITH_TRAINER OFF)
if(WIN32 AND EXISTS "${EG_TRAINER_DIR}/package.json")
    set(EG_WITH_TRAINER ON)
    find_program(EG_NPM npm.cmd REQUIRED)
endif()
set(EG_NATIVE_WEBVIEW OFF)
if(WIN32 AND (EG_WITH_ENGINE_WEB OR EG_WITH_TRAINER))
    set(EG_NATIVE_WEBVIEW ON)
    if(NOT JUCE_WEBVIEW2_PACKAGE_LOCATION)
        set(JUCE_WEBVIEW2_PACKAGE_LOCATION "${CMAKE_BINARY_DIR}/trainer-sdk")
        set(wv_version 1.0.3537.50)
        set(wv_package "${JUCE_WEBVIEW2_PACKAGE_LOCATION}/Microsoft.Web.WebView2.${wv_version}")
        if(NOT EXISTS "${wv_package}/build/native/include/WebView2.h")
            file(MAKE_DIRECTORY "${wv_package}")
            set(wv_archive "${JUCE_WEBVIEW2_PACKAGE_LOCATION}/webview2.zip")
            file(DOWNLOAD "https://api.nuget.org/v3-flatcontainer/microsoft.web.webview2/${wv_version}/microsoft.web.webview2.${wv_version}.nupkg"
                 "${wv_archive}" TLS_VERIFY ON STATUS wv_status
                 EXPECTED_HASH SHA256=5ea526bbd728adda0da4d31219267e96460494a427e4894c4e09d9f320f4b9aa)
            list(GET wv_status 0 wv_code)
            if(NOT wv_code EQUAL 0)
                message(FATAL_ERROR "Could not download the WebView2 SDK: ${wv_status}")
            endif()
            file(ARCHIVE_EXTRACT INPUT "${wv_archive}" DESTINATION "${wv_package}")
        endif()
    endif()
endif()

juce_add_gui_app(EGEngine
    PRODUCT_NAME "neoul"
    COMPANY_NAME "EG"
    BUNDLE_ID com.EG.EGEngine
    ICON_BIG assets/branding/neoul-icon.png
    NEEDS_WEB_BROWSER ${EG_NATIVE_WEBVIEW}
    NEEDS_WEBVIEW2 ${EG_NATIVE_WEBVIEW}
    NEEDS_CURL FALSE)

target_sources(EGEngine PRIVATE
    ${EG_CORE_SOURCES}
    ${EG_RIG_SOURCES}
    src/app/Main.cpp
    src/app/MainComponent.cpp
    src/app/BlockComponents.cpp
    src/app/PedalPicker.cpp
    src/app/EngineLook.cpp
    src/app/PedalSkins.cpp
    src/app/ShortcutsComponent.cpp
    src/app/PracticeComponents.cpp
    src/app/SetlistEditor.cpp
    src/app/SetlistPresetView.cpp
    src/app/ScreenHeader.cpp
    src/app/StageView.cpp
    src/app/CaptureComponent.cpp)

add_custom_target(EGDriveCaptureTrainer
    COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:EGEngine>/conditional_drive"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/tools/conditional_drive/train.py"
        "${CMAKE_CURRENT_SOURCE_DIR}/tools/conditional_drive/run_session.py"
        "$<TARGET_FILE_DIR:EGEngine>/conditional_drive"
    VERBATIM)
add_dependencies(EGEngine EGDriveCaptureTrainer)

if(EG_NATIVE_WEBVIEW)
    target_compile_definitions(EGEngine PRIVATE JUCE_WEB_BROWSER=1 JUCE_USE_WIN_WEBVIEW2_WITH_STATIC_LINKING=1)
endif()
if(WIN32 AND EG_WITH_ENGINE_WEB)
    target_sources(EGEngine PRIVATE src/app/EngineWeb.cpp)
    target_compile_definitions(EGEngine PRIVATE EG_WITH_ENGINE_WEB=1)
endif()
if(EG_PUBLIC_EDITION)
    target_compile_definitions(EGEngine PRIVATE EG_PUBLIC_EDITION=1)
endif()
if(EG_WITH_TRAINER)
    target_sources(EGEngine PRIVATE src/app/TrainerWindow.cpp)
    target_compile_definitions(EGEngine PRIVATE EG_WITH_TRAINER=1)
    set(trainer_bundle "${CMAKE_BINARY_DIR}/trainer-web")
    file(GLOB_RECURSE trainer_sources CONFIGURE_DEPENDS "${EG_TRAINER_DIR}/src/*" "${EG_TRAINER_DIR}/public/*")
    add_custom_command(OUTPUT "${trainer_bundle}/index.html"
        COMMAND "${EG_NPM}" run build -- --outDir "${trainer_bundle}" --emptyOutDir
        WORKING_DIRECTORY "${EG_TRAINER_DIR}"
        DEPENDS ${trainer_sources} "${EG_TRAINER_DIR}/index.html" "${EG_TRAINER_DIR}/package-lock.json"
        VERBATIM)
    add_custom_target(EGTrainerWeb DEPENDS "${trainer_bundle}/index.html")
    if(EG_COMBINED_OUTPUT)
        set_target_properties(EGEngine PROPERTIES RUNTIME_OUTPUT_DIRECTORY_RELEASE "${EG_COMBINED_OUTPUT}")
    endif()
    add_custom_target(EGTrainerAssets
        COMMAND ${CMAKE_COMMAND} -E copy_directory "${trainer_bundle}" "$<TARGET_FILE_DIR:EGEngine>/Trainer"
        DEPENDS EGTrainerWeb VERBATIM)
    add_dependencies(EGEngine EGTrainerAssets)

    juce_add_gui_app(EGPiano
        PRODUCT_NAME "EG Piano"
        COMPANY_NAME "EG"
        NEEDS_WEB_BROWSER TRUE
        NEEDS_WEBVIEW2 TRUE
        NEEDS_CURL FALSE)
    target_sources(EGPiano PRIVATE src/app/PianoMain.cpp src/app/TrainerWindow.cpp src/app/PianoPluginHost.cpp
        src/app/PluginSlotController.cpp src/core/HostedPluginSlot.cpp src/core/PluginLibrary.cpp src/core/PluginStateRestorer.cpp)
    target_include_directories(EGPiano PRIVATE src)
    target_compile_definitions(EGPiano PRIVATE ${EG_COMMON_DEFINITIONS} EG_PIANO_APP=1
        JUCE_WEB_BROWSER=1 JUCE_USE_WIN_WEBVIEW2_WITH_STATIC_LINKING=1)
    target_link_libraries(EGPiano PRIVATE juce::juce_audio_devices juce::juce_gui_extra juce::juce_audio_processors
        juce::juce_recommended_config_flags juce::juce_recommended_warning_flags)
    add_custom_target(EGPianoAssets
        COMMAND ${CMAKE_COMMAND} -E copy_directory "${trainer_bundle}" "$<TARGET_FILE_DIR:EGPiano>/Trainer"
        DEPENDS EGTrainerWeb VERBATIM)
    add_dependencies(EGPiano EGPianoAssets)
elseif(NOT EG_NATIVE_WEBVIEW)
    # Without 마디 the one-screen window still needs the web view; only a build with neither goes without it.
    target_compile_definitions(EGEngine PRIVATE JUCE_WEB_BROWSER=0)
endif()

# A desktop shortcut to the built program, only when asked for (-DEG_DESKTOP_SHORTCUT=ON): a build should not
# change anyone's desktop by itself.
option(EG_DESKTOP_SHORTCUT "Create or update a desktop shortcut '너울' to the built program" OFF)
if(WIN32 AND CMAKE_HOST_WIN32 AND EG_DESKTOP_SHORTCUT)
    find_program(EG_POWERSHELL NAMES powershell.exe pwsh.exe REQUIRED)
    set(eg_shortcut_command
        "${EG_POWERSHELL}" -NoProfile -NonInteractive -ExecutionPolicy Bypass
        -File "${CMAKE_CURRENT_SOURCE_DIR}/cmake/CreateDesktopShortcut.ps1"
        -TargetPath "$<TARGET_FILE_DIR:EGEngine>/$<TARGET_FILE_NAME:EGEngine>")

    # Restore the shortcut on incremental builds even when the executable is up to date.
    add_custom_target(EGEngineDesktopShortcut
        COMMAND ${eg_shortcut_command} -SkipMissing
        VERBATIM)
    add_dependencies(EGEngine EGEngineDesktopShortcut)

    # On a clean build the shortcut can only be created after linking.
    add_custom_command(TARGET EGEngine POST_BUILD
        COMMAND ${eg_shortcut_command}
        VERBATIM)
endif()

target_include_directories(EGEngine PRIVATE src)

target_compile_definitions(EGEngine PRIVATE
    ${EG_COMMON_DEFINITIONS}
    JUCE_APPLICATION_NAME_STRING="$<TARGET_PROPERTY:EGEngine,JUCE_PRODUCT_NAME>"
    JUCE_APPLICATION_VERSION_STRING="$<TARGET_PROPERTY:EGEngine,JUCE_VERSION>")

target_link_libraries(EGEngine
    PRIVATE
        EGPedalArt
        ${EG_JUCE_MODULES}
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags
        juce::juce_recommended_warning_flags)

#==================================================================================
# Console verification tool: offline engine tests + real plugin load/render/state checks
juce_add_console_app(EGHostCheck
    PRODUCT_NAME "EGHostCheck")

target_sources(EGHostCheck PRIVATE
    ${EG_CORE_SOURCES}
    ${EG_RIG_SOURCES}
    src/app/SetlistPresetView.cpp
    src/app/ScreenHeader.cpp
    tests/HostCheck.cpp)

target_include_directories(EGHostCheck PRIVATE src)
# Needed for MessageManager::runDispatchLoopUntil (plug-in warm-up in a console app)
target_compile_definitions(EGHostCheck PRIVATE ${EG_COMMON_DEFINITIONS} JUCE_WEB_BROWSER=0 JUCE_MODAL_LOOPS_PERMITTED=1
    EG_NAM_EXAMPLES="${NAM_DIR}/example_models")

target_link_libraries(EGHostCheck
    PRIVATE
        ${EG_JUCE_MODULES}
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_warning_flags)

#==================================================================================
# Tiny VST3 used to exercise the hosting path without a commercial plug-in
juce_add_plugin(EGTestPlugin
    PLUGIN_MANUFACTURER_CODE EgEn
    PLUGIN_CODE EgTp
    COMPANY_NAME "EG"
    PRODUCT_NAME "EG Test Plugin"
    FORMATS VST3
    IS_SYNTH FALSE
    NEEDS_MIDI_INPUT FALSE
    COPY_PLUGIN_AFTER_BUILD FALSE)

target_sources(EGTestPlugin PRIVATE tests/TestPlugin.cpp)
target_compile_definitions(EGTestPlugin PUBLIC
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0)
target_link_libraries(EGTestPlugin
    PRIVATE
        juce::juce_audio_utils
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_warning_flags)

juce_add_plugin(EGTestPiano
    PLUGIN_MANUFACTURER_CODE EgEn
    PLUGIN_CODE EgPi
    COMPANY_NAME "EG"
    PRODUCT_NAME "EG Test Piano"
    FORMATS VST3
    IS_SYNTH TRUE
    NEEDS_MIDI_INPUT TRUE
    COPY_PLUGIN_AFTER_BUILD FALSE)

set_target_properties(EGTestPiano EGTestPiano_VST3 PROPERTIES EXCLUDE_FROM_ALL TRUE)
target_sources(EGTestPiano PRIVATE tests/TestPiano.cpp)
target_compile_definitions(EGTestPiano PUBLIC JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_VST3_CAN_REPLACE_VST2=0)
target_link_libraries(EGTestPiano PRIVATE juce::juce_audio_processors)
