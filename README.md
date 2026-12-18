# Smart Home Energy Monitoring System

Non-invasive, local-first IoT energy monitor built with **ESP32-DevKitC**, **SCT-013-050** current clamps, **Eclipse Mosquitto**, **Telegraf**, **InfluxDB v2**, **Grafana**, and **Home Assistant**.

## Architecture

```mermaid
flowchart LR
    CT["SCT-013-050 Clamps (50A / 1V)"] --> AFE["1.65V Mid-Bias + RC Filter"]
    AFE --> ESP["ESP32-DevKitC (RMS + NVS Cal + OTA)"]
    ESP -->|"MQTT: home/energy/node1/c1..c4"| MQTT["Eclipse Mosquitto (:1883)"]
    MQTT --> TEL["Telegraf (mqtt_consumer)"]
    TEL --> INF["InfluxDB v2 (:8086)"]
    INF --> GRAF["Grafana (:3000)"]
    MQTT --> HA["Home Assistant (:8123)"]
```

## Project Structure

```text
smart-home-energy-monitor/
├── docker-compose.yml                  # Mosquitto, InfluxDB v2, Telegraf, Grafana, Home Assistant
├── .env.example                        # Environment variables template for Docker services
├── firmware/                           # PlatformIO ESP32 project
│   ├── platformio.ini                  # Dependencies & OTA upload settings
│   ├── include/
│   │   ├── config.h                    # Sensor backend selection, pins, sampling, nominal 230 V
│   │   ├── secrets.h.example           # Wi-Fi, MQTT, and OTA credentials template
│   │   ├── energy_calc.h               # Single-pass RMS accumulator with dynamic DC removal
│   │   ├── ads_sampler.h               # Step 7: ADS1115 16-bit ADC backend
│   │   └── pzem_modbus.h               # Step 9: PZEM-004T v3 / RS-485 Modbus true power backend
│   └── src/
│       ├── main.cpp                    # Sampling loop, NVS calibration CLI, MQTT, OTA
│       ├── ads_sampler.cpp
│       └── pzem_modbus.cpp
├── mosquitto/config/mosquitto.conf     # MQTT broker config
├── telegraf/telegraf.conf              # MQTT -> InfluxDB v2 ingestion & topic tag parsing
├── grafana/provisioning/               # Pre-configured InfluxDB datasource & dashboard
├── homeassistant/
│   ├── configuration.yaml              # MQTT sensors (c1..c4 + optional main) & utility_meter
│   └── automations.yaml                # Standby, appliance cycle-complete & peak load alerts
└── tools/mqtt_simulator.py             # Pure-Python simulator for testing without hardware
```

## Safety First

- **Never touch exposed mains wiring.** Use split-core non-invasive current clamps (`SCT-013-050`) snapped around a **single insulated live conductor** (never both live and neutral together).
- **True-power upgrades (`PZEM-004T v3` or DIN RS-485 meters)** require mains connections and **must be installed by a qualified electrician**; connect the ESP32 only to the isolated low-voltage UART/RS-485 side.
- House the ESP32 and analog front-end inside a labeled enclosure with strain reliefs/grommets.

## Bill of Materials (Starter)

- 1x ESP32-DevKitC
- 1–4x SCT-013-050 current clamps (50 A / 1 V built-in burden)
- Per channel analog front-end: 2x `10 kΩ` (1.65 V divider), 1x `100 kΩ` series resistor, 1x `100 Ω` bleed resistor, 1x `10 µF` decoupling cap, 1x `0.1 µF` anti-alias filter cap, 3.5 mm jack
- 5 V USB power supply
- Optional upgrades: `ADS1115` 16-bit I2C ADC (Step 7) or `PZEM-004T v3` / `SDM120` RS-485 meter (Step 9)

### Low-Voltage Analog Front-End Wiring (Per Channel)

- `3.3 V` -> `10 kΩ` -> **Bias Node (~1.65 V)** -> `10 kΩ` -> `GND`
- **Bias Node** -> `10 µF` -> `GND`
- Clamp jack sleeve -> **Bias Node**; Clamp jack tip -> `100 kΩ` -> **ESP32 ADC1 pin** (`GPIO34` for `c1`, `GPIO35` for `c2`, `GPIO32` for `c3`, `GPIO33` for `c4`)
- **ESP32 ADC pin** -> `0.1 µF` -> `GND` (low-pass filter) and `100 Ω` bleed resistor as specified in your circuit protection layout.

## 1. Run the Backend Stack (Docker)

1. Copy `.env.example` to `.env` and update passwords/tokens:
   ```bash
   cp .env.example .env
   ```
2. Start all services:
   ```bash
   docker compose up -d
   ```
3. Access the UIs:
   - **Grafana**: `http://localhost:3000` (auto-provisioned *Smart Home Energy Monitor* dashboard)
   - **InfluxDB v2**: `http://localhost:8086`
   - **Home Assistant**: `http://localhost:8123` (complete initial onboarding, then go to *Settings -> Devices & Services -> Add Integration -> MQTT* and point it to `mosquitto`, port `1883`)
   - **Mosquitto MQTT**: `localhost:1883`

## 2. Test Without Hardware (Optional)

Run the included zero-dependency Python simulator to stream realistic `c1..c4` data into Mosquitto:

```bash
python tools/mqtt_simulator.py --host 127.0.0.1 --node node1
```

You should see live metrics appear in Grafana and Home Assistant within a few seconds.

## 3. Build, Flash, and Calibrate the ESP32 Firmware

1. Edit [`firmware/include/secrets.h`](firmware/include/secrets.h) with your Wi-Fi SSID/password and the LAN IP of your Docker host (`MQTT_HOST`).
2. Review [`firmware/include/config.h`](firmware/include/config.h):
   - Set `ACTIVE_CLAMP_CHANNELS` (`1` to `4`).
   - Switch `ACTIVE_SENSOR_MODE` between `SENSOR_MODE_ESP32_ADC` (default), `SENSOR_MODE_ADS1115`, or `SENSOR_MODE_PZEM_MODBUS`.
3. Build and upload with PlatformIO:
   ```bash
   cd firmware
   pio run --target upload
   pio device monitor -b 115200
   ```
4. **Calibrate against a known resistive load** (e.g., 1000 W heater or 60 W bulb on Channel 1) via the USB Serial Monitor:
   ```text
   status
   cal 1 1000
   ```
   The firmware computes `I_expected = 1000 / 230`, adjusts `calAmpsPerCount`, and saves it to ESP32 NVS (`Preferences`).
5. **OTA Updates (Step 10)**: After the first USB flash, uncomment `upload_protocol = espota` in [`firmware/platformio.ini`](firmware/platformio.ini) to push future updates over Wi-Fi.

## 4. Validation Checklist

- Compare daily `wh_total` against a reference smart plug or utility meter:
  - Target error **<= 5–8%** for non-invasive clamps (apparent power, `V_NOMINAL = 230 V`).
  - Target error **<= 2%** with true-power metering (`PZEM-004T v3` / DIN RS-485).
- Verify backups of `./mosquitto/data`, `./influxdb/data`, `./grafana/data`, and `./homeassistant`.
