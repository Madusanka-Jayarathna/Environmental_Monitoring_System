// Copyright (c) 2026 Madusanka Jayarathna. All rights reserved.
// Use of this source code is governed by the MIT license.

#pragma once

namespace FIRMWARE {
namespace NETWORK {

class MqttClient;

class ConfigHttpServer {
public:
    ConfigHttpServer() = default;
    ~ConfigHttpServer();

    ConfigHttpServer(const ConfigHttpServer &) = delete;
    ConfigHttpServer &operator=(const ConfigHttpServer &) = delete;

    bool start(MqttClient *mqttClient);
    void stop();

private:
    MqttClient *_mqttClient = nullptr;
    void       *_server     = nullptr;
};

} // namespace NETWORK
} // namespace FIRMWARE
