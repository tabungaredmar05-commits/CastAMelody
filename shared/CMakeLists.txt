# INTERFACE library: each plugin compiles these sources with its own JUCE settings.
add_library(casta_shared INTERFACE)
target_sources(casta_shared INTERFACE CastAUI.cpp)
target_include_directories(casta_shared INTERFACE ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions(casta_shared INTERFACE
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0
    JUCE_DISPLAY_SPLASH_SCREEN=0)
target_link_libraries(casta_shared INTERFACE juce::juce_audio_utils juce::juce_dsp)
