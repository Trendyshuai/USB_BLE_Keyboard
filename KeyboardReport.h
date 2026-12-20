#pragma once

#include <stdint.h>
#include <string.h>

struct KeyboardReport {
  uint8_t modifiers;
  uint8_t reserved;
  uint8_t keys[6];

  KeyboardReport() : modifiers(0), reserved(0), keys{0, 0, 0, 0, 0, 0} {}

  KeyboardReport(uint8_t mods, const uint8_t keyUsages[6]) : modifiers(mods), reserved(0) {
    if (keyUsages == nullptr) {
      memset(keys, 0, sizeof(keys));
    } else {
      memcpy(keys, keyUsages, sizeof(keys));
    }
  }

  bool isReleased() const {
    if (modifiers != 0) {
      return false;
    }
    for (uint8_t key : keys) {
      if (key != 0) {
        return false;
      }
    }
    return true;
  }

  bool equals(const KeyboardReport& other) const {
    return modifiers == other.modifiers && memcmp(keys, other.keys, sizeof(keys)) == 0;
  }

  bool operator==(const KeyboardReport& other) const {
    return equals(other);
  }

  bool operator!=(const KeyboardReport& other) const {
    return !equals(other);
  }
};

static_assert(sizeof(KeyboardReport) == 8, "BLE boot keyboard input report must be 8 bytes.");
