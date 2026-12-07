#include <Arduino.h>
#include "driver/twai.h"

#define CAN_TX_PIN GPIO_NUM_10
#define CAN_RX_PIN GPIO_NUM_11

// ---------- NEW: N2K settings ----------
// true  = the simulator also joins the N2K network and sends battery data the Simrad can show
// false = JK frames only, so anything on the Simrad must have come through the gateway
const bool SEND_N2K = false;

const uint8_t SIM_SA = 0x16;  // N2K source address (the gateway uses 0x15)
const uint8_t BATTERY_INSTANCE = 0;

unsigned long lastVoltSend = 0;
const unsigned long SEND_INTERVAL_MS_VOLT = 200;

unsigned long lastTempSend = 0;
const unsigned long SEND_INTERVAL_MS_TEMP = 1000;

unsigned long lastSwitch = 0;
const unsigned long SEND_INTERVAL_MS_SWITCH = 30000;

unsigned long lastN2KSend = 0;                    // NEW
const unsigned long SEND_INTERVAL_MS_N2K = 1000;  // NEW

uint8_t state = 0;  // 0 = idle, 1 = light, 2 = heavy

uint8_t bms_idle[8] = { 0x15, 0x02, 0xA0, 0x0F, 0x59, 0x00, 0x00, 0x00 };
uint8_t bms_light[8] = { 0x15, 0x02, 0x9C, 0x0F, 0x59, 0x00, 0x00, 0x00 };
uint8_t bms_heavy[8] = { 0x15, 0x02, 0x98, 0x0F, 0x59, 0x00, 0x00, 0x00 };
uint8_t bms_temp[8] = { 0x45, 0x00, 0x45, 0x01, 0x45, 0x00, 0x00, 0x00 };

// ---------- NEW: N2K helper functions ----------

// Builds a 29-bit N2K CAN ID, same formula as the gateway
uint32_t n2kId(uint8_t priority, uint32_t pgn, uint8_t source) {
  return ((uint32_t)priority << 26) | (pgn << 8) | source;
}

// Sends one 8-byte extended (29-bit) frame
void sendN2K(uint32_t id, uint8_t* bytes, const char* label) {
  twai_message_t message = {};
  message.identifier = id;
  message.extd = 1;  // 29-bit N2K ID, unlike the 11-bit JK frames
  message.rtr = 0;
  message.data_length_code = 8;
  for (int i = 0; i < 8; i++) {  // same job as your 8 copy lines
    message.data[i] = bytes[i];
  }
  esp_err_t result = twai_transmit(&message, pdMS_TO_TICKS(100));
  if (result == ESP_OK) {
    Serial.print("Queued ");
    Serial.println(label);
  } else {
    Serial.print(label);
    Serial.print(" failed, error 0x");
    Serial.println(result, HEX);
  }
}

// PGN 60928: tells the network "I'm address 0x16, and this is who I am"
void sendAddressClaim() {
  uint64_t name = 0;
  name |= (uint64_t)2;           // Unique Number (gateway is 1, so the simulator is 2)
  name |= (uint64_t)2046 << 21;  // Manufacturer Code (same as gateway)
  name |= (uint64_t)0 << 32;     // Device Instance
  name |= (uint64_t)170 << 40;   // Device Function 170 = Battery
  name |= (uint64_t)35 << 49;    // Device Class 35 = Electrical Generation
  name |= (uint64_t)0 << 56;     // System Instance
  name |= (uint64_t)4 << 60;     // Industry Group 4 = Marine
  name |= (uint64_t)1 << 63;     // Arbitrary Address Capable

  uint8_t bytes[8];
  for (int i = 0; i < 8; i++) {
    bytes[i] = (name >> (8 * i)) & 0xFF;  // little-endian: lowest byte first
  }
  // PDU1: the low byte of the PGN field is the destination. 0xFF = everyone.
  sendN2K(n2kId(6, 60928 | 0xFF, SIM_SA), bytes, "60928 address claim");
}

// PGN 127508 Battery Status, built from the same JK payload the 0x2F4 block sends
void sendBatteryStatus(uint8_t* jk) {
  uint16_t rawVolt = jk[0] | (jk[1] << 8);            // 0x0215 = 533, 0.1 V per count
  uint16_t rawCurr = jk[2] | (jk[3] << 8);            // 4000 = 0 A, 0.1 A per count
  uint16_t volt = rawVolt * 10;                       // N2K: 0.01 V per count -> 5330
  int16_t current = (int16_t)(rawCurr - 4000);        // N2K: 0.1 A per count, signed -> 0, -4, -8
  uint16_t tempK = (bms_temp[4] - 50) * 100 + 27315;  // 19 C -> 29215 (Kelvin x 100)

  uint8_t bytes[8];
  bytes[0] = BATTERY_INSTANCE;
  bytes[1] = volt & 0xFF;
  bytes[2] = volt >> 8;
  bytes[3] = current & 0xFF;
  bytes[4] = (current >> 8) & 0xFF;
  bytes[5] = tempK & 0xFF;
  bytes[6] = tempK >> 8;
  bytes[7] = 0xFF;  // SID not used
  sendN2K(n2kId(6, 127508, SIM_SA), bytes, "127508 battery");
}
void sendFuelLevel(uint8_t* jk) {
  uint16_t level = jk[4] * 250;

  uint8_t bytes[8];
  bytes[0] = 0x00;
  bytes[1] = level & 0xFF;
  bytes[2] = level >> 8;

}

// PGN 130312 Temperature, same layout your gateway uses (source 0 = sea water)
void sendTemperature() {
  uint16_t tempK = (bms_temp[4] - 50) * 100 + 27315;

  uint8_t bytes[8];
  bytes[0] = 0xFF;  // SID not used
  bytes[1] = 0;     // temperature instance
  bytes[2] = 0;     // source 0 = sea water temperature
  bytes[3] = tempK & 0xFF;
  bytes[4] = tempK >> 8;
  bytes[5] = 0xFF;  // set temperature: not available
  bytes[6] = 0xFF;
  bytes[7] = 0xFF;  // reserved
  sendN2K(n2kId(5, 130312, SIM_SA), bytes, "130312 temperature");
}

void setup() {
  Serial.begin(115200);
  Serial.setTxTimeoutMs(0);
  delay(1000);

  Serial.println();
  Serial.println("BMS Simulator starting");


  twai_general_config_t g_config = TWAI_GENERAL_CONFIG_DEFAULT(CAN_TX_PIN, CAN_RX_PIN, TWAI_MODE_NORMAL);
  twai_timing_config_t t_config = TWAI_TIMING_CONFIG_250KBITS();
  twai_filter_config_t f_config = TWAI_FILTER_CONFIG_ACCEPT_ALL();

  if (twai_driver_install(&g_config, &t_config, &f_config) != ESP_OK) {
    Serial.println("ERROR: Failed to install TWAI driver");
    while (1) { delay(1000); }
  }

  if (twai_start() != ESP_OK) {
    Serial.println("ERROR: Failed to start TWAI driver");
    while (1) { delay(1000); }
  }

  uint32_t alerts = TWAI_ALERT_TX_SUCCESS | TWAI_ALERT_TX_FAILED | TWAI_ALERT_ERR_PASS | TWAI_ALERT_BUS_OFF | TWAI_ALERT_BUS_RECOVERED;
  twai_reconfigure_alerts(alerts, NULL);

  // ---------- NEW: join the N2K network ----------
  if (SEND_N2K) {
    sendAddressClaim();
    delay(250);  // N2K rule: wait 250 ms after claiming before sending data
  }
}

void loop() {
  // ---------- NEW: answer the plotter's ISO Requests (PGN 59904) ----------
  // The Simrad keeps asking "who's out there?". Without an answer it drops the device.
  if (SEND_N2K) {
    twai_message_t rx = {};
    while (twai_receive(&rx, 0) == ESP_OK) {
      if (!rx.extd || rx.data_length_code < 3) {
        continue;  // JK frames and short frames can't be requests
      }
      uint32_t pf = (rx.identifier >> 16) & 0xFF;
      uint32_t pgn = (rx.identifier >> 8) & 0x3FFFF;
      uint8_t dest = 0xFF;
      if (pf < 240) {  // PDU1: low byte is a destination, not part of the PGN
        dest = pgn & 0xFF;
        pgn = pgn & 0x3FF00;
      }
      if (pgn == 59904 && (dest == SIM_SA || dest == 0xFF)) {
        uint32_t requested = rx.data[0] | (rx.data[1] << 8) | ((uint32_t)rx.data[2] << 16);
        if (requested == 60928) {
          sendAddressClaim();
        }
      }
    }
  }

  if (millis() - lastSwitch >= SEND_INTERVAL_MS_SWITCH) {
    lastSwitch = millis();
    state = state + 1;
    if (state > 2) {
      state = 0;
    }
    Serial.print("State: ");
    Serial.println(state);
  }
  // put your main code here, to run repeatedly:
  if (millis() - lastVoltSend >= SEND_INTERVAL_MS_VOLT) {
    lastVoltSend = millis();
    uint8_t* pickedPayload = bms_idle;
    if (state == 1) {
      pickedPayload = bms_light;
    } else if (state == 2) {
      pickedPayload = bms_heavy;
    }
    twai_message_t message = {};
    message.identifier = 0x2F4;
    message.extd = 0;
    message.rtr = 0;
    message.data_length_code = 8;
    message.data[0] = pickedPayload[0];
    message.data[1] = pickedPayload[1];
    message.data[2] = pickedPayload[2];
    message.data[3] = pickedPayload[3];
    message.data[4] = pickedPayload[4];
    message.data[5] = pickedPayload[5];
    message.data[6] = pickedPayload[6];
    message.data[7] = pickedPayload[7];
    esp_err_t result = twai_transmit(&message, pdMS_TO_TICKS(100));
    if (result == ESP_OK) {
      Serial.println("Queued 0x2F4.");
    } else if (result == ESP_ERR_TIMEOUT) {
      Serial.println("Queue full - earlier frames never left the bus");

    } else {
      Serial.print("Transmit error 0x");
      Serial.println(result, HEX);
    }
  }
  if (millis() - lastTempSend >= SEND_INTERVAL_MS_TEMP) {
    lastTempSend = millis();
    bms_temp[4] = bms_temp[4] + 1;
    if (bms_temp[4] > 90) {
      bms_temp[4] = 70;
    }
    twai_message_t message = {};
    message.identifier = 0x5F4;
    message.extd = 0;
    message.rtr = 0;
    message.data_length_code = 8;
    message.data[0] = bms_temp[0];
    message.data[1] = bms_temp[1];
    message.data[2] = bms_temp[2];
    message.data[3] = bms_temp[3];
    message.data[4] = bms_temp[4];
    message.data[5] = bms_temp[5];
    message.data[6] = bms_temp[6];
    message.data[7] = bms_temp[7];
    esp_err_t result = twai_transmit(&message, pdMS_TO_TICKS(100));
    if (result == ESP_OK) {
      Serial.println("Queued 0x5F4.");
    } else if (result == ESP_ERR_TIMEOUT) {
      Serial.println("Queue full - earlier frames never left the bus");

    } else {
      Serial.print("Transmit error 0x");
      Serial.println(result, HEX);
    }
  }

  // ---------- NEW: N2K frames the Simrad can display, once a second ----------
  if (SEND_N2K && millis() - lastN2KSend >= SEND_INTERVAL_MS_N2K) {
    lastN2KSend = millis();
    uint8_t* pickedPayload = bms_idle;
    if (state == 1) {
      pickedPayload = bms_light;
    } else if (state == 2) {
      pickedPayload = bms_heavy;
    }
    sendBatteryStatus(pickedPayload);
    sendTemperature();
  }
}