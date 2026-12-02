#include "rescue_monitor.h"

#include "application.h"
#include "config.h"

#include <driver/gpio.h>
#include <driver/rtc_io.h>
#include <esp_attr.h>
#include <esp_log.h>
#include <esp_system.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

namespace rescue {
namespace {

constexpr const char* TAG = "Rescue";
constexpr uint32_t kMagic = 0x52455343;  // "RESC"
constexpr int kPollMs = 100;
constexpr int kForcedRestartHoldMs = 10000;
// The main loop wakes at least once a second for the clock tick, so a minute
// of silence means it is stuck (usually blocked inside a network send).
constexpr int64_t kMainLoopStallUs = 60LL * 1000 * 1000;

enum Reason : uint32_t {
    kNone = 0,
    kButtonHold = 1,
    kMainLoopStall = 2,
};

struct Record {
    uint32_t magic;
    uint32_t reason;
    uint32_t detail_ms;
    uint32_t state;
};

// Survives software, panic and watchdog resets; garbage after power-on, which
// the magic check filters out.
RTC_NOINIT_ATTR Record s_record;
Record s_previous = {};

const char* ReasonName(uint32_t reason) {
    switch (reason) {
        case kButtonHold: return "button_hold_10s";
        case kMainLoopStall: return "main_loop_stall";
        default: return "none";
    }
}

const char* ResetName(esp_reset_reason_t reason) {
    switch (reason) {
        case ESP_RST_POWERON: return "power_on";
        case ESP_RST_EXT: return "external";
        case ESP_RST_SW: return "software";
        case ESP_RST_PANIC: return "panic";
        case ESP_RST_INT_WDT: return "interrupt_watchdog";
        case ESP_RST_TASK_WDT: return "task_watchdog";
        case ESP_RST_WDT: return "other_watchdog";
        case ESP_RST_DEEPSLEEP: return "deep_sleep";
        case ESP_RST_BROWNOUT: return "brownout";
        case ESP_RST_SDIO: return "sdio";
        default: return "unknown";
    }
}

[[noreturn]] void Restart(Reason reason, uint32_t detail_ms) {
    s_record = {kMagic, reason, detail_ms,
                static_cast<uint32_t>(Application::GetInstance().GetDeviceState())};
    ESP_LOGE(TAG, "Restarting: %s after %lu ms", ReasonName(reason),
             static_cast<unsigned long>(detail_ms));
    // Keep the power latch high through the reset; boot code releases the hold
    // in PowerController::LatchPowerOn().
    rtc_gpio_set_level(PWR_EN_GPIO, 1);
    rtc_gpio_hold_en(PWR_EN_GPIO);
    esp_restart();
}

void MonitorTask(void*) {
    // A press that powered the device on must be released before it counts.
    bool armed = gpio_get_level(PWR_BUTTON_GPIO) == 0;
    int held_ms = 0;

    while (true) {
        vTaskDelay(pdMS_TO_TICKS(kPollMs));

        if (gpio_get_level(PWR_BUTTON_GPIO) == 0) {
            armed = true;
            held_ms = 0;
        } else if (armed) {
            held_ms += kPollMs;
            if (held_ms >= kForcedRestartHoldMs) {
                Restart(kButtonHold, held_ms);
            }
        }

        auto& app = Application::GetInstance();
        int64_t last_loop_us = app.LastMainLoopUs();
        if (last_loop_us > 0 && app.GetDeviceState() != kDeviceStateUpgrading) {
            int64_t stalled_us = esp_timer_get_time() - last_loop_us;
            if (stalled_us > kMainLoopStallUs) {
                Restart(kMainLoopStall, static_cast<uint32_t>(stalled_us / 1000));
            }
        }
    }
}

}  // namespace

void Start() {
    s_previous = s_record;
    s_record = {};
    // Above the main loop, audio and network tasks so a busy system cannot
    // starve it; it only reads a GPIO and an atomic every 100 ms.
    xTaskCreate(MonitorTask, "rescue", 3072, nullptr, configMAX_PRIORITIES - 2, nullptr);
    ESP_LOGI(TAG, "Started: hold power %d s to restart", kForcedRestartHoldMs / 1000);
}

std::string BootReport() {
    bool rescued = s_previous.magic == kMagic;
    std::string json = "{\"reset\":\"";
    json += ResetName(esp_reset_reason());
    json += "\",\"rescue\":\"";
    json += rescued ? ReasonName(s_previous.reason) : "none";
    json += "\"";
    if (rescued) {
        json += ",\"detail_ms\":" + std::to_string(s_previous.detail_ms);
        json += ",\"state\":" + std::to_string(s_previous.state);
    }
    json += "}";
    return json;
}

}  // namespace rescue
