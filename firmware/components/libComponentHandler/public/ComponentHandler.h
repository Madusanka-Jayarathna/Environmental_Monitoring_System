// Copyright (c) 2026 Madusanka Jayarathna. All rights reserved.
// Use of this source code is governed by the MIT license.

#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include "components/libUtils/public/defines.h"

struct i2c_master_bus_t;
using i2c_master_bus_handle_t = i2c_master_bus_t*;

struct adc_oneshot_unit_ctx_t;
using adc_oneshot_unit_handle_t = adc_oneshot_unit_ctx_t*;

struct QueueDefinition;
typedef struct QueueDefinition* QueueHandle_t;

namespace FIRMWARE {

struct metric_t {
    char  key[16];
    float value;
};

struct reading_t {
    static constexpr size_t kMaxMetrics = 12;

    uint32_t seq;
    uint32_t timestamp_ms;
    int64_t  epoch_s;
    uint32_t flags;
    float    score;
    uint8_t  metricCount;
    metric_t metrics[kMaxMetrics];

    bool addMetric(const char *key, float value) {
        if (metricCount >= kMaxMetrics || key == nullptr) {
            return false;
        }
        std::strncpy(metrics[metricCount].key, key, sizeof(metrics[metricCount].key) - 1);
        metrics[metricCount].key[sizeof(metrics[metricCount].key) - 1] = '\0';
        metrics[metricCount].value = value;
        ++metricCount;
        return true;
    }

    float getMetric(const char *key, float fallback = 0.0f) const {
        if (key == nullptr) {
            return fallback;
        }
        for (uint8_t i = 0; i < metricCount; ++i) {
            if (std::strcmp(metrics[i].key, key) == 0) {
                return metrics[i].value;
            }
        }
        return fallback;
    }
};

class ComponentHandler {
public:
    struct Option {
        Option() = default;
        bool        _serialRun        = false;
        size_t      _maxRingFileBytes = MAX_FILE_SIZE;
        const char *_wifiSsid         = WIFI_SSID;
        const char *_wifiPassword     = WIFI_PASSWORD;
        const char *_mqttBrokerURL    = MQTT_BROKER_URL; 
        const char *_nodeId           = MQTT_NODE;
        uint8_t     _oledAddress      = OLED_ADDR;
    };

public:
    void run();
    Option& opt() { return _opt; }
    const Option& opt() const { return _opt; }

private:
    bool initI2CConnection();
    bool initADC();
    bool initNVS();

    static void sensorTask(void *pvParameters);
    static void storageTask(void *pvParameters);
    static void wifiTask(void *pvParameters);
    static void commTask(void *pvParameters);
    static void inferenceTask(void *pvParameters);
    static void displayTask(void *pvParameters);

private:
    i2c_master_bus_handle_t         _i2cBusHandle = nullptr;
    adc_oneshot_unit_handle_t       _adcHandle    = nullptr;
    QueueHandle_t                   _sensorQueue  = nullptr;
    QueueHandle_t                   _inferenceQueue = nullptr;
    QueueHandle_t                   _publishQueue = nullptr;
    Option                          _opt;
};

} // namespace FIRMWARE
