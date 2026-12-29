include(FetchContent)

# CONSERVATIVE_JUCE_PATH points at an existing JUCE checkout, which saves the download.
set(CONSERVATIVE_JUCE_PATH "" CACHE PATH "Use this JUCE checkout instead of downloading")
if(CONSERVATIVE_JUCE_PATH)
    add_subdirectory("${CONSERVATIVE_JUCE_PATH}" "${CMAKE_BINARY_DIR}/JUCE" EXCLUDE_FROM_ALL)
else()
    FetchContent_Declare(JUCE
        GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
        GIT_TAG 9.0.4
        GIT_SHALLOW TRUE)
    FetchContent_MakeAvailable(JUCE)
endif()

if(APPLE)
    set(CONSERVATIVE_FORMATS AU VST3)
else()
    set(CONSERVATIVE_FORMATS VST3)   # only to test on
endif()

# The codes and the bundle are version 1's, so projects find it.
juce_add_plugin(Conservative
    PRODUCT_NAME "Conservative"
    COMPANY_NAME "Hiccup Audio"
    BUNDLE_ID com.hiccupaudio.conservative
    PLUGIN_MANUFACTURER_CODE Hicc
    PLUGIN_CODE Cnsv
    DESCRIPTION "Vocal pitch editor"
    FORMATS ${CONSERVATIVE_FORMATS}
    IS_SYNTH FALSE
    NEEDS_MIDI_INPUT FALSE
    NEEDS_MIDI_OUTPUT FALSE
    IS_MIDI_EFFECT FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS TRUE
    COPY_PLUGIN_AFTER_BUILD FALSE
    NEEDS_WEB_BROWSER FALSE
    NEEDS_CURL FALSE
    VST3_CATEGORIES Fx "Pitch Shift"
    AU_MAIN_TYPE kAudioUnitType_Effect)

hiccup_add_fonts(ConservativeAssets NAMESPACE ConservativeData)

set(CONSERVATIVE_SOURCES Clip.cpp Look.cpp Roll.cpp PluginProcessor.cpp PluginEditor.cpp)
target_sources(Conservative PRIVATE ${CONSERVATIVE_SOURCES})
if(NOT MSVC)    # An untouched value is exactly what it was, and is compared as such.
    set_source_files_properties(${CONSERVATIVE_SOURCES} ${CMAKE_SOURCE_DIR}/tests/plugin_tests.cpp PROPERTIES COMPILE_OPTIONS -Wno-float-equal)
endif()

target_compile_definitions(Conservative PUBLIC
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0
    JUCE_REPORT_APP_USAGE=0
    JUCE_USE_FLAC=1
    JUCE_USE_OGGVORBIS=1
    JUCE_USE_MP3AUDIOFORMAT=1
    JUCE_USE_OPUS=0)

if(UNIX AND NOT APPLE)
    target_compile_definitions(Conservative PUBLIC
        JUCE_USE_XRANDR=0 JUCE_USE_XINERAMA=0 JUCE_USE_XCURSOR=0 JUCE_USE_XINPUT=0 JUCE_USE_XRENDER=0 JUCE_JACK=0 JUCE_ALSA=0)
endif()

target_link_libraries(Conservative
    PRIVATE
        conservative_engine
        ConservativeAssets
        juce::juce_audio_formats
        juce::juce_audio_processors
        juce::juce_gui_basics
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags
        juce::juce_recommended_warning_flags)

# The tests link the plug-in's own objects, so what ships is what is tested.
add_executable(conservative_plugin_tests ${CMAKE_SOURCE_DIR}/tests/plugin_tests.cpp)
target_include_directories(conservative_plugin_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} $<TARGET_PROPERTY:Conservative,INCLUDE_DIRECTORIES>)
target_compile_definitions(conservative_plugin_tests PRIVATE $<TARGET_PROPERTY:Conservative,COMPILE_DEFINITIONS>)
target_link_libraries(conservative_plugin_tests PRIVATE Conservative conservative_engine ConservativeAssets)
add_test(NAME plugin COMMAND conservative_plugin_tests)

if(APPLE)
    # The licences stay with every copy of the plug-in: they are inside both bundles, in Contents/Resources.
    set(notices ${CMAKE_SOURCE_DIR}/LICENSE ${CMAKE_SOURCE_DIR}/packaging/macos/resources/THIRD-PARTY-NOTICES.txt)
    set_source_files_properties(${notices} PROPERTIES HEADER_FILE_ONLY TRUE MACOSX_PACKAGE_LOCATION Resources)
    target_sources(Conservative_AU PRIVATE ${notices})
    target_sources(Conservative_VST3 PRIVATE ${notices})
endif()
