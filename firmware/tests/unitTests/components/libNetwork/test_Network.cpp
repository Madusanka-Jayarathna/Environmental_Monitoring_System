// Copyright (c) 2026 Madusanka Jayarathna. All rights reserved.
// Use of this source code is governed by the MIT license.

#include "unity.h"
#include "libNetwork/public/MqttClient.h"
#include "libNetwork/public/WifiManager.h"
#include <cstring>

using FIRMWARE::NETWORK::MqttClient;
using FIRMWARE::NETWORK::WifiManager;

TEST_CASE("Network: MqttClient::Option defaults", "[libNetwork]")
{
    MqttClient::Option opt;
    TEST_ASSERT_TRUE(std::strcmp(MQTT_BROKER_URL, opt._mqttBrokerURL) == 0);
    TEST_ASSERT_TRUE(std::strcmp(MQTT_NODE, opt._nodeId) == 0);
    TEST_ASSERT_TRUE(std::strcmp("farm/node1/readings", opt._publishTopic) == 0);
    TEST_ASSERT_EQUAL_UINT32(15, opt._keepaliveSec);
}

TEST_CASE("Network: WifiManager::Option defaults and event bits", "[libNetwork]")
{
    WifiManager::Option opt;
    TEST_ASSERT_TRUE(std::strcmp(WIFI_SSID, opt._ssid) == 0);
    TEST_ASSERT_TRUE(std::strcmp(WIFI_PASSWORD, opt._password) == 0);
    TEST_ASSERT_EQUAL_UINT32(1000, opt._initialBackoffMs);
    TEST_ASSERT_EQUAL_UINT32(8000, opt._maxBackoffMs);
    TEST_ASSERT_TRUE(WifiManager::kConnectedBit != WifiManager::kLostBit);
}
