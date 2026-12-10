// Copyright (c) 2026 Madusanka Jayarathna. All rights reserved.
// Use of this source code is governed by the MIT license.

#pragma once

#include <cstdint>

struct i2c_master_bus_t;
using i2c_master_bus_handle_t = i2c_master_bus_t*;

namespace FIRMWARE {
namespace DISPLAY {

struct StatusData {
    bool     wifiConnected  = false;
    bool     mqttConnected  = false;
    bool     replaying      = false;
    uint32_t bufferedCount  = 0;     // storage.unackedCount()
    uint32_t latestSeq      = 0;
    float    temp           = 0.0f;
    float    hum            = 0.0f;
    float    pressure       = 0.0f;
    float    moisture       = 0.0f;
    bool     anomalyActive  = false;
    float    anomalyScore   = 0.0f;
};

class OledDisplay {
public:
    struct Option {
        Option() = default;
        uint8_t  _i2cAddress = 0x3C;
        uint32_t _sclSpeedHz = 400000;
        uint16_t _width      = 128;
        uint16_t _height     = 64;
    };

public:
    OledDisplay() = default;
    ~OledDisplay();

    OledDisplay(const OledDisplay &) = delete;
    OledDisplay &operator=(const OledDisplay &) = delete;

    Option &opt() { return _opt; }
    const Option &opt() const { return _opt; }

    bool init(i2c_master_bus_handle_t i2cBusHandle);
    void renderStatus(const StatusData &status);
    void clear();

private:
    void drawChar(int x, int y, char c, bool invert);
    void drawText(int x, int y, const char *text, bool invert = false);
    void fillRect(int x, int y, int w, int h, bool on);
    void drawHLine(int x, int y, int w, bool on);
    void flush();

private:
    Option   _opt;
    bool     _initialized = false;
    void    *_ioHandle    = nullptr;
    void    *_panelHandle = nullptr;
    uint8_t  _frameBuffer[128 * 64 / 8] = {};
};

} // namespace DISPLAY
} // namespace FIRMWARE
