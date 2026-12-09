#include "system_hud.h"

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <limits>
#include <mutex>
#include <string>
#include <system_error>
#include <vector>

namespace san14 {
namespace {

constexpr auto ThermalRoot = "/sys/class/thermal";
constexpr int Missing = std::numeric_limits<int>::min();

int ReadDegrees(const std::filesystem::path& path) {
    long value = 0;
    if (!(std::ifstream(path) >> value)) return Missing;
    if (value >= 1000) value /= 1000;
    return value > 0 && value < 200 ? static_cast<int>(value) : Missing;
}

void PublishTemperature(const EdenDsmodHostApi& host, int value, const char* key,
                        const char* label) {
    char text[32];
    if (value == Missing) {
        std::snprintf(text, sizeof(text), "%s —", label);
    } else {
        std::snprintf(text, sizeof(text), "%s %d°C", label, value);
    }
    host.publish_text(host.userdata, key, text);
    const auto level = value >= 80 ? "hot" : value >= 70 ? "warm" : "normal";
    char binding[48];
    std::snprintf(binding, sizeof(binding), "%s.%s", key, level);
    host.publish_i64(host.userdata, binding, 1);
}

} // namespace

void SystemHud::SampleTemperatures(std::stop_token stop) {
    using namespace std::chrono;
    std::array<std::vector<std::filesystem::path>, 2> zones;
    auto discover_at = steady_clock::time_point::min();
    std::mutex mutex;
    std::condition_variable_any next_sample;
    std::unique_lock lock(mutex);
    while (!stop.stop_requested()) {
        const auto now = steady_clock::now();
        if (now >= discover_at) {
            discover_at = now + seconds(30);
            zones = {};
            std::error_code error;
            for (std::filesystem::directory_iterator it(ThermalRoot, error), end;
                 !error && it != end && !stop.stop_requested(); it.increment(error)) {
                const auto& path = it->path();
                if (!path.filename().string().starts_with("thermal_zone")) continue;
                std::string type;
                std::string mode;
                std::ifstream(path / "type") >> type;
                std::ifstream(path / "mode") >> mode;
                if (type.find("trip") != std::string::npos || mode.starts_with("disabled")) continue;
                if (type.starts_with("cpu")) zones[0].push_back(path / "temp");
                if (type.starts_with("gpu")) zones[1].push_back(path / "temp");
            }
        }
        for (size_t chip = 0; chip < zones.size(); ++chip) {
            int value = Missing;
            for (const auto& path : zones[chip]) value = std::max(value, ReadDegrees(path));
            temperatures_[chip].store(value, std::memory_order_relaxed);
        }
        next_sample.wait_for(lock, stop, seconds(2), [] { return false; });
    }
}

void SystemHud::Publish(const EdenDsmodHostApi& host) {
    if (!host.publish_text) return;
    if (!reader_.joinable()) {
        reader_ = std::jthread([this](std::stop_token stop) { SampleTemperatures(stop); });
    }
    const auto publish = [&](const char* key, const char* text) {
        host.publish_text(host.userdata, key, text);
    };
    char text[32];
    const auto seconds = std::time(nullptr);
    std::tm local{};
    if (localtime_r(&seconds, &local)) {
        std::strftime(text, sizeof(text), "%H:%M", &local);
        publish("san14.hud.clock", text);
    }
    const auto displayed_fps = host.get_i64(host.userdata, "@perf.display_fps", -1);
    const auto fps = displayed_fps >= 0 ? displayed_fps : host.get_i64(host.userdata, "@perf.fps", -1);
    if (fps >= 0) {
        std::snprintf(text, sizeof(text), "%s %lld FPS", displayed_fps >= 0 ? "上屏" : "原生",
                      static_cast<long long>(fps));
    }
    publish("san14.hud.fps", fps >= 0 ? text : "— FPS");
    const auto battery = host.get_i64(host.userdata, "@device.battery_pct", -1);
    const auto charging = host.get_i64(host.userdata, "@device.charging", 0) == 1;
    if (battery >= 0 && battery <= 100) {
        std::snprintf(text, sizeof(text), "%lld%%%s", static_cast<long long>(battery),
                      charging ? " 充电" : "");
    }
    publish("san14.hud.battery", battery >= 0 && battery <= 100 ? text : "—%");
    PublishTemperature(host, temperatures_[0].load(std::memory_order_relaxed), "san14.hud.cpu", "CPU");
    PublishTemperature(host, temperatures_[1].load(std::memory_order_relaxed), "san14.hud.gpu", "GPU");
}

void SystemHud::Stop() {
    if (!reader_.joinable()) return;
    reader_ = {};
    for (auto& temperature : temperatures_) temperature.store(Missing, std::memory_order_relaxed);
}

} // namespace san14
