// raii_demo.cpp - the ONLY C++ file in the project.
// It shows why a customer would wrap a C handle: construction acquires the
// device, destruction releases it, and copy is deleted to prevent double-free.
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <stdexcept>
#include "ethsdk.h"

namespace {

class Device {
public:
    explicit Device(const ethsdk_config &config) {
        if (ethsdk_init(&dev_, &config) != ETHSDK_OK || dev_ == nullptr) {
            throw std::runtime_error("ethsdk_init failed");
        }
    }

    ~Device() { ethsdk_shutdown(dev_); }

    Device(const Device &) = delete;
    Device &operator=(const Device &) = delete;

    Device(Device &&other) noexcept : dev_(other.dev_) {
        other.dev_ = nullptr;
    }

    void transmit(const uint8_t *frame, uint32_t len) {
        if (ethsdk_tx(dev_, frame, len) != ETHSDK_OK) {
            throw std::runtime_error("ethsdk_tx failed");
        }
    }

    bool receive(uint8_t *out, uint32_t cap, uint32_t &len) {
        return ethsdk_rx_poll(dev_, 0u, out, cap, &len, nullptr) > 0;
    }

    void stats(ethsdk_stats &out) const {
        if (ethsdk_get_stats(dev_, &out) != ETHSDK_OK) {
            throw std::runtime_error("ethsdk_get_stats failed");
        }
    }

private:
    ethsdk_device *dev_ = nullptr;
};

} // namespace

int main() {
    ethsdk_config config;
    if (ethsdk_default_config(&config) != ETHSDK_OK) {
        return 1;
    }
    config.loopback = 1u;

    uint32_t major = 0u, minor = 0u, patch = 0u, abi = 0u;
    ethsdk_version(&major, &minor, &patch, &abi);
    std::printf("cpp RAII: SDK %u.%u.%u (ABI %u)\n", major, minor, patch, abi);

    try {
        Device device(config);
        uint8_t frame[64] = {};
        frame[12] = 0x88u;
        frame[13] = 0xB5u;
        for (uint32_t i = 14u; i < sizeof(frame); ++i) {
            frame[i] = static_cast<uint8_t>(i);
        }

        device.transmit(frame, sizeof(frame));
        uint8_t echoed[64] = {};
        uint32_t len = 0u;
        bool matched = false;
        for (uint32_t spin = 0u; spin < 100u && !matched; ++spin) {
            if (device.receive(echoed, sizeof(echoed), len) &&
                len == sizeof(frame) && std::memcmp(frame, echoed, len) == 0) {
                matched = true;
            }
        }

        ethsdk_stats stats {};
        device.stats(stats);
        std::printf("cpp RAII: loopback=%s tx=%llu rx=%llu\n",
                    matched ? "ok" : "FAILED",
                    static_cast<unsigned long long>(stats.tx_packets),
                    static_cast<unsigned long long>(stats.rx_packets));
        return matched ? 0 : 1;
    } catch (const std::exception &error) {
        std::fprintf(stderr, "cpp RAII: %s\n", error.what());
        return 1;
    }
}
