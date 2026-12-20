#include <bluefruit.h>
#include <Adafruit_TinyUSB.h>
#include <switch_tinyusb.h>
#include <MIDI.h>
#include <Adafruit_LittleFS.h>
#include <InternalFileSystem.h>
#include <hal/nrf_gpio.h>

using namespace Adafruit_LittleFS_Namespace;

// --- Hardware Pins (Pro Micro nRF52840 / nice!nano) ---
const uint32_t STATUS_LED_PIN  = NRF_GPIO_PIN_MAP(0, 15); // Onboard blue LED
const bool     LED_ACTIVE_HIGH = true;
const uint32_t REPAIR_BTN_PIN  = NRF_GPIO_PIN_MAP(0, 17); // Pin 017 -> GND to run Pin 017 Sequence

const uint8_t STICK_CENTER = 128;

// --- Persistent Main Configuration ---
const char*   CONFIG_FILE       = "/ocarina.cfg";
const uint8_t CONFIG_VERSION    = 2;
const uint8_t CONFIG_PACKET_LEN = 16;

struct AdapterConfig {
  uint8_t  version;
  bool     useClassicLayout;
  bool     uartFallbackEnabled;
  int8_t   octaveShift;        // -2 to +2 (0 = B4..F6)
  uint8_t  stickFullUp;        // Whole step sharp (default 0)
  uint8_t  stickHalfUp;        // Retained for BLE config compatibility
  uint8_t  stickHalfDown;      // Retained for BLE config compatibility
  uint8_t  stickFullDown;      // Whole step flat (default 255)
  uint16_t pitchBendDeadzone;  // 0..1024 (default 24 for LUMI Glide)
  int8_t   equipMidiNote;      // Default 48 (C3), -1 = disabled
  int8_t   pairMidiNote;       // Default 50 (D3), -1 = disabled
  int8_t   equipMidiCC;        // Default 64 (Sustain), -1 = disabled
  uint8_t  equipDpadDir;       // 0=Up, 1=Right, 2=Down, 3=Left
  uint8_t  pitchBendGain;      // 1..20x multiplier (default 6)
  uint8_t  pitchBendMaxDepth;  // 0..127 max stick deflection (default 32)
};

AdapterConfig cfg;

// --- Persistent Sequences (On Connect + Pin 017) ---
const char*   MACRO_FILE       = "/macro.cfg";
const char*   BTN017_FILE      = "/btn017.cfg";
const uint8_t MAX_MACRO_STEPS  = 16;
const uint8_t MACRO_PACKET_LEN = 2 + (MAX_MACRO_STEPS * 5); // 82 bytes

struct MacroStep {
  uint16_t buttons;    // Bitmask for Switch buttons 0..13
  uint8_t  dpad;       // 0=Center, 1=Up, 2=Right, 3=Down, 4=Left
  uint16_t durationMs; // 10..10000 ms
};

struct MacroSequence {
  uint8_t   repeats;   // 1..10
  uint8_t   stepCount; // 0..MAX_MACRO_STEPS
  MacroStep steps[MAX_MACRO_STEPS];
};

MacroSequence onConnectMacro;
MacroSequence btn017Macro;

// --- BLE MIDI Client UUIDs (Apple/MMA spec) ---
const uint8_t BLE_MIDI_SERVICE_UUID[] = {
  0x00, 0xC7, 0xC4, 0x4E, 0xE3, 0x6C, 0x51, 0xA7,
  0x33, 0x4B, 0xE8, 0xED, 0x5A, 0x0E, 0xB8, 0x03
};
const uint8_t BLE_MIDI_CHAR_UUID[] = {
  0xF3, 0x6B, 0x10, 0x9D, 0x66, 0xF2, 0xA9, 0xA1,
  0x12, 0x41, 0x68, 0x38, 0xDB, 0xE5, 0x72, 0x77
};

// --- Web Bluetooth Config & Stream Service UUIDs ---
// Service:        7f3a0001-4c2b-4e8a-9d1f-8b6e5a2c1001
// ConfigChar:     7f3a0002-4c2b-4e8a-9d1f-8b6e5a2c1001
// MacroChar:      7f3a0003-4c2b-4e8a-9d1f-8b6e5a2c1001 (On Connect)
// Btn017Char:     7f3a0004-4c2b-4e8a-9d1f-8b6e5a2c1001 (Pin 017 Button)
// MidiStreamChar: 7f3a0005-4c2b-4e8a-9d1f-8b6e5a2c1001 (Live MIDI Stream)
const uint8_t CONFIG_SERVICE_UUID[] = {
  0x01, 0x10, 0x2C, 0x5A, 0x6E, 0x8B, 0x1F, 0x9D,
  0x8A, 0x4E, 0x2B, 0x4C, 0x01, 0x00, 0x3A, 0x7F
};
const uint8_t CONFIG_CHAR_UUID[] = {
  0x01, 0x10, 0x2C, 0x5A, 0x6E, 0x8B, 0x1F, 0x9D,
  0x8A, 0x4E, 0x2B, 0x4C, 0x02, 0x00, 0x3A, 0x7F
};
const uint8_t MACRO_CHAR_UUID[] = {
  0x01, 0x10, 0x2C, 0x5A, 0x6E, 0x8B, 0x1F, 0x9D,
  0x8A, 0x4E, 0x2B, 0x4C, 0x03, 0x00, 0x3A, 0x7F
};
const uint8_t BTN017_CHAR_UUID[] = {
  0x01, 0x10, 0x2C, 0x5A, 0x6E, 0x8B, 0x1F, 0x9D,
  0x8A, 0x4E, 0x2B, 0x4C, 0x04, 0x00, 0x3A, 0x7F
};
const uint8_t MIDI_STREAM_CHAR_UUID[] = {
  0x01, 0x10, 0x2C, 0x5A, 0x6E, 0x8B, 0x1F, 0x9D,
  0x8A, 0x4E, 0x2B, 0x4C, 0x05, 0x00, 0x3A, 0x7F
};

BLEClientService        midiClientService(BLE_MIDI_SERVICE_UUID);
BLEClientCharacteristic midiClientChar(BLE_MIDI_CHAR_UUID);

BLEService        configService(CONFIG_SERVICE_UUID);
BLECharacteristic configChar(CONFIG_CHAR_UUID);
BLECharacteristic macroChar(MACRO_CHAR_UUID);
BLECharacteristic btn017Char(BTN017_CHAR_UUID);
BLECharacteristic midiStreamChar(MIDI_STREAM_CHAR_UUID);

Adafruit_USBD_HID G_usb_hid;
NSGamepad Gamepad(&G_usb_hid);

MIDI_CREATE_INSTANCE(HardwareSerial, Serial1, MIDI_UART);

// --- Runtime State ---
int8_t  activeNote    = -1;
int8_t  activeChannel = -1; // 1..16 for MPE pitch-bend isolation
int16_t pitchBend     = 0;
bool    equipKeyHeld  = false;
bool    equipCCHeld   = false;
bool    pairKeyHeld   = false;

// Last-note priority held-note stack with MPE channel tracking
struct HeldNote {
  uint8_t note;
  uint8_t channel;
};

const uint8_t MAX_HELD_NOTES = 16;
HeldNote heldNotes[MAX_HELD_NOTES];
uint8_t  heldNoteCount = 0;

void clearHeldNotes() {
  heldNoteCount = 0;
  activeNote    = -1;
  activeChannel = -1;
  pitchBend     = 0;
}

void pushHeldNote(uint8_t note, uint8_t channel) {
  for (uint8_t i = 0; i < heldNoteCount; i++) {
    if (heldNotes[i].note == note) {
      for (uint8_t j = i; j + 1 < heldNoteCount; j++) {
        heldNotes[j] = heldNotes[j + 1];
      }
      heldNoteCount--;
      break;
    }
  }
  if (heldNoteCount >= MAX_HELD_NOTES) {
    for (uint8_t i = 0; i + 1 < MAX_HELD_NOTES; i++) {
      heldNotes[i] = heldNotes[i + 1];
    }
    heldNoteCount = MAX_HELD_NOTES - 1;
  }
  heldNotes[heldNoteCount++] = { note, channel };
  activeNote    = (int8_t)note;
  activeChannel = (int8_t)channel;
  pitchBend     = 0; // Center vibrato on fresh keypress
}

void removeHeldNote(uint8_t note) {
  for (uint8_t i = 0; i < heldNoteCount; i++) {
    if (heldNotes[i].note == note) {
      for (uint8_t j = i; j + 1 < heldNoteCount; j++) {
        heldNotes[j] = heldNotes[j + 1];
      }
      heldNoteCount--;
      break;
    }
  }
  if (heldNoteCount > 0) {
    activeNote    = (int8_t)heldNotes[heldNoteCount - 1].note;
    activeChannel = (int8_t)heldNotes[heldNoteCount - 1].channel;
  } else {
    activeNote    = -1;
    activeChannel = -1;
  }
  pitchBend = 0;
}

// Active Macro Playback State
const MacroSequence* activeMacroPtr     = nullptr;
bool                 macroActive        = false;
uint8_t              macroStepIndex     = 0;
uint8_t              macroRepeatsLeft   = 0;
uint32_t             macroStepStartTime = 0;

// Physical button debounce state
bool     lastBtnReading   = true;
bool     btnState         = true;
uint32_t lastDebounceTime = 0;

// Low-latency USB flush & LED state
volatile bool     gamepadDirty    = false;
volatile bool     bleConnected    = false;
volatile uint32_t midiActivityEnd = 0;

// Deferred BLE write buffers
volatile bool configPending = false;
uint8_t       pendingConfigBuf[CONFIG_PACKET_LEN];
volatile bool macroPending  = false;
uint8_t       pendingMacroBuf[MACRO_PACKET_LEN];
volatile bool btn017Pending = false;
uint8_t       pendingBtn017Buf[MACRO_PACKET_LEN];

void setDefaultConfig() {
  cfg.version             = CONFIG_VERSION;
  cfg.useClassicLayout    = false;
  cfg.uartFallbackEnabled = true;
  cfg.octaveShift         = 0;
  cfg.stickFullUp         = 0;
  cfg.stickHalfUp         = 64;
  cfg.stickHalfDown       = 192;
  cfg.stickFullDown       = 255;
  cfg.pitchBendDeadzone   = 24;  // Sensitive for LUMI Keys Glide
  cfg.equipMidiNote       = 48;  // C3
  cfg.pairMidiNote        = 50;  // D3
  cfg.equipMidiCC         = 64;  // Sustain
  cfg.equipDpadDir        = 3;   // Left
  cfg.pitchBendGain       = 6;   // 6x boost for MPE +/-48st range
  cfg.pitchBendMaxDepth   = 32;  // Subtle vibrato cap (+/-32 stick units)
}

void setDefaultMacro(MacroSequence& seq, uint8_t defaultRepeats) {
  seq.repeats   = defaultRepeats;
  seq.stepCount = 6;
  seq.steps[0]  = { (uint16_t)((1 << 4) | (1 << 5)), 0, 250 }; // L + R
  seq.steps[1]  = { 0, 0, 1000 };                              // Delay
  seq.steps[2]  = { (uint16_t)(1 << 2), 0, 250 };              // A
  seq.steps[3]  = { 0, 0, 1000 };                              // Delay
  seq.steps[4]  = { 0, 4, 250 };                               // D-Pad Left
  seq.steps[5]  = { 0, 0, 1250 };                              // Delay
  for (uint8_t i = 6; i < MAX_MACRO_STEPS; i++) {
    seq.steps[i] = { 0, 0, 0 };
  }
}

void packConfig(uint8_t* buf) {
  buf[0]  = cfg.version;
  buf[1]  = (cfg.useClassicLayout ? 0x01 : 0x00) | (cfg.uartFallbackEnabled ? 0x02 : 0x00);
  buf[2]  = (uint8_t)cfg.octaveShift;
  buf[3]  = cfg.stickFullUp;
  buf[4]  = cfg.stickHalfUp;
  buf[5]  = cfg.stickHalfDown;
  buf[6]  = cfg.stickFullDown;
  buf[7]  = (uint8_t)(cfg.pitchBendDeadzone & 0xFF);
  buf[8]  = (uint8_t)((cfg.pitchBendDeadzone >> 8) & 0xFF);
  buf[9]  = (uint8_t)cfg.equipMidiNote;
  buf[10] = (uint8_t)cfg.pairMidiNote;
  buf[11] = (uint8_t)cfg.equipMidiCC;
  buf[12] = cfg.equipDpadDir;
  buf[13] = cfg.pitchBendGain;
  buf[14] = cfg.pitchBendMaxDepth;
  buf[15] = 0; // Command byte always reads back 0
}

void unpackConfig(const uint8_t* buf) {
  cfg.version             = CONFIG_VERSION;
  cfg.useClassicLayout    = (buf[1] & 0x01) != 0;
  cfg.uartFallbackEnabled = (buf[1] & 0x02) != 0;
  cfg.octaveShift         = constrain((int8_t)buf[2], -2, 2);
  cfg.stickFullUp         = buf[3];
  cfg.stickHalfUp         = buf[4];
  cfg.stickHalfDown       = buf[5];
  cfg.stickFullDown       = buf[6];
  cfg.pitchBendDeadzone   = constrain((uint16_t)(buf[7] | ((uint16_t)buf[8] << 8)), 0, 1024);
  cfg.equipMidiNote       = (int8_t)buf[9];
  cfg.pairMidiNote        = (int8_t)buf[10];
  cfg.equipMidiCC         = (int8_t)buf[11];
  cfg.equipDpadDir        = (buf[12] <= 3) ? buf[12] : 3;
  cfg.pitchBendGain       = constrain(buf[13], 1, 20);
  cfg.pitchBendMaxDepth   = constrain(buf[14], 0, 127);
}

void packMacro(const MacroSequence& seq, uint8_t* buf) {
  buf[0] = seq.repeats;
  buf[1] = seq.stepCount;
  for (uint8_t i = 0; i < MAX_MACRO_STEPS; i++) {
    uint16_t off = 2 + (i * 5);
    buf[off + 0] = (uint8_t)(seq.steps[i].buttons & 0xFF);
    buf[off + 1] = (uint8_t)((seq.steps[i].buttons >> 8) & 0xFF);
    buf[off + 2] = seq.steps[i].dpad;
    buf[off + 3] = (uint8_t)(seq.steps[i].durationMs & 0xFF);
    buf[off + 4] = (uint8_t)((seq.steps[i].durationMs >> 8) & 0xFF);
  }
}

void unpackMacro(MacroSequence& seq, const uint8_t* buf) {
  seq.repeats   = constrain(buf[0], 1, 10);
  seq.stepCount = min(buf[1], MAX_MACRO_STEPS);
  for (uint8_t i = 0; i < MAX_MACRO_STEPS; i++) {
    uint16_t off = 2 + (i * 5);
    seq.steps[i].buttons    = (uint16_t)(buf[off] | ((uint16_t)buf[off + 1] << 8));
    seq.steps[i].dpad       = (buf[off + 2] <= 4) ? buf[off + 2] : 0;
    seq.steps[i].durationMs = constrain((uint16_t)(buf[off + 3] | ((uint16_t)buf[off + 4] << 8)), 10, 10000);
  }
}

void saveConfigToFlash() {
  uint8_t buf[CONFIG_PACKET_LEN];
  packConfig(buf);
  InternalFS.remove(CONFIG_FILE);
  File file(InternalFS);
  if (file.open(CONFIG_FILE, FILE_O_WRITE)) {
    file.write(buf, CONFIG_PACKET_LEN);
    file.close();
  }
}

void loadConfigFromFlash() {
  setDefaultConfig();
  File file(InternalFS);
  if (file.open(CONFIG_FILE, FILE_O_READ)) {
    uint8_t buf[CONFIG_PACKET_LEN];
    if (file.read(buf, CONFIG_PACKET_LEN) == CONFIG_PACKET_LEN && buf[0] == CONFIG_VERSION) {
      unpackConfig(buf);
    }
    file.close();
  }
}

void saveMacroToFlash(const char* path, const MacroSequence& seq) {
  uint8_t buf[MACRO_PACKET_LEN];
  packMacro(seq, buf);
  InternalFS.remove(path);
  File file(InternalFS);
  if (file.open(path, FILE_O_WRITE)) {
    file.write(buf, MACRO_PACKET_LEN);
    file.close();
  }
}

void loadMacroFromFlash(const char* path, MacroSequence& seq, uint8_t defaultRepeats) {
  setDefaultMacro(seq, defaultRepeats);
  File file(InternalFS);
  if (file.open(path, FILE_O_READ)) {
    uint8_t buf[MACRO_PACKET_LEN];
    if (file.read(buf, MACRO_PACKET_LEN) == MACRO_PACKET_LEN) {
      unpackMacro(seq, buf);
    }
    file.close();
  }
}

uint8_t mapDpadCode(uint8_t code) {
  switch (code) {
    case 1:  return NSGAMEPAD_DPAD_UP;
    case 2:  return NSGAMEPAD_DPAD_RIGHT;
    case 3:  return NSGAMEPAD_DPAD_DOWN;
    case 4:  return NSGAMEPAD_DPAD_LEFT;
    default: return NSGAMEPAD_DPAD_CENTERED;
  }
}

uint8_t getEquipDpadValue() {
  switch (cfg.equipDpadDir) {
    case 0:  return NSGAMEPAD_DPAD_UP;
    case 1:  return NSGAMEPAD_DPAD_RIGHT;
    case 2:  return NSGAMEPAD_DPAD_DOWN;
    default: return NSGAMEPAD_DPAD_LEFT;
  }
}

void setStatusLed(bool on) {
  nrf_gpio_pin_write(STATUS_LED_PIN, (on == LED_ACTIVE_HIGH) ? 1 : 0);
}

void triggerMidiLed() {
  midiActivityEnd = millis() + 40;
  if (macroActive) {
    macroActive = false;
  }
}

void updateStatusLed() {
  uint32_t now = millis();
  bool midiActive = (int32_t)(midiActivityEnd - now) > 0;

  if (bleConnected) {
    setStatusLed(!midiActive);
  } else {
    bool scanBlink = ((now / 500) % 2) == 0;
    setStatusLed(midiActive ? true : scanBlink);
  }
}

int16_t toBaseOcarinaNote(uint8_t note) {
  return (int16_t)note - ((int16_t)cfg.octaveShift * 12);
}

// Full 19-note chromatic range: B4 (71) through F6 (89)
bool isMappedNote(uint8_t note) {
  int16_t n = toBaseOcarinaNote(note);
  return (n >= 71 && n <= 89);
}

void releaseAllButtons() {
  for (uint8_t i = 0; i < 14; i++) {
    Gamepad.release(i);
  }
}

void updateSwitchGamepad() {
  releaseAllButtons();
  int16_t baseY = STICK_CENTER;
  uint8_t dpadOut = NSGAMEPAD_DPAD_CENTERED;

  if (macroActive && activeMacroPtr != nullptr && macroStepIndex < activeMacroPtr->stepCount) {
    const MacroStep& st = activeMacroPtr->steps[macroStepIndex];
    for (uint8_t i = 0; i < 14; i++) {
      if (st.buttons & (1 << i)) {
        Gamepad.press(i);
      }
    }
    dpadOut = mapDpadCode(st.dpad);
  } else if (pairKeyHeld) {
    Gamepad.press(NSButton_LeftTrigger);
    Gamepad.press(NSButton_RightTrigger);
  } else {
    const uint8_t btnD5 = cfg.useClassicLayout ? NSButton_RightTrigger : NSButton_LeftTrigger;
    const uint8_t btnF5 = cfg.useClassicLayout ? NSButton_B            : NSButton_RightTrigger;

    if (activeNote >= 0) {
      switch (toBaseOcarinaNote((uint8_t)activeNote)) {
        // D5 group (L / R)
        case 71: Gamepad.press(btnD5); baseY = cfg.stickFullDown; dpadOut = NSGAMEPAD_DPAD_DOWN; break; // B4
        case 72: Gamepad.press(btnD5); baseY = cfg.stickFullDown;                                break; // C5
        case 73: Gamepad.press(btnD5);                            dpadOut = NSGAMEPAD_DPAD_DOWN; break; // C#5 / Db5
        case 74: Gamepad.press(btnD5);                                                           break; // D5
        case 75: Gamepad.press(btnD5);                            dpadOut = NSGAMEPAD_DPAD_UP;   break; // D#5 / Eb5
        case 76: Gamepad.press(btnD5); baseY = cfg.stickFullUp;                                  break; // E5

        // F5 group (R / B)
        case 77: Gamepad.press(btnF5);                                                           break; // F5
        case 78: Gamepad.press(btnF5);                            dpadOut = NSGAMEPAD_DPAD_UP;   break; // F#5 / Gb5
        case 79: Gamepad.press(btnF5); baseY = cfg.stickFullUp;                                  break; // G5

        // A5 group (A)
        case 80: Gamepad.press(NSButton_A);                       dpadOut = NSGAMEPAD_DPAD_DOWN; break; // G#5 / Ab5
        case 81: Gamepad.press(NSButton_A);                                                      break; // A5
        case 82: Gamepad.press(NSButton_A);                       dpadOut = NSGAMEPAD_DPAD_UP;   break; // A#5 / Bb5

        // B5 group (Y)
        case 83: Gamepad.press(NSButton_Y);                                                      break; // B5

        // D6 group (X)
        case 84: Gamepad.press(NSButton_X); baseY = cfg.stickFullDown;                           break; // C6
        case 85: Gamepad.press(NSButton_X);                       dpadOut = NSGAMEPAD_DPAD_DOWN; break; // C#6 / Db6
        case 86: Gamepad.press(NSButton_X);                                                      break; // D6
        case 87: Gamepad.press(NSButton_X);                       dpadOut = NSGAMEPAD_DPAD_UP;   break; // D#6 / Eb6
        case 88: Gamepad.press(NSButton_X); baseY = cfg.stickFullUp;                             break; // E6
        case 89: Gamepad.press(NSButton_X); baseY = cfg.stickFullUp; dpadOut = NSGAMEPAD_DPAD_UP; break; // F6

        default: break;
      }
    }

    if (equipKeyHeld || equipCCHeld) {
      dpadOut = getEquipDpadValue();
    }
  }

  // Boosted & clamped MPE wiggle vibrato
  int16_t bendDelta = 0;
  if (!macroActive && activeNote >= 0 && cfg.pitchBendMaxDepth > 0 && abs(pitchBend) >= (int16_t)cfg.pitchBendDeadzone) {
    int32_t eff = (pitchBend > 0)
      ? ((int32_t)pitchBend - (int32_t)cfg.pitchBendDeadzone)
      : ((int32_t)pitchBend + (int32_t)cfg.pitchBendDeadzone);
    int32_t scaled = -(eff * (int32_t)cfg.pitchBendGain * 127L) / 8192L;
    bendDelta = (int16_t)constrain(scaled, -(int32_t)cfg.pitchBendMaxDepth, (int32_t)cfg.pitchBendMaxDepth);
  }

  uint8_t finalY = (uint8_t)constrain(baseY + bendDelta, 0, 255);

  Gamepad.leftXAxis(STICK_CENTER);
  Gamepad.leftYAxis(finalY);
  Gamepad.dPad(dpadOut);

  gamepadDirty = true;
}

void startMacro(const MacroSequence* seq, uint8_t repeats) {
  if (seq == nullptr || seq->stepCount == 0 || repeats == 0) return;
  activeMacroPtr     = seq;
  macroActive        = true;
  macroStepIndex     = 0;
  macroRepeatsLeft   = repeats;
  macroStepStartTime = millis();
  updateSwitchGamepad();
}

void handleActiveMacro() {
  if (!macroActive || activeMacroPtr == nullptr) return;

  uint32_t now = millis();
  if ((now - macroStepStartTime) >= activeMacroPtr->steps[macroStepIndex].durationMs) {
    macroStepIndex++;
    if (macroStepIndex >= activeMacroPtr->stepCount) {
      if (macroRepeatsLeft > 1) {
        macroRepeatsLeft--;
        macroStepIndex = 0;
      } else {
        macroActive = false;
        updateSwitchGamepad();
        return;
      }
    }
    macroStepStartTime = now;
    updateSwitchGamepad();
  }
}

void handleRepairButton() {
  bool reading = (nrf_gpio_pin_read(REPAIR_BTN_PIN) != 0);
  if (reading != lastBtnReading) {
    lastDebounceTime = millis();
    lastBtnReading   = reading;
  }

  if ((millis() - lastDebounceTime) > 50 && reading != btnState) {
    btnState = reading;
    if (!btnState) {
      startMacro(&btn017Macro, btn017Macro.repeats);
    }
  }
}

void handlePendingBleWrites() {
  if (macroPending) {
    macroPending = false;
    unpackMacro(onConnectMacro, pendingMacroBuf);
    saveMacroToFlash(MACRO_FILE, onConnectMacro);
    uint8_t mBuf[MACRO_PACKET_LEN];
    packMacro(onConnectMacro, mBuf);
    macroChar.write(mBuf, MACRO_PACKET_LEN);
  }

  if (btn017Pending) {
    btn017Pending = false;
    unpackMacro(btn017Macro, pendingBtn017Buf);
    saveMacroToFlash(BTN017_FILE, btn017Macro);
    uint8_t bBuf[MACRO_PACKET_LEN];
    packMacro(btn017Macro, bBuf);
    btn017Char.write(bBuf, MACRO_PACKET_LEN);
  }

  if (configPending) {
    configPending = false;
    uint8_t cmd = pendingConfigBuf[15];
    if (cmd == 2) {
      setDefaultConfig();
      saveConfigToFlash();
      setDefaultMacro(onConnectMacro, 4);
      saveMacroToFlash(MACRO_FILE, onConnectMacro);
      setDefaultMacro(btn017Macro, 1);
      saveMacroToFlash(BTN017_FILE, btn017Macro);

      uint8_t mBuf[MACRO_PACKET_LEN];
      packMacro(onConnectMacro, mBuf);
      macroChar.write(mBuf, MACRO_PACKET_LEN);
      packMacro(btn017Macro, mBuf);
      btn017Char.write(mBuf, MACRO_PACKET_LEN);
    } else if (cmd == 1) {
      startMacro(&onConnectMacro, 1);
    } else if (cmd == 3) {
      startMacro(&btn017Macro, btn017Macro.repeats);
    } else {
      unpackConfig(pendingConfigBuf);
      saveConfigToFlash();
    }

    uint8_t outBuf[CONFIG_PACKET_LEN];
    packConfig(outBuf);
    configChar.write(outBuf, CONFIG_PACKET_LEN);
    updateSwitchGamepad();
  }
}

void handleNoteEvent(uint8_t channel, uint8_t note, bool isPressed) {
  triggerMidiLed();

  if (cfg.equipMidiNote >= 0 && note == (uint8_t)cfg.equipMidiNote) {
    equipKeyHeld = isPressed;
    updateSwitchGamepad();
    return;
  }

  if (cfg.pairMidiNote >= 0 && note == (uint8_t)cfg.pairMidiNote) {
    pairKeyHeld = isPressed;
    updateSwitchGamepad();
    return;
  }

  if (!isMappedNote(note)) return;

  if (isPressed) {
    pushHeldNote(note, channel);
  } else {
    removeHeldNote(note);
  }
  updateSwitchGamepad();
}

void handleControlChange(uint8_t cc, uint8_t value) {
  triggerMidiLed();

  if (cc == 123) { // All Notes Off (browser Stop button)
    clearHeldNotes();
    equipKeyHeld = false;
    equipCCHeld  = false;
    pairKeyHeld  = false;
    updateSwitchGamepad();
    return;
  }

  if (cfg.equipMidiCC >= 0 && cc == (uint8_t)cfg.equipMidiCC) {
    equipCCHeld = (value >= 64);
    updateSwitchGamepad();
  }
}

void handlePitchBend(uint8_t channel, int16_t bend) {
  if (activeNote < 0) return;
  // MPE isolation: only apply wiggle from the currently active key's channel
  if (activeChannel > 0 && channel > 0 && channel != (uint8_t)activeChannel) return;

  triggerMidiLed();
  pitchBend = bend;
  updateSwitchGamepad();
}

// --- UART MIDI Callbacks ---
void onUartNoteOn(byte channel, byte note, byte velocity) {
  handleNoteEvent(channel, note, velocity > 0);
}

void onUartNoteOff(byte channel, byte note, byte velocity) {
  handleNoteEvent(channel, note, false);
}

void onUartControlChange(byte channel, byte number, byte value) {
  handleControlChange(number, value);
}

void onUartPitchBend(byte channel, int bend) {
  handlePitchBend(channel, (int16_t)bend);
}

// --- BLE Peripheral Write Callbacks ---
void config_write_cb(uint16_t conn_hdl, BLECharacteristic* chr, uint8_t* data, uint16_t len) {
  if (len < CONFIG_PACKET_LEN) return;
  memcpy(pendingConfigBuf, data, CONFIG_PACKET_LEN);
  configPending = true;
}

void macro_write_cb(uint16_t conn_hdl, BLECharacteristic* chr, uint8_t* data, uint16_t len) {
  if (len < 2) return;
  memset(pendingMacroBuf, 0, MACRO_PACKET_LEN);
  memcpy(pendingMacroBuf, data, min((uint16_t)MACRO_PACKET_LEN, len));
  macroPending = true;
}

void btn017_write_cb(uint16_t conn_hdl, BLECharacteristic* chr, uint8_t* data, uint16_t len) {
  if (len < 2) return;
  memset(pendingBtn017Buf, 0, MACRO_PACKET_LEN);
  memcpy(pendingBtn017Buf, data, min((uint16_t)MACRO_PACKET_LEN, len));
  btn017Pending = true;
}

// Live MIDI stream from browser (chunks of 3 bytes: [status, data1, data2])
void midi_stream_write_cb(uint16_t conn_hdl, BLECharacteristic* chr, uint8_t* data, uint16_t len) {
  for (uint16_t i = 0; (i + 2) < len; i += 3) {
    uint8_t msgType = data[i] & 0xF0;
    uint8_t ch      = (data[i] & 0x0F) + 1;
    uint8_t d1      = data[i + 1] & 0x7F;
    uint8_t d2      = data[i + 2] & 0x7F;

    if (msgType == 0x90) {
      handleNoteEvent(ch, d1, d2 > 0);
    } else if (msgType == 0x80) {
      handleNoteEvent(ch, d1, false);
    } else if (msgType == 0xB0) {
      handleControlChange(d1, d2);
    } else if (msgType == 0xE0) {
      int16_t bend = (int16_t)(((uint16_t)d2 << 7) | d1) - 8192;
      handlePitchBend(ch, bend);
    }
  }
}

// --- BLE MIDI Central Parser ---
void ble_midi_notify_cb(BLEClientCharacteristic* chr, uint8_t* data, uint16_t len) {
  if (len < 3) return;

  uint16_t i = 1;
  uint8_t runningStatus = 0;

  while (i < len) {
    if (data[i] & 0x80) {
      i++;
      if (i >= len) break;
    }

    if (data[i] & 0x80) {
      runningStatus = data[i];
      i++;
    }

    uint8_t msgType = runningStatus & 0xF0;
    uint8_t ch      = (runningStatus & 0x0F) + 1;

    if (msgType == 0x90 && (i + 1) < len) {
      uint8_t note = data[i++];
      uint8_t vel  = data[i++];
      handleNoteEvent(ch, note, vel > 0);
    } else if (msgType == 0x80 && (i + 1) < len) {
      uint8_t note = data[i++];
      i++;
      handleNoteEvent(ch, note, false);
    } else if (msgType == 0xB0 && (i + 1) < len) {
      uint8_t cc  = data[i++] & 0x7F;
      uint8_t val = data[i++] & 0x7F;
      handleControlChange(cc, val);
    } else if (msgType == 0xE0 && (i + 1) < len) {
      uint8_t lsb = data[i++] & 0x7F;
      uint8_t msb = data[i++] & 0x7F;
      int16_t bend = (int16_t)(((uint16_t)msb << 7) | lsb) - 8192;
      handlePitchBend(ch, bend);
    } else if (msgType == 0xA0 && (i + 1) < len) {
      i += 2;
    } else if (msgType == 0xC0 || msgType == 0xD0) {
      i += 1;
    } else {
      i++;
    }
  }
}

void scan_callback(ble_gap_evt_adv_report_t* report) {
  if (Bluefruit.Scanner.checkReportForService(report, midiClientService)) {
    Bluefruit.Central.connect(report);
  } else {
    Bluefruit.Scanner.resume();
  }
}

void connect_callback(uint16_t conn_handle) {
  BLEConnection* conn = Bluefruit.Connection(conn_handle);
  conn->requestConnectionParameter(6); // 7.5ms minimum BLE latency
  conn->requestPHY();                  // Upgrade to 2 Mbps PHY if supported

  if (midiClientService.discover(conn_handle)) {
    if (midiClientChar.discover()) {
      midiClientChar.enableNotify();
      bleConnected = true;
      return;
    }
  }
  Bluefruit.disconnect(conn_handle);
}

void disconnect_callback(uint16_t conn_handle, uint8_t reason) {
  bleConnected = false;
  clearHeldNotes();
  equipKeyHeld = false;
  equipCCHeld  = false;
  pairKeyHeld  = false;
  updateSwitchGamepad();
  Bluefruit.Scanner.start(0);
}

void setup() {
  nrf_gpio_cfg_output(STATUS_LED_PIN);
  setStatusLed(false);
  nrf_gpio_cfg_input(REPAIR_BTN_PIN, NRF_GPIO_PIN_PULLUP);

  // 1. Load saved config & sequences from internal flash
  InternalFS.begin();
  loadConfigFromFlash();
  loadMacroFromFlash(MACRO_FILE, onConnectMacro, 4);
  loadMacroFromFlash(BTN017_FILE, btn017Macro, 1);

  // 2. Strip CDC Serial and enumerate as pure HORI Switch Gamepad
  TinyUSBDevice.detach();
  delay(200);
  TinyUSBDevice.clearConfiguration();
  Gamepad.begin();
  TinyUSBDevice.attach();

  while (!TinyUSBDevice.mounted()) {
    delay(1);
  }

  startMacro(&onConnectMacro, onConnectMacro.repeats);

  // 3. Initialize UART MIDI Fallback
  MIDI_UART.begin(MIDI_CHANNEL_OMNI);
  MIDI_UART.setHandleNoteOn(onUartNoteOn);
  MIDI_UART.setHandleNoteOff(onUartNoteOff);
  MIDI_UART.setHandleControlChange(onUartControlChange);
  MIDI_UART.setHandlePitchBend(onUartPitchBend);

  // 4. Initialize Dual-Role BLE (MAX bandwidth enables 247-byte MTU for macro writes)
  Bluefruit.configPrphBandwidth(BANDWIDTH_MAX);
  Bluefruit.autoConnLed(false);
  Bluefruit.begin(1, 1);
  Bluefruit.Periph.setConnInterval(6, 12); // Tight 7.5-15ms timing for browser MIDI streaming
  Bluefruit.Central.setConnInterval(6, 12);
  Bluefruit.setName("Switch2-Ocarina-MIDI");
  Bluefruit.setTxPower(4);

  // Peripheral: Web Bluetooth Config & Stream Service
  configService.begin();

  configChar.setProperties(CHR_PROPS_READ | CHR_PROPS_WRITE | CHR_PROPS_WRITE_WO_RESP);
  configChar.setPermission(SECMODE_OPEN, SECMODE_OPEN);
  configChar.setFixedLen(CONFIG_PACKET_LEN);
  configChar.setWriteCallback(config_write_cb);
  configChar.begin();

  macroChar.setProperties(CHR_PROPS_READ | CHR_PROPS_WRITE | CHR_PROPS_WRITE_WO_RESP);
  macroChar.setPermission(SECMODE_OPEN, SECMODE_OPEN);
  macroChar.setFixedLen(MACRO_PACKET_LEN);
  macroChar.setWriteCallback(macro_write_cb);
  macroChar.begin();

  btn017Char.setProperties(CHR_PROPS_READ | CHR_PROPS_WRITE | CHR_PROPS_WRITE_WO_RESP);
  btn017Char.setPermission(SECMODE_OPEN, SECMODE_OPEN);
  btn017Char.setFixedLen(MACRO_PACKET_LEN);
  btn017Char.setWriteCallback(btn017_write_cb);
  btn017Char.begin();

  midiStreamChar.setProperties(CHR_PROPS_WRITE_WO_RESP | CHR_PROPS_WRITE);
  midiStreamChar.setPermission(SECMODE_OPEN, SECMODE_OPEN);
  midiStreamChar.setMaxLen(20);
  midiStreamChar.setWriteCallback(midi_stream_write_cb);
  midiStreamChar.begin();

  uint8_t initCfg[CONFIG_PACKET_LEN];
  packConfig(initCfg);
  configChar.write(initCfg, CONFIG_PACKET_LEN);

  uint8_t initMacro[MACRO_PACKET_LEN];
  packMacro(onConnectMacro, initMacro);
  macroChar.write(initMacro, MACRO_PACKET_LEN);

  packMacro(btn017Macro, initMacro);
  btn017Char.write(initMacro, MACRO_PACKET_LEN);

  Bluefruit.Advertising.addFlags(BLE_GAP_ADV_FLAGS_LE_ONLY_GENERAL_DISC_MODE);
  Bluefruit.Advertising.addTxPower();
  Bluefruit.Advertising.addService(configService);
  Bluefruit.ScanResponse.addName();
  Bluefruit.Advertising.restartOnDisconnect(true);
  Bluefruit.Advertising.setInterval(160, 320);
  Bluefruit.Advertising.setFastTimeout(30);
  Bluefruit.Advertising.start(0);

  // Central: BLE MIDI Keyboard Client
  midiClientService.begin();
  midiClientChar.setNotifyCallback(ble_midi_notify_cb);
  midiClientChar.begin();

  Bluefruit.Central.setConnectCallback(connect_callback);
  Bluefruit.Central.setDisconnectCallback(disconnect_callback);

  Bluefruit.Scanner.setRxCallback(scan_callback);
  Bluefruit.Scanner.restartOnDisconnect(true);
  Bluefruit.Scanner.setInterval(160, 80);
  Bluefruit.Scanner.useActiveScan(true);
  Bluefruit.Scanner.start(0);
}

void loop() {
  if (cfg.uartFallbackEnabled) {
    MIDI_UART.read();
  }
  handlePendingBleWrites();
  handleRepairButton();
  handleActiveMacro();
  if (gamepadDirty && Gamepad.ready()) {
    gamepadDirty = false;
    Gamepad.write();
  }
  updateStatusLed();
}
