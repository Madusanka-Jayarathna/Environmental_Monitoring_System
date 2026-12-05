// Copyright (c) 2026 Madusanka Jayarathna. All rights reserved.
// Use of this source code is governed by the MIT license.

#include "components/libInference/public/AnomalyDetector.h"
#include "components/libComponentHandler/public/ComponentHandler.h"
#include "components/libInference/private/anomaly_model_data.h"

#include <algorithm>
#include <cinttypes>
#include <cmath>
#include <cstring>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "tensorflow/lite/micro/micro_interpreter.h"
#include "tensorflow/lite/micro/micro_mutable_op_resolver.h"
#include "tensorflow/lite/micro/schema/schema_generated.h"

namespace FIRMWARE {
namespace INFERENCE {

namespace {
constexpr const char *TAG = "AnomalyDetector";
constexpr size_t kTensorArenaSize = 16 * 1024;
constexpr float kMseThreshold = FIRMWARE::ANOMALY_MODEL::kAnomalyThreshold;
constexpr const char *kFeatureNames[] = {"temp", "hum", "pressure", "moisture"};

struct DetectorImpl {
    uint8_t                           *tensorArena = nullptr;
    const tflite::Model               *model       = nullptr;
    tflite::MicroMutableOpResolver<4> *resolver    = nullptr;
    tflite::MicroInterpreter          *interpreter = nullptr;
    TfLiteTensor                      *input       = nullptr;
    TfLiteTensor                      *output      = nullptr;
};
} // namespace

AnomalyDetector::~AnomalyDetector() {
    auto *impl = static_cast<DetectorImpl *>(_impl);
    if (impl != nullptr) {
        delete impl->interpreter;
        delete impl->resolver;
        if (impl->tensorArena != nullptr) {
            heap_caps_free(impl->tensorArena);
        }
        delete impl;
        _impl = nullptr;
    }
}

bool
AnomalyDetector::init() {
    auto *impl = new DetectorImpl();

    impl->tensorArena = static_cast<uint8_t *>(
        heap_caps_malloc(kTensorArenaSize, MALLOC_CAP_8BIT | MALLOC_CAP_INTERNAL)
    );
    if (impl->tensorArena == nullptr) {
        ESP_LOGE(TAG, "init - Failed to allocate %zu-byte tensor arena", kTensorArenaSize);
        delete impl;
        return false;
    }

    impl->model = tflite::GetModel(FIRMWARE::ANOMALY_MODEL::gAnomalyModelData);
    if (impl->model->version() != TFLITE_SCHEMA_VERSION) {
        ESP_LOGE(TAG, "init - Model schema version %" PRIu32 " != %d",
                 impl->model->version(), TFLITE_SCHEMA_VERSION);
        heap_caps_free(impl->tensorArena);
        delete impl;
        return false;
    }

    impl->resolver = new tflite::MicroMutableOpResolver<4>();
    impl->resolver->AddFullyConnected();
    impl->resolver->AddRelu();
    impl->resolver->AddQuantize();
    impl->resolver->AddDequantize();

    impl->interpreter = new tflite::MicroInterpreter(
        impl->model,
        *impl->resolver,
        impl->tensorArena,
        kTensorArenaSize
    );

    if (impl->interpreter->AllocateTensors() != kTfLiteOk) {
        ESP_LOGE(TAG, "init - AllocateTensors() failed");
        delete impl->interpreter;
        delete impl->resolver;
        heap_caps_free(impl->tensorArena);
        delete impl;
        return false;
    }

    impl->input  = impl->interpreter->input(0);
    impl->output = impl->interpreter->output(0);
    _impl = impl;

    ESP_LOGI(TAG, "init - TFLite Micro ready (arena used: %zu / %zu bytes, MSE threshold=%.5f)",
             impl->interpreter->arena_used_bytes(), kTensorArenaSize, kMseThreshold);
    return true;
}

InferenceResult
AnomalyDetector::pushAndInfer(const reading_t &reading) {
    InferenceResult res{};
    auto *impl = static_cast<DetectorImpl *>(_impl);
    if (impl == nullptr || impl->interpreter == nullptr) {
        return res;
    }

    // Extract all 4 sensor metrics from reading_t[span_5](start_span)[span_5](end_span)
    float rawFeats[kNumFeatures] = {};
    for (size_t f = 0; f < kNumFeatures; ++f) {
        bool found = false;
        for (uint8_t metric = 0; metric < reading.metricCount; ++metric) {
            if (std::strcmp(reading.metrics[metric].key, kFeatureNames[f]) == 0) {
                rawFeats[f] = reading.metrics[metric].value;
                found = true;
                break;
            }
        }

        if (!found || !std::isfinite(rawFeats[f])) {
            ESP_LOGW(TAG, "pushAndInfer - missing/invalid %s; skipping reading", kFeatureNames[f]);
            return res;
        }
    }
    res.inputValid = true;

    for (size_t f = 0; f < kNumFeatures; ++f) {
        _ringWindow[_writeIdx][f] =
            (rawFeats[f] - FIRMWARE::ANOMALY_MODEL::kFeatureMean[f]) /
            FIRMWARE::ANOMALY_MODEL::kFeatureStd[f];
    }
    _writeIdx = (_writeIdx + 1) % kWindowSize;
    if (_count < kWindowSize) {
        ++_count;
    }

    if (_count < kWindowSize) {
        return res;
    }
    res.windowReady = true;

    const int64_t tStartUs = esp_timer_get_time();

    const float inScale    = impl->input->params.scale;
    const int32_t inZeroPt = impl->input->params.zero_point;
    int8_t *inData         = impl->input->data.int8;

    float normedFlat[kInputDim];
    size_t flatIdx = 0;
    for (size_t step = 0; step < kWindowSize; ++step) {
        const size_t ringIdx = (_writeIdx + step) % kWindowSize;
        for (size_t f = 0; f < kNumFeatures; ++f) {
            const float val = _ringWindow[ringIdx][f];
            normedFlat[flatIdx] = val;
            const int32_t q = static_cast<int32_t>(std::lrintf(val / inScale)) + inZeroPt;
            inData[flatIdx] = static_cast<int8_t>(std::clamp<int32_t>(q, -128, 127));
            ++flatIdx;
        }
    }

    if (impl->interpreter->Invoke() != kTfLiteOk) {
        ESP_LOGE(TAG, "pushAndInfer - TFLite Invoke() failed");
        return res;
    }

    const float outScale    = impl->output->params.scale;
    const int32_t outZeroPt = impl->output->params.zero_point;
    const int8_t *outData   = impl->output->data.int8;

    float sumSqErr = 0.0f;
    for (size_t i = 0; i < kInputDim; ++i) {
        const float reconstructed = (static_cast<int32_t>(outData[i]) - outZeroPt) * outScale;
        const float diff = normedFlat[i] - reconstructed;
        sumSqErr += diff * diff;
    }
    const float mse = sumSqErr / static_cast<float>(kInputDim);

    const int64_t tEndUs = esp_timer_get_time();
    res.latencyUs = static_cast<uint32_t>(tEndUs - tStartUs);
    res.rawMse    = mse;

    const float ratio = mse / std::max(kMseThreshold, 1e-6f);
    res.score   = std::clamp(0.65f * ratio, 0.0f, 1.0f);
    res.anomaly = (mse > kMseThreshold);

    return res;
}

} // namespace INFERENCE
} // namespace FIRMWARE
