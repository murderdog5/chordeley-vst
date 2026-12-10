cmake_minimum_required(VERSION 3.22)

project(ChordeleyVST VERSION 0.1.0)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# JUCE（プラグイン作りの部品集）をダウンロードして使う
# 手元にあるJUCEを使うときは -DFETCHCONTENT_SOURCE_DIR_JUCE=<フォルダ> を付ける
include(FetchContent)
FetchContent_Declare(
    JUCE
    GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
    GIT_TAG 8.0.4
    GIT_SHALLOW TRUE
)
FetchContent_MakeAvailable(JUCE)

juce_add_plugin(Chordeley
    COMPANY_NAME "Chordeley"
    PLUGIN_MANUFACTURER_CODE Chdl
    PLUGIN_CODE Chd1
    FORMATS VST3
    PRODUCT_NAME "Chordeley"
    # 音源として読み込み、MIDIを出す（Studio Oneでは別トラックの入力に選ぶ）
    IS_SYNTH TRUE
    NEEDS_MIDI_INPUT TRUE
    NEEDS_MIDI_OUTPUT TRUE
    IS_MIDI_EFFECT FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS TRUE
    COPY_PLUGIN_AFTER_BUILD FALSE
    VST3_CATEGORIES Instrument Generator
)

target_sources(Chordeley PRIVATE
    Source/ChordModel.cpp
    Source/MidiExport.cpp
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp
    Source/StudioOneLink.cpp
    Source/Recommender.cpp
)

target_compile_definitions(Chordeley PUBLIC
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0
)

# 日本語の文字列をUTF-8として扱う（Windowsのコンパイラ向け）
if (MSVC)
    target_compile_options(Chordeley PRIVATE /utf-8)
endif()

target_link_libraries(Chordeley
    PRIVATE
        juce::juce_audio_utils
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags
        juce::juce_recommended_warning_flags
)

# 動作確認用のプログラム（cmake -DCHORDELEY_BUILD_TESTS=ON のときだけ作る）
option(CHORDELEY_BUILD_TESTS "Build ChordeleyTests" OFF)
if (CHORDELEY_BUILD_TESTS)
    juce_add_console_app(ChordeleyTests PRODUCT_NAME "ChordeleyTests")
    target_sources(ChordeleyTests PRIVATE
        Tests/ProcessorTests.cpp
        Source/ChordModel.cpp
        Source/MidiExport.cpp
        Source/PluginProcessor.cpp
        Source/PluginEditor.cpp
        Source/StudioOneLink.cpp
        Source/Recommender.cpp
    )
    target_compile_definitions(ChordeleyTests PRIVATE
        JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JucePlugin_Build_Standalone=0)
    target_link_libraries(ChordeleyTests PRIVATE
        juce::juce_audio_utils
        juce::juce_recommended_config_flags)
endif()
