// Copyright (c) 2026 Madusanka Jayarathna. All rights reserved.
// Use of this source code is governed by the MIT license.

#include "components/libNetwork/public/MqttClient.h"
#include "components/libNetwork/private/MqttClientImpl.h"

#include <algorithm>
#include <cstring>

#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/task.h"
#include "nvs.h"
#include "nvs_flash.h"

namespace FIRMWARE {
namespace NETWORK {

namespace {
constexpr const char *TAG = "MqttClient";
constexpr const char *kNvsNetNs = "network";
constexpr const char *kNvsBrokerKey = "broker_uri";
} // namespace

void
MqttClientImpl::onMqttEvent(void *handlerArgs, esp_event_base_t base, int32_t eventId, void *eventData) {
    auto *impl = static_cast<MqttClientImpl *>(handlerArgs);
    auto *event = static_cast<esp_mqtt_event_handle_t>(eventData);
    if (impl == nullptr || event == nullptr) {
        return;
    }

    switch (static_cast<esp_mqtt_event_id_t>(eventId)) {
        case MQTT_EVENT_CONNECTED:
            impl->_connected.store(true);
            impl->_connectCount.fetch_add(1);
            ESP_LOGI(TAG, "MQTT_EVENT_CONNECTED (session #%" PRIu32 ")", impl->_connectCount.load());
            break;

        case MQTT_EVENT_DISCONNECTED:
            impl->_connected.store(false);
            ESP_LOGW(TAG, "MQTT_EVENT_DISCONNECTED");
            break;

        case MQTT_EVENT_PUBLISHED: {
            const int msgId = event->msg_id;
            impl->_lastAckedMsgId.store(msgId);

            bool signalBatch = false;
            portENTER_CRITICAL(&impl->_batchLock);
            if (impl->_batchActive) {
                for (size_t i = 0; i < impl->_batchSize; ++i) {
                    if (impl->_batchMsgIds[i] == msgId && !impl->_batchAcked[i]) {
                        impl->_batchAcked[i] = true;
                        if (impl->_batchPending > 0) {
                            --impl->_batchPending;
                        }
                        if (impl->_batchPending == 0) {
                            signalBatch = true;
                        }
                        break;
                    }
                }
            }
            portEXIT_CRITICAL(&impl->_batchLock);

            if (signalBatch && impl->_batchDoneSem != nullptr) {
                xSemaphoreGive(impl->_batchDoneSem);
            }
            if (impl->_pubackSem != nullptr && msgId == impl->_pendingMsgId.load()) {
                xSemaphoreGive(impl->_pubackSem);
            }
            break;
        }

        case MQTT_EVENT_ERROR:
            ESP_LOGE(TAG, "MQTT_EVENT_ERROR (type=%d)", event->error_handle ? event->error_handle->error_type : -1);
            break;

        default:
            break;
    }
}

MqttClient::MqttClient() = default;

MqttClient::~MqttClient() {
    auto *impl = static_cast<MqttClientImpl *>(_impl);
    if (impl != nullptr) {
        if (impl->_client != nullptr) {
            esp_mqtt_client_stop(impl->_client);
            esp_mqtt_client_destroy(impl->_client);
        }
        if (impl->_pubackSem != nullptr) {
            vSemaphoreDelete(impl->_pubackSem);
        }
        if (impl->_batchDoneSem != nullptr) {
            vSemaphoreDelete(impl->_batchDoneSem);
        }
        delete impl;
        _impl = nullptr;
    }
}

bool
MqttClient::init() {
    auto *impl = new MqttClientImpl();
    impl->_opt = _opt;
    impl->_pubackSem = xSemaphoreCreateBinary();
    impl->_batchDoneSem = xSemaphoreCreateBinary();
    if (impl->_pubackSem == nullptr || impl->_batchDoneSem == nullptr) {
        if (impl->_pubackSem != nullptr) vSemaphoreDelete(impl->_pubackSem);
        if (impl->_batchDoneSem != nullptr) vSemaphoreDelete(impl->_batchDoneSem);
        delete impl;
        return false;
    }

    // Check NVS for a dynamically saved broker URI; fall back to compile-time option
    std::strncpy(impl->_brokerUri, _opt._mqttBrokerURL ? _opt._mqttBrokerURL : "", sizeof(impl->_brokerUri) - 1);
    impl->_brokerUri[sizeof(impl->_brokerUri) - 1] = '\0';

    nvs_handle_t nvsHandle = 0;
    if (nvs_open(kNvsNetNs, NVS_READONLY, &nvsHandle) == ESP_OK) {
        size_t len = sizeof(impl->_brokerUri);
        if (nvs_get_str(nvsHandle, kNvsBrokerKey, impl->_brokerUri, &len) == ESP_OK && impl->_brokerUri[0] != '\0') {
            ESP_LOGI(TAG, "Loaded broker URI from NVS: %s", impl->_brokerUri);
        }
        nvs_close(nvsHandle);
    }

    esp_mqtt_client_config_t mqttCfg = {};
    mqttCfg.broker.address.uri                  = impl->_brokerUri;
    mqttCfg.session.keepalive                   = static_cast<int>(_opt._keepaliveSec);
    mqttCfg.network.reconnect_timeout_ms        = 2000;
    mqttCfg.network.timeout_ms                  = 3000;

    impl->_client = esp_mqtt_client_init(&mqttCfg);
    if (impl->_client == nullptr) {
        ESP_LOGE(TAG, "init - Failed to initialize esp_mqtt_client");
        vSemaphoreDelete(impl->_pubackSem);
        delete impl;
        return false;
    }

    if (esp_mqtt_client_register_event(impl->_client, MQTT_EVENT_ANY,
                                       &MqttClientImpl::onMqttEvent, impl) != ESP_OK) {
        ESP_LOGE(TAG, "init - Failed to register MQTT event handler");
        esp_mqtt_client_destroy(impl->_client);
        vSemaphoreDelete(impl->_pubackSem);
        delete impl;
        return false;
    }

    _impl = impl;
    ESP_LOGI(TAG, "init - MqttClient configured for %s (topic=%s)",
             impl->_brokerUri, _opt._publishTopic);
    return true;
}

bool
MqttClient::start() {
    auto *impl = static_cast<MqttClientImpl *>(_impl);
    if (impl == nullptr || impl->_client == nullptr) {
        return false;
    }
    if (impl->_started.exchange(true)) {
        return true;
    }
    const esp_err_t err = esp_mqtt_client_start(impl->_client);
    if (err != ESP_OK) {
        impl->_started.store(false);
        ESP_LOGE(TAG, "start - esp_mqtt_client_start failed: %s", esp_err_to_name(err));
        return false;
    }
    return true;
}

bool
MqttClient::stop() {
    auto *impl = static_cast<MqttClientImpl *>(_impl);
    if (impl == nullptr || impl->_client == nullptr) {
        return false;
    }
    if (!impl->_started.exchange(false)) {
        return true;
    }
    impl->_connected.store(false);
    return esp_mqtt_client_stop(impl->_client) == ESP_OK;
}

bool
MqttClient::isConnected() const {
    auto *impl = static_cast<MqttClientImpl *>(_impl);
    return (impl != nullptr) && impl->_connected.load();
}

uint32_t
MqttClient::connectCount() const {
    auto *impl = static_cast<MqttClientImpl *>(_impl);
    return (impl != nullptr) ? impl->_connectCount.load() : 0;
}

bool
MqttClient::publishJsonAndWaitAck(const char *jsonPayload, uint32_t ackTimeoutMs) {
    auto *impl = static_cast<MqttClientImpl *>(_impl);
    if (impl == nullptr || impl->_client == nullptr || !impl->_connected.load() || jsonPayload == nullptr) {
        return false;
    }

    // Drain any stale semaphore token before publishing
    xSemaphoreTake(impl->_pubackSem, 0);
    impl->_lastAckedMsgId.store(-1);

    const int msgId = esp_mqtt_client_publish(
        impl->_client,
        _opt._publishTopic,
        jsonPayload,
        0,    // 0 = compute length automatically via strlen
        1,    // QoS 1 (at-least-once)
        0     // retain = 0
    );

    if (msgId < 0) {
        return false;
    }

    impl->_pendingMsgId.store(msgId);

    // Handle race where PUBACK arrived immediately inside esp_mqtt_client_publish
    if (impl->_lastAckedMsgId.load() == msgId) {
        impl->_pendingMsgId.store(-1);
        return true;
    }

    const bool acked = (xSemaphoreTake(impl->_pubackSem, pdMS_TO_TICKS(ackTimeoutMs)) == pdTRUE);
    impl->_pendingMsgId.store(-1);
    return acked;
}

bool
MqttClient::publishStatus(const char *statusTopic, const char *jsonPayload) {
    auto *impl = static_cast<MqttClientImpl *>(_impl);
    if (impl == nullptr || impl->_client == nullptr || !impl->_connected.load() ||
        statusTopic == nullptr || jsonPayload == nullptr) {
        return false;
    }
    const int msgId = esp_mqtt_client_publish(
        impl->_client,
        statusTopic,
        jsonPayload,
        0,    // auto length via strlen
        0,    // QoS 0 (non-blocking, does not interfere with QoS 1 puback tracking)
        1     // retain = 1 so backend gets latest snapshot immediately on reconnect
    );
    return msgId >= 0;
}

size_t
MqttClient::publishBatchAndWaitAck(const char *const *payloads, size_t count, uint32_t ackTimeoutMs) {
    auto *impl = static_cast<MqttClientImpl *>(_impl);
    if (impl == nullptr || impl->_client == nullptr || !impl->_connected.load() ||
        payloads == nullptr || count == 0 || impl->_batchDoneSem == nullptr) {
        return 0;
    }

    if (count > MqttClientImpl::kMaxPipelineBatch) {
        count = MqttClientImpl::kMaxPipelineBatch;
    }

    xSemaphoreTake(impl->_batchDoneSem, 0);

    portENTER_CRITICAL(&impl->_batchLock);
    impl->_batchSize = count;
    impl->_batchPending = count;
    impl->_batchActive = true;
    for (size_t i = 0; i < count; ++i) {
        impl->_batchMsgIds[i] = -1;
        impl->_batchAcked[i] = false;
    }
    portEXIT_CRITICAL(&impl->_batchLock);

    size_t sentCount = 0;
    for (size_t i = 0; i < count; ++i) {
        if (payloads[i] == nullptr || !impl->_connected.load()) {
            break;
        }
        const int msgId = esp_mqtt_client_publish(
            impl->_client,
            _opt._publishTopic,
            payloads[i],
            0,    // auto length via strlen
            1,    // QoS 1
            0     // retain = 0
        );
        if (msgId < 0) {
            break;
        }
        portENTER_CRITICAL(&impl->_batchLock);
        impl->_batchMsgIds[i] = msgId;
        portEXIT_CRITICAL(&impl->_batchLock);
        ++sentCount;
    }

    if (sentCount == 0) {
        portENTER_CRITICAL(&impl->_batchLock);
        impl->_batchActive = false;
        impl->_batchSize = 0;
        impl->_batchPending = 0;
        portEXIT_CRITICAL(&impl->_batchLock);
        return 0;
    }

    bool alreadyDone = false;
    if (sentCount < count) {
        const size_t unsent = count - sentCount;
        portENTER_CRITICAL(&impl->_batchLock);
        impl->_batchSize = sentCount;
        impl->_batchPending = (impl->_batchPending > unsent) ? (impl->_batchPending - unsent) : 0;
        alreadyDone = (impl->_batchPending == 0);
        portEXIT_CRITICAL(&impl->_batchLock);
    }

    if (!alreadyDone) {
        xSemaphoreTake(impl->_batchDoneSem, pdMS_TO_TICKS(ackTimeoutMs));
    }

    size_t contiguousAcked = 0;
    portENTER_CRITICAL(&impl->_batchLock);
    while (contiguousAcked < sentCount && impl->_batchAcked[contiguousAcked]) {
        ++contiguousAcked;
    }
    impl->_batchActive = false;
    impl->_batchSize = 0;
    impl->_batchPending = 0;
    portEXIT_CRITICAL(&impl->_batchLock);

    return contiguousAcked;
}

void
MqttClient::stepReconnectBackoff(bool wifiConnected) {
    auto *impl = static_cast<MqttClientImpl *>(_impl);
    if (impl == nullptr || impl->_client == nullptr || !impl->_started.load()) {
        return;
    }
    if (!wifiConnected || impl->_connected.load() || !impl->_backoffScheduled) {
        return;
    }

    const int64_t nowUs = esp_timer_get_time();
    if (nowUs >= impl->_nextReconnectUs) {
        impl->_backoffScheduled = false;
        ESP_LOGW(TAG, "MQTT broker unreachable -> retrying connect (current backoff=%" PRIu32 " ms)",
                 impl->_currentBackoffMs);
        esp_mqtt_client_reconnect(impl->_client);
        impl->_currentBackoffMs = std::min<uint32_t>(impl->_currentBackoffMs * 2, 30000);
    }
}

const char *
MqttClient::brokerUri() const {
    auto *impl = static_cast<MqttClientImpl *>(_impl);
    if (impl != nullptr && impl->_brokerUri[0] != '\0') {
        return impl->_brokerUri;
    }
    return _opt._mqttBrokerURL;
}

bool
MqttClient::updateBrokerUri(const char *newUri) {
    auto *impl = static_cast<MqttClientImpl *>(_impl);
    if (impl == nullptr || impl->_client == nullptr || newUri == nullptr) {
        return false;
    }
    const size_t len = std::strlen(newUri);
    if (len == 0 || len >= sizeof(impl->_brokerUri)) {
        return false;
    }
    if (std::strncmp(newUri, "mqtt://", 7) != 0 && std::strncmp(newUri, "mqtts://", 8) != 0) {
        ESP_LOGW(TAG, "updateBrokerUri - Invalid URI scheme: %s", newUri);
        return false;
    }

    nvs_handle_t nvsHandle = 0;
    esp_err_t err = nvs_open(kNvsNetNs, NVS_READWRITE, &nvsHandle);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "updateBrokerUri - nvs_open failed: %s", esp_err_to_name(err));
        return false;
    }
    err = nvs_set_str(nvsHandle, kNvsBrokerKey, newUri);
    if (err == ESP_OK) {
        err = nvs_commit(nvsHandle);
    }
    nvs_close(nvsHandle);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "updateBrokerUri - NVS save failed: %s", esp_err_to_name(err));
        return false;
    }

    std::strncpy(impl->_brokerUri, newUri, sizeof(impl->_brokerUri) - 1);
    impl->_brokerUri[sizeof(impl->_brokerUri) - 1] = '\0';

    const bool wasStarted = impl->_started.load();
    if (wasStarted) {
        esp_mqtt_client_stop(impl->_client);
        impl->_connected.store(false);
    }

    err = esp_mqtt_client_set_uri(impl->_client, impl->_brokerUri);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "updateBrokerUri - esp_mqtt_client_set_uri failed: %s", esp_err_to_name(err));
        if (wasStarted) {
            esp_mqtt_client_start(impl->_client);
        }
        return false;
    }

    if (wasStarted) {
        esp_mqtt_client_start(impl->_client);
    }
    ESP_LOGI(TAG, "updateBrokerUri - Saved & switched MQTT broker to %s", impl->_brokerUri);
    return true;
}


} // namespace NETWORK
} // namespace FIRMWARE
