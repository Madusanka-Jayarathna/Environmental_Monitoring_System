// Copyright (c) 2026 Madusanka Jayarathna. All rights reserved.
// Use of this source code is governed by the MIT license.

#include "components/libNetwork/public/ConfigHttpServer.h"
#include "components/libNetwork/public/MqttClient.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "cJSON.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_timer.h"

namespace FIRMWARE {
namespace NETWORK {

namespace {
constexpr const char *TAG = "ConfigHttpServer";

void urlDecode(char *dst, const char *src, size_t dstSize) {
    size_t di = 0;
    for (size_t si = 0; src[si] != '\0' && di + 1 < dstSize; ++si) {
        if (src[si] == '+') {
            dst[di++] = ' ';
        } else if (src[si] == '%' && src[si + 1] != '\0' && src[si + 2] != '\0') {
            char hex[3] = {src[si + 1], src[si + 2], '\0'};
            dst[di++] = static_cast<char>(std::strtol(hex, nullptr, 16));
            si += 2;
        } else {
            dst[di++] = src[si];
        }
    }
    dst[di] = '\0';
}

bool normalizeBrokerUri(const char *rawInput, char *outUri, size_t outSize) {
    if (rawInput == nullptr || rawInput[0] == '\0' || outSize < 16) {
        return false;
    }
    if (std::strncmp(rawInput, "mqtt://", 7) == 0 || std::strncmp(rawInput, "mqtts://", 8) == 0) {
        std::snprintf(outUri, outSize, "%s", rawInput);
        return true;
    }
    // Allow plain IP/host (e.g. "172.20.10.4") -> "mqtt://172.20.10.4:1883"
    std::snprintf(outUri, outSize, "mqtt://%s:1883", rawInput);
    return true;
}

esp_err_t handleGetRoot(httpd_req_t *req) {
    auto *mqtt = static_cast<MqttClient *>(req->user_ctx);
    const char *currentUri = (mqtt != nullptr && mqtt->brokerUri() != nullptr)
        ? mqtt->brokerUri()
        : "";
    const bool mqttOk = (mqtt != nullptr) && mqtt->isConnected();

    char html[896];
    std::snprintf(
        html, sizeof(html),
        "<!DOCTYPE html><html><head><meta name='viewport' content='width=device-width,initial-scale=1'>"
        "<title>ESP32 MQTT Config</title></head>"
        "<body style='font-family:sans-serif;max-width:420px;margin:24px auto;padding:0 16px'>"
        "<h2>ESP32 MQTT Config</h2>"
        "<p>Current Broker: <b>%s</b></p>"
        "<p>MQTT Status: <b style='color:%s'>%s</b></p>"
        "<form method='POST' action='/config'>"
        "<label>New Broker URI or Host IP:<br>"
        "<input name='broker_uri' value='%s' style='width:100%%;padding:8px;margin:8px 0'></label><br>"
        "<button type='submit' style='padding:10px 18px;background:#95008D;color:#fff;border:0;border-radius:6px'>"
        "Save &amp; Reconnect</button></form></body></html>",
        currentUri,
        mqttOk ? "#16A34A" : "#DC2626",
        mqttOk ? "OK" : "OFF",
        currentUri
    );
    httpd_resp_set_type(req, "text/html");
    return httpd_resp_sendstr(req, html);
}

esp_err_t handlePostConfig(httpd_req_t *req) {
    auto *mqtt = static_cast<MqttClient *>(req->user_ctx);
    if (mqtt == nullptr || req->content_len <= 0 || req->content_len >= 256) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid request body");
        return ESP_FAIL;
    }

    char body[256] = {};
    int received = httpd_req_recv(req, body, static_cast<size_t>(req->content_len));
    if (received <= 0) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Failed to read body");
        return ESP_FAIL;
    }
    body[received] = '\0';

    char rawUri[128] = {};
    if (body[0] == '{') {
        cJSON *root = cJSON_Parse(body);
        if (root != nullptr) {
            const cJSON *item = cJSON_GetObjectItemCaseSensitive(root, "broker_uri");
            if (!cJSON_IsString(item)) {
                item = cJSON_GetObjectItemCaseSensitive(root, "host");
            }
            if (cJSON_IsString(item) && item->valuestring != nullptr) {
                std::strncpy(rawUri, item->valuestring, sizeof(rawUri) - 1);
            }
            cJSON_Delete(root);
        }
    } else if (const char *pos = std::strstr(body, "broker_uri=")) {
        pos += 11;
        char encoded[128] = {};
        const char *amp = std::strchr(pos, '&');
        const size_t copyLen = (amp != nullptr)
            ? std::min<size_t>(static_cast<size_t>(amp - pos), sizeof(encoded) - 1)
            : std::min<size_t>(std::strlen(pos), sizeof(encoded) - 1);
        std::memcpy(encoded, pos, copyLen);
        encoded[copyLen] = '\0';
        urlDecode(rawUri, encoded, sizeof(rawUri));
    }

    char normalized[128] = {};
    if (!normalizeBrokerUri(rawUri, normalized, sizeof(normalized)) || !mqtt->updateBrokerUri(normalized)) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid broker_uri");
        return ESP_FAIL;
    }

    char resp[192];
    std::snprintf(resp, sizeof(resp), "{\"status\":\"ok\",\"broker_uri\":\"%s\"}", normalized);
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, resp);
}

struct StatusRouteCtx {
    StatusCallback *cbPtr = nullptr;
    void          **ctxPtr = nullptr;
};

esp_err_t handleGetStatus(httpd_req_t *req) {
    auto *route = static_cast<StatusRouteCtx *>(req->user_ctx);
    DeviceStatusSnapshot snap{};
    snap.uptimeSec = static_cast<uint32_t>(esp_timer_get_time() / 1000000ULL);

    if (route != nullptr && route->cbPtr != nullptr && *route->cbPtr != nullptr) {
        snap = (*route->cbPtr)(route->ctxPtr != nullptr ? *route->ctxPtr : nullptr);
    }

    char resp[256];
    std::snprintf(
        resp, sizeof(resp),
        "{\"air_sensor\":%s,\"moisture_sensor\":%s,\"sd_card\":%s,"
        "\"wifi\":%s,\"cloud_server\":%s,\"storage\":\"%s\","
        "\"buffered\":%u,\"uptime_s\":%u}",
        snap.airSensorOk ? "true" : "false",
        snap.moistureSensorOk ? "true" : "false",
        snap.sdCardOk ? "true" : "false",
        snap.wifiOk ? "true" : "false",
        snap.cloudServerOk ? "true" : "false",
        snap.storageLabel != nullptr ? snap.storageLabel : "UNKNOWN",
        static_cast<unsigned>(snap.buffered),
        static_cast<unsigned>(snap.uptimeSec)
    );
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, resp);
}
} // namespace

ConfigHttpServer::~ConfigHttpServer() {
    stop();
}

void
ConfigHttpServer::setStatusCallback(StatusCallback cb, void *ctx) {
    _statusCb = cb;
    _statusCtx = ctx;
}

bool
ConfigHttpServer::start(MqttClient *mqttClient) {
    if (_server != nullptr) {
        return true;
    }
    _mqttClient = mqttClient;

    static StatusRouteCtx statusRouteCtx;
    statusRouteCtx.cbPtr = &_statusCb;
    statusRouteCtx.ctxPtr = &_statusCtx;

    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    config.stack_size = 4096;
    config.lru_purge_enable = true;

    httpd_handle_t server = nullptr;
    if (httpd_start(&server, &config) != ESP_OK) {
        ESP_LOGE(TAG, "start - httpd_start failed");
        return false;
    }

    const httpd_uri_t getRoot = {
        .uri      = "/",
        .method   = HTTP_GET,
        .handler  = handleGetRoot,
        .user_ctx = _mqttClient,
    };
    const httpd_uri_t getStatus = {
        .uri      = "/status",
        .method   = HTTP_GET,
        .handler  = handleGetStatus,
        .user_ctx = &statusRouteCtx,
    };
    const httpd_uri_t postConfig = {
        .uri      = "/config",
        .method   = HTTP_POST,
        .handler  = handlePostConfig,
        .user_ctx = _mqttClient,
    };

    httpd_register_uri_handler(server, &getRoot);
    httpd_register_uri_handler(server, &getStatus);
    httpd_register_uri_handler(server, &postConfig);
    _server = server;

    ESP_LOGI(TAG, "start - Config HTTP server listening on port %d (GET /, GET /status, POST /config)", config.server_port);
    return true;
}

void
ConfigHttpServer::stop() {
    if (_server != nullptr) {
        httpd_stop(static_cast<httpd_handle_t>(_server));
        _server = nullptr;
    }
}

} // namespace NETWORK
} // namespace FIRMWARE
