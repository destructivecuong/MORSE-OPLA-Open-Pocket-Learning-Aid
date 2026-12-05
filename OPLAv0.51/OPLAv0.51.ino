/*
 * MORSE OPLA — ESP32-C3 SuperMini
 * Firmware: v0.51
 *
 * Hardware:
 *   - MCU: ESP32-C3 SuperMini
 *   - OLED: SSD1306 128x64 I2C (0x3C, SDA: GPIO 3, SCL: GPIO 4)
 *   - Buttons: L1 (GPIO 10), R1 (GPIO 5, Wake), L2 (GPIO 20), R2 (GPIO 6)
 *   - External keyer: Left GPIO 7, Right GPIO 8 (configurable enable/swap)
 *   - Passive Buzzer: GPIO 21
 *   - GPIO 2 (potentiometer) is not used by this firmware
 *
 * Required libraries:
 *   - Adafruit GFX Library
 *   - Adafruit SSD1306
 *   - Preferences (ESP32 core)
 *
 * Graphics headers:
 *   - graphics_modes.h
 *   - graphics_actions.h
 *   - graphics_navigation.h
 *   - graphics_splash.h
 */

#include <Arduino.h>
#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include <Preferences.h>
#include <esp_sleep.h>

#include "graphics_modes.h"
#include "graphics_actions.h"
#include "graphics_navigation.h"
#include "graphics_splash.h"

// ================================================================
// HARDWARE DEFINITIONS
// ================================================================

#define OLED_WIDTH       128
#define OLED_HEIGHT      64
#define OLED_ADDRESS     0x3C

#define PIN_R1           5
#define PIN_L1           10
#define PIN_L2           20
#define PIN_R2           6
#define PIN_EXT_LEFT     7
// GPIO8 is a boot-strapping pin on ESP32-C3 SuperMini variants.
// Do not hold the external right paddle while powering on.
#define PIN_EXT_RIGHT    8
#define PIN_BUZZER       21

#define BUTTON_ACTIVE    LOW

#define OLED_RESET       -1
#define SCL_PIN          4
#define SDA_PIN          3

Adafruit_SSD1306 display(
    OLED_WIDTH,
    OLED_HEIGHT,
    &Wire,
    OLED_RESET
);

Preferences prefs;

// ================================================================
// TIMING CONSTANTS
// ================================================================

constexpr uint32_t DEBOUNCE_BUTTON_MS = 5;
constexpr uint32_t DEBOUNCE_EXT_MS = 5;
constexpr uint32_t WAKE_HOLD_MS = 5000;
constexpr uint32_t WAKE_SPLASH_MS = 5000;
constexpr uint32_t RENDER_INTERVAL_MS = 67; // ~15 FPS rendering throttle

// Hold-to-repeat while adjusting a value with L2/R2
constexpr uint32_t HOLD_START_MS       = 500;   // hold time before auto-repeat begins
constexpr uint32_t HOLD_REPEAT_SLOW_MS = 150;   // interval of the first repeats
constexpr uint32_t HOLD_REPEAT_FAST_MS = 40;    // fastest repeat interval
constexpr uint32_t HOLD_RAMP_MS        = 1500;  // time to ramp from slow to fast

// Free Input display
constexpr uint8_t FREE_INPUT_WORDS_SHOWN = 3;

// ================================================================
// ENUMS & TYPES
// ================================================================

enum Screen {
    SCREEN_MAIN,
    SCREEN_CONFIG,
    SCREEN_FREE_INPUT,
    SCREEN_LEARN,
    SCREEN_CONFIRM_RESET,
    SCREEN_CONFIRM_CLEAR,
    SCREEN_CONFIRM_POWER_OFF,
    SCREEN_LEARN_RESULTS,
    SCREEN_POWERED_OFF,
    SCREEN_WAKE_SPLASH
};

enum LearnMode {
    LEARN_RANDOM,
    LEARN_SEQUENTIAL,
    LEARN_NUMBERS
};

enum Button {
    BTN_L1, BTN_R1, BTN_L2, BTN_R2, BTN_EXT_LEFT, BTN_EXT_RIGHT, BTN_COUNT
};

struct ButtonEvent {
    Button button;
    bool pressed;
    uint32_t timestamp;
};

struct MorseInputState {
    int8_t activeButton = -1;
    char symbol = '\0';
    uint32_t markEndsAt = 0;
    uint32_t waveEndsAt = 0;
    bool markEndProcessed = false;
    uint32_t pressOrder[BTN_COUNT] = {};
    uint32_t orderCounter = 0;
    int8_t assistedLockButton = -1;
    Screen ownerScreen = SCREEN_MAIN;
};

struct AdjustHoldState {
    int8_t activeButton = -1;   // BTN_L2 or BTN_R2 while held in an adjust mode
    int8_t direction = 0;       // -1 = decrease, +1 = increase
    uint32_t pressedAt = 0;
    uint32_t nextRepeatAt = 0;
};

// ================================================================
// FORWARD DECLARATIONS
// ================================================================

void requestRender();
void enterDeepSleep();
void cancelMorseInput();
void stopBuzzer();
void playTone(uint32_t duration);
void playMorseTone(char symbol);
uint32_t dotDuration();
void saveSettings();
void configureExternalPins();
bool morseKeyingScreen();

// ================================================================
// GLOBAL SETTINGS & CONFIGURATION
// ================================================================

uint8_t globalWPM = 10;          // Range: 5 to 100 WPM, continuous 1-WPM steps
uint16_t dotToneFrequency = 900;
uint16_t dashToneFrequency = 900;
bool externalKeyerEnabled = false;
bool externalKeyerSwap = false;
bool buzzerEnabled = true;

Screen currentScreen = SCREEN_MAIN;
LearnMode learnMode = LEARN_RANDOM;

// Configuration Items
struct ConfigItem {
    const char* label;
    int value;
    int minimum;
    int maximum;
    bool isAction;
};

constexpr uint8_t CFG_WPM = 0;
constexpr uint8_t CFG_DOT_TONE = 1;
constexpr uint8_t CFG_DASH_TONE = 2;
constexpr uint8_t CFG_BUZZER = 3;
constexpr uint8_t CFG_EXT_KEYER = 4;
constexpr uint8_t CFG_EXT_SWAP = 5;
constexpr uint8_t CFG_RESET = 6;

ConfigItem configItems[] = {
    {"WPM", 10, 5, 100, false},
    {"Dot tone", 900, 300, 1200, false},
    {"Dash tone", 900, 300, 1200, false},
    {"Buzzer", 1, 0, 1, false},
    {"Ext keyer", 0, 0, 1, false},
    {"Ext swap", 0, 0, 1, false},
    {"Reset settings", 0, 0, 0, true}
};

constexpr uint8_t CONFIG_COUNT = sizeof(configItems) / sizeof(configItems[0]);

uint8_t configIndex = 0;
bool configEditing = false; // false = navigation, true = adjustment

// ================================================================
// MAIN MENU
// ================================================================

const char* MAIN_ITEMS[] = {
    "Configuration",
    "Free Input",
    "Random Alphabet",
    "Sequential Alphabet",
    "Number Practice",
    "Power Off"
};

constexpr uint8_t MAIN_ITEM_COUNT = 6;
uint8_t mainIndex = 0;

// ================================================================
// MORSE CODE TABLES
// ================================================================

struct MorseEntry {
    char character;
    const char* code;
};

const MorseEntry MORSE_TABLE[] = {
    {'A', ".-"},   {'B', "-..."}, {'C', "-.-."},
    {'D', "-.."},  {'E', "."},    {'F', "..-."},
    {'G', "--."},  {'H', "...."}, {'I', ".."},
    {'J', ".---"}, {'K', "-.-"},  {'L', ".-.."},
    {'M', "--"},   {'N', "-."},   {'O', "---"},
    {'P', ".--."}, {'Q', "--.-"}, {'R', ".-."},
    {'S', "..."},  {'T', "-"},    {'U', "..-"},
    {'V', "...-"}, {'W', ".--"},  {'X', "-..-"},
    {'Y', "-.--"}, {'Z', "--.."}
};

const MorseEntry NUMBER_TABLE[] = {
    {'0', "-----"}, {'1', ".----"},
    {'2', "..---"}, {'3', "...--"},
    {'4', "....-"}, {'5', "....."},
    {'6', "-...."}, {'7', "--..."},
    {'8', "---.."}, {'9', "----."}
};

constexpr uint8_t LETTER_COUNT = sizeof(MORSE_TABLE) / sizeof(MORSE_TABLE[0]);
constexpr uint8_t NUMBER_COUNT = sizeof(NUMBER_TABLE) / sizeof(NUMBER_TABLE[0]);

// ================================================================
// FREE INPUT STATE
// ================================================================

struct FreeInputState {
    String morseBuffer;
    String fullText;

    uint8_t maxChars = 20;

    bool paused = false;
    bool wpmEditing = false;

    uint8_t pauseIndex = 0;

    uint32_t lastSymbolAt = 0;
    uint32_t charDeadline = 0;
    uint32_t wordDeadline = 0;
};

FreeInputState freeInput;

const char* FREE_PAUSE_ITEMS[] = {
    "Resume",
    "WPM",
    "Mute",
    "Clear text",
    "Exit Free Input"
};

constexpr uint8_t FREE_PAUSE_COUNT = 5;

// ================================================================
// LEARNING STATE
// ================================================================

struct Attempt {
    char target;
    bool correct;
};

struct LearningState {
    char target = '\0';
    String input;

    uint8_t sequentialIndex = 0;
    uint8_t misses = 0;
    uint16_t assistedAttempts = 0;

    bool revealed = false;
    bool paused = false;
    bool wpmEditing = false;

    uint8_t pauseIndex = 0;

    Attempt attempts[256];
    uint16_t attemptCount = 0;

    uint32_t gapDeadline = 0;
    bool assistedMistakeLocked = false; // Prevents holding a wrong key from inflating assisted attempts
};

LearningState learning;

const char* LEARN_PAUSE_ITEMS[] = {
    "Resume",
    "WPM",
    "Mute",
    "Quit"
};

constexpr uint8_t LEARN_PAUSE_COUNT = 4;

// ================================================================
// MORSE INPUT ENGINE STATE
// ================================================================

MorseInputState morseInput;

// ================================================================
// RENDER REQUEST FLAG
// ================================================================

bool renderRequested = true;

void requestRender() {
    renderRequested = true;
}

// ================================================================
// SETTINGS PERSISTENCE (NVS)
// ================================================================

void loadSettings() {
    prefs.begin("morse_opla", true);
    globalWPM = constrain(prefs.getUChar("wpm", 10), (uint8_t)5, (uint8_t)100);
    // Legacy "tone" is intentionally ignored.
    dotToneFrequency = constrain(prefs.getUShort("dotTone", 900), (uint16_t)300, (uint16_t)1200);
    dashToneFrequency = constrain(prefs.getUShort("dashTone", 900), (uint16_t)300, (uint16_t)1200);
    buzzerEnabled = prefs.getBool("buzzer", true);
    externalKeyerEnabled = prefs.getBool("extKeyer", false);
    externalKeyerSwap = prefs.getBool("extSwap", false);
    prefs.end();

    configItems[CFG_WPM].value = globalWPM;
    configItems[CFG_DOT_TONE].value = dotToneFrequency;
    configItems[CFG_DASH_TONE].value = dashToneFrequency;
    configItems[CFG_BUZZER].value = buzzerEnabled ? 1 : 0;
    configItems[CFG_EXT_KEYER].value = externalKeyerEnabled ? 1 : 0;
    configItems[CFG_EXT_SWAP].value = externalKeyerSwap ? 1 : 0;
}

void saveSettings() {
    prefs.begin("morse_opla", false);
    prefs.putUChar("wpm", globalWPM);
    prefs.putUShort("dotTone", dotToneFrequency);
    prefs.putUShort("dashTone", dashToneFrequency);
    prefs.putBool("buzzer", buzzerEnabled);
    prefs.putBool("extKeyer", externalKeyerEnabled);
    prefs.putBool("extSwap", externalKeyerSwap);
    prefs.end();
}

void resetSettingsToDefaults() {
    globalWPM = 10;
    dotToneFrequency = 900;
    dashToneFrequency = 900;
    buzzerEnabled = true;
    externalKeyerEnabled = false;
    externalKeyerSwap = false;

    configItems[CFG_WPM].value = 10;
    configItems[CFG_DOT_TONE].value = 900;
    configItems[CFG_DASH_TONE].value = 900;
    configItems[CFG_BUZZER].value = 1;
    configItems[CFG_EXT_KEYER].value = 0;
    configItems[CFG_EXT_SWAP].value = 0;

    prefs.begin("morse_opla", false);
    prefs.clear();
    prefs.end();
}

// ================================================================
// BUTTON HANDLING AND EVENT QUEUE
// ================================================================

struct ButtonState {
    uint8_t pin;
    bool stableState;
    bool lastReading;
    uint32_t lastChange;
};

ButtonState buttons[BTN_COUNT] = {
    {PIN_L1, HIGH, HIGH, 0}, {PIN_R1, HIGH, HIGH, 0},
    {PIN_L2, HIGH, HIGH, 0}, {PIN_R2, HIGH, HIGH, 0},
    {PIN_EXT_LEFT, HIGH, HIGH, 0}, {PIN_EXT_RIGHT, HIGH, HIGH, 0}
};

constexpr uint8_t BUTTON_QUEUE_SIZE = 32;

ButtonEvent buttonQueue[BUTTON_QUEUE_SIZE];
uint8_t buttonQueueHead = 0;
uint8_t buttonQueueTail = 0;
uint8_t buttonQueueCount = 0;

void queueButtonEvent(Button id, bool pressed, uint32_t timestamp) {
    if (buttonQueueCount >= BUTTON_QUEUE_SIZE) {
        // Discard oldest event on overflow
        buttonQueueHead = (buttonQueueHead + 1) % BUTTON_QUEUE_SIZE;
        buttonQueueCount--;
    }

    buttonQueue[buttonQueueTail] = {id, pressed, timestamp};
    buttonQueueTail = (buttonQueueTail + 1) % BUTTON_QUEUE_SIZE;
    buttonQueueCount++;
}

bool popButtonEvent(ButtonEvent& event) {
    if (buttonQueueCount == 0) {
        return false;
    }

    event = buttonQueue[buttonQueueHead];
    buttonQueueHead = (buttonQueueHead + 1) % BUTTON_QUEUE_SIZE;
    buttonQueueCount--;
    return true;
}

void clearButtonQueue() {
    buttonQueueHead = 0;
    buttonQueueTail = 0;
    buttonQueueCount = 0;
}

bool buttonHeld(Button id) {
    return buttons[id].stableState == BUTTON_ACTIVE;
}

void initializeButtons() {
    for (uint8_t i = 0; i < BTN_COUNT; i++) {
        bool ext = (i == BTN_EXT_LEFT || i == BTN_EXT_RIGHT);
        if (ext && !externalKeyerEnabled) {
            pinMode(buttons[i].pin, INPUT);
            buttons[i].stableState = HIGH;
            buttons[i].lastReading = HIGH;
        } else {
            pinMode(buttons[i].pin, INPUT_PULLUP);
            buttons[i].stableState = digitalRead(buttons[i].pin);
            buttons[i].lastReading = buttons[i].stableState;
        }
        buttons[i].lastChange = millis();
    }
}

void configureExternalPins() {
    for (uint8_t i = BTN_EXT_LEFT; i <= BTN_EXT_RIGHT; i++) {
        if (externalKeyerEnabled) {
            pinMode(buttons[i].pin, INPUT_PULLUP);
            buttons[i].stableState = digitalRead(buttons[i].pin);
            buttons[i].lastReading = buttons[i].stableState;
        } else {
            pinMode(buttons[i].pin, INPUT);
            buttons[i].stableState = HIGH;
            buttons[i].lastReading = HIGH;
        }
        buttons[i].lastChange = millis();
    }
}

void updateButtons() {
    uint32_t now = millis();
    for (uint8_t i = 0; i < BTN_COUNT; i++) {
        bool ext = (i == BTN_EXT_LEFT || i == BTN_EXT_RIGHT);
        if (ext && !externalKeyerEnabled) continue;
        ButtonState& b = buttons[i];
        bool reading = digitalRead(b.pin);
        if (reading != b.lastReading) {
            b.lastChange = now;
            b.lastReading = reading;
        }
        uint32_t debounce = ext ? DEBOUNCE_EXT_MS : DEBOUNCE_BUTTON_MS;
        if (now - b.lastChange >= debounce && reading != b.stableState) {
            b.stableState = reading;
            queueButtonEvent((Button)i, reading == BUTTON_ACTIVE, now);
        }
    }
}

// ================================================================
// VALUE ADJUSTMENT (L2/R2 with hold-to-repeat)
// ================================================================

AdjustHoldState adjustHold;

// A press that was consumed by an adjust mode must not also act as a
// navigation press when it is released (e.g. after leaving the mode).
bool releaseSuppressed[BTN_COUNT] = {false, false, false, false};

void applyConfigValue(int newValue) {
    ConfigItem& item = configItems[configIndex];
    if (item.isAction || item.value == newValue) return;
    item.value = newValue;
    switch (configIndex) {
        case CFG_WPM: globalWPM = (uint8_t)newValue; break;
        case CFG_DOT_TONE: dotToneFrequency = (uint16_t)newValue; break;
        case CFG_DASH_TONE: dashToneFrequency = (uint16_t)newValue; break;
        case CFG_BUZZER: buzzerEnabled = (newValue == 1); break;
        case CFG_EXT_KEYER:
            externalKeyerEnabled = (newValue == 1);
            configureExternalPins();
            break;
        case CFG_EXT_SWAP: externalKeyerSwap = (newValue == 1); break;
    }
    requestRender();
}

void applyPauseWPM(int newWPM) {
    uint8_t clamped = (uint8_t)constrain(newWPM, 5, 100);
    if (globalWPM != clamped) {
        globalWPM = clamped;
        configItems[CFG_WPM].value = globalWPM;
        requestRender();
    }
}

void adjustConfigValue(int direction) {
    if (!configEditing) {
        return;
    }

    ConfigItem& item = configItems[configIndex];
    if (item.isAction) {
        return;
    }

    int step = (configIndex == CFG_DOT_TONE || configIndex == CFG_DASH_TONE) ? 10 : 1;

    int newValue = constrain(item.value + direction * step, item.minimum, item.maximum);
    applyConfigValue(newValue);
}

bool adjustModeActive() {
    if (currentScreen == SCREEN_CONFIG) {
        return configEditing;
    }
    if (currentScreen == SCREEN_FREE_INPUT) {
        return freeInput.paused && freeInput.wpmEditing;
    }
    if (currentScreen == SCREEN_LEARN) {
        return learning.paused && learning.wpmEditing;
    }
    return false;
}

void stepAdjustment(int direction) {
    if (currentScreen == SCREEN_CONFIG) {
        adjustConfigValue(direction);
    } else {
        applyPauseWPM((int)globalWPM + direction);
    }
}

void cancelAdjustHold() {
    adjustHold.activeButton = -1;
    adjustHold.direction = 0;
    adjustHold.pressedAt = 0;
    adjustHold.nextRepeatAt = 0;
}

void startAdjustHold(Button id, uint32_t eventTime) {
    adjustHold.activeButton = (int8_t)id;
    adjustHold.direction = (id == BTN_R2) ? 1 : -1;
    adjustHold.pressedAt = eventTime;
    adjustHold.nextRepeatAt = eventTime + HOLD_START_MS;

    stepAdjustment(adjustHold.direction); // act immediately on press
}

void finishAdjustHold(Button id) {
    if (adjustHold.activeButton == (int8_t)id) {
        cancelAdjustHold();
    }
}

void updateAdjustHold() {
    if (adjustHold.activeButton < 0 || buttonQueueCount > 0) {
        return;
    }

    Button id = (Button)adjustHold.activeButton;

    if (!adjustModeActive() || !buttonHeld(id)) {
        cancelAdjustHold();
        return;
    }

    uint32_t now = millis();

    if ((int32_t)(now - adjustHold.nextRepeatAt) < 0) {
        return;
    }

    stepAdjustment(adjustHold.direction);

    // Repeat interval ramps from HOLD_REPEAT_SLOW_MS down to HOLD_REPEAT_FAST_MS
    uint32_t held = now - adjustHold.pressedAt;
    uint32_t ramp = 0;
    if (held > HOLD_START_MS) {
        ramp = held - HOLD_START_MS;
        if (ramp > HOLD_RAMP_MS) {
            ramp = HOLD_RAMP_MS;
        }
    }

    uint32_t interval = HOLD_REPEAT_SLOW_MS -
        ((HOLD_REPEAT_SLOW_MS - HOLD_REPEAT_FAST_MS) * ramp) / HOLD_RAMP_MS;

    adjustHold.nextRepeatAt = now + interval;
}

// ================================================================
// MORSE TIMING & DECODING HELPERS
// ================================================================

uint32_t dotDuration() {
    return 1200UL / (uint32_t)max((uint8_t)1, globalWPM);
}

uint32_t markDuration(char symbol) {
    uint32_t unit = dotDuration();
    return (symbol == '-') ? (unit * 3UL) : unit;
}

const char* decodeMorse(const String& code, bool numbersOnly = false) {
    if (numbersOnly) {
        for (uint8_t i = 0; i < NUMBER_COUNT; i++) {
            if (code == NUMBER_TABLE[i].code) {
                static char resNum[2];
                resNum[0] = NUMBER_TABLE[i].character;
                resNum[1] = '\0';
                return resNum;
            }
        }
        return "";
    }

    for (uint8_t i = 0; i < LETTER_COUNT; i++) {
        if (code == MORSE_TABLE[i].code) {
            static char resLet[2];
            resLet[0] = MORSE_TABLE[i].character;
            resLet[1] = '\0';
            return resLet;
        }
    }

    for (uint8_t i = 0; i < NUMBER_COUNT; i++) {
        if (code == NUMBER_TABLE[i].code) {
            static char resNum2[2];
            resNum2[0] = NUMBER_TABLE[i].character;
            resNum2[1] = '\0';
            return resNum2;
        }
    }

    return "";
}

const char* encodeMorse(char character, bool numbersOnly = false) {
    const MorseEntry* table = numbersOnly ? NUMBER_TABLE : MORSE_TABLE;
    size_t count = numbersOnly ? NUMBER_COUNT : LETTER_COUNT;

    for (size_t i = 0; i < count; i++) {
        if (table[i].character == character) {
            return table[i].code;
        }
    }

    return "";
}

// ================================================================
// BUZZER CONTROL
// ================================================================

void stopBuzzer() {
    noTone(PIN_BUZZER);
}

void playTone(uint32_t duration) {
    if (buzzerEnabled) tone(PIN_BUZZER, dotToneFrequency, duration);
}

void playMorseTone(char symbol) {
    if (!buzzerEnabled) return;
    uint32_t unit = dotDuration();
    uint32_t buzzerDuration = (symbol == '-')
        ? (uint32_t)(unit * 2.5f)
        : (uint32_t)(unit * 0.5f);
    uint16_t frequency = (symbol == '.') ? dotToneFrequency : dashToneFrequency;
    tone(PIN_BUZZER, frequency, buzzerDuration);
}

// ================================================================
// FREE INPUT TEXT MANAGEMENT
// ================================================================

void appendFreeText(char c) {
    freeInput.fullText += c;
    while (freeInput.fullText.length() > freeInput.maxChars) {
        freeInput.fullText.remove(0, 1);
    }
}

// Returns the last maxWords words of text. Spaces at the end (a registered
// word gap) and at the start are ignored, so they never count as a word.
String lastWords(const String& text, uint8_t maxWords) {
    int end = text.length();
    while (end > 0 && text[end - 1] == ' ') {
        end--;
    }

    int start = end;
    int i = end;
    uint8_t words = 0;

    while (i > 0) {
        while (i > 0 && text[i - 1] == ' ') {
            i--;
        }
        if (i == 0) {
            break;
        }

        while (i > 0 && text[i - 1] != ' ') {
            i--;
        }

        start = i;
        words++;
        if (words == maxWords) {
            break;
        }
    }

    return text.substring(start, end);
}

// Largest text size (up to maxSize) at which the text still fits the screen width.
uint8_t fitTextSize(const String& value, uint8_t maxSize) {
    for (uint8_t size = maxSize; size > 1; size--) {
        if ((uint16_t)value.length() * 6 * size <= OLED_WIDTH) {
            return size;
        }
    }
    return 1;
}

void finalizeFreeInputCharacter() {
    if (freeInput.morseBuffer.length() == 0) {
        return;
    }

    const char* decoded = decodeMorse(freeInput.morseBuffer);
    if (decoded[0] != '\0') {
        appendFreeText(decoded[0]);
    }

    freeInput.morseBuffer = "";
    freeInput.charDeadline = 0;
    requestRender();
}

void finalizeFreeInputWord() {
    if (freeInput.fullText.length() == 0) {
        return;
    }

    if (!freeInput.fullText.endsWith(" ")) {
        appendFreeText(' ');
    }

    freeInput.wordDeadline = 0;
    requestRender();
}

void processFreeInputTimersAt(uint32_t eventTime) {
    if (currentScreen != SCREEN_FREE_INPUT || freeInput.paused) {
        return;
    }

    if (freeInput.charDeadline && (int32_t)(eventTime - freeInput.charDeadline) >= 0) {
        finalizeFreeInputCharacter();
    }

    if (freeInput.wordDeadline && (int32_t)(eventTime - freeInput.wordDeadline) >= 0) {
        finalizeFreeInputWord();
    }
}

void updateFreeInputTimers() {
    if (currentScreen != SCREEN_FREE_INPUT || freeInput.paused) {
        return;
    }

    processFreeInputTimersAt(millis());
}

void clearFreeInput() {

    freeInput.fullText = "";
    freeInput.morseBuffer = "";
    freeInput.lastSymbolAt = 0;
    freeInput.charDeadline = 0;
    freeInput.wordDeadline = 0;
    freeInput.paused = false;
    freeInput.wpmEditing = false;
    freeInput.pauseIndex = 0;

    requestRender();
}

// ================================================================
// LEARNING ENGINE
// ================================================================

char randomAlphabetCharacter() {
    return 'A' + random(0, 26);
}

char randomNumberCharacter() {
    return '0' + random(0, 10);
}

void learnNewTarget() {
    learning.input = "";
    learning.misses = 0;
    learning.revealed = false;
    learning.assistedAttempts = 0;
    learning.gapDeadline = 0;
    learning.assistedMistakeLocked = false;

    if (learnMode == LEARN_RANDOM) {
        learning.target = randomAlphabetCharacter();
    } else if (learnMode == LEARN_SEQUENTIAL) {
        learning.target = 'A' + learning.sequentialIndex;
        learning.sequentialIndex = (learning.sequentialIndex + 1) % 26;
    } else {
        learning.target = randomNumberCharacter();
    }
}

void beginLearning(LearnMode mode) {

    learnMode = mode;
    learning.sequentialIndex = 0;
    learning.attemptCount = 0;
    learning.paused = false;
    learning.pauseIndex = 0;
    learning.wpmEditing = false;
    learning.assistedMistakeLocked = false;

    learnNewTarget();
}

void addLearningAttempt(char target, bool correct) {
    if (learning.attemptCount < 256) {
        learning.attempts[learning.attemptCount++] = {target, correct};
    }
}

void finalizeLearningInput() {
    if (learning.input.length() == 0) {
        return;
    }

    const char* decoded = decodeMorse(
        learning.input,
        learnMode == LEARN_NUMBERS
    );

    bool correct = (decoded[0] != '\0' && decoded[0] == learning.target);

    if (!learning.revealed) {
        addLearningAttempt(learning.target, correct);
    }

    if (correct) {
        learnNewTarget();
    } else {
        learning.input = "";
        if (!learning.revealed) {
            learning.misses++;
            if (learning.misses >= 3) {
                learning.revealed = true;
            }
        }
    }

    learning.gapDeadline = 0;
    requestRender();
}

void updateLearningTimers() {
    if (currentScreen != SCREEN_LEARN ||
        learning.paused ||
        !learning.gapDeadline) {
        return;
    }

    if ((int32_t)(millis() - learning.gapDeadline) >= 0) {
        finalizeLearningInput();
    }
}

// ================================================================
// ATOMIC MORSE KEYER ENGINE
// ================================================================

bool isPaddleButton(Button id) {
    return id == BTN_L2 || id == BTN_R2 || id == BTN_EXT_LEFT || id == BTN_EXT_RIGHT;
}

char paddleSymbol(Button id) {
    if (id == BTN_L2) return '.';
    if (id == BTN_R2) return '-';
    bool leftIsDot = !externalKeyerSwap;
    if (id == BTN_EXT_LEFT) return leftIsDot ? '.' : '-';
    return leftIsDot ? '-' : '.';
}

void appendMorseSymbol(char symbol, uint32_t eventTime) {
    if (currentScreen == SCREEN_FREE_INPUT) {
        if (freeInput.paused) return;
        processFreeInputTimersAt(eventTime);
        freeInput.morseBuffer += symbol;
        freeInput.charDeadline = 0;
        freeInput.wordDeadline = 0;
        freeInput.lastSymbolAt = eventTime;
        requestRender();
        return;
    }

    if (currentScreen == SCREEN_LEARN) {
        if (learning.paused) return;
        if (learning.gapDeadline && (int32_t)(eventTime - learning.gapDeadline) >= 0) {
            finalizeLearningInput();
        }
        if (learning.revealed) {
            if (learning.assistedMistakeLocked) return;
            const char* hint = encodeMorse(learning.target, learnMode == LEARN_NUMBERS);
            uint8_t position = learning.input.length();
            uint8_t hintLength = strlen(hint);
            if (position >= hintLength || symbol != hint[position]) {
                learning.assistedAttempts++;
                learning.assistedMistakeLocked = true;
                learning.input = "";
                learning.gapDeadline = 0;
                playTone(max(1UL, dotDuration() / 2UL));
                requestRender();
                return;
            }
        }
        learning.input += symbol;
        learning.gapDeadline = 0;
        requestRender();
    }
}

void startKeyerElement(Button id, uint32_t startAt) {
    if (!morseKeyingScreen() || !buttonHeld(id)) return;
    char symbol = paddleSymbol(id);
    uint32_t unit = dotDuration();
    uint32_t mark = (symbol == '-') ? unit * 3UL : unit;
    morseInput.activeButton = (int8_t)id;
    morseInput.ownerScreen = currentScreen;
    morseInput.symbol = symbol;
    morseInput.markEndsAt = startAt + mark;
    morseInput.waveEndsAt = morseInput.markEndsAt + unit;
    morseInput.markEndProcessed = false;
    appendMorseSymbol(symbol, startAt);
    if (currentScreen == SCREEN_LEARN && learning.assistedMistakeLocked &&
        morseInput.assistedLockButton < 0) {
        morseInput.assistedLockButton = (int8_t)id;
    }
    playMorseTone(symbol);
    requestRender();
}

void startMorseInput(Button id, uint32_t eventTime) {
    if (!isPaddleButton(id) || !morseKeyingScreen()) return;
    morseInput.pressOrder[id] = ++morseInput.orderCounter;
    if (morseInput.activeButton < 0) startKeyerElement(id, eventTime);
    // Presses during a wave are not queued. Held state/order is sampled at wave end.
}

void finishMorseInput(Button id, uint32_t eventTime) {
    (void)eventTime;
    if (morseInput.assistedLockButton == (int8_t)id) {
        morseInput.assistedLockButton = -1;
        if (currentScreen == SCREEN_LEARN) learning.assistedMistakeLocked = false;
    }
    // Physical release cannot shorten the current mark or its 1T gap.
}

void cancelMorseInput() {
    morseInput.activeButton = -1;
    morseInput.symbol = '\0';
    morseInput.markEndsAt = 0;
    morseInput.waveEndsAt = 0;
    morseInput.markEndProcessed = false;
    morseInput.assistedLockButton = -1;
    if (currentScreen == SCREEN_LEARN) learning.assistedMistakeLocked = false;
    stopBuzzer();
}

void updateKeyerWave() {
    if (morseInput.activeButton < 0) return;
    uint32_t now = millis();

    if (!morseInput.markEndProcessed &&
        (int32_t)(now - morseInput.markEndsAt) >= 0) {
        morseInput.markEndProcessed = true;
        uint32_t unit = dotDuration();
        uint32_t markEnd = morseInput.markEndsAt;
        if (currentScreen == SCREEN_FREE_INPUT) {
            freeInput.lastSymbolAt = markEnd;
            freeInput.charDeadline = markEnd + unit * 3UL;
            freeInput.wordDeadline = markEnd + unit * 7UL;
        } else if (currentScreen == SCREEN_LEARN) {
            learning.gapDeadline = markEnd + unit * 3UL;
        }
    }

    if ((int32_t)(now - morseInput.waveEndsAt) < 0) return;

    morseInput.activeButton = -1;
    morseInput.symbol = '\0';
    morseInput.markEndsAt = 0;
    morseInput.waveEndsAt = 0;
    morseInput.markEndProcessed = false;
    stopBuzzer();

    if (!morseKeyingScreen() || currentScreen != morseInput.ownerScreen) {
        requestRender();
        return;
    }

    int8_t selected = -1;
    uint32_t newestOrder = 0;
    for (uint8_t i = BTN_L2; i < BTN_COUNT; i++) {
        Button id = (Button)i;
        if (!buttonHeld(id)) continue;
        if (morseInput.pressOrder[i] >= newestOrder) {
            newestOrder = morseInput.pressOrder[i];
            selected = (int8_t)i;
        }
    }
    if (selected >= 0) startKeyerElement((Button)selected, now);
    else requestRender();
}

// ================================================================
// POWER MANAGEMENT & DEEP SLEEP
// ================================================================

bool wakeVerification = false;
uint32_t wakeHoldStarted = 0;
uint32_t wakeSplashStarted = 0;

void enterDeepSleep() {
    cancelMorseInput();

    display.clearDisplay();
    display.display();
    display.ssd1306_command(SSD1306_DISPLAYOFF);

    esp_deep_sleep_enable_gpio_wakeup(
        (1ULL << PIN_R1),
        ESP_GPIO_WAKEUP_GPIO_LOW
    );

    esp_deep_sleep_start();
}

void startPowerOff() {
    currentScreen = SCREEN_POWERED_OFF;
    enterDeepSleep();
}

void updateWakeVerification() {
    if (!wakeVerification) {
        return;
    }

    if (digitalRead(PIN_R1) != BUTTON_ACTIVE) {
        wakeVerification = false;
        enterDeepSleep();
        return;
    }

    if (millis() - wakeHoldStarted >= WAKE_HOLD_MS) {
        wakeVerification = false;
        currentScreen = SCREEN_WAKE_SPLASH;
        wakeSplashStarted = millis();
        requestRender();
    }
}

void updateWakeSplash() {
    if (currentScreen != SCREEN_WAKE_SPLASH) {
        return;
    }

    if (millis() - wakeSplashStarted >= WAKE_SPLASH_MS) {
        currentScreen = SCREEN_MAIN;
        mainIndex = 0;
        requestRender();
    }
}

// ================================================================
// GRAPHICS & DISPLAY HELPERS
// ================================================================

void drawModeIcon(uint8_t menuIndex, int16_t x, int16_t y) {
    const uint8_t* bitmap = nullptr;

    switch (menuIndex) {
        case 0: bitmap = logo_configuration; break;
        case 1: bitmap = logo_free_input; break;
        case 2: bitmap = logo_random; break;
        case 3: bitmap = logo_sequential; break;
        case 4: bitmap = logo_numbers; break;
        case 5: bitmap = logo_power; break;
        default: return;
    }

    display.drawBitmap(
        x, y,
        bitmap,
        MODE_LOGO_WIDTH,
        MODE_LOGO_HEIGHT,
        SSD1306_WHITE
    );
}

void drawActionIcon(const uint8_t* bitmap, int16_t x, int16_t y) {
    display.drawBitmap(
        x, y,
        bitmap,
        ACTION_LOGO_WIDTH,
        ACTION_LOGO_HEIGHT,
        SSD1306_WHITE
    );
}

void drawNavIcon(const uint8_t* bitmap, int16_t x, int16_t y) {
    display.drawBitmap(
        x, y,
        bitmap,
        NAV_ICON_WIDTH,
        NAV_ICON_HEIGHT,
        SSD1306_WHITE
    );
}

void drawCenteredText(const String& value, int16_t y, uint8_t size = 1) {
    display.setTextSize(size);
    display.setTextColor(SSD1306_WHITE);
    display.setTextWrap(false);

    int16_t x1, y1;
    uint16_t w, h;
    display.getTextBounds(value, 0, y, &x1, &y1, &w, &h);

    display.setCursor((OLED_WIDTH - w) / 2, y);
    display.print(value);
}

void drawInvertedValue(const String& value, int16_t y) {
    display.setTextSize(1);
    display.setTextWrap(false);

    int16_t x1, y1;
    uint16_t w, h;
    display.getTextBounds(value, 0, y, &x1, &y1, &w, &h);

    int16_t x = (OLED_WIDTH - w) / 2;

    display.fillRect(
        x - 3,
        y - 2,
        w + 6,
        h + 4,
        SSD1306_WHITE
    );

    display.setTextColor(SSD1306_BLACK);
    display.setCursor(x, y);
    display.print(value);
    display.setTextColor(SSD1306_WHITE);
}

// True on the screens where L2/R2 are the dot/dash keys
bool morseKeyingScreen() {
    return (currentScreen == SCREEN_FREE_INPUT && !freeInput.paused) ||
           (currentScreen == SCREEN_LEARN && !learning.paused);
}

void drawNav() {
    display.setTextSize(1);
    display.setTextColor(SSD1306_WHITE);
    display.setTextWrap(false);

    display.setCursor(2, 48);
    display.print("L1: BACK   R1: OK");

    if (morseKeyingScreen()) {
        display.setCursor(2, 56);
        display.print("L2: .   R2: -");
        if (externalKeyerEnabled) {
            display.setCursor(82, 56);
            display.print("EXT ON");
        }
    } else {
        drawNavIcon(logo_nav_left, 2, 56);
        drawNavIcon(logo_nav_right, OLED_WIDTH - NAV_ICON_WIDTH - 2, 56);
    }
}

void drawPauseMenu(
    const char* title,
    const char** items,
    uint8_t count,
    uint8_t selected,
    bool editingWPM
) {
    constexpr uint8_t VISIBLE_ITEMS = 4;

    display.clearDisplay();
    drawCenteredText(title, 2);

    uint8_t firstItem = 0;
    if (selected >= VISIBLE_ITEMS) {
        firstItem = selected - VISIBLE_ITEMS + 1;
    }

    for (uint8_t row = 0; row < VISIBLE_ITEMS; row++) {
        uint8_t index = firstItem + row;
        if (index >= count) {
            break;
        }

        display.setCursor(8, 13 + row * 8);
        display.print(index == selected ? "> " : "  ");

        if (index == 1) {
            display.print("WPM ");
            display.print(globalWPM);
            if (editingWPM) {
                display.print("*");
            }
        } else if (index == 2) {
            display.print("Mute: ");
            display.print(buzzerEnabled ? "OFF" : "ON");
        } else {
            display.print(items[index]);
        }
    }

    drawNav();
}

// ================================================================
// SCREEN RENDERING DISPATCH
// ================================================================

void renderMain() {
    display.clearDisplay();
    drawModeIcon(mainIndex, 52, 2);
    drawCenteredText(MAIN_ITEMS[mainIndex], 30);
    drawCenteredText("(" + String(mainIndex + 1) + "/" + String(MAIN_ITEM_COUNT) + ")", 40);
    drawNav();
}

void renderConfig() {
    display.clearDisplay();
    ConfigItem& item = configItems[configIndex];

    drawModeIcon(0, 52, 0);
    drawCenteredText(item.label, 25);

    if (!item.isAction) {
        String value;
        if (configIndex == CFG_BUZZER || configIndex == CFG_EXT_KEYER || configIndex == CFG_EXT_SWAP) {
            bool enabled = (configIndex == CFG_BUZZER) ? buzzerEnabled :
                           (configIndex == CFG_EXT_KEYER) ? externalKeyerEnabled : externalKeyerSwap;
            value = enabled ? "ON" : "OFF";
        } else {
            value = String(item.value);
        }

        if (configEditing) {
            drawInvertedValue(value, 35);
        } else {
            drawCenteredText(value, 35);
        }

        constexpr uint8_t width = 80;
        display.drawRect(24, 44, width, 4, SSD1306_WHITE);

        uint8_t fill = 0;
        if (item.maximum > item.minimum) {
            fill = map(item.value, item.minimum, item.maximum, 0, width);
        }
        display.fillRect(24, 44, fill, 4, SSD1306_WHITE);

        if (configEditing) {
            drawCenteredText("ADJUSTING", 2);
        } else {
            drawCenteredText(String(configIndex + 1) + "/" + String(CONFIG_COUNT), 2);
        }
    } else {
        drawCenteredText("PRESS R1", 35);
    }

    drawNav();
}

void renderFreeInput() {
    display.clearDisplay();

    if (freeInput.paused) {
        drawPauseMenu(
            "FREE INPUT - PAUSED",
            FREE_PAUSE_ITEMS,
            FREE_PAUSE_COUNT,
            freeInput.pauseIndex,
            freeInput.wpmEditing
        );
        return;
    }

    // Show the last three words; the line shrinks as needed to fit the screen
    String shown = lastWords(freeInput.fullText, FREE_INPUT_WORDS_SHOWN);

    uint8_t sz = fitTextSize(shown, 3);
    int16_t yPos = (sz == 1) ? 14 : (sz == 2 ? 10 : 6);
    drawCenteredText(shown, yPos, sz);

    display.setTextSize(1);
    display.setTextColor(SSD1306_WHITE);
    display.setCursor(4, 36);
    display.print("> ");
    display.print(freeInput.morseBuffer);

    drawNav();
}

void renderLearn() {
    display.clearDisplay();

    if (learning.paused) {
        drawPauseMenu(
            learnMode == LEARN_NUMBERS
                ? "NUMBER PRACTICE - PAUSED"
                : "CHARACTER PRACTICE - PAUSED",
            LEARN_PAUSE_ITEMS,
            LEARN_PAUSE_COUNT,
            learning.pauseIndex,
            learning.wpmEditing
        );
        return;
    }

    drawCenteredText(String(learning.target), 2, 2);

    if (learning.revealed) {
        const char* hint = encodeMorse(
            learning.target,
            learnMode == LEARN_NUMBERS
        );

        uint8_t length = strlen(hint);
        constexpr uint8_t charWidth = 8;
        int16_t startX = 64 - (length * charWidth) / 2;

        for (uint8_t i = 0; i < length; i++) {
            int16_t x = startX + i * charWidth;

            if (i < learning.input.length()) {
                display.fillRect(x, 21, charWidth, 15, SSD1306_WHITE);
                display.setTextColor(SSD1306_BLACK);
            } else {
                display.setTextColor(SSD1306_WHITE);
            }

            display.setCursor(x, 23);
            display.print(hint[i]);
        }

        display.setTextColor(SSD1306_WHITE);
        drawCenteredText("Attempt " + String(learning.assistedAttempts), 38);
    } else {
        drawCenteredText("> " + learning.input, 26);
        drawCenteredText("Miss " + String(learning.misses) + "/3", 38);
    }

    drawNav();
}

void renderConfirm(const char* message) {
    display.clearDisplay();

    const uint8_t* icon = logo_confirm;
    if (currentScreen == SCREEN_CONFIRM_RESET) {
        icon = logo_reset;
    } else if (currentScreen == SCREEN_CONFIRM_CLEAR) {
        icon = logo_clear;
    } else if (currentScreen == SCREEN_CONFIRM_POWER_OFF) {
        icon = logo_power;
    }

    drawActionIcon(icon, 54, 1);
    drawCenteredText(message, 27);
    drawNav();
}

void renderLearnResults() {
    display.clearDisplay();

    uint16_t correct = 0;
    for (uint16_t i = 0; i < learning.attemptCount; i++) {
        if (learning.attempts[i].correct) {
            correct++;
        }
    }

    uint8_t rate = learning.attemptCount
        ? (correct * 100) / learning.attemptCount
        : 0;

    drawCenteredText("RESULTS", 4);
    drawCenteredText(String(rate) + "% unassisted", 28);
    drawNav();
}

void renderPowerOff() {
    display.clearDisplay();
}

void renderWakeSplash() {
    display.clearDisplay();
    display.drawBitmap(
        (OLED_WIDTH - SPLASH_LOGO_WIDTH) / 2,
        (OLED_HEIGHT - SPLASH_LOGO_HEIGHT) / 2,
        logo_splash,
        SPLASH_LOGO_WIDTH,
        SPLASH_LOGO_HEIGHT,
        SSD1306_WHITE
    );
}

void renderScreen() {
    static uint32_t lastFrameAt = 0;
    static bool firstFrame = true;

    if (!renderRequested) {
        return;
    }

    uint32_t now = millis();
    if (!firstFrame && now - lastFrameAt < RENDER_INTERVAL_MS) {
        return;
    }

    firstFrame = false;
    lastFrameAt = now;

    switch (currentScreen) {
        case SCREEN_MAIN:
            renderMain();
            break;
        case SCREEN_CONFIG:
            renderConfig();
            break;
        case SCREEN_FREE_INPUT:
            renderFreeInput();
            break;
        case SCREEN_LEARN:
            renderLearn();
            break;
        case SCREEN_CONFIRM_RESET:
            renderConfirm("Reset all settings?");
            break;
        case SCREEN_CONFIRM_CLEAR:
            renderConfirm("Clear text?");
            break;
        case SCREEN_CONFIRM_POWER_OFF:
            renderConfirm("Power off?");
            break;
        case SCREEN_LEARN_RESULTS:
            renderLearnResults();
            break;
        case SCREEN_POWERED_OFF:
            renderPowerOff();
            break;
        case SCREEN_WAKE_SPLASH:
            renderWakeSplash();
            break;
    }

    display.display();
    renderRequested = false;
}

// ================================================================
// CONFIGURATION MODE ENTRY / EXIT
// ================================================================

void enterConfigAdjustment() {
    if (configItems[configIndex].isAction) {
        currentScreen = SCREEN_CONFIRM_RESET;
        return;
    }

    configEditing = true;
    requestRender();
}

void saveConfigAdjustment() {
    configEditing = false;
    saveSettings(); // Persist changes to NVS
    requestRender();
}

// ================================================================
// MENU & BUTTON ACTIONS
// ================================================================

void enterLearningFromMenu() {
    if (mainIndex == 2) {
        beginLearning(LEARN_RANDOM);
    } else if (mainIndex == 3) {
        beginLearning(LEARN_SEQUENTIAL);
    } else if (mainIndex == 4) {
        beginLearning(LEARN_NUMBERS);
    }

    currentScreen = SCREEN_LEARN;
}

void handleMainButton(Button id) {
    if (id == BTN_L2) {
        mainIndex = (mainIndex + MAIN_ITEM_COUNT - 1) % MAIN_ITEM_COUNT;
    }

    if (id == BTN_R2) {
        mainIndex = (mainIndex + 1) % MAIN_ITEM_COUNT;
    }

    if (id == BTN_R1) {
        switch (mainIndex) {
            case 0:
                configEditing = false;
                currentScreen = SCREEN_CONFIG;
                break;
            case 1:
                freeInput.paused = false;
                freeInput.wpmEditing = false;
                currentScreen = SCREEN_FREE_INPUT;
                break;
            case 2:
            case 3:
            case 4:
                enterLearningFromMenu();
                break;
            case 5:
                currentScreen = SCREEN_CONFIRM_POWER_OFF;
                break;
        }
    }
}

void handleConfigButton(Button id) {
    if (configEditing) {
        // L2/R2 adjust on press (see dispatchButtons); only L1 acts here.
        // R1 must NOT save or unexpectedly exit adjustment mode.
        if (id == BTN_L1) {
            saveConfigAdjustment();
        }
        return;
    }

    if (id == BTN_L2) {
        configIndex = (configIndex + CONFIG_COUNT - 1) % CONFIG_COUNT;
    }

    if (id == BTN_R2) {
        configIndex = (configIndex + 1) % CONFIG_COUNT;
    }

    if (id == BTN_L1) {
        currentScreen = SCREEN_MAIN;
    }

    if (id == BTN_R1) {
        enterConfigAdjustment();
    }
}

void handleFreeInputButton(Button id) {
    if (freeInput.paused) {
        if (freeInput.wpmEditing) {
            // L2/R2 adjust on press (see dispatchButtons)
            if (id == BTN_L1 || id == BTN_R1) {
                freeInput.wpmEditing = false;
                saveSettings();
                requestRender();
            }
            return;
        }

        if (id == BTN_L2) {
            freeInput.pauseIndex = (freeInput.pauseIndex + FREE_PAUSE_COUNT - 1) % FREE_PAUSE_COUNT;
        }

        if (id == BTN_R2) {
            freeInput.pauseIndex = (freeInput.pauseIndex + 1) % FREE_PAUSE_COUNT;
        }

        if (id == BTN_R1) {
            switch (freeInput.pauseIndex) {
                case 0: // Resume
                    freeInput.paused = false;
                    break;
                case 1: // WPM
                    freeInput.wpmEditing = true;
                    break;
                case 2: // Mute
                    buzzerEnabled = !buzzerEnabled;
                    configItems[CFG_BUZZER].value = buzzerEnabled ? 1 : 0;
                    saveSettings();
                    break;
                case 3: // Clear text
                    currentScreen = SCREEN_CONFIRM_CLEAR;
                    break;
                case 4: // Exit
                    freeInput.paused = false;
                    currentScreen = SCREEN_MAIN;
                    break;
            }
        }

        if (id == BTN_L1) {
            freeInput.paused = false;
        }
    } else if (id == BTN_L1) {
        freeInput.paused = true;
        freeInput.wpmEditing = false;
    }
}

void handleLearningButton(Button id) {
    if (learning.paused) {
        if (learning.wpmEditing) {
            // L2/R2 adjust on press (see dispatchButtons)
            if (id == BTN_L1 || id == BTN_R1) {
                learning.wpmEditing = false;
                saveSettings();
                requestRender();
            }
            return;
        }

        if (id == BTN_L2) {
            learning.pauseIndex = (learning.pauseIndex + LEARN_PAUSE_COUNT - 1) % LEARN_PAUSE_COUNT;
        }

        if (id == BTN_R2) {
            learning.pauseIndex = (learning.pauseIndex + 1) % LEARN_PAUSE_COUNT;
        }

        if (id == BTN_R1) {
            switch (learning.pauseIndex) {
                case 0: // Resume
                    learning.paused = false;
                    break;
                case 1: // WPM
                    learning.wpmEditing = true;
                    break;
                case 2: // Mute
                    buzzerEnabled = !buzzerEnabled;
                    configItems[CFG_BUZZER].value = buzzerEnabled ? 1 : 0;
                    saveSettings();
                    break;
                case 3: // Quit
                    learning.wpmEditing = false;
                    currentScreen = SCREEN_LEARN_RESULTS;
                    break;
            }
        }

        if (id == BTN_L1) {
            learning.paused = false;
        }
    } else if (id == BTN_L1) {
        learning.paused = true;
        learning.wpmEditing = false;
    }
}

void resetSettingsAndRestart() {
    cancelMorseInput();
    resetSettingsToDefaults();
    delay(250);
    ESP.restart();
}

// ================================================================
// BUTTON RELEASE DISPATCH
// ================================================================

void handleButtonRelease(Button id) {
    switch (currentScreen) {
        case SCREEN_MAIN:
            handleMainButton(id);
            break;
        case SCREEN_CONFIG:
            handleConfigButton(id);
            break;
        case SCREEN_FREE_INPUT:
            handleFreeInputButton(id);
            break;
        case SCREEN_LEARN:
            handleLearningButton(id);
            break;
        case SCREEN_CONFIRM_RESET:
            if (id == BTN_L1) {
                currentScreen = SCREEN_CONFIG;
                configEditing = false;
            }
            if (id == BTN_R1) {
                resetSettingsAndRestart();
            }
            break;
        case SCREEN_CONFIRM_CLEAR:
            if (id == BTN_L1) {
                currentScreen = SCREEN_FREE_INPUT;
                freeInput.paused = true;
            }
            if (id == BTN_R1) {
                clearFreeInput();
                currentScreen = SCREEN_FREE_INPUT;
            }
            break;
        case SCREEN_CONFIRM_POWER_OFF:
            if (id == BTN_L1) {
                currentScreen = SCREEN_MAIN;
            }
            if (id == BTN_R1) {
                startPowerOff();
            }
            break;
        case SCREEN_LEARN_RESULTS:
            if (id == BTN_R1 || id == BTN_L1) {
                currentScreen = SCREEN_MAIN;
                learning.attemptCount = 0;
            }
            break;
        default:
            break;
    }

    requestRender();
}

// ================================================================
// INPUT EVENT DISPATCH
// ================================================================

void dispatchButtons() {
    ButtonEvent event;
    while (popButtonEvent(event)) {
        Button id = event.button;
        if (event.pressed) {
            if (isPaddleButton(id)) {
                if (morseKeyingScreen()) {
                    startMorseInput(id, event.timestamp);
                } else if ((id == BTN_L2 || id == BTN_R2) && adjustModeActive()) {
                    releaseSuppressed[id] = true;
                    startAdjustHold(id, event.timestamp);
                }
            }
        } else {
            if (isPaddleButton(id)) finishMorseInput(id, event.timestamp);
            finishAdjustHold(id);
            if (releaseSuppressed[id]) {
                releaseSuppressed[id] = false;
                continue;
            }
            if (id == BTN_EXT_LEFT || id == BTN_EXT_RIGHT) continue;
            handleButtonRelease(id);
        }
    }
}

// ================================================================
// SETUP
// ================================================================

void setup() {
    Serial.begin(115200);

    Wire.begin(SDA_PIN, SCL_PIN);

    pinMode(PIN_BUZZER, OUTPUT);
    pinMode(PIN_R1, INPUT_PULLUP);

    esp_sleep_wakeup_cause_t wakeCause = esp_sleep_get_wakeup_cause();
    if (wakeCause == ESP_SLEEP_WAKEUP_GPIO) {
        wakeVerification = true;
        wakeHoldStarted = millis();
    }

    loadSettings();
    initializeButtons();

    if (!display.begin(SSD1306_SWITCHCAPVCC, OLED_ADDRESS)) {
        while (true) {
            delay(1000);
        }
    }

    display.clearDisplay();
    display.setTextColor(SSD1306_WHITE);
    display.display();
    display.setRotation(2); // 180 degree rotation

    // Seed RNG from hardware random generator on ESP32
    randomSeed(esp_random());

    if (wakeVerification && digitalRead(PIN_R1) != BUTTON_ACTIVE) {
        enterDeepSleep();
    }

    requestRender();
}

// ================================================================
// MAIN LOOP
// ================================================================

void loop() {
    updateButtons();

    if (wakeVerification) {
        updateWakeVerification();
        return;
    }

    updateWakeSplash();

    dispatchButtons();
    updateKeyerWave();
    updateAdjustHold();

    updateFreeInputTimers();
    updateLearningTimers();

    renderScreen();
}