/* =====================================================
 * INCLUDES & LIBRARIES
 * ===================================================== */
#include <WiFi.h>
#include <InfluxDbClient.h>
#include <InfluxDbCloud.h>
#include <ModbusRTU.h>

/* =====================================================
 * WIFI & INFLUXDB CONFIGURATION
 * ===================================================== */
#include "secrets.h"  // WIFI_SSID, WIFI_PASSWORD, INFLUXDB_* (copy secrets.h.example)


#define TZ_INFO "CST-8"
#define NTP_SERVER "pool.ntp.org"
#define MEASUREMENT_NAME "plc_power_monitor_260518"

/* =====================================================
 * MODBUS CONFIGURATION
 * ===================================================== */
#define SLAVE_ID 1

// TTL485-V2.0:
// TTL485 module TXD -> ESP32 RX2, GPIO16
// TTL485 module RXD -> ESP32 TX2, GPIO17
#define RX_PIN 16
#define TX_PIN 17

// PLC values are scaled x100, so the ESP32 divides by 100
#define SCALE_FACTOR 100.0f

ModbusRTU mb;

/* =====================================================
 * DATA STRUCTURE
 * Holds the 4 values received from the PLC
 * ===================================================== */
struct PlcDataPacket {
  float bat_vol_1;
  float bat_cur_2;
  float pv_vol_3;
  float pv_cur_4;
};

/* =====================================================
 * QUEUE
 * ===================================================== */
QueueHandle_t plcDataQueue;

/* =====================================================
 * PREVIOUS RAW VALUES, USED TO DETECT NEW DATA
 * ===================================================== */
uint16_t prev_raw_bat_vol_1 = 0;
uint16_t prev_raw_bat_cur_2 = 0;
uint16_t prev_raw_pv_vol_3  = 0;
uint16_t prev_raw_pv_cur_4  = 0;

bool firstPacket = true;

/* =====================================================
 * INFLUXDB CLIENT INITIALIZATION
 * ===================================================== */
InfluxDBClient client(
  INFLUXDB_URL,
  INFLUXDB_ORG,
  INFLUXDB_BUCKET,
  INFLUXDB_TOKEN,
  InfluxDbCloud2CACert
);

/* =====================================================
 * FREERTOS TASK HANDLES
 * ===================================================== */
TaskHandle_t TaskModbusHandle;
TaskHandle_t TaskInfluxHandle;

/* =====================================================
 * WIFI CONNECTION FUNCTION
 * ===================================================== */
void connectWiFi() {
  if (WiFi.status() == WL_CONNECTED) return;

  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);

  Serial.print("Connecting to WiFi");

  uint32_t startTime = millis();

  while (WiFi.status() != WL_CONNECTED && millis() - startTime < 15000) {
    delay(500);
    Serial.print(".");
  }

  if (WiFi.status() == WL_CONNECTED) {
    Serial.println("\nWiFi connected.");
    timeSync(TZ_INFO, NTP_SERVER, "time.nis.gov");
  } else {
    Serial.println("\nWiFi connection timeout. Will retry later.");
  }
}

/* =====================================================
 * TASK 1: MODBUS RTU SLAVE
 * ESP32 receives 4 registers from the PLC over RS485
 * ===================================================== */
void modbusTask(void *pvParameters) {
  for (;;) {
    // Must be called continuously so the ESP32 answers the PLC's Modbus requests
    mb.task();

    // Read 4 holding registers:
    // Hreg 0~3: raw measurements, scaled x100 by the PLC
    uint16_t raw_bat_vol_1 = mb.Hreg(0);
    uint16_t raw_bat_cur_2 = mb.Hreg(1);
    uint16_t raw_pv_vol_3  = mb.Hreg(2);
    uint16_t raw_pv_cur_4  = mb.Hreg(3);

    // Detect new data by comparing the 4 raw values
    bool dataChanged =
      firstPacket ||
      raw_bat_vol_1 != prev_raw_bat_vol_1 ||
      raw_bat_cur_2 != prev_raw_bat_cur_2 ||
      raw_pv_vol_3  != prev_raw_pv_vol_3  ||
      raw_pv_cur_4  != prev_raw_pv_cur_4;

    if (dataChanged) {
      firstPacket = false;

      prev_raw_bat_vol_1 = raw_bat_vol_1;
      prev_raw_bat_cur_2 = raw_bat_cur_2;
      prev_raw_pv_vol_3  = raw_pv_vol_3;
      prev_raw_pv_cur_4  = raw_pv_cur_4;

      PlcDataPacket packet;

      // Divide the PLC values by 100
      packet.bat_vol_1 = raw_bat_vol_1 / SCALE_FACTOR;
      packet.bat_cur_2 = raw_bat_cur_2 / SCALE_FACTOR;
      packet.pv_vol_3  = raw_pv_vol_3  / SCALE_FACTOR;
      packet.pv_cur_4  = raw_pv_cur_4  / SCALE_FACTOR;

      Serial.printf(
        ">>> [Modbus Rx] RAW: [%u, %u, %u, %u] | Scaled: [%.2f, %.2f, %.2f, %.2f]\n",
        raw_bat_vol_1,
        raw_bat_cur_2,
        raw_pv_vol_3,
        raw_pv_cur_4,
        packet.bat_vol_1,
        packet.bat_cur_2,
        packet.pv_vol_3,
        packet.pv_cur_4
      );

      // Pass the scaled data to the InfluxDB task
      if (xQueueSend(plcDataQueue, &packet, 0) != pdTRUE) {
        Serial.println("!!! [Queue] Queue full. Dropped one PLC packet.");
      }
    }

    // Short delay to yield the CPU while keeping Modbus responsive
    vTaskDelay(pdMS_TO_TICKS(1));
  }
}

/* =====================================================
 * TASK 2: INFLUXDB PUSH
 * Push the 4 scaled values to InfluxDB
 * ===================================================== */
void influxTask(void *pvParameters) {
  connectWiFi();

  if (WiFi.status() == WL_CONNECTED) {
    if (client.validateConnection()) {
      Serial.println("[System] Connected to InfluxDB");
    } else {
      Serial.print("[System] InfluxDB Error: ");
      Serial.println(client.getLastErrorMessage());
    }
  }

  PlcDataPacket packet;

  for (;;) {
    // Wait for new PLC data
    if (xQueueReceive(plcDataQueue, &packet, portMAX_DELAY) == pdTRUE) {
      connectWiFi();

      if (WiFi.status() != WL_CONNECTED) {
        Serial.println("<<< [InfluxDB Tx] Skip: WiFi not connected.");
        continue;
      }

      Point sensor(MEASUREMENT_NAME);
      sensor.addTag("device", "ESP32-PLC-Gateway");

      // Send only the 4 values to InfluxDB
      sensor.addField("bat_vol_1", packet.bat_vol_1);
      sensor.addField("bat_cur_2", packet.bat_cur_2);
      sensor.addField("pv_vol_3", packet.pv_vol_3);
      sensor.addField("pv_cur_4", packet.pv_cur_4);

      Serial.print("<<< [InfluxDB Tx] Pushing 4 values to the cloud... ");

      if (!client.writePoint(sensor)) {
        Serial.print("FAILED: ");
        Serial.println(client.getLastErrorMessage());
      } else {
        Serial.printf(
          "OK! Data sent: [%.2f, %.2f, %.2f, %.2f]\n",
          packet.bat_vol_1,
          packet.bat_cur_2,
          packet.pv_vol_3,
          packet.pv_cur_4
        );
      }
    }
  }
}

/* =====================================================
 * SETUP
 * ===================================================== */
void setup() {
  Serial.begin(115200);
  delay(500);

  Serial.println("\n[System] Starting ESP32 PLC Gateway...");

  // Keep this line if the PLC uses 9600 baud, 8N1
  Serial2.begin(9600, SERIAL_8N1, RX_PIN, TX_PIN);

  // If the PLC uses 9600 baud, 8E1, use the line below instead:
  // Serial2.begin(9600, SERIAL_8E1, RX_PIN, TX_PIN);

  mb.begin(&Serial2);
  mb.slave(SLAVE_ID);

  // Create 4 consecutive holding registers: 0, 1, 2, 3
  // Matches the PLC instruction: MODRW K1 K16 H0 D200 K4
  mb.addHreg(0, 0, 4);

  // Queue for up to 20 PLC data packets
  plcDataQueue = xQueueCreate(20, sizeof(PlcDataPacket));

  if (plcDataQueue == NULL) {
    Serial.println("!!! [System] Failed to create PLC data queue.");
    while (true) {
      delay(1000);
    }
  }

  // Create the Modbus task first so the ESP32 can answer the PLC immediately
  xTaskCreatePinnedToCore(
    modbusTask,
    "ModbusTask",
    4096,
    NULL,
    3,
    &TaskModbusHandle,
    1
  );

  // Create the InfluxDB task
  xTaskCreatePinnedToCore(
    influxTask,
    "InfluxTask",
    8192,
    NULL,
    1,
    &TaskInfluxHandle,
    0
  );

  Serial.println("[System] Started. Waiting for 4 registers from the PLC...");
}

/* =====================================================
 * LOOP
 * ===================================================== */
void loop() {
  vTaskDelay(pdMS_TO_TICKS(1000));
}