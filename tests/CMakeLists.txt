# This file is part of Likyu — https://github.com/pob31/likyu
#
# Copyright (C) 2026 Pierre-Olivier Boulant
#
# Likyu is free software: you can redistribute it and/or modify it under the
# terms of the GNU General Public License as published by the Free Software
# Foundation, either version 3 of the License, or (at your option) any later
# version. Likyu is distributed in the hope that it will be useful, but
# WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY
# or FITNESS FOR A PARTICULAR PURPOSE. See the GNU General Public License
# (LICENSE, at the repository root) for more details.
#
# SPDX-License-Identifier: GPL-3.0-or-later

# Three executables.
#
#   likyu_dsp_tests   lib/dsp alone: the C++ standard library and doctest, no JUCE. Builds
#                     and runs in seconds, and is all the RTSan job builds.
#   likyu_tests       the core and the plugin's processor, with JUCE compiled into the
#                     executable. Run twice by CTest, under C and under French
#                     (LIKYU_LOCALE_FR), because the state chunk is number text.
#   likyu_bench       lib/dsp's figures: timing per block, precision (tests/bench/).
#
# Both replace operator new (support/RtAllocCounter.cpp), so an allocation inside a
# realtime region is counted (dsp/rt/RtCheck.h); on Linux malloc is wrapped as well, for
# JUCE's containers, which do not use operator new.
function(likyu_count_allocations target)
    target_sources(${target} PRIVATE "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/support/RtAllocCounter.cpp")
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND NOT LIKYU_RTSAN)
        target_compile_definitions(${target} PRIVATE LIKYU_WRAP_MALLOC=1)
        foreach(f IN ITEMS malloc calloc realloc posix_memalign aligned_alloc)
            target_link_options(${target} PRIVATE "LINKER:--wrap=${f}")
        endforeach()
    endif()
endfunction()

# ---------------------------------------------------------------------------
# lib/dsp
# ---------------------------------------------------------------------------
add_executable(likyu_dsp_tests
    dsp/DspTestMain.cpp
    dsp/DspTestSupport.h
    dsp/ArithmeticTests.cpp
    dsp/ChainTests.cpp
    dsp/ChannelsTests.cpp
    dsp/DetectorTests.cpp
    dsp/DynamicsTests.cpp
    dsp/EnvTests.cpp
    dsp/Exp2Tests.cpp
    dsp/KernelTests.cpp
    dsp/ParameterTableTests.cpp
    dsp/LookaheadTests.cpp
    dsp/ModesTests.cpp
    dsp/MovementTests.cpp
    dsp/ResponseTests.cpp
    dsp/RobustnessTests.cpp
    dsp/SimdTests.cpp
    dsp/SvfTests.cpp
    dsp/TanTests.cpp
    dsp/TrackTests.cpp
    dsp/TransientTests.cpp)
likyu_count_allocations(likyu_dsp_tests)

# doctest from its own submodule, SYSTEM so its warnings stay off our -Werror.
target_include_directories(likyu_dsp_tests SYSTEM PRIVATE "${PROJECT_SOURCE_DIR}/ThirdParty/doctest")
target_link_libraries(likyu_dsp_tests PRIVATE likyu::dsp likyu::warnings)

add_test(NAME dsp COMMAND likyu_dsp_tests)

# The bench runner (devplan 2d, 2f): figures, not a gate. CTest only keeps it building and
# running; the figures come from a Release build run by hand (docs/bench/).
add_executable(likyu_bench bench/BenchMain.cpp bench/BenchThread.h bench/BenchThread.cpp)
target_link_libraries(likyu_bench PRIVATE likyu::dsp likyu::warnings)

# MMCSS, for the measuring thread's priority (bench/BenchThread.cpp).
if(WIN32)
    target_link_libraries(likyu_bench PRIVATE avrt)
endif()

# The bits ledger (devplan, Phase 7) is made and read back: the two must agree, here and
# on every platform. Whether it is the ledger of the commit before is for whoever
# optimises to check, on one machine, with --expect.
add_test(NAME bench.hash.smoke COMMAND likyu_bench hash --out "${CMAKE_CURRENT_BINARY_DIR}/ledger-$<CONFIG>.txt")
add_test(NAME bench.hash.again COMMAND likyu_bench hash --expect "${CMAKE_CURRENT_BINARY_DIR}/ledger-$<CONFIG>.txt")
set_tests_properties(bench.hash.again PROPERTIES DEPENDS bench.hash.smoke)

add_test(NAME bench.smoke COMMAND likyu_bench time --seconds 0.2 --warmup 10)
add_test(NAME bench.dynamic.smoke COMMAND likyu_bench time --scenario dynamic --seconds 0.2 --warmup 10)
add_test(NAME bench.transient.smoke COMMAND likyu_bench time --scenario transient --lookahead 3 --seconds 0.2 --warmup 10)
add_test(NAME bench.env.smoke COMMAND likyu_bench time --scenario env --seconds 0.2 --warmup 10)
add_test(NAME bench.track.smoke COMMAND likyu_bench time --scenario track --lookahead 2 --seconds 0.2 --warmup 10)
add_test(NAME bench.seeding.smoke COMMAND likyu_bench time --scenario seeding --seconds 0.2 --warmup 10)

# The PRD's Denormals row, its timing half: a block of silence after noise takes no longer.
# Release alone, whose figures mean something; 1.5 is generous, for a runner's own noise,
# and subnormals would cost far more than that.
foreach(scenario IN ITEMS decay decaymodes)
    add_test(NAME bench.${scenario}
        COMMAND likyu_bench time --scenario ${scenario} --seconds 8 --runs 3 --max-silence-ratio 1.5
        CONFIGURATIONS Release)
    set_tests_properties(bench.${scenario} PROPERTIES RUN_SERIAL TRUE)
endforeach()

add_test(NAME bench.precision.smoke COMMAND likyu_bench precision --seconds 0.5)

# The RTSan job's canary: a violation on purpose, which the sanitizer must die on.
if(LIKYU_RTSAN)
    add_executable(likyu_rtsan_canary dsp/RtsanCanary.cpp)
    target_link_libraries(likyu_rtsan_canary PRIVATE likyu::dsp)
    add_test(NAME rtsan.canary COMMAND likyu_rtsan_canary)
    set_tests_properties(rtsan.canary PROPERTIES WILL_FAIL TRUE)
endif()

# ---------------------------------------------------------------------------
# The core and the processor
# ---------------------------------------------------------------------------
if(LIKYU_BUILD_PLUGINS)
    add_executable(likyu_tests
        TestMain.cpp
        TestSupport.h
        LocaleTests.cpp
        core/AnalyserTapTests.cpp
        core/BandChannelsTests.cpp
        core/DispatchTests.cpp
        core/MeterSnapshotTests.cpp
        core/StateTests.cpp
        core/ValueTextTests.cpp
        editor/CurveGeometryTests.cpp
        editor/EditorTests.cpp
        editor/PresentationTests.cpp
        editor/SpectrumTests.cpp
        plugin/ProcessorTests.cpp

        # The processor itself and its editor window, without PluginEntry.cpp: no format
        # wrapper here. The editor's own sources come with likyu::editor.
        "${PROJECT_SOURCE_DIR}/src/shims/juce/PluginProcessor.h"
        "${PROJECT_SOURCE_DIR}/src/shims/juce/PluginProcessor.cpp"
        "${PROJECT_SOURCE_DIR}/src/shims/juce/EditorWindow.h"
        "${PROJECT_SOURCE_DIR}/src/shims/juce/EditorWindow.cpp")

    likyu_count_allocations(likyu_tests)

    target_include_directories(likyu_tests SYSTEM PRIVATE "${PROJECT_SOURCE_DIR}/ThirdParty/doctest")
    target_include_directories(likyu_tests PRIVATE "${PROJECT_SOURCE_DIR}/src/shims/juce")

    target_compile_definitions(likyu_tests PRIVATE
        LIKYU_TEST_STATE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/state"
        LIKYU_LOCALE_FR="${LIKYU_LOCALE_FR}")

    # juce_audio_processors PRIVATE compiles the JUCE modules into this executable, as
    # juce_add_plugin does for a plugin; likyu::core brings headers and switches only.
    target_link_libraries(likyu_tests
        PRIVATE
            likyu::core
            likyu::editor
            likyu::dsp
            juce::juce_audio_processors
            juce::juce_gui_basics
            likyu::juce_config
            likyu::warnings
            juce::juce_recommended_config_flags)

    add_test(NAME unit.C COMMAND likyu_tests --likyu-locale=C)
    add_test(NAME unit.fr_FR COMMAND likyu_tests --likyu-locale=${LIKYU_LOCALE_FR})
endif()
