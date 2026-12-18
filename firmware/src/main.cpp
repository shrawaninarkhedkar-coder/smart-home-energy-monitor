#include <Arduino.h>
#include <ArduinoJson.h>
#include <ArduinoOTA.h>
#include <Preferences.h>
#include <PubSubClient.h>
#include <WiFi.h>
#include <time.h>

#include "ads_sampler.h"
#include "config.h"
#include "energy_calc.h"
#include "pzem_modbus.h"
#include "secrets.h"

namespace {

WiFiClient wifiClient;
PubSubClient mqtt(wifiClient);
Preferences prefs;

ChannelReading channels[NUM_CLAMP_CHANNELS];
AdsSampler adsSampler;
PzemReader pzemReader;
bool adsReady = false;

uint32_t lastReconnectAttemptMs = 0;
uint32_t lastSampleCycleMs = 0;
uint32_t lastPublishMs = 0;
uint32_t lastNvsPersistMs = 0;
String serialCmdBuffer;

constexpr uint32_t RECONNECT_INTERVAL_MS = 5000UL;
constexpr uint32_t NVS_PERSIST_INTERVAL_MS = 300000UL; // 5 minutes to protect flash wear

uint64_t currentTimestamp() {
    time_t now = 0;
    time(&now);
    // If NTP has synced (post-2020 epoch), return Unix seconds; otherwise uptime seconds.
    if (now > 1577836800) {
        return static_cast<uint64_t>(now);
    }
    return static_cast<uint64_t>(millis() / 1000UL);
}

void loadCalibrationAndEnergy() {
    prefs.begin("cal", false);
    for (uint8_t i = 0; i < NUM_CLAMP_CHANNELS; ++i) {
        char calKey[12];
        char whKey[12];
        snprintf(calKey, sizeof(calKey), "cal%u", i + 1);
        snprintf(whKey, sizeof(whKey), "wh%u", i + 1);

        const float defaultCal = (ACTIVE_SENSOR_MODE == SENSOR_MODE_ADS1115)
                                     ? DEFAULT_ADS_A_PER_COUNT
                                     : DEFAULT_CAL_A_PER_COUNT;
        channels[i].calAmpsPerCount = prefs.getFloat(calKey, defaultCal);
        channels[i].whTotal = prefs.getDouble(whKey, 0.0);
    }
}

void saveChannelCalibration(uint8_t idx) {
    char calKey[12];
    snprintf(calKey, sizeof(calKey), "cal%u", idx + 1);
    prefs.putFloat(calKey, channels[idx].calAmpsPerCount);
}

void saveAllEnergyTotals() {
    for (uint8_t i = 0; i < ACTIVE_CLAMP_CHANNELS; ++i) {
        char whKey[12];
        snprintf(whKey, sizeof(whKey), "wh%u", i + 1);
        prefs.putDouble(whKey, channels[i].whTotal);
    }
}

void setupWiFi() {
    WiFi.mode(WIFI_STA);
    WiFi.setHostname("energy-" NODE_ID);
    WiFi.begin(WIFI_SSID, WIFI_PASS);

    Serial.print("[WiFi] Connecting");
    const uint32_t startMs = millis();
    while (WiFi.status() != WL_CONNECTED && (millis() - startMs) < 15000UL) {
        delay(500);
        Serial.print('.');
    }
    if (WiFi.status() == WL_CONNECTED) {
        Serial.printf("\n[WiFi] Connected, IP=%s\n", WiFi.localIP().toString().c_str());
        configTime(GMT_OFFSET_SEC, DAYLIGHT_OFFSET_SEC, NTP_SERVER);
    } else {
        Serial.println("\n[WiFi] Initial connect timed out; will retry in background.");
    }
}

void setupOTA() {
    ArduinoOTA.setHostname("energy-" NODE_ID);
    ArduinoOTA.setPassword(OTA_PASSWORD);
    ArduinoOTA.onStart([]() { Serial.println("[OTA] Update starting..."); });
    ArduinoOTA.onEnd([]() { Serial.println("\n[OTA] Update complete."); });
    ArduinoOTA.onError([](ota_error_t error) {
        Serial.printf("[OTA] Error[%u]\n", static_cast<unsigned>(error));
    });
    ArduinoOTA.begin();
}

bool ensureConnections() {
    if (WiFi.status() != WL_CONNECTED) {
        return false;
    }
    if (mqtt.connected()) {
        return true;
    }
    const uint32_t now = millis();
    if (now - lastReconnectAttemptMs < RECONNECT_INTERVAL_MS) {
        return false;
    }
    lastReconnectAttemptMs = now;

    String clientId = "energy-" + String(NODE_ID) + "-" + String(static_cast<uint32_t>(ESP.getEfuseMac()), HEX);
    bool ok = false;
    if (strlen(MQTT_USER) > 0) {
        ok = mqtt.connect(clientId.c_str(), MQTT_USER, MQTT_PASS);
    } else {
        ok = mqtt.connect(clientId.c_str());
    }
    Serial.printf("[MQTT] Connect %s (state=%d)\n", ok ? "OK" : "FAILED", mqtt.state());
    return ok;
}

void sampleInternalAdcChannel(uint8_t idx, uint32_t elapsedMs) {
    const uint8_t pin = ADC_PINS[idx];
    RmsAccumulator acc(ESP32_ADC_COUNTS * 0.5);

    for (uint16_t s = 0; s < ADC_SAMPLES_PER_WINDOW; ++s) {
        const uint32_t t0 = micros();
        acc.add(static_cast<double>(analogRead(pin)));
        while ((micros() - t0) < ADC_SAMPLE_PERIOD_US) {
            // Busy-wait preserves uniform ~4 kHz sampling cadence across 25 mains cycles.
        }
    }

    ChannelReading& ch = channels[idx];
    ch.lastRmsCounts = acc.rmsCounts();
    float irms = static_cast<float>(ch.lastRmsCounts) * ch.calAmpsPerCount;
    if (irms < CURRENT_NOISE_FLOOR_A) {
        irms = 0.0f;
    }
    ch.irms = irms;
    ch.apparentW = irms * V_NOMINAL;
    ch.whTotal += static_cast<double>(ch.apparentW) * (static_cast<double>(elapsedMs) / 3600000.0);
}

void publishChannelJson(uint8_t idx) {
    if (!mqtt.connected()) {
        return;
    }

    JsonDocument doc;
    doc["Irms"] = roundf(channels[idx].irms * 1000.0f) / 1000.0f;
    doc["apparent_w"] = roundf(channels[idx].apparentW * 10.0f) / 10.0f;
    doc["wh_total"] = round(channels[idx].whTotal * 1000.0) / 1000.0;
    doc["ts"] = currentTimestamp();

    char topic[64];
    snprintf(topic, sizeof(topic), "%s/%s/c%u", MQTT_TOPIC_PREFIX, NODE_ID, idx + 1);

    char payload[256];
    serializeJson(doc, payload, sizeof(payload));
    mqtt.publish(topic, payload, true);
}

void publishPzemJson(const PzemReading& r) {
    if (!mqtt.connected() || !r.valid) {
        return;
    }

    JsonDocument doc;
    doc["voltage_v"] = roundf(r.voltageV * 10.0f) / 10.0f;
    doc["Irms"] = roundf(r.currentA * 1000.0f) / 1000.0f;
    doc["active_w"] = roundf(r.activePowerW * 10.0f) / 10.0f;
    doc["apparent_w"] = roundf((r.voltageV * r.currentA) * 10.0f) / 10.0f;
    doc["pf"] = roundf(r.powerFactor * 100.0f) / 100.0f;
    doc["freq_hz"] = roundf(r.frequencyHz * 10.0f) / 10.0f;
    doc["wh_total"] = r.energyWh;
    doc["ts"] = currentTimestamp();

    char topic[64];
    snprintf(topic, sizeof(topic), "%s/%s/main", MQTT_TOPIC_PREFIX, NODE_ID);

    char payload[320];
    serializeJson(doc, payload, sizeof(payload));
    mqtt.publish(topic, payload, true);
}

void printSerialHelp() {
    Serial.println("\n=== Energy Monitor Calibration CLI ===");
    Serial.println("  status                 - Show channel readings & NVS cal constants");
    Serial.println("  cal <ch> <watts>       - Calibrate channel 1..4 against a known resistive load");
    Serial.println("  setcal <ch> <val>      - Manually set A/count for channel 1..4");
    Serial.println("  resetwh                - Zero all Wh accumulators and save to NVS");
    Serial.println("  help                   - Show this menu\n");
}

void handleSerialCommand(const String& cmdLine) {
    String cmd = cmdLine;
    cmd.trim();
    if (cmd.length() == 0) {
        return;
    }

    if (cmd == "help") {
        printSerialHelp();
        return;
    }
    if (cmd == "status") {
        for (uint8_t i = 0; i < ACTIVE_CLAMP_CHANNELS; ++i) {
            Serial.printf("c%u: Irms=%.3f A, VA=%.1f, Wh=%.3f, rmsCounts=%.2f, cal=%.6f\n",
                          i + 1,
                          channels[i].irms,
                          channels[i].apparentW,
                          channels[i].whTotal,
                          channels[i].lastRmsCounts,
                          channels[i].calAmpsPerCount);
        }
        return;
    }
    if (cmd == "resetwh") {
        for (uint8_t i = 0; i < NUM_CLAMP_CHANNELS; ++i) {
            channels[i].whTotal = 0.0;
        }
        saveAllEnergyTotals();
        Serial.println("[CAL] Energy totals reset and persisted to NVS.");
        return;
    }
    if (cmd.startsWith("cal ")) {
        int chNum = 0;
        float knownWatts = 0.0f;
        if (sscanf(cmd.c_str(), "cal %d %f", &chNum, &knownWatts) == 2 &&
            chNum >= 1 && chNum <= NUM_CLAMP_CHANNELS && knownWatts > 0.0f) {
            const uint8_t idx = static_cast<uint8_t>(chNum - 1);
            if (channels[idx].lastRmsCounts < 1.0) {
                Serial.println("[CAL] Signal too low to calibrate. Ensure load is active.");
                return;
            }
            const float iExpected = knownWatts / V_NOMINAL;
            channels[idx].calAmpsPerCount = iExpected / static_cast<float>(channels[idx].lastRmsCounts);
            saveChannelCalibration(idx);
            Serial.printf("[CAL] c%d calibrated: Iexpected=%.3f A => cal=%.6f A/count (saved)\n",
                          chNum, iExpected, channels[idx].calAmpsPerCount);
        } else {
            Serial.println("[CAL] Usage: cal <1..4> <known_watts>");
        }
        return;
    }
    if (cmd.startsWith("setcal ")) {
        int chNum = 0;
        float newCal = 0.0f;
        if (sscanf(cmd.c_str(), "setcal %d %f", &chNum, &newCal) == 2 &&
            chNum >= 1 && chNum <= NUM_CLAMP_CHANNELS && newCal > 0.0f) {
            const uint8_t idx = static_cast<uint8_t>(chNum - 1);
            channels[idx].calAmpsPerCount = newCal;
            saveChannelCalibration(idx);
            Serial.printf("[CAL] c%d cal set to %.6f A/count (saved)\n", chNum, newCal);
        } else {
            Serial.println("[CAL] Usage: setcal <1..4> <a_per_count>");
        }
        return;
    }

    Serial.printf("[CLI] Unknown command '%s'. Type 'help'.\n", cmd.c_str());
}

void pollSerialCli() {
    while (Serial.available() > 0) {
        const char c = static_cast<char>(Serial.read());
        if (c == '\n' || c == '\r') {
            handleSerialCommand(serialCmdBuffer);
            serialCmdBuffer = "";
        } else if (serialCmdBuffer.length() < 96) {
            serialCmdBuffer += c;
        }
    }
}

} // namespace

void setup() {
    Serial.begin(115200);
    delay(200);
    Serial.println("\n[BOOT] Smart Home Energy Monitor starting...");

    loadCalibrationAndEnergy();

    if (ACTIVE_SENSOR_MODE == SENSOR_MODE_ESP32_ADC) {
        analogReadResolution(12);
        analogSetAttenuation(ADC_11db);
        for (uint8_t i = 0; i < ACTIVE_CLAMP_CHANNELS; ++i) {
            pinMode(ADC_PINS[i], INPUT);
        }
        Serial.printf("[SENSE] ESP32 internal ADC mode (%u active channels)\n", ACTIVE_CLAMP_CHANNELS);
    } else if (ACTIVE_SENSOR_MODE == SENSOR_MODE_ADS1115) {
        adsReady = adsSampler.begin(ADS1115_I2C_ADDR);
        Serial.printf("[SENSE] ADS1115 mode init %s\n", adsReady ? "OK" : "FAILED");
    } else if (ACTIVE_SENSOR_MODE == SENSOR_MODE_PZEM_MODBUS) {
        pzemReader.begin(PZEM_SLAVE_ADDR, PZEM_RX_PIN, PZEM_TX_PIN, PZEM_BAUD);
        Serial.println("[SENSE] PZEM-004T Modbus mode initialized");
    }

    setupWiFi();
    mqtt.setServer(MQTT_HOST, MQTT_PORT);
    mqtt.setBufferSize(512);
    setupOTA();
    printSerialHelp();

    lastSampleCycleMs = millis();
    lastPublishMs = millis();
    lastNvsPersistMs = millis();
}

void loop() {
    ArduinoOTA.handle();
    pollSerialCli();

    if (ensureConnections()) {
        mqtt.loop();
    }

    const uint32_t now = millis();
    const uint32_t elapsedMs = now - lastSampleCycleMs;
    if (elapsedMs == 0) {
        return;
    }

    if (ACTIVE_SENSOR_MODE == SENSOR_MODE_ESP32_ADC) {
        lastSampleCycleMs = now;
        for (uint8_t i = 0; i < ACTIVE_CLAMP_CHANNELS; ++i) {
            sampleInternalAdcChannel(i, elapsedMs);
        }
    } else if (ACTIVE_SENSOR_MODE == SENSOR_MODE_ADS1115 && adsReady) {
        lastSampleCycleMs = now;
        for (uint8_t i = 0; i < ACTIVE_CLAMP_CHANNELS; ++i) {
            adsSampler.sampleChannel(i, ADS_SAMPLES_PER_CHANNEL, V_NOMINAL,
                                     CURRENT_NOISE_FLOOR_A, elapsedMs, channels[i]);
        }
    }

    if (now - lastPublishMs >= PUBLISH_INTERVAL_MS) {
        lastPublishMs = now;
        if (ACTIVE_SENSOR_MODE == SENSOR_MODE_PZEM_MODBUS) {
            const PzemReading r = pzemReader.read();
            publishPzemJson(r);
        } else {
            for (uint8_t i = 0; i < ACTIVE_CLAMP_CHANNELS; ++i) {
                publishChannelJson(i);
            }
        }
    }

    if (ACTIVE_SENSOR_MODE != SENSOR_MODE_PZEM_MODBUS &&
        (now - lastNvsPersistMs >= NVS_PERSIST_INTERVAL_MS)) {
        lastNvsPersistMs = now;
        saveAllEnergyTotals();
    }
}
