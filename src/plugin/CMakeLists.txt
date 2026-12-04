# Guitar Studio Pro as a plugin (VST3 on Windows and macOS, AU on macOS): the pedalboard
# (input, noise gate, pedals, AMP, cabinet, EQ, output) without the recording tab.
# It reuses the engine (gsp_core) and the pedalboard / capture library / MIDI widgets of the app.

set(GSP_PLUGIN_FORMATS VST3)
if(APPLE)
    list(APPEND GSP_PLUGIN_FORMATS AU)
endif()

juce_add_plugin(GuitarStudioProPlugin
    PRODUCT_NAME                "Guitar Studio Pro"
    COMPANY_NAME                "MontsPlugin"
    BUNDLE_ID                   com.montsplugin.guitarstudiopro.plugin
    VERSION                     ${PROJECT_VERSION}
    PLUGIN_MANUFACTURER_CODE    Mnts
    PLUGIN_CODE                 Gspr
    FORMATS                     ${GSP_PLUGIN_FORMATS}
    IS_SYNTH                    FALSE
    NEEDS_MIDI_INPUT            TRUE      # MIDI controller: footswitches, knobs, Program Change
    NEEDS_MIDI_OUTPUT           FALSE
    IS_MIDI_EFFECT              FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS TRUE      # T = TAP, Esc cancels a MIDI learn
    COPY_PLUGIN_AFTER_BUILD     FALSE
    VST3_CATEGORIES             Fx Distortion
    AU_MAIN_TYPE                kAudioUnitType_MusicEffect   # an effect that also receives MIDI
    HARDENED_RUNTIME_ENABLED    TRUE
    NEEDS_WEB_BROWSER           FALSE
    NEEDS_CURL                  FALSE
    ICON_BIG                    "${CMAKE_SOURCE_DIR}/resources/icon.png")

# Processor side (no editor): also compiled into the plugin tests.
add_library(gsp_plugin_core INTERFACE)
target_sources(gsp_plugin_core INTERFACE
    ${CMAKE_CURRENT_SOURCE_DIR}/PluginParameters.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/PluginProcessor.cpp)
target_include_directories(gsp_plugin_core INTERFACE
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_SOURCE_DIR}/src/app)
target_link_libraries(gsp_plugin_core INTERFACE gsp_core juce::juce_audio_processors)

set(GSP_APP_DIR ${CMAKE_SOURCE_DIR}/src/app)
target_sources(GuitarStudioProPlugin PRIVATE
    PluginEditor.cpp
    ${GSP_APP_DIR}/PedalboardView.cpp
    ${GSP_APP_DIR}/CaptureBrowser.cpp
    ${GSP_APP_DIR}/MidiControl.cpp)

target_compile_definitions(GuitarStudioProPlugin PUBLIC
    GSP_PLUGIN_EDITOR=1
    JUCE_VST3_CAN_REPLACE_VST2=0
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0)

target_link_libraries(GuitarStudioProPlugin
    PRIVATE
        gsp_plugin_core
        juce::juce_audio_utils
        juce::juce_gui_extra
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags
        juce::juce_recommended_warning_flags)
