#include <Arduino.h>
#include "driver/twai.h"

#define CAN_TX_PIN GPIO_NUM_10
#define CAN_RX_PIN GPIO_NUM_11
#define TEST_CAN_ID 0x123

float tempValue = 20.0;
unsigned long lastSend = 0;
const unsigned long SEND_INTERVAL_MS = 1000;
int priority = 6;
uint32_t pgn = 130312;
uint8_t sourceAddress = 0x15;
uint32_t canId = (priority << 26) | (pgn << 8) | (sourceAddress);
uint32_t claimId = (6 << 26) | (60928 << 8) | (0x15); 
const char *stateName(twai_state_t state) {
  switch (state) {
    case TWAI_STATE_STOPPED:    return "STOPPED";
    case TWAI_STATE_RUNNING:    return "RUNNING";
    case TWAI_STATE_BUS_OFF:    return "BUS_OFF";
    case TWAI_STATE_RECOVERING: return "RECOVERING";
    default:                    return "UNKNOWN";
  }
}

void sendAddressClaim () { 
  uint64_t name = 0;
  name |= ((uint64_t)1 & 0x1FFFFF);
  name |= ((uint64_t)2046 & 0x7FF) << 21;
  name |= ((uint64_t)0 & 0xFF) << 32;
  name |= ((uint64_t)130 & 0xFF) << 40;
  name |= ((uint64_t)75 & 0x7F) << 48;
  name |= ((uint64_t)0 & 0x1) << 55;
  name |= ((uint64_t)0 & 0xF) << 56;
  name |= ((uint64_t)4 & 0x7) << 60;
  name |= ((uint64_t)1 & 0x1) << 63;
twai_message_t claim = {};
claim.identifier = claimId;
claim.extd = 1;
claim.rtr = 0;
claim.data_length_code = 8;

// split the 64-bit name into 8 little-endian bytes
claim.data[0] = name & 0xFF;
claim.data[1] = (name >> 8)  & 0xFF;
claim.data[2] = (name >> 16) & 0xFF;
claim.data[3] = (name >> 24) & 0xFF;
claim.data[4] = (name >> 32) & 0xFF;
claim.data[5] = (name >> 40) & 0xFF;
claim.data[6] = (name >> 48) & 0xFF;
claim.data[7] = (name >> 56) & 0xFF;

twai_transmit(&claim, pdMS_TO_TICKS(100));
Serial.println("Address claim sent");
}
void setup() {
  Serial.begin(115200);
  Serial.setTxTimeoutMs(0);
  delay(1000);
  Serial.println();
  Serial.println("TRANSMITTER starting");
  Serial.println(claimId, HEX);

  twai_general_config_t g_config =
      TWAI_GENERAL_CONFIG_DEFAULT(CAN_TX_PIN, CAN_RX_PIN, TWAI_MODE_NORMAL);
  twai_timing_config_t t_config = TWAI_TIMING_CONFIG_250KBITS();
  twai_filter_config_t f_config = TWAI_FILTER_CONFIG_ACCEPT_ALL();

  if (twai_driver_install(&g_config, &t_config, &f_config) != ESP_OK) {
    Serial.println("ERROR: Failed to install TWAI driver");
    while (1) delay(1000);
  }

  if (twai_start() != ESP_OK) {
    Serial.println("ERROR: Failed to start TWAI driver");
    while (1) delay(1000);
  }

  // TX_SUCCESS is the only thing that proves a frame was acknowledged on the
  // bus. twai_transmit() returning ESP_OK only means the frame was queued.
  // BUS_ERROR is deliberately not enabled: it fires per error frame, thousands
  // per second, and printStatus() already reports the running count.
  uint32_t alerts = TWAI_ALERT_TX_SUCCESS | TWAI_ALERT_TX_FAILED |
                    TWAI_ALERT_ERR_PASS | TWAI_ALERT_BUS_OFF |
                    TWAI_ALERT_BUS_RECOVERED;
  twai_reconfigure_alerts(alerts, NULL);
  sendAddressClaim();

  Serial.println("TWAI driver started at 250 kbit/s on GPIO 10/11");
  Serial.print("Transmitting on CAN ID 0x");
  Serial.println(TEST_CAN_ID, HEX);
}

void printStatus() {
  twai_status_info_t status;
  if (twai_get_status_info(&status) != ESP_OK) {
    return;
  }
  Serial.print("  state=");
  Serial.print(stateName(status.state));
  Serial.print(" tx_err=");
  Serial.print(status.tx_error_counter);
  Serial.print(" queued=");
  Serial.print(status.msgs_to_tx);
  Serial.print(" rx=");
  Serial.print(status.msgs_to_rx);
  Serial.print(" tx_failed=");
  Serial.print(status.tx_failed_count);
  Serial.print(" bus_err=");
  Serial.print(status.bus_error_count);
  Serial.print(" arb_lost=");
  Serial.println(status.arb_lost_count);
}

// Returns true once the controller is back in RUNNING after a bus-off
void checkAlerts() {
  uint32_t alerts;
  if (twai_read_alerts(&alerts, 0) != ESP_OK) {
    return;
  }

  if (alerts & TWAI_ALERT_TX_SUCCESS) {
    Serial.println("  ACKed by another node - frame is on the bus");
  }
  if (alerts & TWAI_ALERT_TX_FAILED) {
    Serial.println("  TX failed - no node ACKed the frame");
  }
  if (alerts & TWAI_ALERT_ERR_PASS) {
    Serial.println("  error-passive - nothing is ACKing us");
  }
  if (alerts & TWAI_ALERT_BUS_OFF) {
    Serial.println("  BUS-OFF - starting recovery");
    twai_initiate_recovery();
  }
  if (alerts & TWAI_ALERT_BUS_RECOVERED) {
    Serial.println("  recovered - restarting driver");
    twai_start();
  }
}
void loop() {
  checkAlerts();
  twai_message_t rx = {};
while (twai_receive(&rx, 0) == ESP_OK) {
  Serial.print("RX id=0x");
  Serial.println(rx.identifier, HEX);
  uint32_t rxPgn = (rx.identifier >> 8) & 0x3FF00;
  Serial.print("PGN is ");
  Serial.println(rxPgn, DEC);
  if (rxPgn == 59904){ 
  sendAddressClaim();
  }
}
  if (millis() - lastSend < SEND_INTERVAL_MS) {
    return;
  }
  lastSend = millis();

  twai_status_info_t status;
  twai_get_status_info(&status);
  if (status.state != TWAI_STATE_RUNNING) {
    // Queueing while bus-off or recovering just times out; report and wait
    printStatus();
    return;
  }

  twai_message_t message = {};
  message.identifier = canId;
  message.extd = 1;
  message.rtr = 0;
  message.data_length_code = 8;

  uint16_t tempField = (uint16_t)((tempValue + 273.15) * 100);
  message.data[0] = 0x00;              // SID
  message.data[1] = 0x00;              // Temperature Instance
  message.data[2] = 0x00;              // Temperature Source (enum)
  message.data[3] = tempField & 0xFF;  // Actual Temp, low byte
  message.data[4] = tempField >> 8;    // Actual Temp, high byte
  message.data[5] = 0xFF;              // Set Temp, not available
  message.data[6] = 0xFF;              // Set Temp, not available
  message.data[7] = 0xFF;              // Reserved
 
  // Short timeout: a full queue means nothing is draining, and we would
  // rather report that immediately than stall the loop for a second
  esp_err_t result = twai_transmit(&message, pdMS_TO_TICKS(100));
  if (result == ESP_OK) {
    Serial.print("Queued temp value: ");
    Serial.println(tempValue);
  } else if (result == ESP_ERR_TIMEOUT) {
    Serial.println("Queue full - earlier frames never left the bus");
  } else {
    Serial.print("Transmit error 0x");
    Serial.println(result, HEX);
  }

  printStatus();
  tempValue += 1.0;
  if (tempValue > 40){
    tempValue = 20;
  }
  
}
