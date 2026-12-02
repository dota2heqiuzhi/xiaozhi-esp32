#ifndef _APPLICATION_H_
#define _APPLICATION_H_

#include <freertos/FreeRTOS.h>
#include <freertos/event_groups.h>
#include <freertos/task.h>
#include <esp_timer.h>

#include <string>
#include <mutex>
#include <deque>
#include <memory>
#include <functional>
#include <atomic>

#include "protocol.h"
#include "ota.h"
#include "audio_service.h"
#include "device_state.h"
#include "device_state_machine.h"

// Main event bits
#define MAIN_EVENT_SCHEDULE             (1 << 0)
#define MAIN_EVENT_SEND_AUDIO           (1 << 1)
#define MAIN_EVENT_WAKE_WORD_DETECTED   (1 << 2)
#define MAIN_EVENT_VAD_CHANGE           (1 << 3)
#define MAIN_EVENT_ERROR                (1 << 4)
#define MAIN_EVENT_ACTIVATION_DONE      (1 << 5)
#define MAIN_EVENT_CLOCK_TICK           (1 << 6)
#define MAIN_EVENT_NETWORK_CONNECTED    (1 << 7)
#define MAIN_EVENT_NETWORK_DISCONNECTED (1 << 8)
#define MAIN_EVENT_TOGGLE_CHAT          (1 << 9)
#define MAIN_EVENT_START_LISTENING      (1 << 10)
#define MAIN_EVENT_STOP_LISTENING       (1 << 11)
#define MAIN_EVENT_STATE_CHANGED        (1 << 12)
#define MAIN_EVENT_START_SINGLE_TURN    (1 << 13)
#define MAIN_EVENT_ABORT_TO_IDLE        (1 << 14)


enum AecMode {
    kAecOff,
    kAecOnDeviceSide,
    kAecOnServerSide,
};

class Application {
public:
    static Application& GetInstance() {
        static Application instance;
        return instance;
    }
    // Delete copy constructor and assignment operator
    Application(const Application&) = delete;
    Application& operator=(const Application&) = delete;

    /**
     * Initialize the application
     * This sets up display, audio, network callbacks, etc.
     * Network connection starts asynchronously.
     */
    void Initialize();

    /**
     * Run the main event loop
     * This function runs in the main task and never returns.
     * It handles all events including network, state changes, and user interactions.
     */
    void Run();

    DeviceState GetDeviceState() const { return state_machine_.GetState(); }
    bool IsVoiceDetected() const { return audio_service_.IsVoiceDetected(); }
    
    /**
     * Request state transition
     * Returns true if transition was successful
     */
    bool SetDeviceState(DeviceState state);

    /**
     * Schedule a callback to be executed in the main task
     */
    void Schedule(std::function<void()>&& callback);

    /**
     * Alert with status, message, emotion and optional sound
     */
    void Alert(const char* status, const char* message, const char* emotion = "", const std::string_view& sound = "");
    void DismissAlert();

    void AbortSpeaking(AbortReason reason);

    /**
     * Toggle chat state (event-based, thread-safe)
     * Sends MAIN_EVENT_TOGGLE_CHAT to be handled in Run()
     */
    void ToggleChatState();

    /**
     * Start listening (event-based, thread-safe)
     * Sends MAIN_EVENT_START_LISTENING to be handled in Run()
     */
    void StartListening();

    /**
     * Start a one-shot conversation turn (event-based, thread-safe).
     * The device listens once, lets the server detect end-of-speech, replies,
     * then returns to Idle after TTS stop instead of continuing multi-turn listening.
     */
    void StartSingleTurn();

    /**
     * Abort current listening/speaking turn and return to Idle (event-based, thread-safe).
     */
    void AbortToIdle();

    /**
     * Stop listening (event-based, thread-safe)
     * Sends MAIN_EVENT_STOP_LISTENING to be handled in Run()
     */
    void StopListening();

    void Reboot();
    void WakeWordInvoke(const std::string& wake_word);
    bool UpgradeFirmware(const std::string& url, const std::string& version = "");
    bool CanEnterSleepMode();
    void SendMcpMessage(const std::string& payload);

    /**
     * 上报一条 client_event 给服务端，用于运营态可观测性。
     *
     * 设计原则：
     * - fire-and-forget，绝不阻塞业务，绝不影响主流程
     * - 失败（protocol 为 null / 通道未开 / SendText 失败）静默忽略
     * - data_json 必须是已经组好的合法 JSON 值字符串；不解析、不转义
     *   常用形态："{\"k\":\"v\"}"；空时直接传 "{}"（也可省略）
     *
     * 典型使用场景（设备没有串口时的"远程现场"）：
     *   - 按键回调里上报 OnClick/OnDoubleClick/... 触发时机 + 当时 state
     *   - SetDeviceState 后上报 state 切换
     *   - AbortSpeaking 等"设备主动结束某状态"的代码路径上报
     */
    void ReportClientEvent(const char* category,
                           const char* name,
                           const std::string& data_json = "{}");

    // Board-provided JSON sent once as client_event system/boot when the first
    // audio channel opens (how the previous run ended).
    void SetBootReport(std::string json) { boot_report_json_ = std::move(json); }

    // esp_timer time of the latest main-loop iteration; 0 before the loop runs.
    // The loop wakes at least every second (clock tick), so a stale value means
    // the main task is stuck.
    int64_t LastMainLoopUs() const { return last_main_loop_us_.load(); }
    void RegisterMcpBroadcastCallback(std::function<void(const std::string&)> callback);
    void SetAecMode(AecMode mode);
    AecMode GetAecMode() const { return aec_mode_; }
    void PlaySound(const std::string_view& sound);
    AudioService& GetAudioService() { return audio_service_; }
    
    /**
     * Reset protocol resources (thread-safe)
     * Can be called from any task to release resources allocated after network connected
     * This includes closing audio channel, resetting protocol and ota objects
     */
    void ResetProtocol();

private:
    Application();
    ~Application();

    std::mutex mutex_;
    std::deque<std::function<void()>> main_tasks_;
    std::unique_ptr<Protocol> protocol_;
    EventGroupHandle_t event_group_ = nullptr;
    esp_timer_handle_t clock_timer_handle_ = nullptr;
    DeviceStateMachine state_machine_;
    ListeningMode listening_mode_ = kListeningModeAutoStop;
    AecMode aec_mode_ = kAecOff;
    std::string last_error_message_;
    AudioService audio_service_;
    std::unique_ptr<Ota> ota_;

    std::function<void(const std::string&)> mcp_broadcast_callback_;

    bool has_server_time_ = false;
    bool aborted_ = false;
    bool assets_version_checked_ = false;
    bool single_turn_mode_ = false;  // Button-initiated one-shot turn: return to Idle after TTS stop
    bool waiting_for_stopped_turn_reply_ = false;
    std::atomic<uint32_t> button_turn_generation_{0};
    bool first_single_turn_welcome_ = true;  // Play welcome sound before the first button-initiated listening turn
    bool play_popup_on_listening_ = false;  // Flag to play popup sound after state changes to listening
    int clock_ticks_ = 0;
    TaskHandle_t activation_task_handle_ = nullptr;
    std::atomic<int64_t> last_main_loop_us_{0};
    std::string boot_report_json_;

    // Client events are queued and sent by their own task, so a stalled
    // WebSocket send never blocks the caller (button callbacks run on the
    // shared esp_timer task). Bounded; overflow is dropped.
    struct PendingClientEvent {
        std::string category;
        std::string name;
        std::string data_json;
        uint64_t ts_ms;
    };
    static constexpr size_t kMaxPendingClientEvents = 16;
    std::mutex client_event_mutex_;
    std::deque<PendingClientEvent> client_events_;
    TaskHandle_t client_event_task_ = nullptr;
    void ClientEventTask();

    // Remote-friendly updates: while the speaker sits idle it asks the OTA
    // server for a newer version every kUpdatePollMinutes and installs it, so
    // a release reaches the device without a power cycle or a button press.
    static constexpr int kUpdatePollMinutes = 15;
    static constexpr int kUpdateIdleMinutes = 5;
    static constexpr int kUpdateMinBattery = 20;
    std::atomic<int64_t> last_state_change_us_{0};
    void UpdatePollTask();


    // Event handlers
    void HandleStateChangedEvent();
    void HandleToggleChatEvent();
    void HandleStartListeningEvent();
    void HandleStartSingleTurnEvent();
    void HandleAbortToIdleEvent();
    void HandleStopListeningEvent();
    void SendPendingAudio();
    void HandleNetworkConnectedEvent();
    void HandleNetworkDisconnectedEvent();
    void HandleActivationDoneEvent();
    void HandleWakeWordDetectedEvent();
    void ContinueOpenAudioChannel(ListeningMode mode);
    void ContinueOpenAudioChannelForSingleTurn(ListeningMode mode);
    void StartSingleTurnListening(ListeningMode mode);
    void ContinueWakeWordInvoke(const std::string& wake_word);

    // Activation task (runs in background)
    void ActivationTask();

    // Helper methods
    void CheckAssetsVersion();
    void CheckNewVersion();
    void InitializeProtocol();
    void ShowActivationCode(const std::string& code, const std::string& message);
    void SetListeningMode(ListeningMode mode);
    ListeningMode GetDefaultListeningMode() const;
    
    // State change handler called by state machine
    void OnStateChanged(DeviceState old_state, DeviceState new_state);
};


class TaskPriorityReset {
public:
    TaskPriorityReset(BaseType_t priority) {
        original_priority_ = uxTaskPriorityGet(NULL);
        vTaskPrioritySet(NULL, priority);
    }
    ~TaskPriorityReset() {
        vTaskPrioritySet(NULL, original_priority_);
    }

private:
    BaseType_t original_priority_;
};

#endif // _APPLICATION_H_
