# casta_add_plugin(<target> NAME <display name> CODE <4 chars> CATEGORIES <...> SOURCES <...>)
function(casta_add_plugin target)
    cmake_parse_arguments(P "" "NAME;CODE" "CATEGORIES;SOURCES" ${ARGN})

    juce_add_plugin(${target}
        PRODUCT_NAME "${P_NAME}"
        COMPANY_NAME "CastA"
        BUNDLE_ID "com.casta.${target}"
        PLUGIN_MANUFACTURER_CODE CstA
        PLUGIN_CODE ${P_CODE}
        FORMATS VST3
        VST3_CATEGORIES ${P_CATEGORIES})

    target_sources(${target} PRIVATE ${P_SOURCES})
    target_link_libraries(${target}
        PRIVATE casta_shared
        PUBLIC juce::juce_recommended_config_flags
               juce::juce_recommended_lto_flags
               juce::juce_recommended_warning_flags)
endfunction()
