// Bluetooth LE link: the same newline-delimited JSON protocol as USB, over a private GATT service.
//
// Security model (docs/security-review.md):
// - Every characteristic and the notification switch require an encrypted, MITM-protected link,
//   so nothing can be read, written or subscribed to without a bond.
// - New bonds are only accepted while pairing mode is open on the knob itself (menu > Bluetooth
//   pair, 2 minutes). Pairing is LE Secure Connections with a 6-digit passkey shown on the knob's
//   screen and typed on the computer, so a nearby attacker can't pair silently.
// - Any connection that hasn't encrypted within BLE_AUTH_GRACE_MS (outside pairing mode) is
//   dropped, so a stranger can't sit on the single connection slot.
// - "Forget Bluetooth" in the menu removes every bond.
#pragma once
#include <BLEDevice.h>
#include <BLEServer.h>
#include <BLE2902.h>
#include <BLESecurity.h>
#include "esp_gap_ble_api.h"
#include "freertos/stream_buffer.h"

#define KNOB_BLE_NAME "SmartKnob"
#define KNOB_BLE_SERVICE "8f5d0001-3c2a-4e7b-9a61-5b2c7d1e4a90"
#define KNOB_BLE_RX "8f5d0002-3c2a-4e7b-9a61-5b2c7d1e4a90" // host -> knob (write)
#define KNOB_BLE_TX "8f5d0003-3c2a-4e7b-9a61-5b2c7d1e4a90" // knob -> host (notify)
#define BLE_PAIRING_WINDOW_MS (120UL * 1000)
#define BLE_AUTH_GRACE_MS (20UL * 1000)

static const esp_gatt_perm_t BLE_SECURE_PERMS =
    (esp_gatt_perm_t)(ESP_GATT_PERM_READ_ENC_MITM | ESP_GATT_PERM_WRITE_ENC_MITM);

static BLEServer *ble_server = nullptr;
static BLECharacteristic *ble_tx = nullptr;
static BLE2902 *ble_tx_cccd = nullptr;
static StreamBufferHandle_t ble_rx_buf = nullptr;

static volatile bool ble_connected = false;
static volatile bool ble_secure = false;       // link encrypted with an authenticated bond
static volatile uint16_t ble_conn_id = 0;
static volatile uint32_t ble_connected_at = 0;
static volatile bool ble_pairing = false;      // pairing window open
// Bluetooth is only used when no computer is on USB (battery or wall charger). The PC's
// Bluetooth adapter may also carry the user's mouse and keyboard, so the knob stays off the air
// whenever it doesn't need it, advertises slowly, and asks for a relaxed connection.
static volatile bool ble_radio_wanted = false; // off until we know no computer is on USB
static uint32_t ble_pairing_until = 0;

// Events for the main loop (set from the Bluetooth task).
static volatile uint32_t ble_passkey = 0;
static volatile bool ble_ev_passkey = false;
static volatile bool ble_ev_paired = false;
static volatile bool ble_ev_pair_failed = false;
static volatile bool ble_ev_disconnected = false;
static volatile bool ble_ev_connected = false;
static volatile int ble_disconnect_reason = 0;  // esp_gatt_conn_reason_t (HCI reason code)
static volatile int ble_auth_events = 0;        // reported to the host as diagnostics
static volatile bool ble_ev_auth = false;
static volatile bool ble_last_auth_ok = false;
static volatile int ble_last_auth_reason = 0;

static int ble_bonded_count() { return esp_ble_get_bond_device_num(); }

class KnobServerCallbacks : public BLEServerCallbacks {
  void onConnect(BLEServer *s, esp_ble_gatts_cb_param_t *p) override {
    // Relaxed link: 45-75 ms interval, may skip 4 events when idle, 6 s supervision timeout.
    // Plenty for a knob (a few small messages per turn), and light on the computer's adapter.
    s->updateConnParams(p->connect.remote_bda, 36, 60, 4, 600);
    ble_conn_id = p->connect.conn_id;
    ble_connected_at = millis();
    // Don't clear ble_secure here: a bonded host (Windows) can finish encrypting before this
    // GATT callback runs, so the flag is only cleared on disconnect.
    ble_connected = true;
    ble_ev_connected = true;
  }
  void onDisconnect(BLEServer *, esp_ble_gatts_cb_param_t *p) override {
    ble_disconnect_reason = p->disconnect.reason;
    ble_connected = false;
    ble_secure = false;
    if (ble_tx_cccd) ble_tx_cccd->setNotifications(false); // a new link must subscribe again
    ble_ev_disconnected = true;
    if (ble_radio_wanted) BLEDevice::startAdvertising();
  }
};

class KnobSecurityCallbacks : public BLESecurityCallbacks {
  uint32_t onPassKeyRequest() override { return 0; } // we display; we never type
  void onPassKeyNotify(uint32_t key) override {
    ble_passkey = key;
    ble_ev_passkey = true;
  }
  bool onConfirmPIN(uint32_t) override { return false; } // numeric comparison not offered
  bool onSecurityRequest() override { return ble_pairing; } // refuse new pairings unless opened
  void onAuthenticationComplete(esp_ble_auth_cmpl_t r) override {
    ble_auth_events++;
    ble_last_auth_ok = r.success;
    ble_last_auth_reason = r.fail_reason;
    ble_ev_auth = true;
    if (r.success) {
      ble_secure = true;
      if (ble_pairing && ble_passkey) ble_ev_paired = true; // a new bond, not a reconnect
    } else if (ble_pairing) {
      ble_ev_pair_failed = true;
    }
  }
};

// The stack only lets these writes through on an encrypted, MITM-authenticated link (see
// BLE_SECURE_PERMS), so reaching them proves the link is secure.
class KnobCccdCallbacks : public BLEDescriptorCallbacks {
  void onWrite(BLEDescriptor *) override { ble_secure = true; }
};

class KnobRxCallbacks : public BLECharacteristicCallbacks {
  void onWrite(BLECharacteristic *c) override {
    ble_secure = true;
    std::string v = c->getValue();
    xStreamBufferSend(ble_rx_buf, v.data(), v.size(), 0);
  }
};

static void ble_begin() {
  ble_rx_buf = xStreamBufferCreate(2048, 1);
  BLEDevice::init(KNOB_BLE_NAME);
  BLEDevice::setMTU(247);
  BLEDevice::setSecurityCallbacks(new KnobSecurityCallbacks());

  BLESecurity sec;
  sec.setCapability(ESP_IO_CAP_OUT); // display only: the computer types the code we show
  sec.setAuthenticationMode(ESP_LE_AUTH_REQ_SC_MITM_BOND);
  sec.setKeySize(16);
  sec.setInitEncryptionKey(ESP_BLE_ENC_KEY_MASK | ESP_BLE_ID_KEY_MASK);
  sec.setRespEncryptionKey(ESP_BLE_ENC_KEY_MASK | ESP_BLE_ID_KEY_MASK);
  uint8_t only_specified = ESP_BLE_ONLY_ACCEPT_SPECIFIED_AUTH_ENABLE; // no "just works" fallback
  esp_ble_gap_set_security_param(ESP_BLE_SM_ONLY_ACCEPT_SPECIFIED_SEC_AUTH, &only_specified, 1);

  ble_server = BLEDevice::createServer();
  ble_server->setCallbacks(new KnobServerCallbacks());
  BLEService *svc = ble_server->createService(KNOB_BLE_SERVICE);

  BLECharacteristic *rx = svc->createCharacteristic(
      KNOB_BLE_RX, BLECharacteristic::PROPERTY_WRITE | BLECharacteristic::PROPERTY_WRITE_NR);
  rx->setAccessPermissions(BLE_SECURE_PERMS);
  rx->setCallbacks(new KnobRxCallbacks());

  ble_tx = svc->createCharacteristic(KNOB_BLE_TX, BLECharacteristic::PROPERTY_NOTIFY);
  ble_tx->setAccessPermissions(BLE_SECURE_PERMS);
  ble_tx_cccd = new BLE2902();
  ble_tx_cccd->setAccessPermissions(BLE_SECURE_PERMS);
  ble_tx_cccd->setCallbacks(new KnobCccdCallbacks());
  ble_tx->addDescriptor(ble_tx_cccd);
  svc->start();

  BLEAdvertising *adv = BLEDevice::getAdvertising();
  BLEAdvertisementData ad, sr;
  ad.setFlags(ESP_BLE_ADV_FLAG_GEN_DISC | ESP_BLE_ADV_FLAG_BREDR_NOT_SPT);
  ad.setCompleteServices(BLEUUID(KNOB_BLE_SERVICE));
  ad.setAppearance(0x0180); // generic remote control
  sr.setName(KNOB_BLE_NAME);
  adv->setAdvertisementData(ad);
  adv->setScanResponseData(sr);
  adv->setMinInterval(1280); // 0.8 s (units of 0.625 ms): slow, quiet advertising
  adv->setMaxInterval(1760); // 1.1 s
  if (ble_radio_wanted) BLEDevice::startAdvertising();
}

// Send bytes to the host, if one is bonded, connected and subscribed.
static void ble_send(const char *data, size_t len) {
  if (!ble_connected || !ble_secure || !ble_tx_cccd || !ble_tx_cccd->getNotifications()) return;
  size_t chunk = ble_server->getPeerMTU(ble_conn_id);
  chunk = chunk > 3 ? chunk - 3 : 20;
  const bool many = len > chunk * 3; // e.g. right after connecting, before the MTU is raised
  for (size_t off = 0; off < len; off += chunk) {
    size_t n = min(chunk, len - off);
    ble_tx->setValue((uint8_t *)data + off, n);
    ble_tx->notify();
    if (many) delay(4); // let the stack drain; a burst of small notifications gets dropped
  }
}

// Bytes the host wrote; returns -1 when there are none.
static int ble_read_byte() {
  uint8_t c;
  return xStreamBufferReceive(ble_rx_buf, &c, 1, 0) == 1 ? c : -1;
}

static void ble_open_pairing() {
  ble_passkey = 0;
  ble_ev_passkey = ble_ev_paired = ble_ev_pair_failed = false;
  ble_pairing_until = millis() + BLE_PAIRING_WINDOW_MS;
  ble_pairing = true;
}

static void ble_close_pairing() { ble_pairing = false; }

// Remove every bond and drop the current link. Returns how many were removed.
static int ble_forget_all() {
  int n = esp_ble_get_bond_device_num();
  if (n > 0) {
    esp_ble_bond_dev_t *list = (esp_ble_bond_dev_t *)malloc(sizeof(esp_ble_bond_dev_t) * n);
    if (list && esp_ble_get_bond_device_list(&n, list) == ESP_OK) {
      for (int i = 0; i < n; i++) esp_ble_remove_bond_device(list[i].bd_addr);
    }
    free(list);
  }
  if (ble_connected) ble_server->disconnect(ble_conn_id);
  return n;
}

// Turn advertising (and any link) on or off; called when USB comes and goes.
static void ble_set_wanted(bool wanted) {
  if (wanted == ble_radio_wanted) return;
  ble_radio_wanted = wanted;
  if (wanted) {
    BLEDevice::startAdvertising();
  } else {
    BLEDevice::getAdvertising()->stop();
    if (ble_connected && !ble_pairing) ble_server->disconnect(ble_conn_id);
  }
}

// Housekeeping from the main loop.
static void ble_poll() {
  if (ble_pairing && (int32_t)(millis() - ble_pairing_until) > 0) ble_pairing = false;
  if (ble_connected && !ble_secure && !ble_pairing && millis() - ble_connected_at > BLE_AUTH_GRACE_MS) {
    ble_server->disconnect(ble_conn_id); // never bonded/encrypted: free the slot
    ble_connected_at = millis();         // don't spam disconnect while it tears down
  }
}
