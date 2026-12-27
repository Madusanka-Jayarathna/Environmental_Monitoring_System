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
constexpr const char *kSpiffsFileActive  = "/spiffs/buffer.csv";

// Oldest -> newest ring file lists (all 8.3 FATFS-safe filenames)
constexpr size_t kSpiffsFileCount = 3;
constexpr const char *kSpiffsFilesOldestFirst[kSpiffsFileCount] = {
    "/spiffs/buf2.csv",
    "/spiffs/buf1.csv",
    kSpiffsFileActive,
};

// 9 x 1 MB = 9 MB SD ring buffer (~103,600 rows ≈ ~36 days at 30 s persist interval)
constexpr size_t kSdFileCount = 9;
constexpr const char *kSdFilesOldestFirst[kSdFileCount] = {
    "/sdcard/buf8.csv",
    "/sdcard/buf7.csv",
    "/sdcard/buf6.csv",
    "/sdcard/buf5.csv",
    "/sdcard/buf4.csv",
    "/sdcard/buf3.csv",
    "/sdcard/buf2.csv",
    "/sdcard/buf1.csv",
    kFileActive,
};

constexpr size_t kMaxMergeBatch = 16;
constexpr const char *kNvsNs             = "storage";
constexpr const char *kNvsKeySeq         = "last_seq";
constexpr const char *kNvsKeyAckSeq      = "last_ack_seq";
constexpr int64_t     kSdRetryIntervalUs    = 30 * 1000 * 1000;
constexpr int64_t     kPersistIntervalUs    = 30 * 1000 * 1000;
constexpr int64_t     kNvsPersistIntervalUs = 60 * 1000 * 1000;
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
        if (_persistedSeq != _lastNvsSeqValue) {
            persistU32ToNvs(kNvsKeySeq, _persistedSeq);
        }
        if (_ackedSeq != _lastNvsAckValue) {
            persistU32ToNvs(kNvsKeyAckSeq, _ackedSeq);
        }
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
        ESP_LOGW(TAG, "init - SD card absent at boot -> falling back to SPIFFS (%s, 30s write interval)", kSpiffsMountPoint);
        _lastSdRetryUs = esp_timer_get_time();
    }

    recoverMaxSeqFromStorage();

    // Guard against last_ack_seq getting ahead of last_seq (which would silently skip
    // live publishing until seq catches up to last_ack_seq).
    if (_ackedSeq > _persistedSeq) {
        ESP_LOGW(TAG, "init - last_ack_seq (%" PRIu32 ") > last_seq (%" PRIu32 ") -> advancing nextSeq",
                 _ackedSeq, _persistedSeq);
        _persistedSeq = _ackedSeq;
        _nextSeq      = _ackedSeq;
        if (persistU32ToNvs(kNvsKeySeq, _persistedSeq)) {
            _lastNvsSeqValue = _persistedSeq;
            _lastNvsSeqPersistUs = esp_timer_get_time();
        }
    }

    recoverBufferedCount();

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

    const int64_t nowUs = esp_timer_get_time();
    _lastNvsSeqValue     = _persistedSeq;
    _lastNvsAckValue     = _ackedSeq;
    _lastNvsSeqPersistUs = nowUs;
    _lastNvsAckPersistUs = nowUs;

    ESP_LOGI(TAG, "initNvs - Recovered last_seq=%" PRIu32 ", last_ack_seq=%" PRIu32 " (unacked=%" PRIu32 ", NVS checkpoint=%ds)",
             _persistedSeq, _ackedSeq, unackedCount(), static_cast<int>(kNvsPersistIntervalUs / 1000000));
    return true;
}

uint32_t
Storage::readMaxSeqFromTail(const char *path) {
    struct stat st{};
    if (stat(path, &st) != 0 || st.st_size <= 0) {
        return 0;
    }

    std::FILE *fp = std::fopen(path, "r");
    if (fp == nullptr) {
        return 0;
    }

    constexpr long kTailBytes = 1024;
    const bool seekedIntoMiddle = (st.st_size > kTailBytes);
    if (seekedIntoMiddle) {
        std::fseek(fp, st.st_size - kTailBytes, SEEK_SET);
    }

    char line[320];
    if (seekedIntoMiddle && std::fgets(line, sizeof(line), fp) == nullptr) {
        std::fclose(fp);
        return 0;
    }

    uint32_t maxSeq = 0;
    while (std::fgets(line, sizeof(line), fp) != nullptr) {
        uint32_t seq = 0;
        if (std::sscanf(line, "%" SCNu32 ",", &seq) == 1 && seq > maxSeq) {
            maxSeq = seq;
        }
    }

    std::fclose(fp);
    return maxSeq;
}

void
Storage::recoverMaxSeqFromStorage() {
    uint32_t diskMaxSeq = 0;
    if (_spiffsMounted) {
        const uint32_t spiffsMax = readMaxSeqFromTail(kSpiffsFileActive);
        if (spiffsMax > diskMaxSeq) {
            diskMaxSeq = spiffsMax;
        }
    }
    if (_isMounted) {
        const uint32_t sdMax = readMaxSeqFromTail(kFileActive);
        if (sdMax > diskMaxSeq) {
            diskMaxSeq = sdMax;
        }
    }

    if (diskMaxSeq > _persistedSeq) {
        ESP_LOGI(TAG, "recoverMaxSeqFromStorage - Advancing seq from %" PRIu32 " to %" PRIu32 " (recovered from CSV tail)",
                 _persistedSeq, diskMaxSeq);
        _persistedSeq = diskMaxSeq;
        _nextSeq      = diskMaxSeq;
    }
}

uint32_t
Storage::countRowsAfterSeq(const char *path, uint32_t afterSeq) {
    // Fast skip: if the file doesn't exist or its tail seq is already acked, skip full scan.
    const uint32_t tailMax = readMaxSeqFromTail(path);
    if (tailMax == 0 || tailMax <= afterSeq) {
        return 0;
    }

    std::FILE *fp = std::fopen(path, "r");
    if (fp == nullptr) {
        return 0;
    }

    uint32_t count = 0;
    char line[320];
    while (std::fgets(line, sizeof(line), fp) != nullptr) {
        uint32_t seq = 0;
        if (std::sscanf(line, "%" SCNu32 ",", &seq) == 1 && seq > afterSeq) {
            ++count;
        }
    }

    std::fclose(fp);
    return count;
}

void
Storage::recoverBufferedCount() {
    uint32_t total = 0;
    if (_spiffsMounted) {
        for (const char *path : kSpiffsFilesOldestFirst) {
            total += countRowsAfterSeq(path, _ackedSeq);
        }
    }
    if (_isMounted) {
        for (const char *path : kSdFilesOldestFirst) {
            total += countRowsAfterSeq(path, _ackedSeq);
        }
    }
    _bufferedRows = total;
    ESP_LOGI(TAG, "recoverBufferedCount - Recovered %" PRIu32 " buffered rows after seq=%" PRIu32,
             _bufferedRows, _ackedSeq);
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
    resetReplayCursor();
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

    const char *const *ringFiles = _isMounted ? kSdFilesOldestFirst : kSpiffsFilesOldestFirst;
    const size_t ringCount = _isMounted ? kSdFileCount : kSpiffsFileCount;

    unlink(ringFiles[0]);
    for (size_t i = 0; i + 1 < ringCount; ++i) {
        unlink(ringFiles[i]);
        if (rename(ringFiles[i + 1], ringFiles[i]) != 0 && errno != ENOENT) {
            ESP_LOGE(TAG, "rotateIfNeeded - Rename %s -> %s failed (errno=%d)",
                     ringFiles[i + 1], ringFiles[i], errno);
        }
    }
    resetReplayCursor();

    openActiveFile();
}

uint32_t
Storage::nextSeq() {
    return ++_nextSeq;
}

bool
Storage::appendReading(const reading_t &reading, bool countAsBuffered) {
    if ((!_isMounted && !_spiffsMounted) || _mutex == nullptr) {
        return false;
    }

    xSemaphoreTake(static_cast<SemaphoreHandle_t>(_mutex), portMAX_DELAY);

    // Periodically attempt to remount SD card if currently running on SPIFFS fallback[span_3](start_span)[span_3](end_span)
    const int64_t nowUs = esp_timer_get_time();
    if (!_isMounted) {
        if ((nowUs - _lastSdRetryUs) >= kSdRetryIntervalUs) {
            _lastSdRetryUs = nowUs;
            if (mountSdCard()) {
                ESP_LOGI(TAG, "SD card reconnected! Switching active buffer from SPIFFS back to %s (30s persist interval)", kMountPoint);
                _lastPersistWriteUs = 0;
                resetReplayCursor();
                openActiveFile();
            }
        }
    }

    // Reduce flash/SD wear: persist to SD or SPIFFS at most once every 30 s.
    // Live 1 Hz MQTT publishing still proceeds through publishQueue.
    if (_lastPersistWriteUs != 0 && (nowUs - _lastPersistWriteUs) < kPersistIntervalUs) {
        xSemaphoreGive(static_cast<SemaphoreHandle_t>(_mutex));
        return true;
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
            if (written > 0 && r.epoch_s > 0) {
                const int tw = std::fprintf(
                    fp,
                    "%sts=%" PRId64,
                    (r.metricCount == 0) ? "" : ";",
                    r.epoch_s
                );
                if (tw <= 0) {
                    written = -1;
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

    if (ok) {
        _lastPersistWriteUs = nowUs;
        _persistedSeq = reading.seq;
        if (countAsBuffered) {
            ++_bufferedRows;
        }

        if (_persistedSeq != _lastNvsSeqValue &&
            (nowUs - _lastNvsSeqPersistUs) >= kNvsPersistIntervalUs) {
            if (persistU32ToNvs(kNvsKeySeq, _persistedSeq)) {
                _lastNvsSeqValue = _persistedSeq;
                _lastNvsSeqPersistUs = nowUs;
            }
        }
    }

    xSemaphoreGive(static_cast<SemaphoreHandle_t>(_mutex));

    if (!ok) {
        ESP_LOGE(TAG, "appendReading - Write/flush failed for seq=%" PRIu32, reading.seq);
        return false;
    }

    return true;
}

bool
Storage::commitAckedSeq(uint32_t seq) {
    if (seq <= _ackedSeq) {
        return true; // Already acked
    }

    if (_mutex != nullptr) {
        xSemaphoreTake(static_cast<SemaphoreHandle_t>(_mutex), portMAX_DELAY);
    }

    if (seq > _ackedSeq) {
        _ackedSeq = seq;
        const int64_t nowUs = esp_timer_get_time();
        if (_ackedSeq != _lastNvsAckValue &&
            (nowUs - _lastNvsAckPersistUs) >= kNvsPersistIntervalUs) {
            if (persistU32ToNvs(kNvsKeyAckSeq, _ackedSeq)) {
                _lastNvsAckValue = _ackedSeq;
                _lastNvsAckPersistUs = nowUs;
            }
        }
    }

    if (_mutex != nullptr) {
        xSemaphoreGive(static_cast<SemaphoreHandle_t>(_mutex));
    }
    return true;
}

void
Storage::onReplayedAcked(size_t count) {
    if (count == 0) {
        return;
    }
    if (_mutex != nullptr) {
        xSemaphoreTake(static_cast<SemaphoreHandle_t>(_mutex), portMAX_DELAY);
    }
    const uint32_t dec = static_cast<uint32_t>(count);
    _bufferedRows = (_bufferedRows > dec) ? (_bufferedRows - dec) : 0;
    if (_mutex != nullptr) {
        xSemaphoreGive(static_cast<SemaphoreHandle_t>(_mutex));
    }
}

void
Storage::resetBufferedRows() {
    if (_mutex != nullptr) {
        xSemaphoreTake(static_cast<SemaphoreHandle_t>(_mutex), portMAX_DELAY);
    }
    _bufferedRows = 0;
    if (_mutex != nullptr) {
        xSemaphoreGive(static_cast<SemaphoreHandle_t>(_mutex));
    }
}

void
Storage::resetReplayCursor() {
    _spiffsCursor  = {};
    _sdCursor      = {};
    _mergeActive   = false;
    _mergeAfterSeq = 0;
}

size_t
Storage::readFileAfterSeq(
    const char *path,
    size_t fileIdx,
    uint32_t afterSeq,
    long startOffset,
    long *endOffset,
    reading_t *outBuffer,
    size_t *outFileIdx,
    long *outStartOffsets,
    size_t maxCount
) {
    if (endOffset != nullptr) {
        *endOffset = 0;
    }
    if (maxCount == 0) {
        return 0;
    }

    std::FILE *fp = std::fopen(path, "r");
    if (fp == nullptr) {
        return 0; // Rotated archive does not exist yet
    }

    if (startOffset > 0 && std::fseek(fp, startOffset, SEEK_SET) != 0) {
        startOffset = 0;
        std::fseek(fp, 0, SEEK_SET);
    }

    size_t count = 0;
    size_t linesRead = 0;
    size_t parseFail = 0;
    uint32_t maxSeqSeen = 0;
    char line[320];

    while (count < maxCount) {
        const long lineStart = std::ftell(fp);
        if (std::fgets(line, sizeof(line), fp) == nullptr) {
            break;
        }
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
            if (linesRead > 1 || startOffset > 0) {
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
                        if (std::strcmp(token, "ts") == 0) {
                            r.epoch_s = std::strtoll(eq + 1, nullptr, 10);
                        } else {
                            r.addMetric(token, std::strtof(eq + 1, nullptr));
                        }
                    }
                    token = std::strtok(nullptr, ",;\r\n");
                }
            }
            if (outFileIdx != nullptr) {
                outFileIdx[count] = fileIdx;
            }
            if (outStartOffsets != nullptr) {
                outStartOffsets[count] = (lineStart >= 0) ? lineStart : 0;
            }
            outBuffer[count++] = r;
        }
    }

    if (endOffset != nullptr) {
        const long pos = std::ftell(fp);
        *endOffset = (pos >= 0) ? pos : 0;
    }

    if (count == 0 && linesRead > 0 && startOffset == 0) {
        ESP_LOGW(TAG, "readFileAfterSeq(%s, after=%" PRIu32 ") -> 0 matches (lines=%zu, parseFail=%zu, maxSeq=%" PRIu32 ")",
                 path, afterSeq, linesRead, parseFail, maxSeqSeen);
    }

    std::fclose(fp);
    return count;
}

size_t
Storage::readStreamChunk(
    const char *const *filesOldestFirst,
    size_t fileCount,
    StreamCursor &cursor,
    uint32_t afterSeq,
    reading_t *outBuffer,
    size_t *outFileIdx,
    long *outStartOffsets,
    size_t maxCount,
    size_t &nextFileIdx,
    long &nextOffset
) {
    size_t startIdx = 0;
    long startOffset = 0;
    if (cursor.valid && cursor.fileIdx < fileCount && cursor.afterSeq <= afterSeq) {
        startIdx = cursor.fileIdx;
        startOffset = cursor.offset;
    }

    size_t total = 0;
    nextFileIdx = startIdx;
    nextOffset = 0;

    for (size_t i = startIdx; i < fileCount; ++i) {
        if (total >= maxCount) {
            break;
        }
        const uint32_t cursorSeq = (total > 0) ? outBuffer[total - 1].seq : afterSeq;
        long endOffset = 0;
        const long fileStartOffset = (i == startIdx) ? startOffset : 0;
        const size_t got = readFileAfterSeq(
            filesOldestFirst[i],
            i,
            cursorSeq,
            fileStartOffset,
            &endOffset,
            outBuffer + total,
            outFileIdx + total,
            outStartOffsets + total,
            maxCount - total
        );
        total += got;
        if (total >= maxCount) {
            nextFileIdx = i;
            nextOffset = endOffset;
            break;
        }
        nextFileIdx = i + 1;
        nextOffset = 0;
    }

    return total;
}

size_t
Storage::readUnackedChunk(uint32_t afterSeq, reading_t *outBuffer, size_t maxCount) {
    if ((!_isMounted && !_spiffsMounted) || _mutex == nullptr || outBuffer == nullptr || maxCount == 0) {
        return 0;
    }

    if (maxCount > kMaxMergeBatch) {
        maxCount = kMaxMergeBatch;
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

    if (!_mergeActive || afterSeq != _mergeAfterSeq) {
        resetReplayCursor();
    }

    // Static merge buffers protected by _mutex (zero heap alloc, zero task stack growth)
    static reading_t spiffsBuf[kMaxMergeBatch];
    static size_t    spiffsFileIdx[kMaxMergeBatch];
    static long      spiffsOffsets[kMaxMergeBatch];

    static reading_t sdBuf[kMaxMergeBatch];
    static size_t    sdFileIdx[kMaxMergeBatch];
    static long      sdOffsets[kMaxMergeBatch];

    size_t spiffsNextFile = 0;
    long   spiffsNextOff  = 0;
    size_t spiffsCount = 0;
    if (_spiffsMounted) {
        spiffsCount = readStreamChunk(
            kSpiffsFilesOldestFirst, kSpiffsFileCount, _spiffsCursor,
            afterSeq, spiffsBuf, spiffsFileIdx, spiffsOffsets, maxCount,
            spiffsNextFile, spiffsNextOff
        );
    }

    size_t sdNextFile = 0;
    long   sdNextOff  = 0;
    size_t sdCount = 0;
    if (_isMounted) {
        sdCount = readStreamChunk(
            kSdFilesOldestFirst, kSdFileCount, _sdCursor,
            afterSeq, sdBuf, sdFileIdx, sdOffsets, maxCount,
            sdNextFile, sdNextOff
        );
    }

    // Two-pointer merge in strictly ascending seq order (deduplicates equal seq)
    size_t si = 0;
    size_t di = 0;
    size_t total = 0;
    while (total < maxCount && (si < spiffsCount || di < sdCount)) {
        if (si < spiffsCount && (di >= sdCount || spiffsBuf[si].seq < sdBuf[di].seq)) {
            outBuffer[total++] = spiffsBuf[si++];
        } else if (di < sdCount && (si >= spiffsCount || sdBuf[di].seq < spiffsBuf[si].seq)) {
            outBuffer[total++] = sdBuf[di++];
        } else {
            // Same seq present in both stores -> emit once, advance both
            outBuffer[total++] = sdBuf[di++];
            ++si;
        }
    }

    if (total > 0) {
        const uint32_t lastSeq = outBuffer[total - 1].seq;

        auto updateCursor = [lastSeq](StreamCursor &cur, size_t consumed, size_t count,
                                      size_t fileCount, const size_t *itemFiles, const long *itemOffs,
                                      size_t nextFile, long nextOff) {
            if (count == 0) {
                cur.valid = false;
                return;
            }
            if (consumed == 0) {
                // None consumed -> keep cursor at exact start of first unconsumed item
                cur.valid    = true;
                cur.fileIdx  = itemFiles[0];
                cur.offset   = itemOffs[0];
                cur.afterSeq = lastSeq;
            } else if (consumed < count) {
                // Partially consumed -> park cursor at exact start of next unconsumed item
                cur.valid    = true;
                cur.fileIdx  = itemFiles[consumed];
                cur.offset   = itemOffs[consumed];
                cur.afterSeq = lastSeq;
            } else {
                // All consumed -> advance cursor to end of last scanned position
                cur.valid    = (nextFile < fileCount);
                cur.fileIdx  = nextFile;
                cur.offset   = nextOff;
                cur.afterSeq = lastSeq;
            }
        };

        updateCursor(_spiffsCursor, si, spiffsCount, kSpiffsFileCount,
                     spiffsFileIdx, spiffsOffsets, spiffsNextFile, spiffsNextOff);
        updateCursor(_sdCursor, di, sdCount, kSdFileCount,
                     sdFileIdx, sdOffsets, sdNextFile, sdNextOff);

        _mergeActive   = true;
        _mergeAfterSeq = lastSeq;
    } else {
        resetReplayCursor();
    }

    if (reopenAfterScan) {
        openActiveFile();
    }

    xSemaphoreGive(static_cast<SemaphoreHandle_t>(_mutex));
    return total;
}

} // namespace STORAGE
} // namespace FIRMWARE
