#include <WiFi.h>
#include <InfluxDbClient.h>
#include <InfluxDbCloud.h>
#include <esp_system.h>
#include <math.h>

// =====================================================
// WIFI CONFIG
// Set your Wi-Fi credentials in secrets.h
// ESP32 needs 2.4 GHz Wi-Fi
// =====================================================
#include "secrets.h"  // WIFI_SSID, WIFI_PASSWORD, INFLUXDB_* (copy secrets.h.example)

// =====================================================
// INFLUXDB CONFIG
// Set your InfluxDB Cloud token in secrets.h
// =====================================================

#define TZ_INFO "CST-8"
#define NTP_SERVER "pool.ntp.org"

// =====================================================
// SERIAL CONFIG
// Serial Monitor: 115200 baud
// =====================================================
#define SERIAL_BAUD 115200

// 1: Print the InfluxDB line protocol on the serial port
// 0: Disable detailed printing
#define PRINT_INFLUX_LINE_PROTOCOL 1

// 1: Print in Serial Plotter format
// 0: Disable Serial Plotter output
// Note: when using Serial Plotter, set PRINT_INFLUX_LINE_PROTOCOL = 0
#define PRINT_SERIAL_PLOTTER 0

// =====================================================
// TEST CONFIG
// =====================================================
#define DEVICE_NAME "ESP32-WROOM-UE"
#define MEASUREMENT_NAME "plc_power_monitor"

#define SEND_INTERVAL_MS 5000UL

// Allowed measuring range
#define VOLTAGE_MAX_ALLOWED 50.0f
#define CURRENT_MAX_ALLOWED 50.0f

// Fault threshold: 20% above the allowed value
// 50V/50A => high threshold = 60V/60A
#define FAULT_MARGIN 0.20f

#define VOLTAGE_UPPER_FAULT_LIMIT (VOLTAGE_MAX_ALLOWED * (1.0f + FAULT_MARGIN))
#define CURRENT_UPPER_FAULT_LIMIT (CURRENT_MAX_ALLOWED * (1.0f + FAULT_MARGIN))

// Low threshold to detect abnormal negative data
#define VOLTAGE_LOWER_FAULT_LIMIT (-VOLTAGE_MAX_ALLOWED * FAULT_MARGIN)
#define CURRENT_LOWER_FAULT_LIMIT (-CURRENT_MAX_ALLOWED * FAULT_MARGIN)

// 0: Generate normal random data in 0~50
// 1: Occasionally generate faulty data >60 to test alarms
#define SIMULATE_FAULT_DATA 0
#define SIM_FAULT_EVERY_N_PACKETS 10

// =====================================================
// INFLUXDB CLIENT
// =====================================================
InfluxDBClient client(
  INFLUXDB_URL,
  INFLUXDB_ORG,
  INFLUXDB_BUCKET,
  INFLUXDB_TOKEN,
  InfluxDbCloud2CACert
);

// =====================================================
// DATA STRUCT
// =====================================================
struct SensorData {
  float voltageCH1 = 0.0f;
  float currentCH2 = 0.0f;
  float voltageCH3 = 0.0f;
  float currentCH4 = 0.0f;

  bool fault = false;
  uint8_t faultCode = 0;
  String faultMessage = "OK";
};

uint32_t packetCounter = 0;
bool influxValidated = false;

// =====================================================
// RANDOM FLOAT
// =====================================================
static float randomFloat(float minValue, float maxValue) {
  uint32_t r = esp_random();
  float unit = (float)r / 4294967295.0f;
  return minValue + unit * (maxValue - minValue);
}

static float round2(float value) {
  return roundf(value * 100.0f) / 100.0f;
}

// =====================================================
// WIFI CONNECT / RECONNECT
// =====================================================
void connectWiFiIfNeeded() {
  if (WiFi.status() == WL_CONNECTED) {
    return;
  }

  influxValidated = false;

  Serial.println();
  Serial.println("WiFi disconnected. Reconnecting...");

  WiFi.disconnect(false);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);

  for (int i = 0; i < 30 && WiFi.status() != WL_CONNECTED; i++) {
    delay(500);
    Serial.print(".");
  }

  Serial.println();

  if (WiFi.status() == WL_CONNECTED) {
    Serial.print("WiFi connected. IP: ");
    Serial.println(WiFi.localIP());

    // Sync time so HTTPS/TLS to InfluxDB Cloud works reliably
    timeSync(TZ_INFO, NTP_SERVER, "time.nis.gov");

    if (client.validateConnection()) {
      influxValidated = true;
      Serial.print("Connected to InfluxDB: ");
      Serial.println(client.getServerUrl());
    } else {
      influxValidated = false;
      Serial.print("InfluxDB connection failed: ");
      Serial.println(client.getLastErrorMessage());
    }
  } else {
    Serial.println("WiFi reconnect failed.");
  }
}

// =====================================================
// GENERATE RANDOM TEST DATA
// =====================================================
SensorData generateRandomSensorData() {
  SensorData data;

#if SIMULATE_FAULT_DATA
  bool makeFault = (packetCounter > 0) && (packetCounter % SIM_FAULT_EVERY_N_PACKETS == 0);
  float maxValue = makeFault ? 65.0f : 50.0f;
#else
  float maxValue = 50.0f;
#endif

  data.voltageCH1 = round2(randomFloat(0.0f, maxValue));
  data.currentCH2 = round2(randomFloat(0.0f, maxValue));
  data.voltageCH3 = round2(randomFloat(0.0f, maxValue));
  data.currentCH4 = round2(randomFloat(0.0f, maxValue));

  return data;
}

// =====================================================
// DETECT VALUES 20% ABOVE THE ALLOWED RANGE
// =====================================================
void detectFault(SensorData &data) {
  data.fault = false;
  data.faultCode = 0;
  data.faultMessage = "OK";

  String msg = "";

  if (data.voltageCH1 > VOLTAGE_UPPER_FAULT_LIMIT || data.voltageCH1 < VOLTAGE_LOWER_FAULT_LIMIT) {
    data.fault = true;
    data.faultCode |= 0x01;
    msg += "CH1_voltage_out_of_range;";
  }

  if (data.currentCH2 > CURRENT_UPPER_FAULT_LIMIT || data.currentCH2 < CURRENT_LOWER_FAULT_LIMIT) {
    data.fault = true;
    data.faultCode |= 0x02;
    msg += "CH2_current_out_of_range;";
  }

  if (data.voltageCH3 > VOLTAGE_UPPER_FAULT_LIMIT || data.voltageCH3 < VOLTAGE_LOWER_FAULT_LIMIT) {
    data.fault = true;
    data.faultCode |= 0x04;
    msg += "CH3_voltage_out_of_range;";
  }

  if (data.currentCH4 > CURRENT_UPPER_FAULT_LIMIT || data.currentCH4 < CURRENT_LOWER_FAULT_LIMIT) {
    data.fault = true;
    data.faultCode |= 0x08;
    msg += "CH4_current_out_of_range;";
  }

  if (data.fault) {
    data.faultMessage = msg;
  }
}

// =====================================================
// SEND DATA TO INFLUXDB
// =====================================================
bool sendToInfluxDB(const SensorData &data) {
  Point sensor(MEASUREMENT_NAME);

  // -------------------------------
  // TAGS
  // Tags used to classify the data
  // -------------------------------
  sensor.addTag("device", DEVICE_NAME);
  sensor.addTag("system", "PLC_DVP14SS2_DVP06AD");
  sensor.addTag("source", "esp32_random_test");
  sensor.addTag("data_type", "float");

  // -------------------------------
  // MAIN FIELDS
  // -------------------------------
  sensor.addField("voltage_ch1_v", data.voltageCH1);
  sensor.addField("current_ch2_a", data.currentCH2);
  sensor.addField("voltage_ch3_v", data.voltageCH3);
  sensor.addField("current_ch4_a", data.currentCH4);

  // -------------------------------
  // ALARM FIELDS
  // -------------------------------
  sensor.addField("fault", data.fault ? 1 : 0);
  sensor.addField("fault_code", (int)data.faultCode);
  sensor.addField("fault_message", data.faultMessage);

  // -------------------------------
  // TEST FIELDS
  // -------------------------------
  sensor.addField("voltage_upper_fault_limit_v", VOLTAGE_UPPER_FAULT_LIMIT);
  sensor.addField("current_upper_fault_limit_a", CURRENT_UPPER_FAULT_LIMIT);
  sensor.addField("sequence", (long)packetCounter);

#if PRINT_INFLUX_LINE_PROTOCOL
  Serial.println();
  Serial.println("========== INFLUXDB TX PACKET ==========");
  Serial.print("Measurement: ");
  Serial.println(MEASUREMENT_NAME);

  Serial.print("Line protocol: ");
  Serial.println(sensor.toLineProtocol());

  Serial.printf(
    "Values: V1=%.2f V | I2=%.2f A | V3=%.2f V | I4=%.2f A | Fault=%s | Code=0x%02X | Seq=%lu\n",
    data.voltageCH1,
    data.currentCH2,
    data.voltageCH3,
    data.currentCH4,
    data.fault ? "YES" : "NO",
    data.faultCode,
    (unsigned long)packetCounter
  );
#endif

#if PRINT_SERIAL_PLOTTER
  Serial.printf(
    "V1:%.2f\tI2:%.2f\tV3:%.2f\tI4:%.2f\tFault:%d\n",
    data.voltageCH1,
    data.currentCH2,
    data.voltageCH3,
    data.currentCH4,
    data.fault ? 1 : 0
  );
#endif

  Serial.print("Writing to InfluxDB... ");

  if (!client.writePoint(sensor)) {
    Serial.print("FAILED: ");
    Serial.println(client.getLastErrorMessage());
    Serial.println("=========================================");
    return false;
  }

  Serial.println("OK");
  Serial.println("=========================================");

  return true;
}

// =====================================================
// SETUP
// =====================================================
void setup() {
  Serial.begin(SERIAL_BAUD);
  delay(1000);

  Serial.println();
  Serial.println("============================================");
  Serial.println("ESP32 Step 4 Test - Send Random Data to Cloud");
  Serial.println("Target: InfluxDB");
  Serial.println("Data: CH1 Voltage, CH2 Current, CH3 Voltage, CH4 Current");
  Serial.println("Range: 0~50V and 0~50A, float");
  Serial.println("Serial Monitor: COM9, 115200 baud");
  Serial.println("============================================");

  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false);
  WiFi.setAutoReconnect(true);
  WiFi.persistent(false);

  connectWiFiIfNeeded();
}

// =====================================================
// LOOP
// =====================================================
void loop() {
  connectWiFiIfNeeded();

  if (WiFi.status() == WL_CONNECTED) {
    SensorData data = generateRandomSensorData();
    detectFault(data);
    sendToInfluxDB(data);
    packetCounter++;
  } else {
    Serial.println("Skip sending because WiFi is not connected.");
  }

  delay(SEND_INTERVAL_MS);
}