/*
 * SPDX-License-Identifier: Apache-2.0
 */

#include "battery_pack.h"

#include <gtest/gtest.h>
#include <unistd.h>

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <stdexcept>

namespace pc::health {
namespace {

class BatteryPackTest : public testing::Test {
protected:
    std::filesystem::path root;

    void SetUp() override {
        char path[] = "/tmp/pc-battery-test-XXXXXX";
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
        if (!file)
            throw std::runtime_error("Cannot write fixture");
    }

    void battery(const std::string& name) {
        write(name, "type", "Battery");
        write(name, "present", "1");
        write(name, "scope", "System");
    }

    auto read() {
        return readBatteryPacks(root.string());
    }
};

TEST_F(BatteryPackTest, NoBatteries) {
    auto packs = read();
    ASSERT_TRUE(packs);
    EXPECT_TRUE(packs->empty());
}

TEST_F(BatteryPackTest, SingleBattery) {
    battery("BAT0");
    auto packs = read();
    ASSERT_TRUE(packs);
    ASSERT_EQ(packs->size(), 1u);
    EXPECT_EQ(packs->at(0).name, "BAT0");
}

TEST_F(BatteryPackTest, MultipleBatteriesSorted) {
    battery("BAT2");
    battery("BAT0");
    battery("BAT1");

    auto packs = read();
    ASSERT_TRUE(packs);
    ASSERT_EQ(packs->size(), 3u);
    EXPECT_EQ(packs->at(0).name, "BAT0");
    EXPECT_EQ(packs->at(1).name, "BAT1");
    EXPECT_EQ(packs->at(2).name, "BAT2");
}

TEST_F(BatteryPackTest, IgnoresPeripheralBattery) {
    battery("BAT0");
    battery("mouse");
    write("mouse", "scope", "Device");

    auto packs = read();
    ASSERT_TRUE(packs);
    ASSERT_EQ(packs->size(), 1u);
    EXPECT_EQ(packs->at(0).name, "BAT0");
}

TEST_F(BatteryPackTest, IgnoresAbsentBattery) {
    battery("BAT0");
    battery("BAT1");
    write("BAT1", "present", "0");

    auto packs = read();
    ASSERT_TRUE(packs);
    ASSERT_EQ(packs->size(), 1u);
}

TEST_F(BatteryPackTest, IgnoresPowerAdapter) {
    write("AC", "type", "Mains");

    auto packs = read();
    ASSERT_TRUE(packs);
    EXPECT_TRUE(packs->empty());
}

TEST_F(BatteryPackTest, ZeroIsNotMissing) {
    battery("BAT0");
    write("BAT0", "capacity", "0");
    write("BAT0", "energy_now", "0");
    write("BAT0", "power_now", "0");

    auto packs = read();
    ASSERT_TRUE(packs);
    ASSERT_EQ(packs->size(), 1u);

    const auto& pack = packs->at(0);
    EXPECT_EQ(pack.capacity, 0);
    EXPECT_EQ(pack.energyNow, 0);
    EXPECT_EQ(pack.power, 0);
    EXPECT_FALSE(pack.energyFull.has_value());
}

TEST_F(BatteryPackTest, RejectsInvalidMeasurements) {
    battery("BAT0");
    write("BAT0", "energy_now", "-10");
    write("BAT0", "energy_full", "invalid");
    write("BAT0", "voltage_now", "0");
    write("BAT0", "power_now", "123abc");

    auto packs = read();
    ASSERT_TRUE(packs);
    ASSERT_EQ(packs->size(), 1u);

    const auto& pack = packs->at(0);
    EXPECT_FALSE(pack.energyNow);
    EXPECT_FALSE(pack.energyFull);
    EXPECT_FALSE(pack.voltage);
    EXPECT_FALSE(pack.power);
}

TEST_F(BatteryPackTest, ClampsCapacity) {
    battery("BAT0");
    write("BAT0", "capacity", "296");

    auto packs = read();
    ASSERT_TRUE(packs);
    ASSERT_EQ(packs->size(), 1u);
    EXPECT_EQ(packs->at(0).capacity, 100);
}

TEST_F(BatteryPackTest, ReadsChargeBasedBattery) {
    battery("BAT0");
    write("BAT0", "charge_now", "1500000");
    write("BAT0", "charge_full", "2000000");
    write("BAT0", "charge_full_design", "3000000");
    write("BAT0", "current_now", "-500000");

    auto packs = read();
    ASSERT_TRUE(packs);
    ASSERT_EQ(packs->size(), 1u);

    const auto& pack = packs->at(0);
    EXPECT_EQ(pack.chargeNow, 1500000);
    EXPECT_EQ(pack.chargeFull, 2000000);
    EXPECT_EQ(pack.chargeDesign, 3000000);
    EXPECT_EQ(pack.current, -500000);
    EXPECT_FALSE(pack.energyNow);
}

TEST_F(BatteryPackTest, ToshibaDualBattery) {
    battery("BAT1");
    battery("BAT2");

    write("BAT1", "energy_full", "13144000");
    write("BAT2", "energy_full", "11434000");
    write("BAT1", "energy_full_design", "36024000");
    write("BAT2", "energy_full_design", "36024000");
    write("BAT1", "energy_now", "13144000");
    write("BAT2", "energy_now", "10807000");
    write("BAT1", "power_now", "5705000");
    write("BAT2", "power_now", "5226000");
    write("BAT1", "status", "Discharging");
    write("BAT2", "status", "Discharging");

    auto packs = read();
    ASSERT_TRUE(packs);
    ASSERT_EQ(packs->size(), 2u);

    EXPECT_EQ(packs->at(0).energyFull, 13144000);
    EXPECT_EQ(packs->at(1).energyNow, 10807000);
    EXPECT_EQ(packs->at(0).power, 5705000);
    EXPECT_EQ(packs->at(1).power, 5226000);
    EXPECT_EQ(packs->at(1).status, "Discharging");
}

TEST_F(BatteryPackTest, BatteryRemoval) {
    battery("BAT0");
    battery("BAT1");

    auto before = read();
    ASSERT_TRUE(before);
    ASSERT_EQ(before->size(), 2u);

    std::filesystem::remove_all(root / "BAT1");

    auto after = read();
    ASSERT_TRUE(after);
    ASSERT_EQ(after->size(), 1u);
    EXPECT_EQ(after->at(0).name, "BAT0");
}

TEST_F(BatteryPackTest, MissingSysfsDirectory) {
    EXPECT_FALSE(readBatteryPacks(
            (root / "missing").string()));
}

}  // namespace
}  // namespace pc::health
