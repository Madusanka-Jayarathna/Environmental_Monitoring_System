// Copyright (c) 2026 Madusanka Jayarathna. All rights reserved.
// Use of this source code is governed by the MIT license.

#pragma once

#include <cstddef>
#include <cstdint>
#include "components/libUtils/public/defines.h"

namespace FIRMWARE {
namespace NETWORK {

class MqttClient {
public:
    struct Option {
        Option()                    = default;
        const char  *_mqttBrokerURL = MQTT_BROKER_URL; // Laptop IP on hotspot/LAN
        const char  *_nodeId        = MQTT_NODE;
        const char  *_publishTopic  = "farm/node1/readings";
        uint32_t    _keepaliveSec   = 60;
    };

public:
    MqttClient();
    ~MqttClient();

    MqttClient(const MqttClient &) = delete;
    MqttClient &operator=(const MqttClient &) = delete;

    Option& opt() { return _opt; }
    const Option& opt() const {  return _opt; }
    
    bool init();
    bool start();
    bool stop();
    bool isConnected() const;
    uint32_t connectCount() const;
    void stepReconnectBackoff(bool wifiConnected);
    bool updateBrokerUri(const char *newUri);
    const char *brokerUri() const;

    /**
     * @brief Publish JSON with QoS 1 and block until broker PUBACK arrives (or timeout/disconnect).
     */
    bool publishJsonAndWaitAck(const char *jsonPayload, uint32_t ackTimeoutMs = 3000);

    /**
     * @brief Publish a lightweight retained device status JSON (QoS 0, non-blocking).
     */
    bool publishStatus(const char *statusTopic, const char *jsonPayload);

    /**
     * @brief Pipeline up to 16 QoS 1 JSON payloads back-to-back and wait for PUBACKs.
     * Returns the count of contiguously acked messages starting from index 0.
     */
    size_t publishBatchAndWaitAck(const char *const *payloads, size_t count, uint32_t ackTimeoutMs = 5000);

private:
    Option      _opt;
    void        *_impl = nullptr;
};

} // namespace NETWORK
} // namespace FIRMWARE
