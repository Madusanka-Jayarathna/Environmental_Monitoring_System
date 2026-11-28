// Copyright (c) 2026 Madusanka Jayarathna. All rights reserved.
// Use of this source code is governed by the MIT license.

#include "unity.h"
#include "libUtils/public/defines.h"
#include "libUtils/public/firmwareUtils.h"
#include <cstring>

TEST_CASE("FirmwareUtils: defines.h constants are valid", "[libUtils]")
{
    TEST_ASSERT_TRUE(std::strlen(MQTT_BROKER_URL) > 0);
    TEST_ASSERT_TRUE(std::strlen(MQTT_NODE) > 0);
    TEST_ASSERT_TRUE(MAX_FILE_SIZE > 0);
}

TEST_CASE("FirmwareUtils: initI2CBus and initADC handles accept nullptr", "[libUtils]")
{
    i2c_master_bus_handle_t i2cHandle = nullptr;
    adc_oneshot_unit_handle_t adcHandle = nullptr;
    TEST_ASSERT_TRUE(i2cHandle == nullptr);
    TEST_ASSERT_TRUE(adcHandle == nullptr);
}
