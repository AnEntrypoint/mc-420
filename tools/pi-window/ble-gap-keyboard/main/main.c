#include <stdio.h>
#include <string.h>

#include "driver/uart.h"
#include "esp_phy_init.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "host/ble_hs.h"
#include "host/util/util.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "nvs_flash.h"
#include "services/gap/ble_svc_gap.h"
#include "services/gatt/ble_svc_gatt.h"

#define KEYBOARD_NAME "GAP KEYBOARD"
#define PACKET_EVERY_MS 10
#define LONGEST_GAP_MS 10000

static const ble_uuid128_t midi_service = BLE_UUID128_INIT(0x00, 0xC7, 0xC4, 0x4E, 0xE3, 0x6C, 0x51, 0xA7, 0x33, 0x4B, 0xE8, 0xED, 0x5A, 0x0E, 0xB8, 0x03);
static const ble_uuid128_t midi_io = BLE_UUID128_INIT(0xF3, 0x6B, 0x10, 0x9D, 0x66, 0xF2, 0xA9, 0xA1, 0x12, 0x41, 0x68, 0x38, 0xDB, 0xE5, 0x72, 0x77);
static uint16_t midi_handle;
static uint8_t own_address_type;
static volatile uint16_t connection = BLE_HS_CONN_HANDLE_NONE;
static volatile bool subscribed;
static volatile bool in_gap;

static int on_access(uint16_t conn, uint16_t attr, struct ble_gatt_access_ctxt *ctxt, void *arg) { return 0; }

static const struct ble_gatt_svc_def services[] = {
    { .type = BLE_GATT_SVC_TYPE_PRIMARY, .uuid = &midi_service.u, .characteristics = (struct ble_gatt_chr_def[]){
        { .uuid = &midi_io.u, .access_cb = on_access, .val_handle = &midi_handle, .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_WRITE_NO_RSP | BLE_GATT_CHR_F_NOTIFY },
        { 0 } } },
    { 0 },
};

static void advertise(void);

static int on_gap_event(struct ble_gap_event *event, void *arg) {
    switch (event->type) {
    case BLE_GAP_EVENT_CONNECT:
        if (event->connect.status == 0) connection = event->connect.conn_handle;
        else advertise();
        return 0;
    case BLE_GAP_EVENT_DISCONNECT:
        connection = BLE_HS_CONN_HANDLE_NONE;
        subscribed = false;
        advertise();
        return 0;
    case BLE_GAP_EVENT_SUBSCRIBE:
        if (event->subscribe.attr_handle == midi_handle) subscribed = event->subscribe.cur_notify;
        return 0;
    default:
        return 0;
    }
}

static void advertise(void) {
    struct ble_hs_adv_fields advertised = { .flags = BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP, .uuids128 = &midi_service, .num_uuids128 = 1, .uuids128_is_complete = 1 };
    struct ble_hs_adv_fields answered = { .name = (const uint8_t *)KEYBOARD_NAME, .name_len = strlen(KEYBOARD_NAME), .name_is_complete = 1 };
    struct ble_gap_adv_params how = { .conn_mode = BLE_GAP_CONN_MODE_UND, .disc_mode = BLE_GAP_DISC_MODE_GEN };
    ble_gap_adv_set_fields(&advertised);
    ble_gap_adv_rsp_set_fields(&answered);
    ble_gap_adv_start(own_address_type, NULL, BLE_HS_FOREVER, &how, on_gap_event, NULL);
}

static void on_sync(void) {
    ble_hs_util_ensure_addr(0);
    ble_hs_id_infer_auto(0, &own_address_type);
    advertise();
}

static void host_task(void *arg) {
    nimble_port_run();
    nimble_port_freertos_deinit();
}

static void keep_talking(void *arg) {
    TickType_t woke = xTaskGetTickCount();
    for (;;) {
        vTaskDelayUntil(&woke, pdMS_TO_TICKS(PACKET_EVERY_MS));
        if (!subscribed || in_gap) continue;
        const uint32_t ms = (uint32_t)(esp_timer_get_time() / 1000) & 0x1FFF;
        const uint8_t active_sensing[] = { (uint8_t)(0x80 | ms >> 7), (uint8_t)(0x80 | (ms & 0x7F)), 0xFE };
        struct os_mbuf *packet = ble_hs_mbuf_from_flat(active_sensing, sizeof active_sensing);
        if (packet) ble_gatts_notify_custom(connection, midi_handle, packet);
    }
}

static void silence_radio(int ms) {
    in_gap = true;
    printf("GAP_START\n");
    fflush(stdout);
    const int64_t began = esp_timer_get_time();
    esp_phy_disable(PHY_MODEM_BT);
    vTaskDelay(pdMS_TO_TICKS(ms));
    esp_phy_enable(PHY_MODEM_BT);
    in_gap = false;
    printf("GAP_END %lld\n", (long long)((esp_timer_get_time() - began) / 1000));
    fflush(stdout);
}

static void obey_serial(void) {
    char line[32];
    size_t length = 0;
    uart_driver_install(UART_NUM_0, 256, 0, 0, NULL, 0);
    for (;;) {
        char c;
        if (uart_read_bytes(UART_NUM_0, &c, 1, portMAX_DELAY) != 1) continue;
        if (c != '\n') {
            if (length + 1 < sizeof line) line[length++] = c;
            continue;
        }
        line[length] = 0;
        length = 0;
        int ms = 0;
        if (sscanf(line, "gap %d", &ms) == 1 && ms > 0 && ms <= LONGEST_GAP_MS) silence_radio(ms);
    }
}

void app_main(void) {
    if (nvs_flash_init() != ESP_OK) {
        nvs_flash_erase();
        nvs_flash_init();
    }
    nimble_port_init();
    ble_svc_gap_init();
    ble_svc_gatt_init();
    ble_gatts_count_cfg(services);
    ble_gatts_add_svcs(services);
    ble_svc_gap_device_name_set(KEYBOARD_NAME);
    ble_hs_cfg.sync_cb = on_sync;
    nimble_port_freertos_init(host_task);
    xTaskCreate(keep_talking, "keep_talking", 4096, NULL, 5, NULL);
    obey_serial();
}
