#include "pzem_modbus.h"
#include <ModbusMaster.h>

namespace {
ModbusMaster pzemNode;
}

void PzemReader::begin(uint8_t slaveAddr, uint8_t rxPin, uint8_t txPin, uint32_t baud) {
    slaveAddr_ = slaveAddr;
    Serial2.begin(baud, SERIAL_8N1, rxPin, txPin);
    pzemNode.begin(slaveAddr_, Serial2);
}

PzemReading PzemReader::read() {
    PzemReading out;
    // PZEM-004T v3 exposes 10 input registers starting at 0x0000.
    const uint8_t rc = pzemNode.readInputRegisters(0x0000, 10);
    if (rc != pzemNode.ku8MBSuccess) {
        return out;
    }

    const uint32_t rawCurrent = (static_cast<uint32_t>(pzemNode.getResponseBuffer(2)) << 16) |
                                pzemNode.getResponseBuffer(1);
    const uint32_t rawPower = (static_cast<uint32_t>(pzemNode.getResponseBuffer(4)) << 16) |
                              pzemNode.getResponseBuffer(3);
    const uint32_t rawEnergy = (static_cast<uint32_t>(pzemNode.getResponseBuffer(6)) << 16) |
                               pzemNode.getResponseBuffer(5);

    out.voltageV = pzemNode.getResponseBuffer(0) / 10.0f;
    out.currentA = rawCurrent / 1000.0f;
    out.activePowerW = rawPower / 10.0f;
    out.energyWh = static_cast<double>(rawEnergy);
    out.frequencyHz = pzemNode.getResponseBuffer(7) / 10.0f;
    out.powerFactor = pzemNode.getResponseBuffer(8) / 100.0f;
    out.valid = true;
    return out;
}
