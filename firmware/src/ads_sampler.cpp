#include "ads_sampler.h"
#include <Adafruit_ADS1X15.h>
#include <Wire.h>

namespace {
Adafruit_ADS1115 ads;
}

bool AdsSampler::begin(uint8_t i2cAddr) {
    Wire.begin();
    if (!ads.begin(i2cAddr)) {
        return false;
    }
    // GAIN_ONE sets +/-4.096 V full-scale range (0.125 mV/bit), safe for 1.65 V bias + 1 Vrms signal.
    ads.setGain(GAIN_ONE);
    ads.setDataRate(RATE_ADS1115_860SPS);
    return true;
}

bool AdsSampler::sampleChannel(uint8_t channelIdx,
                               uint16_t numSamples,
                               float vNominal,
                               float noiseFloorA,
                               uint32_t elapsedMs,
                               ChannelReading& state) {
    if (channelIdx > 3 || numSamples == 0) {
        return false;
    }

    // Nominal 1.65 V mid-bias at 0.125 mV/bit is ~13200 counts.
    RmsAccumulator acc(13200.0);
    for (uint16_t i = 0; i < numSamples; ++i) {
        const int16_t raw = ads.readADC_SingleEnded(channelIdx);
        acc.add(static_cast<double>(raw));
    }

    state.lastRmsCounts = acc.rmsCounts();
    float irms = static_cast<float>(state.lastRmsCounts) * state.calAmpsPerCount;
    if (irms < noiseFloorA) {
        irms = 0.0f;
    }

    state.irms = irms;
    state.apparentW = irms * vNominal;
    state.whTotal += static_cast<double>(state.apparentW) * (static_cast<double>(elapsedMs) / 3600000.0);
    return true;
}
