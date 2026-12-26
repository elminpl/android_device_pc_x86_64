/*
 * SPDX-License-Identifier: Apache-2.0
 */

#include "battery_publisher.h"

#include <gtest/gtest.h>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <vector>

namespace pc::health {
namespace {

class BatteryPublisherTest : public testing::Test {
protected:
    const std::string prefix = "vendor.pc.battery.";
    std::filesystem::path root;
    std::map<std::string, std::string> properties;
    std::vector<std::pair<std::string, std::string>> writes;
    std::string failKey;
    std::optional<int64_t> seconds = 100;

    void SetUp() override {
        char path[] = "/tmp/pc-publisher-test-XXXXXX";
        const char* result = mkdtemp(path);
        ASSERT_NE(result, nullptr);
        root = result;
    }

    void TearDown() override {
        if (!root.empty()) {
            std::error_code error;
            std::filesystem::remove_all(root, error);
        }
    }

    void write(const std::string& pack,
               const std::string& field,
               const std::string& value) {
        std::filesystem::create_directories(root / pack);
        std::ofstream file(root / pack / field);
        file << value << '\n';
        ASSERT_TRUE(file.good());
    }

    void battery(const std::string& name) {
        write(name, "type", "Battery");
        write(name, "present", "1");
        write(name, "scope", "System");
        write(name, "capacity", "75");
        write(name, "status", "Discharging");
        write(name, "energy_now", "15000000");
        write(name, "energy_full", "20000000");
        write(name, "power_now", "0");
    }

    std::string get(const std::string& key) {
        auto it = properties.find(prefix + key);
        return it == properties.end() ? "" : it->second;
    }

    auto publisher() {
        return std::make_unique<BatteryPackPublisher>(
            [this](const std::string& key) {
                auto it = properties.find(key);
                return it == properties.end()
                        ? std::string{} : it->second;
            },
            [this](const std::string& key,
                   const std::string& value) {
                if (key == failKey) return false;
                properties[key] = value;
                writes.emplace_back(key, value);
                return true;
            },
            [this]() { return seconds; });
    }
};

TEST_F(BatteryPublisherTest, PublishesTwoBatteries) {
    battery("BAT1");
    battery("BAT2");

    publisher()->update(root.string());

    EXPECT_EQ(get("count"), "2");
    EXPECT_EQ(get("pack.0.name"), "BAT1");
    EXPECT_EQ(get("pack.1.name"), "BAT2");
    EXPECT_EQ(get("pack.0.capacity"), "75");
    EXPECT_EQ(get("generation"), "2");
    EXPECT_EQ(get("timestamp"), "100");
}

TEST_F(BatteryPublisherTest, SnapshotGenerationOrder) {
    battery("BAT1");

    publisher()->update(root.string());

    ASSERT_GE(writes.size(), 2u);
    EXPECT_EQ(writes.front().first,
              prefix + "generation");
    EXPECT_EQ(writes.front().second, "1");
    EXPECT_EQ(writes.back().first,
              prefix + "generation");
    EXPECT_EQ(writes.back().second, "2");
}

TEST_F(BatteryPublisherTest, ZeroAndMissingAreDistinct) {
    battery("BAT1");

    publisher()->update(root.string());

    EXPECT_EQ(get("pack.0.power"), "0");
    EXPECT_EQ(get("pack.0.energy_design"), "");
}

TEST_F(BatteryPublisherTest, RestartsAfterCompleteSnapshot) {
    battery("BAT1");

    publisher()->update(root.string());
    EXPECT_EQ(get("generation"), "2");

    publisher()->update(root.string());
    EXPECT_EQ(get("generation"), "4");
}

TEST_F(BatteryPublisherTest, RestartsAfterInterruptedSnapshot) {
    battery("BAT1");
    properties[prefix + "generation"] = "3";
    properties[prefix + "pack.1.name"] = "OLD";

    publisher()->update(root.string());

    EXPECT_EQ(get("generation"), "6");
    EXPECT_EQ(get("count"), "1");
    EXPECT_EQ(get("pack.1.name"), "");
}

TEST_F(BatteryPublisherTest, RemovesStaleBattery) {
    battery("BAT1");
    battery("BAT2");

    publisher()->update(root.string());

    std::filesystem::remove_all(root / "BAT2");
    publisher()->update(root.string());

    EXPECT_EQ(get("count"), "1");
    EXPECT_EQ(get("pack.1.name"), "");
    EXPECT_EQ(get("pack.1.capacity"), "");
}

TEST_F(BatteryPublisherTest, FailedWriteLeavesOddGeneration) {
    battery("BAT1");
    failKey = prefix + "pack.0.capacity";

    publisher()->update(root.string());

    EXPECT_EQ(get("generation"), "1");

    failKey.clear();
    publisher()->update(root.string());

    EXPECT_EQ(get("generation"), "4");
    EXPECT_EQ(get("pack.0.capacity"), "75");
}

TEST_F(BatteryPublisherTest, MissingSysfsInvalidatesSnapshot) {
    battery("BAT1");
    publisher()->update(root.string());

    publisher()->update((root / "missing").string());

    EXPECT_EQ(get("generation"), "3");
}


TEST_F(BatteryPublisherTest, RateLimitsUpdates) {
    battery("BAT1");
    auto instance = publisher();

    instance->update(root.string());
    EXPECT_EQ(get("generation"), "2");

    write("BAT1", "capacity", "70");
    seconds = 104;
    instance->update(root.string());

    EXPECT_EQ(get("generation"), "2");
    EXPECT_EQ(get("pack.0.capacity"), "75");

    seconds = 105;
    instance->update(root.string());

    EXPECT_EQ(get("generation"), "4");
    EXPECT_EQ(get("pack.0.capacity"), "70");
}

TEST_F(BatteryPublisherTest, RecoversWithinSameInstance) {
    battery("BAT1");
    auto instance = publisher();

    failKey = prefix + "pack.0.capacity";
    instance->update(root.string());
    EXPECT_EQ(get("generation"), "1");

    failKey.clear();
    seconds = 105;
    instance->update(root.string());

    EXPECT_EQ(get("generation"), "4");
    EXPECT_EQ(get("pack.0.capacity"), "75");
}

TEST_F(BatteryPublisherTest, HandlesClockFailure) {
    battery("BAT1");
    auto instance = publisher();

    seconds = std::nullopt;
    instance->update(root.string());
    EXPECT_EQ(get("generation"), "2");

    instance->update(root.string());
    EXPECT_EQ(get("generation"), "4");
}

TEST_F(BatteryPublisherTest, TopologyChangeBypassesRateLimit) {
    battery("BAT1");
    auto instance = publisher();
    instance->update(root.string());
    battery("BAT2");
    seconds = 101;
    instance->update(root.string());
    EXPECT_EQ(get("count"), "2");
    EXPECT_EQ(get("timestamp"), "101");
    EXPECT_EQ(get("generation"), "4");
}

TEST_F(BatteryPublisherTest, RejectsExcessiveBatteryCount) {
    for (int i = 0; i < 33; ++i)
        battery("BAT" + std::to_string(i));

    publisher()->update(root.string());

    EXPECT_EQ(get("generation"), "1");
    EXPECT_EQ(get("count"), "");
}

}  // namespace
}  // namespace pc::health
