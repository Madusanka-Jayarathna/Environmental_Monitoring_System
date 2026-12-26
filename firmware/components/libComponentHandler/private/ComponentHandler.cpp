// Copyright (c) 2026 Madusanka Jayarathna. All rights reserved.
// Use of this source code is governed by the MIT license.

#include "components/libComponentHandler/public/ComponentHandler.h"
#include "components/libInference/public/AnomalyDetector.h"
#include "components/libUtils/public/firmwareUtils.h"
#include "components/libSensors/public/BME280Firmware.h"
#include "components/libSensors/public/SoilMoistureFirmware.h"
#include "components/libStorage/public/Storage.h"
#include "components/libStorage/public/OledDisplay.h"
#include "components/libNetwork/public/WifiManager.h"
#include "components/libNetwork/public/ConfigHttpServer.h"
#include "components/libNetwork/public/MqttClient.h"
#include <cinttypes>
#include <cstdio>
#include <ctime>
#include <atomic>
#include "cJSON.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"

namespace FIRMWARE {

namespace {
constexpr const char *TAG = "ComponentHandler";
constexpr size_t kQueueLength = 10;

enum class CommState {
    OFFLINE,
    REPLAYING,
    LIVE
};

char *serializeReadingJson(const char *nodeId, const FIRMWARE::reading_t &reading) {
    cJSON *root = cJSON_CreateObject();
    if (root == nullptr) {
        return nullptr;
    }

    cJSON_AddStringToObject(root, "node", nodeId);
    cJSON_AddNumberToObject(root, "seq", static_cast<double>(reading.seq));
    if (reading.epoch_s > 0) {
        cJSON_AddNumberToObject(root, "ts", static_cast<double>(reading.epoch_s));
    }

    cJSON *metricsObj = cJSON_AddObjectToObject(root, "metrics");
    if (metricsObj != nullptr) {
        for (uint8_t i = 0; i < reading.metricCount; ++i) {
            cJSON_AddNumberToObject(metricsObj, reading.metrics[i].key, static_cast<double>(reading.metrics[i].value));
        }
    }

    cJSON_AddBoolToObject(root, "anomaly", (reading.flags & (1 << 2)) != 0);
    cJSON_AddNumberToObject(root, "score", static_cast<double>(reading.score));

    char *jsonStr = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    return jsonStr;
}

bool publishReadingWithAck(FIRMWARE::NETWORK::MqttClient *mqtt, FIRMWARE::STORAGE::Storage *storage, const FIRMWARE::reading_t &reading) {
    char *jsonStr = serializeReadingJson(mqtt->opt()._nodeId, reading);
    if (jsonStr == nullptr) {
        return false;
    }

    const bool acked = mqtt->publishJsonAndWaitAck(jsonStr, 3000);
    cJSON_free(jsonStr);

    if (acked) {
        storage->commitAckedSeq(reading.seq);
    }
    return acked;
}

struct TaskContext {
    FIRMWARE::BME280::BME280Firmware *bme280;
    FIRMWARE::SOIL_MOISTURE::SoilMoistureFirmware *soilMoisture;
    FIRMWARE::STORAGE::Storage *storage;
    FIRMWARE::NETWORK::WifiManager *wifiManager;
    FIRMWARE::NETWORK::MqttClient *mqttClient;
    FIRMWARE::INFERENCE::AnomalyDetector *detector;
    FIRMWARE::DISPLAY::OledDisplay *display;
    QueueHandle_t sensorQueue;
    QueueHandle_t inferenceQueue;
    QueueHandle_t publishQueue;
    reading_t latestReading;
    std::atomic<bool> isReplaying{false};
};
} // namespace

void
ComponentHandler::sensorTask(void *pvParameters) {
    auto *ctx = static_cast<TaskContext *>(pvParameters);
    TickType_t lastWakeTime = xTaskGetTickCount();
    const TickType_t period = pdMS_TO_TICKS(1000); // 1 Hz (1 second)

    while (true) {
        vTaskDelayUntil(&lastWakeTime, period);

        reading_t reading = {};
        reading.seq = (ctx->storage != nullptr) ? ctx->storage->nextSeq() : 0;
        reading.timestamp_ms = static_cast<uint32_t>(esp_timer_get_time() / 1000ULL);
        time_t nowEpoch = 0;
        std::time(&nowEpoch);
        reading.epoch_s = (nowEpoch >= 1704067200) ? static_cast<int64_t>(nowEpoch) : 0;
        reading.flags = 0;

        float temp = 0.0f;
        float press = 0.0f;
        float hum = 0.0f;
        if (ctx->bme280 != nullptr && ctx->bme280->readBME280Data(&temp, &press, &hum)) {
            reading.addMetric("temp", temp);
            reading.addMetric("hum", hum);
            reading.addMetric("pressure", press);
        } else {
            reading.flags |= (1 << 0); // Bit 0: BME280 read error flag
        }

        uint16_t rawAdc = 0;
        float moisturePercentage = 0.0f;
        if (ctx->soilMoisture != nullptr && ctx->soilMoisture->readSoilMoisture(&rawAdc, &moisturePercentage)) {
            reading.addMetric("moisture", moisturePercentage);
        } else {
            reading.flags |= (1 << 1); // Bit 1: Soil moisture read error flag
        }

        if (xQueueSend(ctx->inferenceQueue, &reading, 0) != pdPASS) {
            ESP_LOGW(TAG, "sensorTask - Queue full, dropped reading seq: %" PRIu32, reading.seq);
        }
    }
}

void
ComponentHandler::storageTask(void *pvParameters) {
    auto *ctx = static_cast<TaskContext *>(pvParameters);
    reading_t reading = {};

    while (true) {
        if (xQueueReceive(ctx->sensorQueue, &reading, portMAX_DELAY) == pdPASS) {
            const bool mqttConnected = (ctx->mqttClient != nullptr) && ctx->mqttClient->isConnected();
            const bool saved = (ctx->storage != nullptr) && ctx->storage->appendReading(reading, !mqttConnected);

            std::printf("[%s] seq=%" PRIu32 ", timestamp_ms=%" PRIu32 ", temp=%.2f C, hum=%.2f %%, pressure=%.2f hPa, moisture=%.2f %%, flags=0x%04" PRIX32 "\n",
                        saved ? "SD_OK" : "SD_ERR",
                        reading.seq,
                        reading.timestamp_ms,
                        reading.getMetric("temp"),
                        reading.getMetric("hum"),
                        reading.getMetric("pressure"),
                        reading.getMetric("moisture"),
                        reading.flags);
            std::fflush(stdout);

            // Forward to live MQTT queue after local persistence (non-blocking)
            if (ctx->publishQueue != nullptr) {
                xQueueSend(ctx->publishQueue, &reading, 0);
            }
        }
    }
}

void
ComponentHandler::wifiTask(void *pvParameters) {
    auto *ctx = static_cast<TaskContext *>(pvParameters);
    if (ctx != nullptr && ctx->wifiManager != nullptr) {
        ctx->wifiManager->runLoop();
    }
    vTaskDelete(nullptr); 
}

void
ComponentHandler::commTask(void *pvParameters) {
    auto *ctx = static_cast<TaskContext *>(pvParameters);
    if (ctx == nullptr || ctx->wifiManager == nullptr || ctx->mqttClient == nullptr || ctx->storage == nullptr) {
        vTaskDelete(nullptr);
        return;
    }

    ESP_LOGI(TAG, "comm_task started -> waiting for Wi-Fi connection...");
    ctx->wifiManager->waitForConnection(UINT32_MAX);
    ctx->mqttClient->start();

    CommState state = CommState::OFFLINE;
    uint32_t lastSeenConnectCount = 0;
    int64_t lastStatusPublishUs = 0;
    constexpr int64_t kStatusPublishIntervalUs = 10 * 1000 * 1000; // 10 s
    static reading_t replayBatch[16];
    reading_t liveReading{};

    while (true) {
        const bool linkUp = ctx->wifiManager->isConnected() && ctx->mqttClient->isConnected();
        const uint32_t currentConnectCount = ctx->mqttClient->connectCount();

        // Publish periodic retained device status to farm/<node>/status for backend/mobile queries
        if (linkUp) {
            const int64_t nowUs = esp_timer_get_time();
            if (lastStatusPublishUs == 0 || (nowUs - lastStatusPublishUs) >= kStatusPublishIntervalUs) {
                lastStatusPublishUs = nowUs;
                const uint32_t flags = ctx->latestReading.flags;
                const bool sdOk = ctx->storage->isMounted();
                const char *storageLabel = sdOk ? "SD" : (ctx->storage->isUsingFallback() ? "SPIFFS" : "NONE");
                char statusTopic[64];
                char statusJson[256];
                std::snprintf(statusTopic, sizeof(statusTopic), "farm/%s/status", ctx->mqttClient->opt()._nodeId);
                std::snprintf(
                    statusJson, sizeof(statusJson),
                    "{\"node\":\"%s\",\"air_sensor\":%s,\"moisture_sensor\":%s,\"sd_card\":%s,"
                    "\"wifi\":true,\"cloud_server\":true,\"storage\":\"%s\","
                    "\"buffered\":%u,\"uptime_s\":%u}",
                    ctx->mqttClient->opt()._nodeId,
                    (flags & (1U << 0)) == 0 ? "true" : "false",
                    (flags & (1U << 1)) == 0 ? "true" : "false",
                    sdOk ? "true" : "false",
                    storageLabel,
                    static_cast<unsigned>(ctx->storage->bufferedCount()),
                    static_cast<unsigned>(nowUs / 1000000ULL)
                );
                ctx->mqttClient->publishStatus(statusTopic, statusJson);
            }
        }

        // Detect any fresh MQTT_EVENT_CONNECTED edge OR recovery from a transient publish timeout while link is still up
        if (linkUp && (currentConnectCount != lastSeenConnectCount || state == CommState::OFFLINE)) {
            lastSeenConnectCount = currentConnectCount;
            state = CommState::REPLAYING;
            ESP_LOGI(TAG, "comm_task state -> REPLAYING (from seq=%" PRIu32 ", unacked=%" PRIu32 ")", ctx->storage->lastAckedSeq() + 1, ctx->storage->unackedCount());
        } else if (!linkUp && state != CommState::OFFLINE) {
            state = CommState::OFFLINE;
            ESP_LOGW(TAG, "comm_task state -> OFFLINE (buffering to SD)");
        }

        switch (state) {
            case CommState::OFFLINE: {
                if (xQueueReceive(ctx->publishQueue, &liveReading, pdMS_TO_TICKS(1000)) == pdPASS) {
                    ESP_LOGI(TAG, "buffering... seq=%" PRIu32 " (unacked=%" PRIu32 ")", liveReading.seq, ctx->storage->unackedCount());
                }
                break;
            }

            case CommState::REPLAYING: {
                const uint32_t afterSeq = ctx->storage->lastAckedSeq();
                const size_t count = ctx->storage->readUnackedChunk(afterSeq, replayBatch, 16);

                if (count == 0) {
                    const uint32_t persisted = ctx->storage->lastPersistedSeq();
                    if (persisted > afterSeq) {
                        ESP_LOGW(TAG, "No readable buffered rows after seq=%" PRIu32
                                      " (persisted=%" PRIu32 ") -> advancing ack cursor to resume LIVE",
                                 afterSeq, persisted);
                        ctx->storage->commitAckedSeq(persisted);
                    }
                    ctx->storage->resetBufferedRows();
                    while (xQueueReceive(ctx->publishQueue, &liveReading, 0) == pdPASS) {}
                    state = CommState::LIVE;
                    ESP_LOGI(TAG, "comm_task state -> LIVE (caught up at seq=%" PRIu32 ")", ctx->storage->lastAckedSeq());
                    break;
                }

                char *jsonPtrs[16] = {};
                size_t jsonCount = 0;
                for (size_t i = 0; i < count; ++i) {
                    char *s = serializeReadingJson(ctx->mqttClient->opt()._nodeId, replayBatch[i]);
                    if (s == nullptr) {
                        break;
                    }
                    jsonPtrs[jsonCount++] = s;
                }

                const size_t ackedCount = (jsonCount > 0)
                    ? ctx->mqttClient->publishBatchAndWaitAck(jsonPtrs, jsonCount, 5000)
                    : 0;

                for (size_t i = 0; i < jsonCount; ++i) {
                    cJSON_free(jsonPtrs[i]);
                }

                if (ackedCount > 0) {
                    const uint32_t lastAcked = replayBatch[ackedCount - 1].seq;
                    ctx->storage->commitAckedSeq(lastAcked);
                    ctx->storage->onReplayedAcked(ackedCount);
                    ESP_LOGI(TAG, "Replayed & acked batch (%zu/%zu) through seq=%" PRIu32 " (buffered=%" PRIu32 ")",
                             ackedCount, count, lastAcked, ctx->storage->bufferedCount());
                }

                if (ackedCount < count) {
                    if (!ctx->wifiManager->isConnected() || !ctx->mqttClient->isConnected()) {
                        state = CommState::OFFLINE;
                        ESP_LOGW(TAG, "Link lost mid-replay -> OFFLINE");
                    } else {
                        ESP_LOGW(TAG, "Replay batch PUBACK timeout (%zu/%zu acked) -> retrying", ackedCount, count);
                        vTaskDelay(pdMS_TO_TICKS(500));
                    }
                }
                break;
            }

            case CommState::LIVE: {
                if (xQueueReceive(ctx->publishQueue, &liveReading, pdMS_TO_TICKS(500)) != pdPASS) {
                    break;
                }

                // Skip if already acked during replay
                if (liveReading.seq <= ctx->storage->lastAckedSeq()) {
                    break;
                }

                // Only switch back to REPLAYING if there are actually unacked rows persisted on SD/SPIFFS.
                // With a 30s persist interval, intermediate 1 Hz seq numbers are not written to disk.
                if (liveReading.seq > ctx->storage->lastAckedSeq() + 1 && ctx->storage->unackedCount() > 0) {
                    state = CommState::REPLAYING;
                    break;
                }

                if (publishReadingWithAck(ctx->mqttClient, ctx->storage, liveReading)) {
                    ESP_LOGI(TAG, "MQTT live published & acked seq=%" PRIu32, liveReading.seq);
                } else {
                    ESP_LOGW(TAG, "MQTT live ack failed at seq=%" PRIu32 " -> buffering", liveReading.seq);
                    state = CommState::OFFLINE;
                    vTaskDelay(pdMS_TO_TICKS(1000));
                }
                break;
            }
        }
    }
}

void
ComponentHandler::inferenceTask(void *pvParameters) {
    auto *ctx = static_cast<TaskContext *>(pvParameters);
    if (ctx == nullptr || ctx->detector == nullptr || ctx->inferenceQueue == nullptr || ctx->sensorQueue == nullptr) {
        vTaskDelete(nullptr);
        return;
    }

    reading_t reading = {};
    uint32_t totalWindows = 0;
    uint32_t anomalyCount = 0;

    while (true) {
        if (xQueueReceive(ctx->inferenceQueue, &reading, portMAX_DELAY) == pdPASS) {
            const auto res = ctx->detector->pushAndInfer(reading);

            if (!res.inputValid) {
                ESP_LOGW(TAG, "TinyML skipped seq=%" PRIu32 " because sensor metrics are missing or invalid",
                         reading.seq);
            } else if (res.windowReady) {
                ++totalWindows;
                reading.score = res.score;
                if (res.anomaly) {
                    reading.flags |= (1U << 2);
                    ++anomalyCount;
                }

                const float fpRatePct = (static_cast<float>(anomalyCount) / static_cast<float>(totalWindows)) * 100.0f;
                ESP_LOGI(TAG, "TinyML seq=%" PRIu32 " | anomaly=%d | score=%.3f (mse=%.5f) | latency=%" PRIu32 " us (%.2f ms) | flag_rate=%.2f%%",
                         reading.seq,
                         res.anomaly ? 1 : 0,
                         res.score,
                         res.rawMse,
                         res.latencyUs,
                         static_cast<float>(res.latencyUs) / 1000.0f,
                         fpRatePct);
            } else if (res.inputValid) {
                ESP_LOGI(TAG, "TinyML warming up window (%zu/%zu)...",
                         ctx->detector->sampleCount(),
                         FIRMWARE::INFERENCE::AnomalyDetector::kWindowSize);
            }

            ctx->latestReading = reading;

            // Forward enriched reading to storageTask -> SD -> commTask
            if (xQueueSend(ctx->sensorQueue, &reading, 0) != pdPASS) {
                ESP_LOGW(TAG, "inferenceTask - _sensorQueue full, dropped seq=%" PRIu32, reading.seq);
            }
        }
    }
}

void
ComponentHandler::displayTask(void *pvParameters) {
    auto *ctx = static_cast<TaskContext *>(pvParameters);
    if (ctx == nullptr || ctx->display == nullptr) {
        vTaskDelete(nullptr);
        return;
    }

    while (true) {
        FIRMWARE::DISPLAY::StatusData status{};
        status.wifiConnected = (ctx->wifiManager != nullptr) && ctx->wifiManager->isConnected();
        status.mqttConnected = (ctx->mqttClient != nullptr) && ctx->mqttClient->isConnected();
        status.replaying     = ctx->isReplaying.load();
        status.bufferedCount = (ctx->storage != nullptr) ? ctx->storage->bufferedCount() : 0;

        const reading_t snap = ctx->latestReading;
        status.latestSeq     = snap.seq;
        status.temp          = snap.getMetric("temp");
        status.hum           = snap.getMetric("hum");
        status.pressure      = snap.getMetric("pressure");
        status.moisture      = snap.getMetric("moisture");
        status.anomalyActive = (snap.flags & (1U << 2)) != 0;
        status.anomalyScore  = snap.score;

        ctx->display->renderStatus(status);
        vTaskDelay(pdMS_TO_TICKS(500)); // 2 Hz UI refresh
    }
}

void
ComponentHandler::run() {
    if(!initI2CConnection()) {
        return;
    }

    if(!initADC()) {
        return;
    }
    
    if(!initNVS()) {
        return;
    }

    FIRMWARE::UTILS::FirmwareUtils::logAndGetResetReason();
    FIRMWARE::UTILS::FirmwareUtils::initTaskWatchdog(10000);

    if(opt()._serialRun) {
        FIRMWARE::BME280::BME280Firmware bme280(_i2cBusHandle);
        FIRMWARE::SOIL_MOISTURE::SoilMoistureFirmware soilMoisture(_adcHandle);

        while(true) {
            bme280.run();
            soilMoisture.run();
        }
        return;
    }

    _sensorQueue = xQueueCreate(kQueueLength, sizeof(reading_t));
    _inferenceQueue = xQueueCreate(kQueueLength, sizeof(reading_t));
    _publishQueue = xQueueCreate(kQueueLength, sizeof(reading_t));
    if (_sensorQueue == nullptr || _inferenceQueue == nullptr || _publishQueue == nullptr) {
        ESP_LOGE(TAG, "run - Failed to create FreeRTOS queues");
        return;
    }

    static FIRMWARE::STORAGE::Storage storage;
    storage.opt()._maxFileSize = opt()._maxRingFileBytes;
    if (!storage.init()) {
        ESP_LOGE(TAG, "run - Failed to initialize SD ring buffer storage");
        return;
    }

    static FIRMWARE::NETWORK::WifiManager wifiManager;
    wifiManager.opt()._ssid = opt()._wifiSsid;
    wifiManager.opt()._password = opt()._wifiPassword;
    if (!wifiManager.init()) {
        ESP_LOGE(TAG, "run - Failed to initialize Wi-Fi manager");
        return;
    }

    static FIRMWARE::NETWORK::MqttClient mqttClient;
    mqttClient.opt()._mqttBrokerURL = opt()._mqttBrokerURL;
    mqttClient.opt()._nodeId = opt()._nodeId;
    if (!mqttClient.init()) {
        ESP_LOGE(TAG, "run - Failed to initialize MQTT client");
        return;
    }

    static FIRMWARE::NETWORK::ConfigHttpServer configServer;
    configServer.start(&mqttClient);

    static FIRMWARE::BME280::BME280Firmware bme280(_i2cBusHandle);
    static FIRMWARE::SOIL_MOISTURE::SoilMoistureFirmware soilMoisture(_adcHandle);
    static FIRMWARE::INFERENCE::AnomalyDetector detector;
    if (!detector.init()) {
        ESP_LOGE(TAG, "run - Failed to initialize anomaly detector");
        return;
    }

    static FIRMWARE::DISPLAY::OledDisplay oledDisplay;
    oledDisplay.opt()._i2cAddress = opt()._oledAddress;
    const bool oledReady = oledDisplay.init(_i2cBusHandle);
    if (!oledReady) {
        ESP_LOGW(TAG, "run - SSD1306 OLED not detected at 0x%02X; continuing headless", opt()._oledAddress);
        return;
    }


    static TaskContext taskCtx = {
        .bme280       = &bme280,
        .soilMoisture = &soilMoisture,
        .storage      = &storage,
        .wifiManager  = &wifiManager,
        .mqttClient   = &mqttClient,
        .detector     = &detector,
        .display      = &oledDisplay,
        .sensorQueue    = _sensorQueue,
        .inferenceQueue = _inferenceQueue,
        .publishQueue   = _publishQueue,
        .latestReading  = {}
    };

    configServer.setStatusCallback(
        [](void *rawCtx) -> FIRMWARE::NETWORK::DeviceStatusSnapshot {
            auto *ctx = static_cast<TaskContext *>(rawCtx);
            FIRMWARE::NETWORK::DeviceStatusSnapshot snap{};
            snap.uptimeSec = static_cast<uint32_t>(esp_timer_get_time() / 1000000ULL);
            if (ctx != nullptr) {
                const uint32_t flags = ctx->latestReading.flags;
                snap.airSensorOk      = (flags & (1U << 0)) == 0;
                snap.moistureSensorOk = (flags & (1U << 1)) == 0;
                snap.sdCardOk         = (ctx->storage != nullptr) && ctx->storage->isMounted();
                snap.wifiOk           = (ctx->wifiManager != nullptr) && ctx->wifiManager->isConnected();
                snap.cloudServerOk    = (ctx->mqttClient != nullptr) && ctx->mqttClient->isConnected();
                snap.storageLabel     = snap.sdCardOk
                    ? "SD"
                    : ((ctx->storage != nullptr && ctx->storage->isUsingFallback()) ? "SPIFFS" : "NONE");
                snap.buffered         = (ctx->storage != nullptr) ? ctx->storage->bufferedCount() : 0;
            }
            return snap;
        },
        &taskCtx
    );

    ESP_LOGI(TAG, "Creating wifi_task, storage_task, sensor_task, comm_task and inference_task");
    xTaskCreatePinnedToCore(wifiTask, "wifi_task", 4096, &taskCtx, 5, nullptr, tskNO_AFFINITY);
    xTaskCreatePinnedToCore(storageTask, "storage_task", 6144, &taskCtx, 4, nullptr, tskNO_AFFINITY);
    xTaskCreatePinnedToCore(sensorTask, "sensor_task", 4096, &taskCtx, 5, nullptr, tskNO_AFFINITY);
    xTaskCreatePinnedToCore(commTask, "comm_task", 6144, &taskCtx, 4, nullptr, tskNO_AFFINITY);
    xTaskCreatePinnedToCore(inferenceTask, "inference_task", 4096, &taskCtx, 4, nullptr, tskNO_AFFINITY);
    xTaskCreatePinnedToCore(displayTask, "display_task", 4096, &taskCtx, 3, nullptr, tskNO_AFFINITY);
    ESP_LOGI(TAG, "Tasks started successfully");

    while(true) {
        vTaskDelay(portMAX_DELAY);
    }
}

bool
ComponentHandler::initI2CConnection() {
    return FIRMWARE::UTILS::FirmwareUtils::initI2CBus(_i2cBusHandle);
}

bool
ComponentHandler::initADC() {
    return FIRMWARE::UTILS::FirmwareUtils::initADC(_adcHandle);
}

bool
ComponentHandler::initNVS() {
    return FIRMWARE::UTILS::FirmwareUtils::initNVS();
}

} // namespace FIRMWARE
