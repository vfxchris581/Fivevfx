cmake_minimum_required(VERSION 3.22)
set(CMAKE_OSX_DEPLOYMENT_TARGET "10.13" CACHE STRING "Oldest supported macOS (ignored elsewhere)")
project(FiveClickMix VERSION 0.6.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release)
endif()

# ---------------------------------------------------------------------------------------
# Core: framework-free C++17, shared by the standalone app, the plug-ins and the tests
# ---------------------------------------------------------------------------------------
file(GLOB FCM_CORE_SOURCES CONFIGURE_DEPENDS
    source/dsp/*.cpp source/engine/*.cpp source/analysis/*.cpp source/mixing/*.cpp)
add_library(fcm_core STATIC ${FCM_CORE_SOURCES})
target_include_directories(fcm_core PUBLIC source)
set_target_properties(fcm_core PROPERTIES POSITION_INDEPENDENT_CODE ON)
find_package(Threads REQUIRED)
target_link_libraries(fcm_core PUBLIC Threads::Threads)
if(MSVC)
    target_compile_options(fcm_core PRIVATE /W4 /wd4100 /wd4127 /O2)
    target_compile_definitions(fcm_core PUBLIC _USE_MATH_DEFINES NOMINMAX)
    # ship the C runtime inside the binaries: no redistributable needed
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>" CACHE STRING "" FORCE)
    set_property(TARGET fcm_core PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
else()
    target_compile_options(fcm_core PRIVATE -Wall -Wextra -Wshadow -O3)
endif()

option(FCM_BUILD_TESTS "Build the automated tests" ON)
if(FCM_BUILD_TESTS)
    enable_testing()
    add_executable(fcm_dsp_tests tests/DspTests.cpp)
    target_link_libraries(fcm_dsp_tests PRIVATE fcm_core)
    add_test(NAME dsp COMMAND fcm_dsp_tests)
    add_executable(fcm_engine_tests tests/EngineTests.cpp)
    target_link_libraries(fcm_engine_tests PRIVATE fcm_core)
    add_test(NAME engine COMMAND fcm_engine_tests)
    add_executable(fcm_mix_tests tests/MixTests.cpp)
    target_link_libraries(fcm_mix_tests PRIVATE fcm_core)
    add_test(NAME mix COMMAND fcm_mix_tests)
endif()

# ---------------------------------------------------------------------------------------
# JUCE: standalone application, VST3 / AU plug-ins, headless checks
# ---------------------------------------------------------------------------------------
option(FCM_BUILD_APPS "Build the application and plug-ins (needs JUCE)" ON)
set(FCM_JUCE_PATH "" CACHE PATH "Local JUCE checkout (otherwise JUCE 8.0.9 is downloaded)")
if(FCM_BUILD_APPS)
    if(FCM_JUCE_PATH)
        add_subdirectory(${FCM_JUCE_PATH} ${CMAKE_BINARY_DIR}/JUCE EXCLUDE_FROM_ALL)
    else()
        include(FetchContent)
        FetchContent_Declare(JUCE GIT_REPOSITORY https://github.com/juce-framework/JUCE.git GIT_TAG 8.0.9 GIT_SHALLOW TRUE)
        FetchContent_MakeAvailable(JUCE)
    endif()
    set(FCM_DEFS JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_REPORT_APP_USAGE=0 JUCE_USE_MP3AUDIOFORMAT=1 JUCE_PLUGINHOST_VST3=1
        JUCE_MODAL_LOOPS_PERMITTED=0 FCM_VERSION="${PROJECT_VERSION}")
    set(FCM_JUCE_LIBS juce::juce_audio_utils juce::juce_audio_formats)
    set(FCM_UI source/shared/AudioIO.cpp source/ui/Theme.cpp source/ui/StripEditor.cpp)
    set(FCM_APP source/host/PluginHost.cpp source/app/InsertBar.cpp source/app/LiveCapture.cpp source/app/Controller.cpp source/app/MixerView.cpp source/app/TrackView.cpp source/app/MainView.cpp)

    juce_add_gui_app(FiveClickMix PRODUCT_NAME "FIVE CLICK MIX" COMPANY_NAME "VFX Audio" BUNDLE_ID com.vfxaudio.fiveclickmix
        VERSION ${PROJECT_VERSION} DOCUMENT_EXTENSIONS fcmix HARDENED_RUNTIME_ENABLED TRUE
        HARDENED_RUNTIME_OPTIONS com.apple.security.cs.disable-library-validation) # lets it load plug-ins signed by other makers
    target_sources(FiveClickMix PRIVATE source/app/Main.cpp ${FCM_APP} ${FCM_UI})
    target_compile_definitions(FiveClickMix PRIVATE ${FCM_DEFS})
    target_link_libraries(FiveClickMix PRIVATE fcm_core ${FCM_JUCE_LIBS} PUBLIC juce::juce_recommended_config_flags)

    set(FCM_FORMATS VST3)
    if(APPLE)
        list(APPEND FCM_FORMATS AU)
    endif()
    juce_add_plugin(FiveClickMixStrip PRODUCT_NAME "FIVE CLICK MIX Strip" COMPANY_NAME "VFX Audio" BUNDLE_ID com.vfxaudio.fiveclickmixstrip
        VERSION ${PROJECT_VERSION} PLUGIN_MANUFACTURER_CODE Vfxa PLUGIN_CODE Fcms FORMATS ${FCM_FORMATS}
        VST3_CATEGORIES Fx Dynamics EQ AU_MAIN_TYPE kAudioUnitType_Effect COPY_PLUGIN_AFTER_BUILD FALSE)
    set(FCM_PLUG source/plugin/Processor.cpp source/plugin/Editor.cpp source/plugin/Link.cpp)
    target_sources(FiveClickMixStrip PRIVATE ${FCM_PLUG} ${FCM_UI})
    target_compile_definitions(FiveClickMixStrip PUBLIC ${FCM_DEFS} JUCE_VST3_CAN_REPLACE_VST2=0)
    target_link_libraries(FiveClickMixStrip PRIVATE fcm_core ${FCM_JUCE_LIBS} PUBLIC juce::juce_recommended_config_flags)

    # the complete application as a plug-in
    juce_add_plugin(FiveClickMixPlugin PRODUCT_NAME "FIVE CLICK MIX" COMPANY_NAME "VFX Audio" BUNDLE_ID com.vfxaudio.fiveclickmixplugin
        VERSION ${PROJECT_VERSION} PLUGIN_MANUFACTURER_CODE Vfxa PLUGIN_CODE Fcmx FORMATS ${FCM_FORMATS}
        VST3_CATEGORIES Fx Mastering AU_MAIN_TYPE kAudioUnitType_Effect COPY_PLUGIN_AFTER_BUILD FALSE)
    target_include_directories(FiveClickMixPlugin PRIVATE ${JUCE_SOURCE_DIR}/modules/juce_audio_processors/format_types/VST3_SDK)
    target_sources(FiveClickMixPlugin PRIVATE source/plugin/ReaperBridge.cpp source/plugin/Bridges.cpp source/plugin/SendBridge.cpp source/plugin/Hub.cpp source/plugin/MixEntry.cpp source/plugin/MixProcessor.cpp ${FCM_APP} ${FCM_UI})
    target_compile_definitions(FiveClickMixPlugin PUBLIC ${FCM_DEFS} JUCE_VST3_CAN_REPLACE_VST2=0)
    target_link_libraries(FiveClickMixPlugin PRIVATE fcm_core ${FCM_JUCE_LIBS} PUBLIC juce::juce_recommended_config_flags)

    # hands one track to the full plug-in, for DAWs that cannot route tracks into it
    juce_add_plugin(FiveClickMixSend PRODUCT_NAME "FIVE CLICK MIX Send" COMPANY_NAME "VFX Audio" BUNDLE_ID com.vfxaudio.fiveclickmixsend
        VERSION ${PROJECT_VERSION} PLUGIN_MANUFACTURER_CODE Vfxa PLUGIN_CODE Fcmd FORMATS ${FCM_FORMATS}
        VST3_CATEGORIES Fx Tools AU_MAIN_TYPE kAudioUnitType_Effect COPY_PLUGIN_AFTER_BUILD FALSE)
    target_sources(FiveClickMixSend PRIVATE source/plugin/SendEntry.cpp source/plugin/SendProcessor.cpp source/plugin/Hub.cpp source/ui/Theme.cpp)
    target_compile_definitions(FiveClickMixSend PUBLIC ${FCM_DEFS} JUCE_VST3_CAN_REPLACE_VST2=0)
    target_link_libraries(FiveClickMixSend PRIVATE fcm_core ${FCM_JUCE_LIBS} PUBLIC juce::juce_recommended_config_flags)

    option(FCM_BUILD_APP_CHECK "Build the headless application check" ON)
    if(FCM_BUILD_TESTS AND FCM_BUILD_APP_CHECK)
        juce_add_console_app(FcmAppCheck PRODUCT_NAME "FcmAppCheck")
        target_sources(FcmAppCheck PRIVATE tests/AppCheck.cpp ${FCM_APP} ${FCM_UI})
        target_include_directories(FcmAppCheck PRIVATE tests)
        target_compile_definitions(FcmAppCheck PRIVATE JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_USE_MP3AUDIOFORMAT=1 JUCE_PLUGINHOST_VST3=1
            JUCE_MODAL_LOOPS_PERMITTED=1 FCM_VERSION="${PROJECT_VERSION}")
        target_link_libraries(FcmAppCheck PRIVATE fcm_core ${FCM_JUCE_LIBS} PUBLIC juce::juce_recommended_config_flags)

        juce_add_console_app(FcmMixPluginCheck PRODUCT_NAME "FcmMixPluginCheck")
        target_sources(FcmMixPluginCheck PRIVATE tests/MixPluginCheck.cpp source/plugin/MixProcessor.cpp ${FCM_APP} ${FCM_UI})
        target_include_directories(FcmMixPluginCheck PRIVATE tests)
        target_compile_definitions(FcmMixPluginCheck PRIVATE JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_USE_MP3AUDIOFORMAT=1 JUCE_PLUGINHOST_VST3=1
            JUCE_MODAL_LOOPS_PERMITTED=1 FCM_VERSION="${PROJECT_VERSION}")
        target_link_libraries(FcmMixPluginCheck PRIVATE fcm_core ${FCM_JUCE_LIBS} PUBLIC juce::juce_recommended_config_flags)

        juce_add_console_app(FcmSendCheck PRODUCT_NAME "FcmSendCheck")
        target_sources(FcmSendCheck PRIVATE tests/SendCheck.cpp source/plugin/MixProcessor.cpp source/plugin/SendBridge.cpp source/plugin/SendProcessor.cpp source/plugin/Hub.cpp ${FCM_APP} ${FCM_UI})
        target_include_directories(FcmSendCheck PRIVATE tests)
        target_compile_definitions(FcmSendCheck PRIVATE JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_USE_MP3AUDIOFORMAT=1 JUCE_PLUGINHOST_VST3=1
            JUCE_MODAL_LOOPS_PERMITTED=1 FCM_VERSION="${PROJECT_VERSION}")
        target_link_libraries(FcmSendCheck PRIVATE fcm_core ${FCM_JUCE_LIBS} PUBLIC juce::juce_recommended_config_flags)

        juce_add_console_app(FcmInsertCheck PRODUCT_NAME "FcmInsertCheck")
        target_sources(FcmInsertCheck PRIVATE tests/InsertCheck.cpp source/plugin/MixProcessor.cpp ${FCM_APP} ${FCM_UI})
        target_include_directories(FcmInsertCheck PRIVATE tests)
        target_compile_definitions(FcmInsertCheck PRIVATE JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_USE_MP3AUDIOFORMAT=1 JUCE_PLUGINHOST_VST3=1
            JUCE_MODAL_LOOPS_PERMITTED=1 FCM_VERSION="${PROJECT_VERSION}")
        target_link_libraries(FcmInsertCheck PRIVATE fcm_core ${FCM_JUCE_LIBS} PUBLIC juce::juce_recommended_config_flags)

        juce_add_console_app(FcmPluginCheck PRODUCT_NAME "FcmPluginCheck")
        target_sources(FcmPluginCheck PRIVATE tests/PluginCheck.cpp ${FCM_PLUG} ${FCM_UI})
        target_include_directories(FcmPluginCheck PRIVATE tests)
        target_compile_definitions(FcmPluginCheck PRIVATE JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_USE_MP3AUDIOFORMAT=1 JUCE_PLUGINHOST_VST3=1
            JUCE_MODAL_LOOPS_PERMITTED=1 FCM_VERSION="${PROJECT_VERSION}" JucePlugin_Name="FIVE CLICK MIX Strip")
        target_link_libraries(FcmPluginCheck PRIVATE fcm_core ${FCM_JUCE_LIBS} PUBLIC juce::juce_recommended_config_flags)
    endif()
endif()
