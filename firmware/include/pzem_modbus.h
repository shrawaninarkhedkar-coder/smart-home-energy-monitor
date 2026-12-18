#pragma once

#include <Arduino.h>

struct PzemReading {
    bool valid = false;
    float voltageV = 0.0f;
    float currentA = 0.0f;
    float activePowerW = 0.0f;
    double energyWh = 0.0;
    float frequencyHz = 0.0f;
    float powerFactor = 0.0f;
};

/**
 * Optional Step 9 backend: PZEM-004T v3 / Modbus true power meter via UART.
 */
class PzemReader {
public:
    void begin(uint8_t slaveAddr, uint8_t rxPin, uint8_t txPin, uint32_t baud);
    PzemReading read();

private:
    uint8_t slaveAddr_ = 0x01;
};
