// Copyright (c) 2026 Madusanka Jayarathna. All rights reserved.
// Use of this source code is governed by the MIT license.

#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "mqtt_client.h"
#include "components/libNetwork/public/MqttClient.h"

namespace FIRMWARE {
namespace NETWORK {

struct MqttClientImpl {
    static constexpr size_t     kMaxPipelineBatch   = 16;

    MqttClient::Option          _opt{};
    char                        _brokerUri[128]     = {};
    esp_mqtt_client_handle_t    _client = nullptr;
    SemaphoreHandle_t           _pubackSem = nullptr;
    SemaphoreHandle_t           _batchDoneSem = nullptr;
    portMUX_TYPE                _batchLock          = portMUX_INITIALIZER_UNLOCKED;
    int                         _batchMsgIds[kMaxPipelineBatch] = {};
    bool                        _batchAcked[kMaxPipelineBatch]  = {};
    size_t                      _batchSize          = 0;
    size_t                      _batchPending       = 0;
    bool                        _batchActive        = false;
    std::atomic<bool>           _connected{false};
    std::atomic<bool>           _started{false};
    std::atomic<uint32_t>       _connectCount{0};
    std::atomic<int>            _pendingMsgId{-1};
    std::atomic<int>            _lastAckedMsgId{-1};
    uint32_t                    _currentBackoffMs   = 1000;
    int64_t                     _nextReconnectUs    = 0;
    bool                        _backoffScheduled   = false;

    static void onMqttEvent(void *handlerArgs, esp_event_base_t base, int32_t eventId, void *eventData);
};

} // namespace NETWORK
} // namespace FIRMWARE
