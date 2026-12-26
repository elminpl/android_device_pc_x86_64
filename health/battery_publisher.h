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

#include "battery_pack.h"

#include <algorithm>
#include <charconv>
#include <ctime>
#include <functional>
#include <utility>

namespace pc::health {

// Publish a consistent snapshot for the Settings application.
class BatteryPackPublisher {
    static constexpr size_t kMaxPacks = 32;
    using Getter = std::function<std::string(
            const std::string&)>;
    using Setter = std::function<bool(
            const std::string&, const std::string&)>;

    using Clock = std::function<std::optional<int64_t>()>;

    Getter getter_;
    Setter setter_;
    Clock clock_;

    static std::optional<int64_t> bootSeconds() {
        struct timespec now {};
        if (clock_gettime(CLOCK_BOOTTIME, &now) != 0)
            return std::nullopt;
        return now.tv_sec;
    }
    uint64_t generation_ = 0;
    size_t previousCount_ = 0;
    bool initialized_ = false;
    std::optional<std::vector<std::string>> lastTopology_;
    int64_t lastPublishSeconds_ = -1;

    bool publish(const std::string& key,
                 const std::string& value) {
        if (getter_(key) == value)
            return true;
        return setter_(key, value);
    }

    static std::string number(
            const std::optional<int64_t>& value) {
        return value ? std::to_string(*value) : "";
    }

public:
    BatteryPackPublisher(Getter getter, Setter setter,
                         Clock clock = bootSeconds)
        : getter_(std::move(getter)),
          setter_(std::move(setter)),
          clock_(std::move(clock)) {}

    void update(
            const std::string& sysfs =
                    "/sys/class/power_supply") {
        const auto seconds = clock_();
        struct timespec now {};
        const bool clockValid = seconds.has_value();
        if (clockValid) now.tv_sec = *seconds;

        const auto topology = listBatteries(sysfs);
        if (topology && lastTopology_ == topology &&
            clockValid && lastPublishSeconds_ >= 0 &&
            now.tv_sec >= lastPublishSeconds_ &&
            now.tv_sec - lastPublishSeconds_ < 5) {
            return;
        }

        if (clockValid)
            lastPublishSeconds_ = now.tv_sec;

        constexpr char prefix[] = "vendor.pc.battery.";
        const std::string generationKey =
                std::string(prefix) + "generation";

        // Recover publication state after a HAL restart.
        if (!initialized_) {
            const auto saved = getter_(generationKey);
            const auto result = std::from_chars(
                    saved.data(),
                    saved.data() + saved.size(),
                    generation_);
            if (result.ec != std::errc{} ||
                result.ptr != saved.data() + saved.size()) {
                generation_ = 0;
            }
            // Advance past any interrupted generation.
            if (generation_ & uint64_t{1})
                ++generation_;

            // A previous process may have written pack
            // properties without updating the count.
            previousCount_ = kMaxPacks;

            initialized_ = true;
        }

        // Odd generation marks an incomplete snapshot.
        generation_ += 2;
        if (!publish(generationKey,
                     std::to_string(generation_ - 1)))
            return;

        auto packs = readBatteryPacks(sysfs);
        if (!packs || packs->size() > kMaxPacks) {
            // Leave the generation odd until a valid snapshot
            // can be published.
            return;
        }

        bool ok = true;

        for (size_t i = 0; i < packs->size(); ++i) {
            const auto& pack = (*packs)[i];
            const std::string base = std::string(prefix) +
                    "pack." + std::to_string(i) + ".";

            auto put = [&](const std::string& key,
                           const std::string& value) {
                // Android non-persistent property values are limited to 91 bytes.
                if (!publish(base + key, value.size() <= 91 ? value : ""))
                    ok = false;
            };

            put("name", pack.name);
            put("status", pack.status);
            put("capacity", number(pack.capacity));
            put("energy_now", number(pack.energyNow));
            put("energy_full", number(pack.energyFull));
            put("energy_design", number(pack.energyDesign));
            put("charge_now", number(pack.chargeNow));
            put("charge_full", number(pack.chargeFull));
            put("charge_design", number(pack.chargeDesign));
            put("voltage", number(pack.voltage));
            put("design_voltage", number(pack.designVoltage));
            put("power", number(pack.power));
            put("current", number(pack.current));
        }

        // Remove stale readings when a battery disappears.
        for (size_t i = packs->size(); i < previousCount_; ++i) {
            const std::string base = std::string(prefix) +
                    "pack." + std::to_string(i) + ".";

            for (const char* field : {
                    "name", "status", "capacity",
                    "energy_now", "energy_full", "energy_design",
                    "charge_now", "charge_full", "charge_design",
                    "voltage", "design_voltage", "power", "current"}) {
                if (!publish(base + field, "")) ok = false;
            }
        }

        previousCount_ = std::max(
                previousCount_, packs->size());

        if (!publish(std::string(prefix) + "count",
                     std::to_string(packs->size())))
            ok = false;

        if (!publish(std::string(prefix) + "timestamp",
                     number(seconds)))
            ok = false;

        // Only complete snapshots receive an even generation.
        if (ok && publish(generationKey,
                          std::to_string(generation_))) {
            previousCount_ = packs->size();
            lastTopology_ = topology;
        }
    }
};

}  // namespace pc::health
