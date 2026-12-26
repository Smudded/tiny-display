// The same commands as over USB, over Bluetooth Low Energy: a central writes packets to IN, in pieces of
// any size, and gets the replies as notifications from OUT. Reading IN tells how large a piece can be.
//
// Both only work over a connection that is encrypted by a pairing with a code. The display shows the code,
// so whoever pairs has to see it. Pairings are kept in flash, up to 15 of them.
#pragma once
#include <Arduino.h>
#include <esp_bt.h>
#include <esp_bt_main.h>
#include <esp_gap_ble_api.h>
#include <esp_gatt_common_api.h>
#include <esp_gatts_api.h>
#include <esp_heap_caps.h>
#include <esp_mac.h>

#include <atomic>

namespace ble {

// 7d1a000X-5c3b-4e8f-9a62-1b4f0c7e5d20, as in app/bluetooth.js and BluetoothPort.java
#define TINY_UUID(x) {0x20, 0x5d, 0x7e, 0x0c, 0x4f, 0x1b, 0x62, 0x9a, 0x8f, 0x4e, 0x3b, 0x5c, x, 0x00, 0x1a, 0x7d}
static uint8_t SERVICE[16] = TINY_UUID(1), IN[16] = TINY_UUID(2), OUT[16] = TINY_UUID(3);
#undef TINY_UUID

constexpr uint32_t ROOM = 65536;       // for what was received; a power of 2
constexpr uint32_t PAIR_WITHIN = 90000;  // ms, so that no stranger keeps others out
constexpr uint16_t LARGEST = 512;      // bytes that a characteristic can hold

static uint8_t *ring;
static std::atomic<uint32_t> head, tail;    // bytes ever received, and ever read
static std::atomic<uint32_t> session;       // counts connections
static std::atomic<uint32_t> startAt;       // where in the ring this one began
static std::atomic<uint32_t> code;          // to be shown, plus 1, or 0
static std::atomic<bool> connected, trusted, subscribed;
static std::atomic<int> verdict;            // on the last notification: an esp_gatt_status_t, or
constexpr int PENDING = -1;
static std::atomic<uint16_t> mtu;
static uint32_t gently = 0;                 // ms to wait after each notification, for screens with no time to spare
static uint32_t reading, connectedAt;       // the session that loop() is with
static uint16_t connection, handles[6];
static esp_gatt_if_t interface;
static esp_bd_addr_t peer;
static const char *failure = nullptr;       // what went wrong at the start
enum Handle { AT_SERVICE, AT_IN_DECLARATION, AT_IN, AT_OUT_DECLARATION, AT_OUT, AT_OUT_SWITCH };

static esp_ble_adv_params_t advertising = {
    .adv_int_min = 160, .adv_int_max = 240,  // 100 to 150 ms
    .adv_type = ADV_TYPE_IND, .own_addr_type = BLE_ADDR_TYPE_PUBLIC, .peer_addr = {}, .peer_addr_type = BLE_ADDR_TYPE_PUBLIC,
    .channel_map = ADV_CHNL_ALL, .adv_filter_policy = ADV_FILTER_ALLOW_SCAN_ANY_CON_ANY};

inline void onGap(esp_gap_ble_cb_event_t event, esp_ble_gap_cb_param_t *p) {
  switch (event) {
    case ESP_GAP_BLE_SCAN_RSP_DATA_SET_COMPLETE_EVT: esp_ble_gap_start_advertising(&advertising); break;
    case ESP_GAP_BLE_SEC_REQ_EVT: esp_ble_gap_security_rsp(p->ble_security.ble_req.bd_addr, true); break;
    case ESP_GAP_BLE_PASSKEY_NOTIF_EVT: code = p->ble_security.key_notif.passkey + 1; break;
    case ESP_GAP_BLE_AUTH_CMPL_EVT:
      code = 0;
      trusted = p->ble_security.auth_cmpl.success;
      break;
    default: break;
  }
}

inline void answer(uint16_t conn, uint32_t trans, esp_gatt_status_t status, uint16_t handle,
                   uint16_t value = 0, uint16_t len = 0) {
  static esp_gatt_rsp_t r;  // too large for the stack; only one task gets here
  memset(&r, 0, sizeof r);
  r.attr_value.handle = handle;
  r.attr_value.len = len;
  memcpy(r.attr_value.value, &value, 2);
  esp_ble_gatts_send_response(interface, conn, trans, status, &r);
}

inline bool keep(const uint8_t *data, uint32_t len) {
  const uint32_t at = head, free = ROOM - (at - tail);
  if (len > free) return false;
  const uint32_t first = std::min(len, ROOM - at % ROOM);
  memcpy(ring + at % ROOM, data, first);
  memcpy(ring, data + first, len - first);
  head = at + len;
  return true;
}

inline void onGatts(esp_gatts_cb_event_t event, esp_gatt_if_t from, esp_ble_gatts_cb_param_t *p) {
  static uint16_t PRIMARY = ESP_GATT_UUID_PRI_SERVICE, DECLARATION = ESP_GATT_UUID_CHAR_DECLARE, SWITCH = ESP_GATT_UUID_CHAR_CLIENT_CONFIG;
  static uint8_t inProperties = ESP_GATT_CHAR_PROP_BIT_READ | ESP_GATT_CHAR_PROP_BIT_WRITE, outProperties = ESP_GATT_CHAR_PROP_BIT_NOTIFY;
#ifdef BLE_WITHOUT_PAIRING  // to measure with; anyone near could use the display
  constexpr uint16_t MAY_READ = ESP_GATT_PERM_READ, MAY_WRITE = ESP_GATT_PERM_WRITE;
#else
  constexpr uint16_t MAY_READ = ESP_GATT_PERM_READ_ENC_MITM, MAY_WRITE = ESP_GATT_PERM_WRITE_ENC_MITM;
#endif
  static const esp_gatts_attr_db_t TABLE[] = {
      {{ESP_GATT_AUTO_RSP}, {ESP_UUID_LEN_16, (uint8_t *)&PRIMARY, ESP_GATT_PERM_READ, 16, 16, SERVICE}},
      {{ESP_GATT_AUTO_RSP}, {ESP_UUID_LEN_16, (uint8_t *)&DECLARATION, ESP_GATT_PERM_READ, 1, 1, &inProperties}},
      {{ESP_GATT_RSP_BY_APP}, {ESP_UUID_LEN_128, IN, MAY_READ | MAY_WRITE, LARGEST, 0, nullptr}},
      {{ESP_GATT_AUTO_RSP}, {ESP_UUID_LEN_16, (uint8_t *)&DECLARATION, ESP_GATT_PERM_READ, 1, 1, &outProperties}},
      {{ESP_GATT_RSP_BY_APP}, {ESP_UUID_LEN_128, OUT, MAY_READ, LARGEST, 0, nullptr}},
      {{ESP_GATT_RSP_BY_APP}, {ESP_UUID_LEN_16, (uint8_t *)&SWITCH, (uint16_t)(ESP_GATT_PERM_READ | MAY_WRITE), 2, 0, nullptr}},
  };
  switch (event) {
    case ESP_GATTS_REG_EVT: {
      interface = from;
      uint8_t mac[6];
      esp_read_mac(mac, ESP_MAC_BT);
      char name[20];
      snprintf(name, sizeof name, "Tiny Display %02X%02X", mac[4], mac[5]);
      esp_ble_gap_set_device_name(name);
      esp_ble_gatts_create_attr_tab(TABLE, from, 6, 0);
      break;
    }
    case ESP_GATTS_CREAT_ATTR_TAB_EVT: {
      if (p->add_attr_tab.status != ESP_GATT_OK || p->add_attr_tab.num_handle != 6) {
        failure = "table";
        break;
      }
      memcpy(handles, p->add_attr_tab.handles, sizeof handles);
      esp_ble_gatts_start_service(handles[AT_SERVICE]);
      // Both do not fit into one packet, so the name goes into a second one, for those who ask.
      esp_ble_adv_data_t data = {};
      data.flag = ESP_BLE_ADV_FLAG_GEN_DISC | ESP_BLE_ADV_FLAG_BREDR_NOT_SPT;
      data.service_uuid_len = 16;
      data.p_service_uuid = SERVICE;
      esp_ble_gap_config_adv_data(&data);
      esp_ble_adv_data_t more = {};
      more.set_scan_rsp = true;
      more.include_name = true;
      esp_ble_gap_config_adv_data(&more);
      break;
    }
    case ESP_GATTS_CONNECT_EVT: {
      connection = p->connect.conn_id;
      memcpy(peer, p->connect.remote_bda, sizeof peer);
      mtu = 23;
      verdict = ESP_GATT_OK;
      subscribed = trusted = false;
      startAt = head.load();
      connectedAt = millis();
      session++;
      connected = true;
      esp_ble_conn_update_params_t pace = {};
      memcpy(pace.bda, peer, sizeof peer);
      pace.min_int = pace.max_int = 24;  // 30 ms; at 15 the iridescent film misses some frames
      pace.latency = 0;
      pace.timeout = 400;  // 4 s
      esp_ble_gap_update_conn_params(&pace);
      esp_ble_gap_set_pkt_data_len(peer, 251);
      break;
    }
    case ESP_GATTS_DISCONNECT_EVT:
      connected = trusted = subscribed = false;
      code = 0;
      esp_ble_gap_start_advertising(&advertising);
      break;
    case ESP_GATTS_MTU_EVT: mtu = p->mtu.mtu; break;
    case ESP_GATTS_CONF_EVT:  // comes for notifications too, once they are in the queue to the radio or were refused
      if (p->conf.handle == handles[AT_OUT]) verdict = p->conf.status;
      break;
    case ESP_GATTS_READ_EVT: {
      const bool in = p->read.handle == handles[AT_IN];
      const uint16_t value = in ? std::min<int>(mtu - 3, LARGEST) : p->read.handle == handles[AT_OUT_SWITCH] ? subscribed.load() : 0;
      answer(p->read.conn_id, p->read.trans_id, ESP_GATT_OK, p->read.handle, value, 2);
      break;
    }
    case ESP_GATTS_WRITE_EVT: {
      const auto &w = p->write;
      esp_gatt_status_t status = ESP_GATT_OK;
      if (w.is_prep) status = ESP_GATT_REQ_NOT_SUPPORTED;
      else if (w.handle == handles[AT_OUT_SWITCH]) subscribed = w.len && w.value[0] & 1;
      else if (w.handle == handles[AT_IN] && !keep(w.value, w.len)) status = ESP_GATT_NO_RESOURCES;
      if (w.need_rsp) answer(w.conn_id, w.trans_id, status, w.handle);
      break;
    }
    default: break;
  }
}

}  // namespace ble

// Arduino asks this at the start, and gives the memory for Bluetooth away otherwise.
extern "C" bool btInUse() { return true; }

namespace ble {

inline bool begin() {
  ring = (uint8_t *)ps_malloc(ROOM);
  if (!ring) return failure = "memory", false;
  // Everything but the smallest pieces from here on goes into slow memory, as there is little of the other.
  heap_caps_malloc_extmem_enable(64);
  esp_bt_controller_config_t config = BT_CONTROLLER_INIT_CONFIG_DEFAULT();
  // It never looks for others, and talks with one at a time.
  config.ble_max_act = 2;
  config.normal_adv_size = 10;
  config.ble_adv_dup_filt_max = 1;
  // Has the radio sleep whenever there is nothing to send or to hear. Otherwise it is on all the time, which made the
  // chip 86 °C warm.
  config.sleep_mode = ESP_BT_SLEEP_MODE_1;
  config.sleep_clock = ESP_BT_SLEEP_CLOCK_MAIN_XTAL;
  if (esp_bt_controller_init(&config) || esp_bt_controller_enable(ESP_BT_MODE_BLE)) return failure = "radio", false;
  if (esp_bluedroid_init() || esp_bluedroid_enable()) return failure = "stack", false;
  esp_ble_gap_register_callback(onGap);
  esp_ble_gatts_register_callback(onGatts);
  esp_ble_gatt_set_local_mtu(517);
  uint8_t need = ESP_LE_AUTH_REQ_SC_MITM_BOND, can = ESP_IO_CAP_OUT, size = 16, keys = ESP_BLE_ENC_KEY_MASK | ESP_BLE_ID_KEY_MASK,
          only = ESP_BLE_ONLY_ACCEPT_SPECIFIED_AUTH_ENABLE;
  esp_ble_gap_set_security_param(ESP_BLE_SM_AUTHEN_REQ_MODE, &need, 1);
  esp_ble_gap_set_security_param(ESP_BLE_SM_IOCAP_MODE, &can, 1);
  esp_ble_gap_set_security_param(ESP_BLE_SM_MAX_KEY_SIZE, &size, 1);
  esp_ble_gap_set_security_param(ESP_BLE_SM_MIN_KEY_SIZE, &size, 1);
  esp_ble_gap_set_security_param(ESP_BLE_SM_SET_INIT_KEY, &keys, 1);
  esp_ble_gap_set_security_param(ESP_BLE_SM_SET_RSP_KEY, &keys, 1);
  esp_ble_gap_set_security_param(ESP_BLE_SM_ONLY_ACCEPT_SPECIFIED_SEC_AUTH, &only, 1);
  if (esp_ble_gatts_app_register(0)) return failure = "service", false;
  return true;
}

// ---- For loop() only

// Whether someone else has connected since the last call. What the one before sent is gone then.
inline bool changed() {
  const uint32_t now = session;
  if (now == reading) return false;
  reading = now;
  tail = startAt.load();
  return true;
}

inline size_t available() { return reading == session ? head - tail : 0; }

inline size_t read(uint8_t *out, size_t most) {
  const uint32_t at = tail;
  size_t n = std::min(std::min(most, available()), (size_t)(ROOM - at % ROOM));
  memcpy(out, ring + at % ROOM, n);
  tail = at + n;
  return n;
}

// The radio sleeps in between, but not while something is being sent or received. Waking up takes time from the
// processor that also paints the room, which would then miss more frames.
inline void stayAwake(bool busy) {
  static uint32_t busyAt = 0;
  static bool awake = false;
  if (failure) return;
  if (busy) busyAt = millis();
  const bool wanted = busy || (awake && millis() - busyAt < 1000);
  if (wanted == awake) return;
  awake = wanted;
  if (awake) esp_bt_sleep_disable();
  else esp_bt_sleep_enable();
}

// Waits for what the stack makes of the last notification. Returns false if it takes too long.
inline bool judged() {
  for (const uint32_t start = millis(); verdict == PENDING; delay(1))
    if (!connected || millis() - start > 3000) return false;
  return true;
}

// One notification at a time, as the stack throws away what does not fit into its queue.
inline void send(const uint8_t *data, size_t len) {
  uint32_t last = millis();
  stayAwake(true);
  while (len) {
    if (!connected || !subscribed || reading != session || millis() - last > 3000) return;
    const uint16_t n = std::min<size_t>(len, std::min<int>(mtu - 3, LARGEST));
    verdict = PENDING;
    // This fails while the queue is full.
    if (esp_ble_gatts_send_indicate(interface, connection, handles[AT_OUT], n, const_cast<uint8_t *>(data), false) != ESP_OK) {
      delay(2);
      continue;
    }
    if (!judged()) return;
    if (gently) delay(gently);
    if (verdict != ESP_GATT_OK && verdict != ESP_GATT_CONGESTED) {  // the latter: it was the last that fitted
      delay(2);
      continue;
    }
    data += n;
    len -= n;
    last = millis();
  }
}

// Call this now and then.
inline void look() {
  stayAwake(available());
#ifndef BLE_WITHOUT_PAIRING
  if (connected && !trusted && millis() - connectedAt > PAIR_WITHIN) {
    connectedAt = millis();
    esp_ble_gap_disconnect(peer);
  }
#endif
}

}  // namespace ble
