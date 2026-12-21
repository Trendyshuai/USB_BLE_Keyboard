#include "BLEManager.h"

#include <esp_mac.h>
#include <new>
#ifdef USING_NIMBLE_ARDUINO_HEADERS
#include "nimble/nimble/host/include/host/ble_store.h"
#else
#include "host/ble_store.h"
#endif

namespace {
uint8_t const HID_REPORT_MAP[] = {
  0x05, 0x01,        // 用途页：通用桌面
  0x09, 0x06,        // 用途：键盘
  0xA1, 0x01,        // 集合：应用
  0x85, BLE_KEYBOARD_REPORT_ID,
  0x05, 0x07,        // 用途页：键盘/小键盘
  0x19, 0xE0,        // 最小用途：左 Control
  0x29, 0xE7,        // 最大用途：右 GUI
  0x15, 0x00,        // 逻辑最小值：0
  0x25, 0x01,        // 逻辑最大值：1
  0x75, 0x01,        // 报告位数：1
  0x95, 0x08,        // 报告数量：8
  0x81, 0x02,        // 输入：修饰键位图
  0x75, 0x08,        // 报告位数：8
  0x95, 0x01,        // 报告数量：1
  0x81, 0x01,        // 输入：保留常量字节
  0x75, 0x08,        // 报告位数：8
  0x95, 0x06,        // 报告数量：6
  0x15, 0x00,        // 逻辑最小值：0
  0x25, 0x65,        // 逻辑最大值：101
  0x05, 0x07,        // 用途页：键盘/小键盘
  0x19, 0x00,        // 最小用途：0
  0x29, 0x65,        // 最大用途：101
  0x81, 0x00,        // 输入：6 个按键 usage 数组
  0xC0             // 结束集合
};

}  // 匿名命名空间

bool BLEManager::samePeer(const PeerAddress& a, const PeerAddress& b) {
  return a.valid == b.valid && (!a.valid || (a.type == b.type && memcmp(a.value, b.value, 6) == 0));
}

bool BLEManager::peerAssignedToOtherSlot(uint8_t slot, const PeerAddress& peer) const {
  if (!peer.valid) {
    return false;
  }
  for (uint8_t otherSlot = 0; otherSlot < DEVICE_SLOT_COUNT; ++otherSlot) {
    if (otherSlot != slot && samePeer(_slots[otherSlot].peer, peer)) {
      return true;
    }
  }
  return false;
}

class BLEManager::ServerCallbacks : public NimBLEServerCallbacks {
public:
  explicit ServerCallbacks(BLEManager& manager) : _manager(manager) {}

  void onConnect(NimBLEServer* server, NimBLEConnInfo& connInfo) override {
    _manager.handleConnect(server, connInfo);
  }

  void onDisconnect(NimBLEServer*, NimBLEConnInfo& connInfo, int reason) override {
    _manager.handleDisconnect(connInfo, reason);
  }

  void onAuthenticationComplete(NimBLEConnInfo& connInfo) override {
    _manager.handleAuthentication(connInfo);
  }

  void onIdentity(NimBLEConnInfo& connInfo) override {
    _manager.handleIdentity(connInfo);
  }

  void onConnParamsUpdate(NimBLEConnInfo& connInfo) override {
    _manager.handleConnParams(connInfo);
  }

private:
  BLEManager& _manager;
};

class BLEManager::InputReportCallbacks : public NimBLECharacteristicCallbacks {
public:
  explicit InputReportCallbacks(BLEManager& manager) : _manager(manager) {}

  void onSubscribe(NimBLECharacteristic*, NimBLEConnInfo& connInfo, uint16_t subValue) override {
    _manager.handleSubscribe(connInfo, subValue);
  }

private:
  BLEManager& _manager;
};

BLEManager::PeerAddress BLEManager::copyAddress(const NimBLEAddress& address) {
  PeerAddress result;
  if (address.isNull()) {
    return result;
  }
  memcpy(result.value, address.getVal(), sizeof(result.value));
  result.type = address.getType();
  result.valid = true;
  return result;
}

NimBLEAddress BLEManager::toNimBLEAddress(const PeerAddress& address) {
  ble_addr_t native = {};
  memcpy(native.val, address.value, sizeof(native.val));
  native.type = address.type;
  return NimBLEAddress(native);
}

String BLEManager::addressString(const PeerAddress& address) {
  if (!address.valid) {
    return String("unset");
  }
  return String(toNimBLEAddress(address).toString().c_str());
}

void BLEManager::makePeerKey(uint8_t slot, char key[8]) {
  snprintf(key, 8, "peer%u", static_cast<unsigned>(slot));
}

bool BLEManager::deriveSlotAddress(uint8_t slot, uint8_t address[6]) const {
  uint8_t mac[6];
  const esp_err_t err = esp_efuse_mac_get_default(mac);
  if (err != ESP_OK) {
    Serial.printf("[BLE] Failed to read eFuse MAC: %d\n", static_cast<int>(err));
    return false;
  }

  // 通过 FNV-1a 域分离，为每个槽位生成稳定且设备唯一的静态地址。
  for (uint8_t byte = 0; byte < 6; ++byte) {
    uint32_t hash = 2166136261UL ^ (0xB1E00000UL + slot * 0x100UL + byte);
    for (uint8_t value : mac) {
      hash ^= value;
      hash *= 16777619UL;
    }
    hash ^= byte + slot * 0x5AU;
    hash *= 16777619UL;
    address[byte] = static_cast<uint8_t>(hash >> 24);
  }
  address[5] |= 0xC0;  // 随机静态地址的最高两位必须置 1。
  return true;
}

bool BLEManager::begin() {
  if (_initialized) {
    return true;
  }

  // 从 NVS 恢复当前槽位和各槽位配对主机元数据，供地址校验及定向广播使用。
  if (!_preferences.begin(BLE_PREFERENCES_NAMESPACE, false)) {
    Serial.println(F("[BLE] Preferences initialization failed"));
    return false;
  }

  _selectedSlot = _preferences.getUChar("slot", 0);
  if (_selectedSlot >= DEVICE_SLOT_COUNT) {
    _selectedSlot = 0;
    _slotSavePending = true;
  }
  _activeSlot = _selectedSlot;

  for (uint8_t slot = 0; slot < DEVICE_SLOT_COUNT; ++slot) {
    loadPeerMetadata(slot, _slots[slot].peer);
  }

  if (!NimBLEDevice::init(DEVICE_SLOT_NAMES[_selectedSlot])) {
    Serial.println(F("[BLE] NimBLE initialization failed"));
    return false;
  }
  Serial.printf("[BLE] NimBLE-Arduino %s\n", NimBLEDevice::getVersion());

  NimBLEDevice::setSecurityAuth(true, false, true);
  NimBLEDevice::setSecurityIOCap(BLE_HS_IO_NO_INPUT_OUTPUT);
  NimBLEDevice::setSecurityInitKey(BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID);
  NimBLEDevice::setSecurityRespKey(BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID);

  _server = NimBLEDevice::createServer();
  _serverCallbacks = new (std::nothrow) ServerCallbacks(*this);
  _inputCallbacks = new (std::nothrow) InputReportCallbacks(*this);
  if (_server == nullptr || _serverCallbacks == nullptr || _inputCallbacks == nullptr) {
    Serial.println(F("[BLE] Failed to allocate BLE server callbacks"));
    return false;
  }
  _server->setCallbacks(_serverCallbacks, false);
  _server->advertiseOnDisconnect(false);

  _hid = new (std::nothrow) NimBLEHIDDevice(_server);
  if (_hid == nullptr) {
    Serial.println(F("[BLE] Failed to allocate HID device"));
    return false;
  }
  _hid->setManufacturer("Espressif");
  _hid->setPnp(0x02, 0x303A, 0x4001, 0x0100);
  _hid->setHidInfo(0x00, 0x00);
  _hid->setReportMap(const_cast<uint8_t*>(HID_REPORT_MAP), sizeof(HID_REPORT_MAP));
  _inputReport = _hid->getInputReport(BLE_KEYBOARD_REPORT_ID);
  if (_inputReport == nullptr) {
    Serial.println(F("[BLE] Failed to create encrypted HID input report"));
    return false;
  }
  _inputReport->setCallbacks(_inputCallbacks);
  _reports.begin(_inputReport);
  _hid->setBatteryLevel(0, false);

  _advertising = NimBLEDevice::getAdvertising();
  if (_advertising == nullptr || !_server->start()) {
    Serial.println(F("[BLE] Failed to start GATT server"));
    return false;
  }

  if (!applySelectedSlot()) {
    return false;
  }

  _initialized = true;
  _nextAdvertisingAttemptMs = millis();
  _nextSlotSaveMs = millis();
  Serial.printf("[BLE] Initialized slot %u as %s\n", _selectedSlot + 1, DEVICE_SLOT_NAMES[_selectedSlot]);
  maintainAdvertising(millis());
  return true;
}

bool BLEManager::applySelectedSlot() {
  uint8_t address[6];
  if (!deriveSlotAddress(_selectedSlot, address)) {
    return false;
  }

  // 每个槽位使用由芯片 eFuse MAC 派生的稳定静态随机地址。
  _advertising->stop();
  if (!NimBLEDevice::setOwnAddrType(BLE_OWN_ADDR_RANDOM) || !NimBLEDevice::setOwnAddr(address)) {
    Serial.println(F("[BLE] Failed to apply slot random static address"));
    return false;
  }
  if (!NimBLEDevice::setDeviceName(DEVICE_SLOT_NAMES[_selectedSlot])) {
    Serial.println(F("[BLE] Failed to apply slot device name"));
    return false;
  }

  portENTER_CRITICAL(&_stateMux);
  _activeSlot = _selectedSlot;
  _intentionalDisconnect = false;
  portEXIT_CRITICAL(&_stateMux);

  _advertisingDirty = true;
  PeerAddress ownAddress;
  memcpy(ownAddress.value, address, sizeof(ownAddress.value));
  ownAddress.type = BLE_ADDR_RANDOM;
  ownAddress.valid = true;
  Serial.printf("[BLE] Slot %u address %s (%s)\n",
                _selectedSlot + 1,
                addressString(ownAddress).c_str(),
                DEVICE_SLOT_NAMES[_selectedSlot]);
  return true;
}

bool BLEManager::configureAdvertising() {
  if (!_advertising->reset()) {
    Serial.println(F("[BLE] Failed to reset advertising configuration"));
    return false;
  }

  // 名称放入扫描响应，给主广播包留出 HID 和电池服务数据空间。
  _advertising->enableScanResponse(true);
  _advertising->setAdvertisingCompleteCallback([this](NimBLEAdvertising*) {
    handleAdvertisingComplete();
  });
  _advertising->setMinInterval(BLE_ADVERTISING_MIN_INTERVAL);
  _advertising->setMaxInterval(BLE_ADVERTISING_MAX_INTERVAL);
  if (!_advertising->setPreferredParams(BLE_CONN_PREF_MIN_INTERVAL, BLE_CONN_PREF_MAX_INTERVAL)) {
    Serial.println(F("[BLE] Preferred connection parameters do not fit in advertising data"));
  }
  const bool appearanceConfigured = _advertising->setAppearance(HID_KEYBOARD);
  const bool hidServiceConfigured = _advertising->addServiceUUID(_hid->getHidService()->getUUID());
  const bool batteryServiceConfigured = _advertising->addServiceUUID(_hid->getBatteryService()->getUUID());
  const bool nameConfigured = _advertising->setName(DEVICE_SLOT_NAMES[_selectedSlot]);
  _advertising->setScanFilter(false, false);
  if (!appearanceConfigured || !hidServiceConfigured || !batteryServiceConfigured || !nameConfigured) {
    Serial.printf("[BLE] Advertising data configuration failed: appearance=%d HID=%d battery=%d name=%d\n",
                  appearanceConfigured,
                  hidServiceConfigured,
                  batteryServiceConfigured,
                  nameConfigured);
    return false;
  }
  _advertisingDirty = false;
  return true;
}

bool BLEManager::startAdvertising(uint32_t nowMs) {
  if (!_initialized || _slotChangePending || _operation != PendingOperation::None) {
    return false;
  }
  LinkState link = linkSnapshot();
  if (link.connected) {
    return false;
  }

  portENTER_CRITICAL(&_stateMux);
  _acceptConnections = true;
  portEXIT_CRITICAL(&_stateMux);

  const PeerAddress& peer = _slots[_selectedSlot].peer;
  _advertising->setDiscoverableMode(BLE_GAP_DISC_MODE_GEN);
  // 已配对槽位只对保存的主机定向可连接广播；未配对槽位开放等待配对。
  _advertising->setConnectableMode(peer.valid ? BLE_GAP_CONN_MODE_DIR : BLE_GAP_CONN_MODE_UND);
  _advertising->enableScanResponse(true);
  const NimBLEAddress target = toNimBLEAddress(peer);
  const bool started = peer.valid ? _advertising->start(0, &target) : _advertising->start(0);
  if (started) {
    if (peer.valid) {
      Serial.printf("[BLE] Directed reconnect advertising for slot %u; expected host %s\n",
                    _selectedSlot + 1,
                    addressString(peer).c_str());
    } else {
      Serial.printf("[BLE] Open pairing advertising for slot %u\n", _selectedSlot + 1);
    }
  }

  if (!started) {
    portENTER_CRITICAL(&_stateMux);
    _acceptConnections = false;
    portEXIT_CRITICAL(&_stateMux);
    if (nowMs - _lastAdvertisingErrorLogMs >= 1000) {
      _lastAdvertisingErrorLogMs = nowMs;
      Serial.println(F("[BLE] Advertising start failed; retry remains scheduled"));
    }
  }
  return started;
}

void BLEManager::maintainAdvertising(uint32_t nowMs) {
  if (!_initialized || _slotChangePending || _operation != PendingOperation::None) {
    return;
  }
  LinkState link = linkSnapshot();
  if (link.connected) {
    return;
  }
  // 连接期间不广播；断开后按检查周期恢复所选槽位的广播。
  if (!timeReached(nowMs, _nextAdvertisingAttemptMs)) {
    return;
  }
  _nextAdvertisingAttemptMs = nowMs + BLE_ADVERTISING_CHECK_MS;

  if (_advertisingDirty && !configureAdvertising()) {
    return;
  }
  if (!_advertising->isAdvertising()) {
    startAdvertising(nowMs);
  }
}

bool BLEManager::switchSlot(uint8_t slot) {
  if (!_initialized || slot >= DEVICE_SLOT_COUNT || _operation != PendingOperation::None) {
    return false;
  }
  if (slot == _selectedSlot && !_slotChangePending) {
    return true;
  }

  _selectedSlot = slot;
  _slotChangePending = true;
  _slotSavePending = true;
  _nextSlotSaveMs = millis();
  _nextSlotApplyMs = millis();
  _unexpectedDisconnect = false;
  // 使旧连接事件失效并拒绝新连接，先停止广播，再由更新循环完成断连和换地址。
  invalidateConnectionEvents();
  _advertising->stop();

  LinkState link = linkSnapshot();
  if (link.connected) {
    requestDisconnect(link.handle);
    _nextDisconnectRequestMs = millis() + BLE_OPERATION_RETRY_MS;
  }

  Serial.printf("[BLE] Switch requested to slot %u\n", _selectedSlot + 1);
  return true;
}

void BLEManager::processSlotChange(uint32_t nowMs) {
  if (!_slotChangePending) {
    return;
  }

  // 确认广播已经停止后才继续；若仍有连接，等待断开后再应用新槽位地址。
  if (_advertising->isAdvertising()) {
    if (!_advertising->stop()) {
      if (nowMs - _lastAdvertisingErrorLogMs >= 1000) {
        _lastAdvertisingErrorLogMs = nowMs;
        Serial.println(F("[BLE] Failed to stop advertising during slot switch; retry remains scheduled"));
      }
      return;
    }
    if (_advertising->isAdvertising()) {
      return;
    }
  }

  LinkState link = linkSnapshot();
  if (link.connected) {
    if (timeReached(nowMs, _nextDisconnectRequestMs)) {
      requestDisconnect(link.handle);
      _nextDisconnectRequestMs = nowMs + BLE_OPERATION_RETRY_MS;
    }
    return;
  }
  if (!timeReached(nowMs, _nextSlotApplyMs)) {
    return;
  }

  if (applySelectedSlot()) {
    _slotChangePending = false;
    _unexpectedDisconnect = false;
    _nextAdvertisingAttemptMs = nowMs;
    Serial.printf("[BLE] Slot %u is active\n", _selectedSlot + 1);
  } else {
    _nextSlotApplyMs = nowMs + BLE_OPERATION_RETRY_MS;
  }
}

bool BLEManager::requestClearSlot(uint8_t slot) {
  if (!_initialized || slot >= DEVICE_SLOT_COUNT || _operation != PendingOperation::None) {
    return false;
  }
  Serial.printf("[BLE] Clearing slot %u pairing\n", slot + 1);
  scheduleOperation(PendingOperation::ClearSlot, slot, _slots[slot].peer, millis());
  return true;
}

bool BLEManager::requestClearAll() {
  if (!_initialized) {
    return false;
  }
  Serial.println(F("[BLE] Clearing all slot records and BLE bonds"));
  scheduleOperation(PendingOperation::ClearAll, _selectedSlot, PeerAddress(), millis());
  return true;
}

void BLEManager::scheduleOperation(PendingOperation operation, uint8_t slot, const PeerAddress& peer, uint32_t nowMs) {
  if (operation == PendingOperation::AuthenticationRetry && _operation != PendingOperation::None) {
    return;
  }
  if (_operation == PendingOperation::ClearAll && operation != PendingOperation::ClearAll) {
    return;
  }

  _operation = operation;
  _operationSlot = slot;
  _operationPeer = peer;
  _nextOperationAttemptMs = nowMs;
  _unexpectedDisconnect = false;

  if (operation == PendingOperation::ClearAll) {
    for (uint8_t index = 0; index < DEVICE_SLOT_COUNT; ++index) {
      _peerSavePending[index] = false;
    }
  } else if (slot < DEVICE_SLOT_COUNT) {
    _peerSavePending[slot] = false;
  }

  // 清除配对期间暂停接入和广播，并主动断开现有连接。
  invalidateConnectionEvents();
  _advertising->stop();

  LinkState link = linkSnapshot();
  if (link.connected) {
    requestDisconnect(link.handle);
    _nextDisconnectRequestMs = nowMs + BLE_OPERATION_RETRY_MS;
  }
}

bool BLEManager::deletePeerBond(const PeerAddress& peer) {
  if (!peer.valid) {
    return true;
  }
  NimBLEAddress address = toNimBLEAddress(peer);
  if (!NimBLEDevice::isBonded(address)) {
    return true;
  }
  if (!NimBLEDevice::deleteBond(address)) {
    Serial.printf("[BLE] Failed to delete bond %s\n", addressString(peer).c_str());
    return false;
  }
  return true;
}

bool BLEManager::removeSlotMetadata(uint8_t slot) {
  if (slot >= DEVICE_SLOT_COUNT) {
    return false;
  }
  char key[8];
  makePeerKey(slot, key);
  if (_preferences.isKey(key) && !_preferences.remove(key)) {
    Serial.printf("[BLE] Failed to remove slot %u metadata\n", slot + 1);
    return false;
  }
  portENTER_CRITICAL(&_stateMux);
  _slots[slot].peer = PeerAddress();
  portEXIT_CRITICAL(&_stateMux);
  return true;
}

bool BLEManager::executeOperation() {
  if (_operation == PendingOperation::AuthenticationRetry) {
    // 认证异常只完成断开流程，保留主机与槽位的配对数据供重连使用。
    return true;
  }

  if (_operation == PendingOperation::ClearAll) {
    if (!NimBLEDevice::deleteAllBonds()) {
      Serial.println(F("[BLE] Failed to delete all bonds; will retry"));
      return false;
    }
    for (uint8_t slot = 0; slot < DEVICE_SLOT_COUNT; ++slot) {
      if (!removeSlotMetadata(slot)) {
        return false;
      }
    }
    return true;
  }

  const uint8_t slot = _operationSlot;
  if (slot >= DEVICE_SLOT_COUNT) {
    return false;
  }

  PeerAddress saved = _slots[slot].peer;
  if (!peerAssignedToOtherSlot(slot, _operationPeer) && !deletePeerBond(_operationPeer)) {
    return false;
  }
  if (!samePeer(saved, _operationPeer) &&
      !peerAssignedToOtherSlot(slot, saved) &&
      !deletePeerBond(saved)) {
    return false;
  }
  return removeSlotMetadata(slot);
}

void BLEManager::processOperation(uint32_t nowMs) {
  if (_operation == PendingOperation::None) {
    return;
  }

  LinkState link = linkSnapshot();
  if (link.connected) {
    if (timeReached(nowMs, _nextDisconnectRequestMs)) {
      requestDisconnect(link.handle);
      _nextDisconnectRequestMs = nowMs + BLE_OPERATION_RETRY_MS;
    }
    return;
  }
  if (!timeReached(nowMs, _nextOperationAttemptMs)) {
    return;
  }

  if (!executeOperation()) {
    _nextOperationAttemptMs = nowMs + BLE_OPERATION_RETRY_MS;
    return;
  }

  const PendingOperation completed = _operation;
  _operation = PendingOperation::None;
  _operationPeer = PeerAddress();
  _unexpectedDisconnect = false;
  _advertisingDirty = true;
  _nextAdvertisingAttemptMs = nowMs;

  portENTER_CRITICAL(&_stateMux);
  _intentionalDisconnect = false;
  portEXIT_CRITICAL(&_stateMux);

  if (completed == PendingOperation::ClearAll) {
    _feedbackPending = 2;
    Serial.printf("[BLE] All pairings cleared; slot %u remains selected\n", _selectedSlot + 1);
  } else if (completed == PendingOperation::ClearSlot) {
    _feedbackPending = 1;
    Serial.printf("[BLE] Slot %u pairing cleared\n", _selectedSlot + 1);
  } else {
    Serial.println(F("[BLE] Authentication failed; saved bond retained and reconnect advertising resumed"));
  }
}

void BLEManager::requestDisconnect(uint16_t handle) {
  if (_server != nullptr && handle != BLE_HS_CONN_HANDLE_NONE) {
    if (!_server->disconnect(handle)) {
      Serial.println(F("[BLE] Disconnect request failed; will retry"));
    }
  }
}

void BLEManager::rememberBoundPeer(uint8_t slot, const PeerAddress& peer) {
  if (slot >= DEVICE_SLOT_COUNT || !peer.valid || _operation == PendingOperation::ClearAll ||
      ((_operation == PendingOperation::ClearSlot || _operation == PendingOperation::AuthenticationRetry) && _operationSlot == slot)) {
    return;
  }

  // 将已加密且已绑定连接的身份地址归属到原槽位，避免同一主机占用多个槽位。
  portENTER_CRITICAL(&_stateMux);
  if (peerAssignedToOtherSlot(slot, peer)) {
    portEXIT_CRITICAL(&_stateMux);
    Serial.printf("[BLE] Refusing to assign host %s to slot %u; it is already assigned to another slot\n",
                  addressString(peer).c_str(),
                  slot + 1);
    return;
  }
  if (samePeer(_slots[slot].peer, peer) && !_peerSavePending[slot]) {
    portEXIT_CRITICAL(&_stateMux);
    return;
  }

  _slots[slot].peer = peer;
  portEXIT_CRITICAL(&_stateMux);
  _peerSavePending[slot] = true;
  _nextPeerSaveMs[slot] = millis();
  _unexpectedDisconnect = false;
  Serial.printf("[BLE] Bonded host for slot %u: %s\n", slot + 1, addressString(peer).c_str());
}

bool BLEManager::loadPeerMetadata(uint8_t slot, PeerAddress& peer) {
  struct StoredPeer {
    uint8_t value[6];
    uint8_t type;
  } stored;

  char key[8];
  makePeerKey(slot, key);
  if (_preferences.getBytes(key, &stored, sizeof(stored)) != sizeof(stored)) {
    peer = PeerAddress();
    return false;
  }

  bool nonzero = false;
  for (uint8_t value : stored.value) {
    nonzero = nonzero || value != 0;
  }
  if (!nonzero || stored.type > BLE_ADDR_RANDOM_ID) {
    Serial.printf("[BLE] Ignoring invalid metadata in slot %u\n", slot + 1);
    peer = PeerAddress();
    return false;
  }

  memcpy(peer.value, stored.value, 6);
  peer.type = stored.type;
  peer.valid = true;
  return true;
}

bool BLEManager::savePeerMetadata(uint8_t slot) {
  struct StoredPeer {
    uint8_t value[6];
    uint8_t type;
  } stored;

  // 配对元数据与 NimBLE bond 分开保存；此处记录槽位对应的主机地址和地址类型。
  const PeerAddress& peer = _slots[slot].peer;
  memcpy(stored.value, peer.value, 6);
  stored.type = peer.type;
  char key[8];
  makePeerKey(slot, key);
  if (_preferences.putBytes(key, &stored, sizeof(stored)) != sizeof(stored)) {
    Serial.printf("[BLE] Failed to persist slot %u host; will retry\n", slot + 1);
    return false;
  }
  _peerSavePending[slot] = false;
  return true;
}

bool BLEManager::saveSelectedSlot() {
  if (_preferences.putUChar("slot", _selectedSlot) != sizeof(uint8_t)) {
    Serial.println(F("[BLE] Failed to persist selected slot; will retry"));
    return false;
  }
  _slotSavePending = false;
  return true;
}

void BLEManager::processPersistence(uint32_t nowMs) {
  if (_slotSavePending && timeReached(nowMs, _nextSlotSaveMs)) {
    if (!saveSelectedSlot()) {
      _nextSlotSaveMs = nowMs + BLE_OPERATION_RETRY_MS;
    }
  }
  for (uint8_t slot = 0; slot < DEVICE_SLOT_COUNT; ++slot) {
    if (_peerSavePending[slot] && timeReached(nowMs, _nextPeerSaveMs[slot])) {
      if (!savePeerMetadata(slot)) {
        _nextPeerSaveMs[slot] = nowMs + BLE_OPERATION_RETRY_MS;
      }
    }
  }
}

void BLEManager::processEvents(uint32_t nowMs) {
  bool connected = false;
  uint32_t connectEpoch = 0;
  uint16_t connectHandle = BLE_HS_CONN_HANDLE_NONE;
  bool disconnected = false;
  uint32_t disconnectEpoch = 0;
  uint16_t disconnectHandle = BLE_HS_CONN_HANDLE_NONE;
  int disconnectReason = 0;
  bool disconnectExpected = false;
  uint8_t disconnectSlot = 0;
  bool authPending = false;
  uint32_t authEpoch = 0;
  uint16_t authHandle = BLE_HS_CONN_HANDLE_NONE;
  bool authEncrypted = false;
  bool authBonded = false;
  uint8_t authSlot = 0;
  PeerAddress authPeer;
  PeerAddress authOta;
  bool identityPending = false;
  uint32_t identityEpoch = 0;
  uint16_t identityHandle = BLE_HS_CONN_HANDLE_NONE;
  bool identityEncrypted = false;
  bool identityBonded = false;
  uint8_t identitySlot = 0;
  PeerAddress identityPeer;
  bool subscriptionPending = false;
  uint32_t subscriptionEpoch = 0;
  uint16_t subscriptionHandle = BLE_HS_CONN_HANDLE_NONE;
  bool subscriptionActive = false;
  bool paramsPending = false;
  uint32_t paramsEpoch = 0;
  uint16_t paramsHandle = BLE_HS_CONN_HANDLE_NONE;
  uint16_t paramsInterval = 0;
  uint16_t paramsLatency = 0;
  uint16_t paramsTimeout = 0;
  bool advertisingStopped = false;

  // 回调可能运行在 NimBLE 任务中；先在临界区取出事件快照，再在主循环处理耗时逻辑。
  portENTER_CRITICAL(&_stateMux);
  if (_connectEventPending) {
    connected = true;
    connectEpoch = _connectEventEpoch;
    connectHandle = _connectEventHandle;
    _connectEventPending = false;
  }
  if (_disconnectEventPending) {
    disconnected = true;
    disconnectEpoch = _disconnectEpoch;
    disconnectHandle = _disconnectHandle;
    disconnectReason = _disconnectReason;
    disconnectExpected = _disconnectExpected;
    disconnectSlot = _disconnectSlot;
    _disconnectEventPending = false;
  }
  if (_authEventPending) {
    authPending = true;
    authEpoch = _authEpoch;
    authHandle = _authHandle;
    authEncrypted = _authEncrypted;
    authBonded = _authBonded;
    authSlot = _authSlot;
    authPeer = _authPeer;
    authOta = _authOtaPeer;
    _authEventPending = false;
  }
  if (_identityEventPending) {
    identityPending = true;
    identityEpoch = _identityEpoch;
    identityHandle = _identityHandle;
    identityEncrypted = _identityEncrypted;
    identityBonded = _identityBonded;
    identitySlot = _identitySlot;
    identityPeer = _identityPeer;
    _identityEventPending = false;
  }
  if (_subscriptionEventPending) {
    subscriptionPending = true;
    subscriptionEpoch = _subscriptionEpoch;
    subscriptionHandle = _subscriptionHandle;
    subscriptionActive = _subscriptionActive;
    _subscriptionEventPending = false;
  }
  if (_paramsEventPending) {
    paramsPending = true;
    paramsEpoch = _paramsEpoch;
    paramsHandle = _paramsHandle;
    paramsInterval = _paramsInterval;
    paramsLatency = _paramsLatency;
    paramsTimeout = _paramsTimeout;
    _paramsEventPending = false;
  }
  if (_advertisingStopEventPending) {
    advertisingStopped = true;
    _advertisingStopEventPending = false;
  }
  portEXIT_CRITICAL(&_stateMux);

  if (connected && eventConnectionActive(connectEpoch, connectHandle)) {
    LinkState link = linkSnapshot();
    _unexpectedDisconnect = false;
    _nextSecurityAttemptMs = nowMs + BLE_SECURITY_DELAY_MS;
    _securityDeadlineMs = nowMs + BLE_SECURITY_TIMEOUT_MS;
    _nextConnParamsAttemptMs = nowMs;
    _connParamsRequestPending = true;
    _connParamFallback = false;
    Serial.printf("[BLE] Connected on slot %u, peer %s, encrypted=%d bonded=%d\n",
                  link.slot + 1,
                  addressString(link.otaPeer).c_str(),
                  link.encrypted,
                  link.bonded);
  } else {
    connected = false;
  }

  if (disconnected) {
    Serial.printf("[BLE] Disconnected slot %u, handle %u, reason 0x%X\n",
                  disconnectSlot + 1,
                  static_cast<unsigned>(disconnectHandle),
                  disconnectReason);
    if (eventEpochCurrent(disconnectEpoch) && !disconnectExpected && !_slotChangePending && _operation == PendingOperation::None) {
      _unexpectedDisconnect = _slots[disconnectSlot].peer.valid;
      _nextAdvertisingAttemptMs = nowMs;
    }
  }

  if (authPending && !eventEpochCurrent(authEpoch)) {
    authPending = false;
  }
  if (authPending) {
    Serial.printf("[BLE] Security result for handle %u: encrypted=%d bonded=%d\n",
                  static_cast<unsigned>(authHandle),
                  authEncrypted,
                  authBonded);
    if (authEncrypted && authBonded) {
      if (authPeer.valid) {
        rememberBoundPeer(authSlot, authPeer);
      } else {
        Serial.println(F("[BLE] Waiting for peer identity address before saving bond"));
      }
    } else {
      Serial.println(F("[BLE] Authentication failed; disconnecting and retrying saved bond"));
      const PeerAddress& failedPeer = authPeer.valid ? authPeer : authOta;
      scheduleOperation(PendingOperation::AuthenticationRetry, authSlot, failedPeer, nowMs);
    }
  }

  if (identityPending) {
    LinkState link = linkSnapshot();
    const bool validConnection = link.connected ? eventConnectionActive(identityEpoch, identityHandle)
                                                : eventEpochCurrent(identityEpoch);
    if (validConnection && identityEncrypted && identityBonded) {
      rememberBoundPeer(identitySlot, identityPeer);
    }
  }

  if (subscriptionPending && eventConnectionActive(subscriptionEpoch, subscriptionHandle)) {
    Serial.printf("[BLE] HID input subscription %s\n", subscriptionActive ? "enabled" : "disabled");
  }

  if (paramsPending && eventEpochCurrent(paramsEpoch)) {
    Serial.printf("[BLE] Connection params: %.2f ms, latency %u, timeout %u ms\n",
                  paramsInterval * 1.25f,
                  paramsLatency,
                  paramsTimeout * 10);
    if (!connected && eventConnectionActive(paramsEpoch, paramsHandle) && paramsInterval > BLE_CONN_FALLBACK_MAX_INTERVAL) {
      _connParamFallback = true;
      _nextConnParamsAttemptMs = nowMs + BLE_CONN_PARAMS_RETRY_MS;
      _connParamsRequestPending = true;
    }
  }

  if (advertisingStopped) {
    Serial.println(F("[BLE] Advertising stopped; recovery check scheduled"));
    _nextAdvertisingAttemptMs = nowMs + BLE_ADVERTISING_CHECK_MS;
  }
}

void BLEManager::processConnectionMaintenance(uint32_t nowMs) {
  if (_slotChangePending || _operation != PendingOperation::None) {
    return;
  }

  LinkState link = linkSnapshot();
  if (!link.connected) {
    return;
  }

  if (!link.encrypted) {
    if (timeReached(nowMs, _securityDeadlineMs)) {
      Serial.println(F("[BLE] Security timed out; disconnecting and retrying saved bond"));
      const PeerAddress& failedPeer = link.peer.valid ? link.peer : link.otaPeer;
      scheduleOperation(PendingOperation::AuthenticationRetry, link.slot, failedPeer, nowMs);
      return;
    }
    if (timeReached(nowMs, _nextSecurityAttemptMs)) {
      int rc = 0;
      const bool started = NimBLEDevice::startSecurity(link.handle, &rc);
      Serial.printf("[BLE] Security request %s (rc=%d)\n", started ? "started" : "failed", rc);
      _nextSecurityAttemptMs = started ? _securityDeadlineMs : nowMs + BLE_SECURITY_RETRY_MS;
    }
  }

  if (_connParamsRequestPending && timeReached(nowMs, _nextConnParamsAttemptMs)) {
    const uint16_t minInterval = _connParamFallback ? BLE_CONN_FALLBACK_MIN_INTERVAL : BLE_CONN_PREF_MIN_INTERVAL;
    const uint16_t maxInterval = _connParamFallback ? BLE_CONN_FALLBACK_MAX_INTERVAL : BLE_CONN_PREF_MAX_INTERVAL;
    _server->updateConnParams(link.handle, minInterval, maxInterval, BLE_CONN_LATENCY, BLE_CONN_SUPERVISION_TIMEOUT);
    Serial.printf("[BLE] Requested connection interval %.2f-%.2f ms\n", minInterval * 1.25f, maxInterval * 1.25f);
    _connParamsRequestPending = false;
  }
}

void BLEManager::update(uint32_t nowMs) {
  if (!_initialized) {
    return;
  }

  // BLE 主循环集中处理异步回调、槽位/清除状态机、持久化、连接维护和广播恢复。
  processEvents(nowMs);
  processSlotChange(nowMs);
  processOperation(nowMs);
  processPersistence(nowMs);
  processConnectionMaintenance(nowMs);
  restorePersistedHidSubscription();

  LinkState link = linkSnapshot();
  const bool linkUsable = link.connected && !_slotChangePending && _operation == PendingOperation::None;
  _reports.setLinkState(linkUsable, linkUsable && link.subscribed && link.encrypted, link.handle);
  _reports.update(nowMs);

  maintainAdvertising(nowMs);
}

bool BLEManager::eventEpochCurrent(uint32_t epoch) const {
  portENTER_CRITICAL(&_stateMux);
  const bool current = epoch == _connectionEpoch;
  portEXIT_CRITICAL(&_stateMux);
  return current;
}

bool BLEManager::eventConnectionActive(uint32_t epoch, uint16_t handle) const {
  portENTER_CRITICAL(&_stateMux);
  const bool active = epoch == _connectionEpoch && _link.connected && _link.epoch == epoch && _link.handle == handle;
  portEXIT_CRITICAL(&_stateMux);
  return active;
}

bool BLEManager::hasPersistedHidSubscription(const PeerAddress& peer) const {
  if (!peer.valid || _inputReport == nullptr) {
    return false;
  }

  ble_store_key_cccd key = {};
  memcpy(key.peer_addr.val, peer.value, sizeof(key.peer_addr.val));
  // NimBLE keys persisted CCCDs with public/random address types (0/1).
  key.peer_addr.type = peer.type & 0x01U;
  key.chr_val_handle = _inputReport->getHandle();

  ble_store_value_cccd value = {};
  if (ble_store_read_cccd(&key, &value) != 0) {
    return false;
  }
  return (value.flags & 0x0001U) != 0;
}

void BLEManager::restorePersistedHidSubscription() {
  const LinkState link = linkSnapshot();
  if (!link.connected || !link.encrypted || !link.bonded || !link.peer.valid) {
    return;
  }

  portENTER_CRITICAL(&_stateMux);
  const bool shouldCheck = !_subscriptionRestoreChecked && _link.connected &&
                           _link.epoch == link.epoch && _link.handle == link.handle;
  if (shouldCheck) {
    _subscriptionRestoreChecked = true;
  }
  portEXIT_CRITICAL(&_stateMux);
  if (!shouldCheck) {
    return;
  }

  if (!hasPersistedHidSubscription(link.peer)) {
    Serial.println(F("[BLE] Bonded peer has no persisted HID input subscription"));
    return;
  }

  portENTER_CRITICAL(&_stateMux);
  const bool current = _link.connected && _link.epoch == link.epoch && _link.handle == link.handle;
  if (current) {
    _link.subscribed = true;
  }
  portEXIT_CRITICAL(&_stateMux);

  if (current) {
    Serial.printf("[BLE] HID input subscription restored for slot %u from bond storage\n", link.slot + 1);
  }
}

void BLEManager::invalidateConnectionEvents() {
  portENTER_CRITICAL(&_stateMux);
  ++_connectionEpoch;
  _acceptConnections = false;
  _intentionalDisconnect = true;
  portEXIT_CRITICAL(&_stateMux);
}

BLEManager::LinkState BLEManager::linkSnapshot() const {
  portENTER_CRITICAL(&_stateMux);
  LinkState copy = _link;
  portEXIT_CRITICAL(&_stateMux);
  return copy;
}

LEDStatus BLEManager::ledStatus() const {
  LinkState link = linkSnapshot();
  // 连接状态优先；未连接时按配对记录和断开原因区分等待配对、重连及意外掉线。
  if (link.connected && !_slotChangePending && _operation == PendingOperation::None) {
    return LEDStatus::Connected;
  }
  if (_slots[_selectedSlot].peer.valid) {
    return _unexpectedDisconnect ? LEDStatus::UnexpectedReconnect : LEDStatus::SavedReconnect;
  }
  return LEDStatus::OpenPairing;
}

bool BLEManager::consumeClearFeedback(bool& allSlots) {
  if (_feedbackPending == 0) {
    return false;
  }
  allSlots = _feedbackPending == 2;
  _feedbackPending = 0;
  return true;
}

void BLEManager::submitKeyboardReport(const KeyboardReport& report, bool forceRelease) {
  if (_initialized) {
    _reports.submitReport(report, forceRelease);
  }
}

void BLEManager::notifyUserActivity(uint32_t nowMs) {
  _reports.notifyUserActivity(nowMs);
}

void BLEManager::setBatteryLevel(uint8_t percentage) {
  if (_initialized && _hid != nullptr) {
    _hid->setBatteryLevel(percentage, linkSnapshot().connected);
  }
}

void BLEManager::handleConnect(NimBLEServer* server, NimBLEConnInfo& connInfo) {
  bool reject = false;
  bool wrongSlotPeer = false;
  uint8_t duplicateSlot = DEVICE_SLOT_COUNT;
  const PeerAddress peer = copyAddress(connInfo.getIdAddress());
  const PeerAddress otaPeer = copyAddress(connInfo.getAddress());
  PeerAddress expectedPeer;
  // 新连接必须属于当前活动槽位；拒绝未授权接入或分配给其他槽位的主机。
  portENTER_CRITICAL(&_stateMux);
  if (_link.connected) {
    reject = _link.handle != connInfo.getConnHandle();
  } else if (!_acceptConnections) {
    reject = true;
  } else {
    expectedPeer = _slots[_activeSlot].peer;
    if (expectedPeer.valid && !samePeer(expectedPeer, peer) && !samePeer(expectedPeer, otaPeer)) {
      reject = true;
      wrongSlotPeer = true;
    } else {
      for (uint8_t slot = 0; slot < DEVICE_SLOT_COUNT; ++slot) {
        if (slot != _activeSlot &&
            (samePeer(_slots[slot].peer, peer) || samePeer(_slots[slot].peer, otaPeer))) {
          reject = true;
          duplicateSlot = slot;
          break;
        }
      }
    }

    if (!reject) {
      ++_connectionEpoch;
      _link.connected = true;
      _link.subscribed = false;
      _subscriptionRestoreChecked = false;
      _link.encrypted = connInfo.isEncrypted();
      _link.bonded = connInfo.isBonded();
      _link.handle = connInfo.getConnHandle();
      _link.epoch = _connectionEpoch;
      _link.slot = _activeSlot;
      _link.peer = peer;
      _link.otaPeer = otaPeer;
      _connectEventEpoch = _link.epoch;
      _connectEventHandle = _link.handle;
      _connectEventPending = true;
      _paramsEpoch = _link.epoch;
      _paramsHandle = _link.handle;
      _paramsInterval = connInfo.getConnInterval();
      _paramsLatency = connInfo.getConnLatency();
      _paramsTimeout = connInfo.getConnTimeout();
      _paramsEventPending = true;
    }
  }
  portEXIT_CRITICAL(&_stateMux);

  if (reject) {
    if (wrongSlotPeer) {
      Serial.printf("[BLE] Rejected host %s on slot %u; expected %s\n",
                    addressString(peer.valid ? peer : otaPeer).c_str(),
                    _activeSlot + 1,
                    addressString(expectedPeer).c_str());
    } else if (duplicateSlot < DEVICE_SLOT_COUNT) {
      Serial.printf("[BLE] Rejected host already assigned to slot %u\n", duplicateSlot + 1);
    }
    server->disconnect(connInfo.getConnHandle());
  }
}

void BLEManager::handleDisconnect(NimBLEConnInfo& connInfo, int reason) {
  // 回调中只记录断开快照；重连策略由主循环根据是否为主动断开决定。
  portENTER_CRITICAL(&_stateMux);
  if (_link.connected && _link.handle == connInfo.getConnHandle()) {
    _disconnectSlot = _link.slot;
    _disconnectEpoch = _link.epoch;
    _disconnectHandle = _link.handle;
    _disconnectReason = reason;
    _disconnectExpected = _intentionalDisconnect;
    _disconnectEventPending = true;
    _link.connected = false;
    _link.subscribed = false;
    _link.encrypted = false;
    _link.bonded = false;
    _link.handle = BLE_HS_CONN_HANDLE_NONE;
  }
  portEXIT_CRITICAL(&_stateMux);
}

void BLEManager::handleAuthentication(NimBLEConnInfo& connInfo) {
  portENTER_CRITICAL(&_stateMux);
  if (_link.connected && _link.handle == connInfo.getConnHandle()) {
    _link.encrypted = connInfo.isEncrypted();
    _link.bonded = connInfo.isBonded();
    _link.peer = copyAddress(connInfo.getIdAddress());
    _authEpoch = _link.epoch;
    _authHandle = _link.handle;
    _authSlot = _link.slot;
    _authEncrypted = _link.encrypted;
    _authBonded = _link.bonded;
    _authPeer = _link.peer;
    _authOtaPeer = copyAddress(connInfo.getAddress());
    _authEventPending = true;
  }
  portEXIT_CRITICAL(&_stateMux);
}

void BLEManager::handleIdentity(NimBLEConnInfo& connInfo) {
  portENTER_CRITICAL(&_stateMux);
  if (_link.connected && _link.handle == connInfo.getConnHandle()) {
    _identityPeer = copyAddress(connInfo.getIdAddress());
    _identityEpoch = _link.epoch;
    _identityHandle = _link.handle;
    _identityEncrypted = connInfo.isEncrypted();
    _identityBonded = connInfo.isBonded();
    _identitySlot = _link.slot;
    _link.peer = _identityPeer;
    _identityEventPending = _identityPeer.valid;
  }
  portEXIT_CRITICAL(&_stateMux);
}

void BLEManager::handleSubscribe(NimBLEConnInfo& connInfo, uint16_t subValue) {
  portENTER_CRITICAL(&_stateMux);
  if (_link.connected && _link.handle == connInfo.getConnHandle()) {
    _link.subscribed = (subValue & 0x01) != 0;
    _subscriptionRestoreChecked = true;
    _subscriptionEpoch = _link.epoch;
    _subscriptionHandle = _link.handle;
    _subscriptionActive = _link.subscribed;
    _subscriptionEventPending = true;
  }
  portEXIT_CRITICAL(&_stateMux);
}

void BLEManager::handleConnParams(NimBLEConnInfo& connInfo) {
  portENTER_CRITICAL(&_stateMux);
  if (_link.connected && _link.handle == connInfo.getConnHandle()) {
    _paramsEpoch = _link.epoch;
    _paramsHandle = _link.handle;
    _paramsInterval = connInfo.getConnInterval();
    _paramsLatency = connInfo.getConnLatency();
    _paramsTimeout = connInfo.getConnTimeout();
    _paramsEventPending = true;
  }
  portEXIT_CRITICAL(&_stateMux);
}

void BLEManager::handleAdvertisingComplete() {
  portENTER_CRITICAL(&_stateMux);
  _advertisingStopEventPending = true;
  portEXIT_CRITICAL(&_stateMux);
}
