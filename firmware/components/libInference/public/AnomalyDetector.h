// Copyright (c) 2026 Madusanka Jayarathna. All rights reserved.
// Use of this source code is governed by the MIT license.

#pragma once

#include <cstddef>
#include <cstdint>

namespace FIRMWARE {

struct reading_t;

namespace INFERENCE {

struct InferenceResult {
    bool     inputValid  = false;
    bool     windowReady = false;
    bool     anomaly     = false;
    float    score       = 0.0f;
    float    rawMse      = 0.0f;
    uint32_t latencyUs   = 0;
};

class AnomalyDetector {
public:
    static constexpr size_t kWindowSize  = 60;
    static constexpr size_t kNumFeatures = 4; // [temp, hum, pressure, moisture]
    static constexpr size_t kInputDim    = kWindowSize * kNumFeatures; // 240

public:
    AnomalyDetector() = default;
    ~AnomalyDetector();

    AnomalyDetector(const AnomalyDetector &) = delete;
    AnomalyDetector &operator=(const AnomalyDetector &) = delete;

    bool init();
    InferenceResult pushAndInfer(const reading_t &reading);
    size_t sampleCount() const { return _count; }

private:
    float   _ringWindow[kWindowSize][kNumFeatures] = {};
    size_t  _writeIdx = 0;
    size_t  _count    = 0;
    void   *_impl     = nullptr;
};

} // namespace INFERENCE
} // namespace FIRMWARE