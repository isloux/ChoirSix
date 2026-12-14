#include <catch2/catch_test_macros.hpp>

#include "dsp/Config.hpp"

TEST_CASE ("Engine is configured for six voices", "[config]")
{
    STATIC_REQUIRE (choirsix::kNumVoices == 6);
}

TEST_CASE ("Max delay buffer covers 2.4 s at every supported rate", "[config]")
{
    for (const double sr : { 44100.0, 48000.0, 96000.0, choirsix::kMaxSupportedSampleRate })
        REQUIRE (static_cast<double> (choirsix::maxDelaySamples (sr)) >= choirsix::kMaxVoiceDelaySeconds * sr);
}
