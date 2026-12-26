// Copyright (c) 2026 Madusanka Jayarathna. All rights reserved.
// Use of this source code is governed by the MIT license.

#include "components/libStorage/public/Storage.h"
#include "components/libComponentHandler/public/ComponentHandler.h"
#include "components/libUtils/public/defines.h"
#include "components/libUtils/public/firmwareUtils.h"

#include <cerrno>
#include <cinttypes>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <sys/stat.h>
#include <unistd.h>

#include "driver/sdspi_host.h"
#include "driver/spi_common.h"
#include "esp_log.h"
#include "esp_spiffs.h"
#include "esp_timer.h"
#include "esp_vfs_fat.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "sdmmc_cmd.h"

namespace FIRMWARE {
namespace STORAGE {

namespace {
constexpr const char *TAG                = "Storage";
constexpr const char *kMountPoint        = "/sdcard";
constexpr const char *kSpiffsMountPoint  = "/spiffs";
constexpr const char *kFileActive        = "/sdcard/buffer.csv";
constexpr const char *kFileRot1          = "/sdcard/buf1.csv";
constexpr const char *kFileRot2          = "/sdcard/buf2.csv";
constexpr const char *kSpiffsFileActive  = "/spiffs/buffer.csv";
constexpr const char *kSpiffsFileRot1    = "/spiffs/buf1.csv";
constexpr const char *kSpiffsFileRot2    = "/spiffs/buf2.csv";
constexpr const char *kNvsNs             = "storage";
constexpr const char *kNvsKeySeq         = "last_seq";
constexpr const char *kNvsKeyAckSeq      = "last_ack_seq";
constexpr int64_t     kSdRetryIntervalUs = 30 * 1000 * 1000; 
} // namespace


Storage::Storage() = default;

Storage::~Storage() {
    if (_activeFile != nullptr) {
        auto *activeFile = static_cast<FILE *>(_activeFile);
        std::fflush(activeFile);
        fsync(fileno(activeFile));
        std::fclose(activeFile);
        _activeFile = nullptr;
    }

    unmountSdCard();

    if (_spiffsMounted) {
        esp_vfs_spiffs_unregister("spiffs");
        _spiffsMounted = false;
    }

    if (_nvsHandle != 0) {
        nvs_close(_nvsHandle);
        _nvsHandle = 0;
    }
    if (_mutex != nullptr) {
        vSemaphoreDelete(static_cast<SemaphoreHandle_t>(_mutex));
        _mutex = nullptr;
    }
}

const char *
Storage::activePath() const {
    return _isMounted ? kFileActive : kSpiffsFileActive;
}

const char *
Storage::rot1Path() const {
    return _isMounted ? kFileRot1 : kSpiffsFileRot1;
}

const char *
Storage::rot2Path() const {
    return _isMounted ? kFileRot2 : kSpiffsFileRot2;
}

size_t
Storage::currentMaxFileSize() const {
    return _isMounted ? static_cast<size_t>(opt()._maxFileSize) : (256 * 1024);
}

bool
Storage::init() {
    _mutex = static_cast<void *>(xSemaphoreCreateMutex());
    if (_mutex == nullptr) {
        ESP_LOGE(TAG, "init - Failed to create storage mutex");
        return false;
    }
    if (!initNvs()) {
        return false;
    }

    if (!mountSpiffs()) {
        ESP_LOGE(TAG, "init - Failed to mount SPIFFS fallback partition");
        return false;
    }

    // F11: Do NOT fail boot if SD card is absent; fall back to SPIFFS and log warning[span_2](start_span)[span_2](end_span)
    if (!mountSdCard()) {
        ESP_LOGW(TAG, "init - SD card absent at boot -> falling back to SPIFFS (%s)", kSpiffsMountPoint);
        _lastSdRetryUs = esp_timer_get_time();
    }

    if (!openActiveFile()) {
        return false;
    }
    return true;
}

bool
Storage::initNvs() {
    if (!UTILS::FirmwareUtils::initNVS()) {
        return false;
    }

    nvs_handle_t handle = 0;
    esp_err_t err = nvs_open(kNvsNs, NVS_READWRITE, &handle);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "initNvs - nvs_open failed: %s", esp_err_to_name(err));
        return false;
    }
    _nvsHandle = static_cast<uint32_t>(handle);

    uint32_t savedSeq = 0;
    err = nvs_get_u32(handle, kNvsKeySeq, &savedSeq);
    if (err == ESP_OK) {
        _persistedSeq = savedSeq;
        _nextSeq      = savedSeq;
    } else if (err == ESP_ERR_NVS_NOT_FOUND) {
        _persistedSeq = 0;
        _nextSeq      = 0;
    } else {
        ESP_LOGE(TAG, "initNvs - Failed reading %s: %s", kNvsKeySeq, esp_err_to_name(err));
        return false;
    }

    uint32_t savedAckSeq = 0;
    err = nvs_get_u32(handle, kNvsKeyAckSeq, &savedAckSeq);
    if (err == ESP_OK) {
        _ackedSeq = savedAckSeq;
    } else if (err == ESP_ERR_NVS_NOT_FOUND) {
        _ackedSeq = 0;
    } else {
        ESP_LOGE(TAG, "initNvs - Failed reading %s: %s", kNvsKeyAckSeq, esp_err_to_name(err));
        return false;
    }

    // Guard against last_ack_seq getting ahead of last_seq (which would silently skip
    // live publishing until seq catches up to last_ack_seq).
    if (_ackedSeq > _persistedSeq) {
        ESP_LOGW(TAG, "initNvs - last_ack_seq (%" PRIu32 ") > last_seq (%" PRIu32 ") -> advancing nextSeq",
                 _ackedSeq, _persistedSeq);
        _persistedSeq = _ackedSeq;
        _nextSeq      = _ackedSeq;
        persistU32ToNvs(kNvsKeySeq, _persistedSeq);
    }

    ESP_LOGI(TAG, "initNvs - Recovered last_seq=%" PRIu32 ", last_ack_seq=%" PRIu32 " (unacked=%" PRIu32 ")",
             _persistedSeq, _ackedSeq, unackedCount());
    return true;
}

bool
Storage::persistU32ToNvs(const char *key, uint32_t value) {
    auto handle = static_cast<nvs_handle_t>(_nvsHandle);
    esp_err_t err = nvs_set_u32(handle, key, value);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "persistU32ToNvs - nvs_set_u32(%s) failed: %s", key, esp_err_to_name(err));
        return false;
    }
    err = nvs_commit(handle);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "persistU32ToNvs - nvs_commit(%s) failed: %s", key, esp_err_to_name(err));
        return false;
    }
    return true;
}

bool
Storage::mountSpiffs() {
    esp_vfs_spiffs_conf_t conf = {
        .base_path              = kSpiffsMountPoint,
        .partition_label        = "spiffs",
        .max_files              = 6,
        .format_if_mount_failed = true,
    };

    const esp_err_t err = esp_vfs_spiffs_register(&conf);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "mountSpiffs - esp_vfs_spiffs_register failed: %s", esp_err_to_name(err));
        return false;
    }

    size_t total = 0;
    size_t used = 0;
    esp_spiffs_info("spiffs", &total, &used);
    _spiffsMounted = true;
    ESP_LOGI(TAG, "mountSpiffs - SPIFFS ready (%zu / %zu bytes used)", used, total);
    return true;
}

bool
Storage::mountSdCard() {
    if (_isMounted) {
        return true;
    }

    esp_vfs_fat_sdmmc_mount_config_t mountConfig = {};
    mountConfig.format_if_mount_failed = false;
    mountConfig.max_files              = 6;
    mountConfig.allocation_unit_size   = 16 * 1024;
    mountConfig.disk_status_check_enable = false;
    mountConfig.use_one_fat            = false;
    

    sdmmc_host_t host = SDSPI_HOST_DEFAULT();
    host.max_freq_khz = 4000; // 4 MHz for stable jumper wire operation

    if (!_spiBusReady) {
        spi_bus_config_t busCfg = {};
        busCfg.mosi_io_num           = static_cast<gpio_num_t>(SPI_MOSI_PIN);
        busCfg.miso_io_num           = static_cast<gpio_num_t>(SPI_MISO_PIN);
        busCfg.sclk_io_num           = static_cast<gpio_num_t>(SPI_CLK_PIN);
        busCfg.quadwp_io_num         = -1;
        busCfg.quadhd_io_num         = -1;
        busCfg.data4_io_num          = -1;
        busCfg.data5_io_num          = -1;
        busCfg.data6_io_num          = -1;
        busCfg.data7_io_num          = -1;
        busCfg.data_io_default_level = false;
        busCfg.max_transfer_sz       = 4096;
        busCfg.flags                 = 0;
        busCfg.isr_cpu_id            = ESP_INTR_CPU_AFFINITY_AUTO;
        busCfg.intr_flags            = 0;

        esp_err_t err = spi_bus_initialize(static_cast<spi_host_device_t>(host.slot), &busCfg, SDSPI_DEFAULT_DMA);
        if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
            ESP_LOGE(TAG, "mountSdCard - spi_bus_initialize failed: %s", esp_err_to_name(err));
            return false;
        }
        _spiBusReady = true;
    }

    sdspi_device_config_t slotConfig = SDSPI_DEVICE_CONFIG_DEFAULT();
    slotConfig.gpio_cs = static_cast<gpio_num_t>(SPI_CS_PIN);
    slotConfig.host_id = static_cast<spi_host_device_t>(host.slot);

    sdmmc_card_t *card = nullptr;
    esp_err_t err = esp_vfs_fat_sdspi_mount(kMountPoint, &host, &slotConfig, &mountConfig, &card);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "mountSdCard - Failed to mount SD card (%s)", esp_err_to_name(err));
        return false;
    }

    _card = card;
    _isMounted = true;
    sdmmc_card_print_info(stdout, card);
    return true;
}

void
Storage::unmountSdCard() {
    if (_isMounted && _card != nullptr) {
        auto *card = static_cast<sdmmc_card_t *>(_card);
        esp_vfs_fat_sdcard_unmount(kMountPoint, card);
    }
    _card = nullptr;
    _isMounted = false;
}

void
Storage::switchToFallback(const char *reason) {
    ESP_LOGW(TAG, "SD card unavailable (%s) -> falling back to SPIFFS (%s)", reason, kSpiffsMountPoint);
    if (_activeFile != nullptr) {
        std::fclose(static_cast<FILE *>(_activeFile));
        _activeFile = nullptr;
    }
    unmountSdCard();
    _lastSdRetryUs = esp_timer_get_time();
    openActiveFile();
}

bool
Storage::openActiveFile() {
    if (_activeFile != nullptr) {
        std::fclose(static_cast<FILE *>(_activeFile));
        _activeFile = nullptr;
    }

    const char *path = activePath();
    struct stat st{};
    const bool isNewFile = (stat(path, &st) != 0);

    auto *activeFile = std::fopen(path, "a");
    if (activeFile == nullptr) {
        ESP_LOGE(TAG, "openActiveFile - Failed to open %s (errno=%d)", path, errno);
        return false;
    }
    _activeFile = activeFile;

    if (isNewFile || st.st_size == 0) {
        std::fprintf(activeFile, "seq,timestamp_ms,flags,score,metrics\n");
        std::fflush(activeFile);
        fsync(fileno(activeFile));
    }

    return true;
}

void
Storage::rotateIfNeeded() {
    const char *path = activePath();
    struct stat st{};
    if (stat(path, &st) != 0) {
        return;
    }

    const size_t maxBytes = currentMaxFileSize();
    if (static_cast<size_t>(st.st_size) < maxBytes) {
        return;
    }

    ESP_LOGW(TAG, "rotateIfNeeded - Rotating %s ring buffer (%ld >= %zu bytes)",
             _isMounted ? "SD" : "SPIFFS", static_cast<long>(st.st_size), maxBytes);

    if (_activeFile != nullptr) {
        auto *activeFile = static_cast<FILE *>(_activeFile);
        std::fflush(activeFile);
        fsync(fileno(activeFile));
        std::fclose(activeFile);
        _activeFile = nullptr;
    }

    const char *r1 = rot1Path();
    const char *r2 = rot2Path();
    unlink(r2);
    rename(r1, r2);
    unlink(r1);
    if (rename(path, r1) != 0) {
        ESP_LOGE(TAG, "rotateIfNeeded - Rename failed (errno=%d)", errno);
    }

    openActiveFile();
}

uint32_t
Storage::nextSeq() {
    return ++_nextSeq;
}

bool
Storage::appendReading(const reading_t &reading) {
    if ((!_isMounted && !_spiffsMounted) || _mutex == nullptr) {
        return false;
    }

    xSemaphoreTake(static_cast<SemaphoreHandle_t>(_mutex), portMAX_DELAY);

    // Periodically attempt to remount SD card if currently running on SPIFFS fallback[span_3](start_span)[span_3](end_span)
    if (!_isMounted) {
        const int64_t nowUs = esp_timer_get_time();
        if ((nowUs - _lastSdRetryUs) >= kSdRetryIntervalUs) {
            _lastSdRetryUs = nowUs;
            if (mountSdCard()) {
                ESP_LOGI(TAG, "SD card reconnected! Switching active buffer from SPIFFS back to %s", kMountPoint);
                openActiveFile();
            }
        }
    }

    rotateIfNeeded();

    if (_activeFile == nullptr && !openActiveFile()) {
        if (_isMounted) {
            switchToFallback("openActiveFile failed");
        }
        if (_activeFile == nullptr) {
            xSemaphoreGive(static_cast<SemaphoreHandle_t>(_mutex));
            return false;
        }
    }

    auto formatCsvLine = [this](FILE *fp, const reading_t &r) -> bool {
        int written = std::fprintf(
            fp,
            "%" PRIu32 ",%" PRIu32 ",0x%04" PRIX32 ",%.6f,",
            r.seq,
            r.timestamp_ms,
            r.flags,
            static_cast<double>(r.score)
        );
        if (written > 0) {
            for (uint8_t i = 0; i < r.metricCount; ++i) {
                const int mw = std::fprintf(
                    fp,
                    "%s%s=%.4f",
                    (i == 0) ? "" : ";",
                    r.metrics[i].key,
                    r.metrics[i].value
                );
                if (mw <= 0) {
                    written = -1;
                    break;
                }
            }
            if (written > 0 && std::fputc('\n', fp) == EOF) {
                written = -1;
            }
        }
        if (written <= 0 || std::fflush(fp) != 0) {
            return false;
        }
        const int syncRet = fsync(fileno(fp));
        return _isMounted ? (syncRet == 0) : true;
    };

    auto *activeFile = static_cast<FILE *>(_activeFile);
    bool ok = formatCsvLine(activeFile, reading);

    // Hot-removal protection: if SD write/sync fails mid-run, fail over to SPIFFS immediately[span_4](start_span)[span_4](end_span)
    if (!ok && _isMounted) {
        switchToFallback("SD write/fsync failed");
        if (_activeFile != nullptr) {
            ok = formatCsvLine(static_cast<FILE *>(_activeFile), reading);
        }
    }

    xSemaphoreGive(static_cast<SemaphoreHandle_t>(_mutex));

    if (!ok) {
        ESP_LOGE(TAG, "appendReading - Write/flush failed for seq=%" PRIu32, reading.seq);
        return false;
    }

    if (persistU32ToNvs(kNvsKeySeq, reading.seq)) {
        _persistedSeq = reading.seq;
        return true;
    }
    return false;
}

bool
Storage::commitAckedSeq(uint32_t seq) {
    if (seq <= _ackedSeq) {
        return true; // Already acked
    }
    if (persistU32ToNvs(kNvsKeyAckSeq, seq)) {
        _ackedSeq = seq;
        return true;
    }
    return false;
}

size_t
Storage::readFileAfterSeq(const char *path, uint32_t afterSeq, reading_t *outBuffer, size_t maxCount) {
    if (maxCount == 0) {
        return 0;
    }

    std::FILE *fp = std::fopen(path, "r");
    if (fp == nullptr) {
        return 0; // Rotated archive does not exist yet
    }

    size_t count = 0;
    size_t linesRead = 0;
    size_t parseFail = 0;
    uint32_t maxSeqSeen = 0;
    char line[320];
    while (count < maxCount && std::fgets(line, sizeof(line), fp) != nullptr) {
        ++linesRead;
        reading_t r{};
        int offset = 0;
        const int parsed = std::sscanf(
            line,
            "%" SCNu32 ",%" SCNu32 ",0x%" SCNx32 ",%n",
            &r.seq,
            &r.timestamp_ms,
            &r.flags,
            &offset
        );
        if (parsed != 3) {
            if (linesRead > 1) {
                ++parseFail;
            }
            continue;
        }
        if (r.seq > maxSeqSeen) {
            maxSeqSeen = r.seq;
        }
        if (r.seq > afterSeq) {
            if (offset > 0) {
                char *cursor = line + offset;
                float score = 0.0f;
                int scoreOffset = 0;
                if (std::sscanf(cursor, "%f,%n", &score, &scoreOffset) == 1 && scoreOffset > 0) {
                    r.score = score;
                    cursor += scoreOffset;
                }

                char *token = std::strtok(cursor, ",;\r\n");
                while (token != nullptr) {
                    char *eq = std::strchr(token, '=');
                    if (eq != nullptr) {
                        *eq = '\0';
                        r.addMetric(token, std::strtof(eq + 1, nullptr));
                    }
                    token = std::strtok(nullptr, ",;\r\n");
                }
            }
            outBuffer[count++] = r;
        }
    }

    if (count == 0 && linesRead > 0) {
        ESP_LOGW(TAG, "readFileAfterSeq(%s, after=%" PRIu32 ") -> 0 matches (lines=%zu, parseFail=%zu, maxSeq=%" PRIu32 ")",
                 path, afterSeq, linesRead, parseFail, maxSeqSeen);
    }

    std::fclose(fp);
    return count;
}

size_t
Storage::readUnackedChunk(uint32_t afterSeq, reading_t *outBuffer, size_t maxCount) {
    if ((!_isMounted && !_spiffsMounted) || _mutex == nullptr || outBuffer == nullptr || maxCount == 0) {
        return 0;
    }

    xSemaphoreTake(static_cast<SemaphoreHandle_t>(_mutex), portMAX_DELAY);

    // Flush active file so any buffered stdio bytes are visible to fopen("r").
    // On SPIFFS, close the append handle during scan so the reader sees all newly written bytes.
    const bool reopenAfterScan = (!_isMounted && _activeFile != nullptr);
    if (_activeFile != nullptr) {
        auto *activeFile = static_cast<FILE *>(_activeFile);
        std::fflush(activeFile);
        if (reopenAfterScan) {
            std::fclose(activeFile);
            _activeFile = nullptr;
        }
    }

    size_t total = 0;
    // Scan both SPIFFS fallback files and SD ring files oldest-first
    const char *filesOldestFirst[] = {
        kSpiffsFileRot2, kSpiffsFileRot1, kSpiffsFileActive,
        kFileRot2, kFileRot1, kFileActive
    };

    for (const char *path : filesOldestFirst) {
        if (total >= maxCount) {
            break;
        }
        const uint32_t cursorSeq = (total > 0) ? outBuffer[total - 1].seq : afterSeq;
        total += readFileAfterSeq(path, cursorSeq, outBuffer + total, maxCount - total);
    }

    if (reopenAfterScan) {
        openActiveFile();
    }

    xSemaphoreGive(static_cast<SemaphoreHandle_t>(_mutex));
    return total;
}

} // namespace STORAGE
} // namespace FIRMWARE
