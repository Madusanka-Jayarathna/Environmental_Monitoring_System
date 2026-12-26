// Copyright (c) 2026 Madusanka Jayarathna. All rights reserved.
// Use of this source code is governed by the MIT license.

#pragma once

#include <cstddef>
#include <cstdint>

namespace FIRMWARE {
namespace NETWORK {

class MqttClient;

struct DeviceStatusSnapshot {
    bool     airSensorOk      = true;
    bool     moistureSensorOk = true;
    bool     sdCardOk         = false;
    bool     wifiOk           = false;
    bool     cloudServerOk    = false;
    const char *storageLabel  = "SPIFFS";
    uint32_t buffered         = 0;
    uint32_t uptimeSec        = 0;
};

using StatusCallback = DeviceStatusSnapshot (*)(void *ctx);

class ConfigHttpServer {
public:
    ConfigHttpServer() = default;
    ~ConfigHttpServer();

    ConfigHttpServer(const ConfigHttpServer &) = delete;
    ConfigHttpServer &operator=(const ConfigHttpServer &) = delete;

    bool start(MqttClient *mqttClient);
    void setStatusCallback(StatusCallback cb, void *ctx);
    void stop();

private:
    MqttClient    *_mqttClient = nullptr;
    StatusCallback _statusCb   = nullptr;
    void          *_statusCtx  = nullptr;
    void          *_server     = nullptr;
};

} // namespace NETWORK
} // namespace FIRMWARE
