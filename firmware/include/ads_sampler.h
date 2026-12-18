#pragma once

#include <Arduino.h>
#include "energy_calc.h"

/**
 * Optional Step 7 backend: 4-channel 16-bit sampling via ADS1115 over I2C.
 */
class AdsSampler {
public:
    bool begin(uint8_t i2cAddr);
    bool sampleChannel(uint8_t channelIdx,
                       uint16_t numSamples,
                       float vNominal,
                       float noiseFloorA,
                       uint32_t elapsedMs,
                       ChannelReading& state);
};
