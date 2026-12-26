/*
 * Copyright (C) 2026 The LineageOS Project
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *      http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

#include "battery_pack.h"

#include <algorithm>
#include <charconv>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <system_error>

namespace pc::health {
namespace {

std::string readText(const std::string& path) {
    std::ifstream input(path);
    std::string text{
        std::istreambuf_iterator<char>(input),
        std::istreambuf_iterator<char>()
    };

    const auto first = text.find_first_not_of(" \t\r\n\f\v");
    if (first == std::string::npos) return "";

    const auto last = text.find_last_not_of(" \t\r\n\f\v");
    return text.substr(first, last - first + 1);
}

bool parseInteger(const std::string& text, int64_t* value) {
    if (text.empty()) return false;
    const auto result = std::from_chars(
            text.data(), text.data() + text.size(), *value);
    return result.ec == std::errc{} &&
            result.ptr == text.data() + text.size();
}

std::optional<int64_t> readNumber(const std::string& path) {
    int64_t value = 0;
    if (!parseInteger(readText(path), &value) || value <= 0)
        return std::nullopt;
    return value;
}

}  // namespace

// Enumerate present internal batteries in a deterministic order.
std::optional<std::vector<std::string>> listBatteries(
        const std::string& base) {
    std::error_code error;
    std::vector<std::string> batteries;
    std::filesystem::directory_iterator it(base, error), end;
    for (; !error && it != end; it.increment(error)) {
        const std::string dir = it->path();
        if (readText(dir + "/type") != "Battery" ||
            readText(dir + "/scope") == "Device" ||
            readText(dir + "/present") == "0") continue;
        batteries.push_back(dir);
    }
    if (error) return std::nullopt;
    std::sort(batteries.begin(), batteries.end());
    return batteries;
}


// Individual battery readings in native Linux power_supply units.
// Missing values remain distinct from valid zero readings.


std::optional<int64_t> readMeasurement(
        const std::string& path, bool allowNegative = false) {
    int64_t value = 0;
    if (!parseInteger(readText(path), &value))
        return std::nullopt;
    if (!allowNegative && value < 0)
        return std::nullopt;
    return value;
}

BatteryPack readBatteryPack(const std::string& dir) {
    BatteryPack pack;
    pack.name = std::filesystem::path(dir).filename().string();
    pack.status = readText(dir + "/status");

    pack.capacity = readMeasurement(dir + "/capacity");
    if (pack.capacity)
        pack.capacity = std::clamp<int64_t>(*pack.capacity, 0, 100);

    pack.energyNow = readMeasurement(dir + "/energy_now");
    pack.energyFull = readNumber(dir + "/energy_full");
    pack.energyDesign = readNumber(dir + "/energy_full_design");

    pack.chargeNow = readMeasurement(dir + "/charge_now");
    pack.chargeFull = readNumber(dir + "/charge_full");
    pack.chargeDesign = readNumber(dir + "/charge_full_design");

    pack.voltage = readNumber(dir + "/voltage_now");
    pack.designVoltage = readNumber(dir + "/voltage_min_design");

    pack.power = readMeasurement(dir + "/power_now");
    pack.current = readMeasurement(dir + "/current_now", true);

    return pack;
}

std::optional<std::vector<BatteryPack>> readBatteryPacks(
        const std::string& base) {
    auto batteries = listBatteries(base);
    if (!batteries) return std::nullopt;

    std::vector<BatteryPack> packs;
    packs.reserve(batteries->size());

    for (const auto& dir : *batteries)
        packs.push_back(readBatteryPack(dir));

    return packs;
}



}  // namespace pc::health
