#pragma once

#include <Arduino.h>
#include <NimBLEDevice.h>
#include <NimBLEHIDDevice.h>
#include <Preferences.h>
#include "BLEReportManager.h"
#include "Config.h"
#include "KeyboardReport.h"
#include "LEDManager.h"

class BLEManager {
public:
  BLEManager() = default;

  bool begin();
  void update(uint32_t nowMs);

  bool switchSlot(uint8_t slot);
  bool requestClearSlot(uint8_t slot);
  bool requestClearAll();
  void submitKeyboardReport(const KeyboardReport& report, bool forceRelease = false);
  void notifyUserActivity(uint32_t nowMs);
  void setBatteryLevel(uint8_t percentage);

  uint8_t currentSlot() const { return _selectedSlot; }
  bool isIdle() const { return _reports.isIdle(); }
  bool isKeyboardReportReleased() const { return _reports.isCurrentReportReleased(); }
  LEDStatus ledStatus() const;
  bool consumeClearFeedback(bool& allSlots);

private:
  struct PeerAddress {
    uint8_t value[6] = {0, 0, 0, 0, 0, 0};
    uint8_t type = 0;
    bool valid = false;
  };

  struct SlotData {
    PeerAddress peer;
  };

  struct LinkState {
    bool connected = false;
    bool subscribed = false;
    bool encrypted = false;
    bool bonded = false;
    uint16_t handle = BLE_HS_CONN_HANDLE_NONE;
    uint32_t epoch = 0;
    uint8_t slot = 0;
    PeerAddress peer;
    PeerAddress otaPeer;
  };

  enum class PendingOperation : uint8_t {
    None,
    ClearSlot,
    ClearAll,
    AuthenticationRecovery
  };

  class ServerCallbacks;
  class InputReportCallbacks;

  static PeerAddress copyAddress(const NimBLEAddress& address);
  static NimBLEAddress toNimBLEAddress(const PeerAddress& address);
  static bool samePeer(const PeerAddress& a, const PeerAddress& b);
  bool peerAssignedToOtherSlot(uint8_t slot, const PeerAddress& peer) const;
  static String addressString(const PeerAddress& address);
  static bool timeReached(uint32_t nowMs, uint32_t deadlineMs) {
    return static_cast<int32_t>(nowMs - deadlineMs) >= 0;
  }

  void handleConnect(NimBLEServer* server, NimBLEConnInfo& connInfo);
  void handleDisconnect(NimBLEConnInfo& connInfo, int reason);
  void handleAuthentication(NimBLEConnInfo& connInfo);
  void handleIdentity(NimBLEConnInfo& connInfo);
  void handleSubscribe(NimBLEConnInfo& connInfo, uint16_t subValue);
  void handleConnParams(NimBLEConnInfo& connInfo);
  void handleAdvertisingComplete();

  LinkState linkSnapshot() const;
  bool eventEpochCurrent(uint32_t epoch) const;
  bool eventConnectionActive(uint32_t epoch, uint16_t handle) const;
  void invalidateConnectionEvents();
  bool hasPersistedHidSubscription(const PeerAddress& peer) const;
  void restorePersistedHidSubscription();
  void processEvents(uint32_t nowMs);
  void processSlotChange(uint32_t nowMs);
  void processConnectionMaintenance(uint32_t nowMs);
  void processPersistence(uint32_t nowMs);
  void processOperation(uint32_t nowMs);
  void maintainAdvertising(uint32_t nowMs);

  bool applySelectedSlot();
  bool configureAdvertising();
  bool startAdvertising(uint32_t nowMs);
  void requestDisconnect(uint16_t handle);
  void scheduleOperation(PendingOperation operation, uint8_t slot, const PeerAddress& peer, uint32_t nowMs);
  bool executeOperation();
  bool deletePeerBond(const PeerAddress& peer);
  bool removeSlotMetadata(uint8_t slot);
  void rememberBoundPeer(uint8_t slot, const PeerAddress& peer);
  bool saveSelectedSlot();
  bool savePeerMetadata(uint8_t slot);
  bool loadPeerMetadata(uint8_t slot, PeerAddress& peer);
  bool deriveSlotAddress(uint8_t slot, uint8_t address[6]) const;
  static void makePeerKey(uint8_t slot, char key[8]);

  NimBLEServer* _server = nullptr;
  NimBLEHIDDevice* _hid = nullptr;
  NimBLECharacteristic* _inputReport = nullptr;
  NimBLEAdvertising* _advertising = nullptr;
  ServerCallbacks* _serverCallbacks = nullptr;
  InputReportCallbacks* _inputCallbacks = nullptr;
  Preferences _preferences;
  BLEReportManager _reports;

  mutable portMUX_TYPE _stateMux = portMUX_INITIALIZER_UNLOCKED;
  LinkState _link;
  SlotData _slots[DEVICE_SLOT_COUNT];
  uint8_t _selectedSlot = 0;
  uint8_t _activeSlot = 0;
  bool _initialized = false;
  bool _slotChangePending = false;
  bool _acceptConnections = false;
  bool _intentionalDisconnect = false;
  uint32_t _connectionEpoch = 0;
  bool _unexpectedDisconnect = false;
  bool _advertisingDirty = false;
  uint32_t _nextSlotApplyMs = 0;
  uint32_t _nextAdvertisingAttemptMs = 0;
  uint32_t _lastAdvertisingErrorLogMs = 0;
  uint32_t _nextDisconnectRequestMs = 0;

  bool _connectEventPending = false;
  uint32_t _connectEventEpoch = 0;
  uint16_t _connectEventHandle = BLE_HS_CONN_HANDLE_NONE;
  bool _disconnectEventPending = false;
  uint32_t _disconnectEpoch = 0;
  uint16_t _disconnectHandle = BLE_HS_CONN_HANDLE_NONE;
  int _disconnectReason = 0;
  bool _disconnectExpected = false;
  uint8_t _disconnectSlot = 0;
  bool _authEventPending = false;
  uint32_t _authEpoch = 0;
  uint16_t _authHandle = BLE_HS_CONN_HANDLE_NONE;
  bool _authEncrypted = false;
  bool _authBonded = false;
  uint8_t _authSlot = 0;
  PeerAddress _authPeer;
  PeerAddress _authOtaPeer;
  bool _identityEventPending = false;
  uint32_t _identityEpoch = 0;
  uint16_t _identityHandle = BLE_HS_CONN_HANDLE_NONE;
  bool _identityEncrypted = false;
  bool _identityBonded = false;
  uint8_t _identitySlot = 0;
  PeerAddress _identityPeer;
  bool _subscriptionEventPending = false;
  bool _subscriptionRestoreChecked = false;
  uint32_t _subscriptionEpoch = 0;
  uint16_t _subscriptionHandle = BLE_HS_CONN_HANDLE_NONE;
  bool _subscriptionActive = false;
  bool _paramsEventPending = false;
  uint32_t _paramsEpoch = 0;
  uint16_t _paramsHandle = BLE_HS_CONN_HANDLE_NONE;
  uint16_t _paramsInterval = 0;
  uint16_t _paramsLatency = 0;
  uint16_t _paramsTimeout = 0;
  bool _advertisingStopEventPending = false;

  uint32_t _nextSecurityAttemptMs = 0;
  uint32_t _securityDeadlineMs = 0;
  uint32_t _nextConnParamsAttemptMs = 0;
  bool _connParamsRequestPending = false;
  bool _connParamFallback = false;

  PendingOperation _operation = PendingOperation::None;
  uint8_t _operationSlot = 0;
  PeerAddress _operationPeer;
  uint32_t _nextOperationAttemptMs = 0;
  uint8_t _feedbackPending = 0;

  bool _slotSavePending = false;
  uint32_t _nextSlotSaveMs = 0;
  bool _peerSavePending[DEVICE_SLOT_COUNT] = {false, false, false};
  uint32_t _nextPeerSaveMs[DEVICE_SLOT_COUNT] = {0, 0, 0};
};
