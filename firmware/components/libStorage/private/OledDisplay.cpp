// Copyright (c) 2026 Madusanka Jayarathna. All rights reserved.
// Use of this source code is governed by the MIT license.

#include "components/libStorage/public/OledDisplay.h"

#include <cinttypes>
#include <cstdio>
#include <cstring>

#include "driver/i2c_master.h"
#include "esp_lcd_io_i2c.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_ssd1306.h"
#include "esp_log.h"

namespace FIRMWARE {
namespace DISPLAY {

namespace {
constexpr const char *TAG = "OledDisplay";

// Compact 5x7 ASCII font (characters 0x20 ' ' through 0x7E '~')
constexpr uint8_t kFont5x7[][5] = {
    {0x00,0x00,0x00,0x00,0x00}, {0x00,0x00,0x5F,0x00,0x00}, {0x00,0x07,0x00,0x07,0x00}, // ' ' ! "
    {0x14,0x7F,0x14,0x7F,0x14}, {0x24,0x2A,0x7F,0x2A,0x12}, {0x23,0x13,0x08,0x64,0x62}, // # $ %
    {0x36,0x49,0x55,0x22,0x50}, {0x00,0x05,0x03,0x00,0x00}, {0x00,0x1C,0x22,0x41,0x00}, // & ' (
    {0x00,0x41,0x22,0x1C,0x00}, {0x14,0x08,0x3E,0x08,0x14}, {0x08,0x08,0x3E,0x08,0x08}, // ) * +
    {0x00,0x50,0x30,0x00,0x00}, {0x08,0x08,0x08,0x08,0x08}, {0x00,0x60,0x60,0x00,0x00}, // , - .
    {0x20,0x10,0x08,0x04,0x02}, {0x3E,0x51,0x49,0x45,0x3E}, {0x00,0x42,0x7F,0x40,0x00}, // / 0 1
    {0x42,0x61,0x51,0x49,0x46}, {0x21,0x41,0x45,0x4B,0x31}, {0x18,0x14,0x12,0x7F,0x10}, // 2 3 4
    {0x27,0x45,0x45,0x45,0x39}, {0x3C,0x4A,0x49,0x49,0x30}, {0x01,0x71,0x09,0x05,0x03}, // 5 6 7
    {0x36,0x49,0x49,0x49,0x36}, {0x06,0x49,0x49,0x29,0x1E}, {0x00,0x36,0x36,0x00,0x00}, // 8 9 :
    {0x00,0x56,0x36,0x00,0x00}, {0x08,0x14,0x22,0x41,0x00}, {0x14,0x14,0x14,0x14,0x14}, // ; < =
    {0x00,0x41,0x22,0x14,0x08}, {0x02,0x01,0x51,0x09,0x06}, {0x32,0x49,0x79,0x41,0x3E}, // > ? @
    {0x7E,0x11,0x11,0x11,0x7E}, {0x7F,0x49,0x49,0x49,0x36}, {0x3E,0x41,0x41,0x41,0x22}, // A B C
    {0x7F,0x41,0x41,0x22,0x1C}, {0x7F,0x49,0x49,0x49,0x41}, {0x7F,0x09,0x09,0x09,0x01}, // D E F
    {0x3E,0x41,0x49,0x49,0x7A}, {0x7F,0x08,0x08,0x08,0x7F}, {0x00,0x41,0x7F,0x41,0x00}, // G H I
    {0x20,0x40,0x41,0x3F,0x01}, {0x7F,0x08,0x14,0x22,0x41}, {0x7F,0x40,0x40,0x40,0x40}, // J K L
    {0x7F,0x02,0x0C,0x02,0x7F}, {0x7F,0x04,0x08,0x10,0x7F}, {0x3E,0x41,0x41,0x41,0x3E}, // M N O
    {0x7F,0x09,0x09,0x09,0x06}, {0x3E,0x41,0x51,0x21,0x5E}, {0x7F,0x09,0x19,0x29,0x46}, // P Q R
    {0x46,0x49,0x49,0x49,0x31}, {0x01,0x01,0x7F,0x01,0x01}, {0x3F,0x40,0x40,0x40,0x3F}, // S T U
    {0x1F,0x20,0x40,0x20,0x1F}, {0x3F,0x40,0x38,0x40,0x3F}, {0x63,0x14,0x08,0x14,0x63}, // V W X
    {0x07,0x08,0x70,0x08,0x07}, {0x61,0x51,0x49,0x45,0x43}, {0x00,0x7F,0x41,0x41,0x00}, // Y Z [
    {0x02,0x04,0x08,0x10,0x20}, {0x00,0x41,0x41,0x7F,0x00}, {0x04,0x02,0x01,0x02,0x04}, // \ ] ^
    {0x40,0x40,0x40,0x40,0x40}, {0x00,0x01,0x02,0x04,0x00}, {0x20,0x54,0x54,0x54,0x78}, // _ ` a
    {0x7F,0x48,0x44,0x44,0x38}, {0x38,0x44,0x44,0x44,0x20}, {0x38,0x44,0x44,0x48,0x7F}, // b c d
    {0x38,0x54,0x54,0x54,0x18}, {0x08,0x7E,0x09,0x01,0x02}, {0x0C,0x52,0x52,0x52,0x3E}, // e f g
    {0x7F,0x08,0x04,0x04,0x78}, {0x00,0x44,0x7D,0x40,0x00}, {0x20,0x40,0x44,0x3D,0x00}, // h i j
    {0x7F,0x10,0x28,0x44,0x00}, {0x00,0x41,0x7F,0x40,0x00}, {0x7C,0x04,0x18,0x04,0x78}, // k l m
    {0x7C,0x08,0x04,0x04,0x78}, {0x38,0x44,0x44,0x44,0x38}, {0x7C,0x14,0x14,0x14,0x08}, // n o p
    {0x08,0x14,0x14,0x18,0x7C}, {0x7C,0x08,0x04,0x04,0x08}, {0x48,0x54,0x54,0x54,0x20}, // q r s
    {0x04,0x3F,0x44,0x40,0x20}, {0x3C,0x40,0x40,0x20,0x7C}, {0x1C,0x20,0x40,0x20,0x1C}, // t u v
    {0x3C,0x40,0x30,0x40,0x3C}, {0x44,0x28,0x10,0x28,0x44}, {0x0C,0x50,0x50,0x50,0x3C}, // w x y
    {0x44,0x64,0x54,0x4C,0x44}, {0x00,0x08,0x36,0x41,0x00}, {0x00,0x00,0x7F,0x00,0x00}, // z { |
    {0x00,0x41,0x36,0x08,0x00}, {0x08,0x04,0x08,0x10,0x08}                              // } ~
};
} // namespace

OledDisplay::~OledDisplay() {
    if (_panelHandle != nullptr) {
        esp_lcd_panel_del(static_cast<esp_lcd_panel_handle_t>(_panelHandle));
        _panelHandle = nullptr;
    }
    if (_ioHandle != nullptr) {
        esp_lcd_panel_io_del(static_cast<esp_lcd_panel_io_handle_t>(_ioHandle));
        _ioHandle = nullptr;
    }
}

bool
OledDisplay::init(i2c_master_bus_handle_t i2cBusHandle) {
    if (i2cBusHandle == nullptr) {
        ESP_LOGE(TAG, "init - Null I2C bus handle");
        return false;
    }

    esp_lcd_panel_io_handle_t ioHandle = nullptr;
    esp_lcd_panel_io_i2c_config_t ioConfig = {};
    ioConfig.dev_addr            = _opt._i2cAddress;
    ioConfig.scl_speed_hz        = _opt._sclSpeedHz;
    ioConfig.control_phase_bytes = 1;
    ioConfig.dc_bit_offset       = 6;
    ioConfig.lcd_cmd_bits        = 8;
    ioConfig.lcd_param_bits      = 8;

    esp_err_t err = esp_lcd_new_panel_io_i2c(i2cBusHandle, &ioConfig, &ioHandle);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "init - esp_lcd_new_panel_io_i2c(0x%02X) failed: %s",
                 _opt._i2cAddress, esp_err_to_name(err));
        return false;
    }

    esp_lcd_panel_handle_t panelHandle = nullptr;
    esp_lcd_panel_dev_config_t panelConfig = {};
    panelConfig.bits_per_pixel = 1;
    panelConfig.reset_gpio_num = -1;

    esp_lcd_panel_ssd1306_config_t ssd1306Config = {
        .height = static_cast<uint8_t>(_opt._height),
    };
    panelConfig.vendor_config = &ssd1306Config;

    err = esp_lcd_new_panel_ssd1306(ioHandle, &panelConfig, &panelHandle);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "init - esp_lcd_new_panel_ssd1306 failed: %s", esp_err_to_name(err));
        esp_lcd_panel_io_del(ioHandle);
        return false;
    }

    if (esp_lcd_panel_reset(panelHandle) != ESP_OK ||
        esp_lcd_panel_init(panelHandle) != ESP_OK ||
        esp_lcd_panel_mirror(panelHandle, true, true) != ESP_OK ||
        esp_lcd_panel_disp_on_off(panelHandle, true) != ESP_OK) {
        ESP_LOGE(TAG, "init - SSD1306 panel startup sequence failed");
        esp_lcd_panel_del(panelHandle);
        esp_lcd_panel_io_del(ioHandle);
        return false;
    }

    _ioHandle    = ioHandle;
    _panelHandle = panelHandle;
    _initialized = true;

    clear();
    drawText(10, 20, "EDGE-FIRST NODE");
    drawText(10, 34, "INITIALIZING...");
    flush();

    ESP_LOGI(TAG, "init - SSD1306 OLED ready at I2C 0x%02X (%ux%u)",
             _opt._i2cAddress, _opt._width, _opt._height);
    return true;
}

void
OledDisplay::clear() {
    std::memset(_frameBuffer, 0, sizeof(_frameBuffer));
}

void
OledDisplay::fillRect(int x, int y, int w, int h, bool on) {
    for (int py = y; py < y + h; ++py) {
        if (py < 0 || py >= static_cast<int>(_opt._height)) continue;
        const int page = py / 8;
        const uint8_t bitMask = static_cast<uint8_t>(1U << (py % 8));
        for (int px = x; px < x + w; ++px) {
            if (px < 0 || px >= static_cast<int>(_opt._width)) continue;
            const size_t idx = static_cast<size_t>(page * _opt._width + px);
            if (on) {
                _frameBuffer[idx] |= bitMask;
            } else {
                _frameBuffer[idx] &= ~bitMask;
            }
        }
    }
}

void
OledDisplay::drawHLine(int x, int y, int w, bool on) {
    fillRect(x, y, w, 1, on);
}

void
OledDisplay::drawChar(int x, int y, char c, bool invert) {
    if (c < 0x20 || c > 0x7E) {
        c = '?';
    }
    const uint8_t *glyph = kFont5x7[static_cast<size_t>(c - 0x20)];
    for (int col = 0; col < 5; ++col) {
        const uint8_t colBits = glyph[col];
        for (int row = 0; row < 7; ++row) {
            const bool pixelOn = ((colBits >> row) & 0x01U) != 0;
            fillRect(x + col, y + row, 1, 1, invert ? !pixelOn : pixelOn);
        }
    }
}

void
OledDisplay::drawText(int x, int y, const char *text, bool invert) {
    if (text == nullptr) return;
    int cursorX = x;
    for (size_t i = 0; text[i] != '\0'; ++i) {
        if (cursorX + 6 > static_cast<int>(_opt._width)) {
            break;
        }
        if (invert) {
            fillRect(cursorX - 1, y - 1, 7, 9, true);
        }
        drawChar(cursorX, y, text[i], invert);
        cursorX += 6;
    }
}

void
OledDisplay::flush() {
    if (!_initialized || _panelHandle == nullptr) {
        return;
    }
    esp_lcd_panel_draw_bitmap(
        static_cast<esp_lcd_panel_handle_t>(_panelHandle),
        0, 0,
        _opt._width, _opt._height,
        _frameBuffer
    );
}

void
OledDisplay::renderStatus(const StatusData &status) {
    if (!_initialized) {
        return;
    }

    clear();
    char line[32];

    // Row 0 (y=0): Wi-Fi & MQTT link states
    std::snprintf(line, sizeof(line), "WIFI:%-3s MQTT:%-3s",
                  status.wifiConnected ? "OK" : "OFF",
                  status.mqttConnected ? "OK" : "OFF");
    drawText(0, 0, line);
    drawHLine(0, 10, 128, true);

    // Row 1 (y=14): Store-and-forward buffered count (demo gold counter)
    if (status.replaying && status.bufferedCount > 0) {
        std::snprintf(line, sizeof(line), "BUF:%" PRIu32 " [REPLAY]", status.bufferedCount);
    } else {
        std::snprintf(line, sizeof(line), "BUF:%" PRIu32 " (%s)",
                      status.bufferedCount,
                      status.bufferedCount == 0 ? "SYNCED" : "QUEUED");
    }
    drawText(0, 14, line);

    // Row 2 (y=26): Live sensor summary (21 chars max at 6px/char on 128px width)
    std::snprintf(line, sizeof(line), "T:%.0f H:%.0f P:%.0f M:%.0f",
                  status.temp, status.hum, status.pressure, status.moisture);
    drawText(0, 26, line);

    // Bottom zone (y=38..63): Live Anomaly Banner vs Normal Status
    if (status.anomalyActive) {
        fillRect(0, 38, 128, 26, true); // Solid white banner background
        drawText(6, 41, "!! ANOMALY ALERT !!", true);
        std::snprintf(line, sizeof(line), "SEQ:%" PRIu32 " SCR:%.3f",
                      status.latestSeq, status.anomalyScore);
        drawText(6, 52, line, true);
    } else {
        drawHLine(0, 38, 128, true);
        std::snprintf(line, sizeof(line), "STATUS: NORMAL");
        drawText(0, 42, line);
        std::snprintf(line, sizeof(line), "SEQ:#%" PRIu32, status.latestSeq);
        drawText(0, 53, line);
    }

    flush();
}

} // namespace DISPLAY
} // namespace FIRMWARE
