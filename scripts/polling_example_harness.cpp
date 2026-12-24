// Runs a polling example's setup() and loop() on a simulated device that boots
// into a trial. Build with -DSKETCH="path/to/Example.ino"; exits 1 with a message
// when the sketch would lose a healthy update or keep one that never checked in.

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <string>

#include <simpleota.h>

static const uint32_t CONFIRM_TIMEOUT_MS = 300000;
static const int FAILED_CHECKS = 2;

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
    bool begin(const char*, bool) { return false; }
    String getString(const char*) { return String(); }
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

static void delay(uint32_t ms) {
    now_ms += ms;
    require(!trial || now_ms < CONFIRM_TIMEOUT_MS, "a healthy trial missed the confirm timeout");
}

esp_err_t simpleota_init(const simpleota_config_t* cfg) {
    require(strncmp(cfg->token, "soto_reg_", 9) == 0, "the token is not a registration token");
    require(!cfg->device_id || cfg->device_id[0], "the device ID is empty");
    return ESP_OK;
}

esp_err_t simpleota_check(bool* update) {
    last_check_ok = ++checks > FAILED_CHECKS;
    *update = last_check_ok;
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

bool simpleota_is_trial_boot(void) { return trial; }
const char* simpleota_last_offered_version(void) { return ""; }
esp_err_t simpleota_reboot_for_update(void) { return ESP_OK; }

#include SKETCH

int main() {
    setup();
    for (int i = 0; i < 100 && !applies; ++i) loop();
    require(!trial, "the trial was never confirmed");
    require(applies > 0, "an offer was never applied after the trial");
    require(report_sent_at_ms - confirmed_at_ms < 60000,
            "the confirmed report waited a minute or more");
    return 0;
}
