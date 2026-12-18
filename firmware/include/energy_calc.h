#pragma once

#include <Arduino.h>
#include <math.h>

/**
 * Single-pass RMS accumulator with dynamic DC bias removal.
 *
 * Subtracting `nominalMid` before accumulating avoids floating-point
 * cancellation, while subtracting the window mean removes hardware
 * resistor-divider tolerance offsets around 1.65 V.
 */
class RmsAccumulator {
public:
    explicit RmsAccumulator(double nominalMid = 2048.0)
        : nominalMid_(nominalMid) {}

    void reset(double nominalMid) {
        nominalMid_ = nominalMid;
        sum_ = 0.0;
        sumSq_ = 0.0;
        count_ = 0;
    }

    inline void add(double sample) {
        const double shifted = sample - nominalMid_;
        sum_ += shifted;
        sumSq_ += shifted * shifted;
        ++count_;
    }

    double rmsCounts() const {
        if (count_ == 0) {
            return 0.0;
        }
        const double mean = sum_ / static_cast<double>(count_);
        const double variance = (sumSq_ / static_cast<double>(count_)) - (mean * mean);
        return variance > 0.0 ? sqrt(variance) : 0.0;
    }

    uint32_t count() const { return count_; }

private:
    double nominalMid_;
    double sum_ = 0.0;
    double sumSq_ = 0.0;
    uint32_t count_ = 0;
};

struct ChannelReading {
    float irms = 0.0f;
    float apparentW = 0.0f;
    double whTotal = 0.0;
    float calAmpsPerCount = 0.04029f;
    double lastRmsCounts = 0.0;
};
