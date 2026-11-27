#pragma once
#include <stdint.h>
#include <stddef.h>
typedef int esp_err_t;
typedef uint32_t esp_ota_handle_t;
struct esp_partition_t { uint32_t size; const char *label; uint8_t subtype; };
enum esp_ota_img_states_t { ESP_OTA_IMG_NEW, ESP_OTA_IMG_PENDING_VERIFY, ESP_OTA_IMG_VALID };
#define ESP_OK 0
#define ESP_FAIL -1
#define OTA_WITH_SEQUENTIAL_WRITES 0xfffffffe
#define ESP_PARTITION_SUBTYPE_APP_FACTORY 0
const esp_partition_t *esp_ota_get_running_partition();
esp_err_t esp_ota_get_state_partition(const esp_partition_t *, esp_ota_img_states_t *);
esp_err_t esp_ota_mark_app_valid_cancel_rollback();
esp_err_t esp_ota_mark_app_invalid_rollback_and_reboot();
const esp_partition_t *esp_ota_get_next_update_partition(const esp_partition_t *);
esp_err_t esp_ota_begin(const esp_partition_t *, size_t, esp_ota_handle_t *);
esp_err_t esp_ota_abort(esp_ota_handle_t);
esp_err_t esp_ota_write(esp_ota_handle_t, const void *, size_t);
esp_err_t esp_ota_end(esp_ota_handle_t);
esp_err_t esp_ota_set_boot_partition(const esp_partition_t *);
const char *esp_err_to_name(esp_err_t);
