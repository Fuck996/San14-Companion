#pragma once

#include "dsmod_module_abi.h"

#include <array>
#include <atomic>
#include <limits>
#include <thread>

namespace san14 {

class SystemHud {
public:
    void Publish(const EdenDsmodHostApi& host);
    void Stop();

private:
    void SampleTemperatures(std::stop_token stop);

    std::array<std::atomic<int>, 2> temperatures_{std::numeric_limits<int>::min(),
                                                  std::numeric_limits<int>::min()};
    std::jthread reader_;
};

} // namespace san14
