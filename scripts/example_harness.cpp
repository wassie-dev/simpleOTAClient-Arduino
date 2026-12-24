// Runs an example's setup() and loop() on a simulated device that boots into a
// trial. Build with -DSKETCH="path/to/Example.ino" and run with the serial number
// in the unit's NVS (may be empty) and "offer" or "idle", what the server answers.
// Exits 1 with a message when the sketch would lose a healthy update, keep one that
// never checked in, or not register as a device of its own.

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <string>

#include <simpleota.h>

static const uint32_t DEFAULT_CONFIRM_TIMEOUT_S = 300;
static const uint32_t MANAGED_TRIAL_CHECK_MS = 10000;
static const int FAILED_CHECKS = 2;

static const char* unit_serial;
static bool offering;

static simpleota_config_t config;
static bool managed;
static uint64_t next_managed_check_ms;
static uint64_t now_ms;
static bool trial = true;
static int checks;
static int applies;
static bool last_check_ok;
static uint64_t confirmed_at_ms;
static uint64_t report_sent_at_ms;

static void require(bool ok, const char* what) {
    if (ok) return;
    printf("FAIL: %s\n", what);
    exit(1);
}

struct String : std::string {
    using std::string::string;
    bool isEmpty() const { return empty(); }
};

struct Preferences {
    bool begin(const char*, bool) { return unit_serial[0]; }
    String getString(const char*) { return String(unit_serial); }
};

struct Address {
    String toString() const { return "192.0.2.1"; }
};

enum { WIFI_STA, WL_CONNECTED };

struct {
    void mode(int) {}
    void begin(const char*, const char*) {}
    int status() { return WL_CONNECTED; }
    Address localIP() { return Address(); }
} WiFi;

struct {
    void begin(int) {}
    void print(const char*) {}
    void print(char) {}
    void println(const char*) {}
    template <typename... Args>
    void printf(const char*, Args...) {}
} Serial;

enum { ESP_LOG_INFO, ESP_LOG_DEBUG };
static void esp_log_level_set(const char*, int) {}
static const char* esp_err_to_name(esp_err_t) { return ""; }

esp_err_t simpleota_init(const simpleota_config_t* cfg) {
    require(strncmp(cfg->token, "soto_reg_", 9) == 0, "the token is not a registration token");
    if (cfg->device_id) {
        require(cfg->device_id[0], "the device ID is empty");
        require(strcmp(cfg->device_id, unit_serial) == 0, "the device ID is not this unit's own");
    }
    config = *cfg;
    if (!config.confirm_timeout_s) config.confirm_timeout_s = DEFAULT_CONFIRM_TIMEOUT_S;
    return ESP_OK;
}

esp_err_t simpleota_start(void) {
    managed = true;
    return ESP_OK;
}

esp_err_t simpleota_check(bool* update) {
    last_check_ok = ++checks > FAILED_CHECKS;
    *update = last_check_ok && offering;
    if (last_check_ok && !trial && !report_sent_at_ms) report_sent_at_ms = now_ms;
    return last_check_ok ? ESP_OK : ESP_FAIL;
}

esp_err_t simpleota_confirm(void) {
    if (!trial) return ESP_OK;
    require(last_check_ok, "the trial was confirmed without a successful check-in");
    trial = false;
    confirmed_at_ms = now_ms;
    return ESP_OK;
}

simpleota_result_t simpleota_apply(void) {
    require(!trial, "an update was applied during the trial");
    ++applies;
    return SIMPLEOTA_NO_OFFER;
}

static void managed_check() {
    bool update = false;
    if (simpleota_check(&update) != ESP_OK) return;
    if (!config.manual_confirm) simpleota_confirm();
    simpleota_event_t event = {};
    event.id = update ? SIMPLEOTA_EVENT_UPDATE_AVAILABLE : SIMPLEOTA_EVENT_CHECK_DONE;
    if (config.event_cb) config.event_cb(&event, config.user_ctx);
}

static void delay(uint32_t ms) {
    now_ms += ms;
    require(!trial || now_ms < config.confirm_timeout_s * 1000ull,
            "a healthy trial missed the confirm timeout");
    if (!managed || !trial || now_ms < next_managed_check_ms) return;
    next_managed_check_ms = now_ms + MANAGED_TRIAL_CHECK_MS;
    managed_check();
}

bool simpleota_is_trial_boot(void) { return trial; }
const char* simpleota_last_offered_version(void) { return ""; }
esp_err_t simpleota_reboot_for_update(void) { return ESP_OK; }

#include SKETCH

int main(int argc, char** argv) {
    require(argc == 3, "usage: <unit serial> offer|idle");
    unit_serial = argv[1];
    offering = strcmp(argv[2], "offer") == 0;

    setup();
    for (int i = 0; i < 100; ++i) loop();
    require(!trial, "the trial was never confirmed");
    if (managed) return 0;
    require(!offering || applies > 0, "an offer was never applied after the trial");
    require(report_sent_at_ms > 0, "the confirmed report was never sent");
    require(report_sent_at_ms - confirmed_at_ms < 60000,
            "the confirmed report waited a minute or more");
    return 0;
}
