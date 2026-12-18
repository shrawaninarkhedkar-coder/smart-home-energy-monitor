#pragma once

#include <Arduino.h>

// -----------------------------------------------------------------------------
// Sensor Backend Selection (choose ONE)
// -----------------------------------------------------------------------------
// 1 = ESP32 internal 12-bit ADC (Step 2 & Step 4 starter build)
// 2 = ADS1115 16-bit I2C external ADC (Step 7 multi-circuit upgrade)
// 3 = PZEM-004T v3 / RS-485 Modbus true power (Step 9 upgrade)
#define SENSOR_MODE_ESP32_ADC   1
#define SENSOR_MODE_ADS1115     2
#define SENSOR_MODE_PZEM_MODBUS 3

#ifndef ACTIVE_SENSOR_MODE
#define ACTIVE_SENSOR_MODE SENSOR_MODE_ESP32_ADC
#endif

// -----------------------------------------------------------------------------
// Node & Telemetry Identity
// -----------------------------------------------------------------------------
#define NODE_ID "node1"
#define MQTT_TOPIC_PREFIX "home/energy"
#define PUBLISH_INTERVAL_MS 1000UL

// Nominal mains parameters (India 230 V / 50 Hz)
constexpr float V_NOMINAL = 230.0f;
constexpr float MAINS_FREQ_HZ = 50.0f;

// -----------------------------------------------------------------------------
// ESP32 Internal ADC Configuration (Step 2 & Step 4)
// -----------------------------------------------------------------------------
// ADC1 channels only (GPIO32-39) so Wi-Fi does not interfere with readings.
constexpr uint8_t NUM_CLAMP_CHANNELS = 4;
constexpr uint8_t ACTIVE_CLAMP_CHANNELS = 1; // Increase up to 4 as you add clamps
constexpr uint8_t ADC_PINS[NUM_CLAMP_CHANNELS] = {34, 35, 32, 33};

constexpr float ESP32_VREF = 3.3f;
constexpr float ESP32_ADC_COUNTS = 4095.0f;

// Sampling: ~4 kHz for 0.5 s = 2000 samples (25 full 50 Hz mains cycles)
constexpr uint16_t ADC_SAMPLES_PER_WINDOW = 2000;
constexpr uint16_t ADC_SAMPLE_PERIOD_US = 250; // 1 / 4000 Hz

// Default calibration for SCT-013-050 (50 A / 1 Vrms output):
// 1 Vrms => ~1.414 Vpeak. With 3.3 V / 4095 counts (~0.8059 mV/count),
// 50 A / 1.0 V * (3.3 / 4095) = ~0.04029 A/count? Wait:
// Let's keep the starter calibration constant adjustable via NVS Serial CLI.
// Note: 50 A per 1 Vrms => 50 A * (3.3 V / 4095 counts) = 0.04029 A_rms / count_rms.
constexpr float DEFAULT_CAL_A_PER_COUNT = 0.04029f;

// Noise floor (Amps) below which tiny ADC jitter is clamped to zero
constexpr float CURRENT_NOISE_FLOOR_A = 0.04f;

// -----------------------------------------------------------------------------
// ADS1115 16-bit ADC Configuration (Step 7)
// -----------------------------------------------------------------------------
constexpr uint8_t ADS1115_I2C_ADDR = 0x48;
// GAIN_ONE = +/-4.096 V range => 0.125 mV per count; 50 A/V => 0.00625 A/count
constexpr float DEFAULT_ADS_A_PER_COUNT = 0.00625f;
constexpr uint16_t ADS_SAMPLES_PER_CHANNEL = 120;

// -----------------------------------------------------------------------------
// PZEM-004T v3 / Modbus UART Configuration (Step 9)
// -----------------------------------------------------------------------------
constexpr uint8_t PZEM_SLAVE_ADDR = 0x01;
constexpr uint8_t PZEM_RX_PIN = 16;
constexpr uint8_t PZEM_TX_PIN = 17;
constexpr uint32_t PZEM_BAUD = 9600;

// -----------------------------------------------------------------------------
// NTP Time Sync (optional; falls back to millis() if offline)
// -----------------------------------------------------------------------------
#define NTP_SERVER "pool.ntp.org"
constexpr long GMT_OFFSET_SEC = 19800; // UTC+5:30 (IST)
constexpr int DAYLIGHT_OFFSET_SEC = 0;
