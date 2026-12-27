#include <string.h>
#include "esp_err.h"
#include "esp_log.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "host/ble_hs.h"
#include "host/ble_gap.h"
#include "host/ble_gatt.h"
#include "services/gap/ble_svc_gap.h"
#include "services/gatt/ble_svc_gatt.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"

static const char *BLE_TAG = "VoiceLightBLE";
static QueueHandle_t action_queue;
static const ble_uuid16_t service_uuid = BLE_UUID16_INIT(0xFFF0);
static const ble_uuid16_t command_uuid = BLE_UUID16_INIT(0xFFF1);
static uint8_t own_addr_type;

static void start_advertising(void) {
    int rc = ble_hs_id_infer_auto(0, &own_addr_type);
    if (rc != 0) {
        ESP_LOGE(BLE_TAG, "Address setup failed: %d", rc);
        return;
    }
    struct ble_hs_adv_fields fields = {};
    fields.flags = BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP;
    fields.name = (const uint8_t *)ble_svc_gap_device_name();
    fields.name_len = strlen(ble_svc_gap_device_name());
    fields.name_is_complete = 1;
    fields.uuids16 = &service_uuid;
    fields.num_uuids16 = 1;
    fields.uuids16_is_complete = 1;
    rc = ble_gap_adv_set_fields(&fields);
    if (rc != 0) {
        ESP_LOGE(BLE_TAG, "Advertisement setup failed: %d", rc);
        return;
    }
    struct ble_gap_adv_params params = {};
    params.conn_mode = BLE_GAP_CONN_MODE_UND;
    params.disc_mode = BLE_GAP_DISC_MODE_GEN;
    rc = ble_gap_adv_start(own_addr_type, nullptr, BLE_HS_FOREVER, &params,
                           [](struct ble_gap_event *event, void *) -> int {
                               if (event->type == BLE_GAP_EVENT_CONNECT) {
                                   if (event->connect.status == 0) ESP_LOGI(BLE_TAG, "Phone connected");
                                   else start_advertising();
                               } else if (event->type == BLE_GAP_EVENT_DISCONNECT) {
                                   ESP_LOGI(BLE_TAG, "Phone disconnected");
                                   start_advertising();
                               }
                               return 0;
                           }, nullptr);
    if (rc != 0) ESP_LOGE(BLE_TAG, "Advertising start failed: %d", rc);
    else ESP_LOGI(BLE_TAG, "Advertising as VoiceLight; service FFF0, command FFF1");
}

static int command_access(uint16_t, uint16_t, struct ble_gatt_access_ctxt *ctxt, void *) {
    if (ctxt->op != BLE_GATT_ACCESS_OP_WRITE_CHR) return BLE_ATT_ERR_UNLIKELY;
    const uint16_t len = OS_MBUF_PKTLEN(ctxt->om);
    if (len != 1) return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
    uint8_t value = 0;
    if (os_mbuf_copydata(ctxt->om, 0, 1, &value) != 0) return BLE_ATT_ERR_UNLIKELY;
    uint8_t command;
    if (value == '1') command = 1;
    else if (value == '0') command = 2;
    else return BLE_ATT_ERR_VALUE_NOT_ALLOWED;
    if (xQueueSend(action_queue, &command, 0) != pdTRUE) return BLE_ATT_ERR_INSUFFICIENT_RES;
    ESP_LOGI(BLE_TAG, "Phone command accepted: %s", command == 1 ? "open" : "close");
    return 0;
}

static const struct ble_gatt_svc_def services[] = {
    {.type = BLE_GATT_SVC_TYPE_PRIMARY,
     .uuid = &service_uuid.u,
     .characteristics = (struct ble_gatt_chr_def[]){{
         .uuid = &command_uuid.u,
         .access_cb = command_access,
         .flags = BLE_GATT_CHR_F_WRITE,
     }, {0}}},
    {0},
};

static void on_sync(void) { start_advertising(); }
static void host_task(void *) { nimble_port_run(); nimble_port_freertos_deinit(); }

void ble_control_init(QueueHandle_t queue) {
    action_queue = queue;
    ESP_ERROR_CHECK(nimble_port_init());
    ble_svc_gap_init();
    ble_svc_gatt_init();
    ble_svc_gap_device_name_set("VoiceLight");
    ble_hs_cfg.sync_cb = on_sync;
    int rc = ble_gatts_count_cfg(services);
    if (rc == 0) rc = ble_gatts_add_svcs(services);
    if (rc != 0) {
        ESP_LOGE(BLE_TAG, "GATT setup failed: %d", rc);
        return;
    }
    nimble_port_freertos_init(host_task);
}
