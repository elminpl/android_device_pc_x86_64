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

#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace pc::health {

struct BatteryPack {
    std::string name;
    std::string status;
    std::optional<int64_t> capacity;
    std::optional<int64_t> energyNow;
    std::optional<int64_t> energyFull;
    std::optional<int64_t> energyDesign;
    std::optional<int64_t> chargeNow;
    std::optional<int64_t> chargeFull;
    std::optional<int64_t> chargeDesign;
    std::optional<int64_t> voltage;
    std::optional<int64_t> designVoltage;
    std::optional<int64_t> power;
    std::optional<int64_t> current;
};

std::optional<std::vector<std::string>> listBatteries(
        const std::string& base = "/sys/class/power_supply");

std::optional<std::vector<BatteryPack>> readBatteryPacks(
        const std::string& base = "/sys/class/power_supply");

}  // namespace pc::health
