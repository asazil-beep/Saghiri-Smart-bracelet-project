#include <WiFi.h>
#include <WebServer.h>
#include <Wire.h>
#include <OneWire.h>
#include <DallasTemperature.h>
#include <ArduinoJson.h>
#include "MAX30105.h"
#include "heartRate.h"
#include "spo2_algorithm.h"

// ---------------- PIN SETUP ----------------
#define DS18B20_PIN 4
#define I2C_SDA 8
#define I2C_SCL 9

// ---------------- WIFI AP ----------------
const char* apSSID = "ESP32S3_Health";
const char* apPassword = "12345678";

WebServer server(80);

// ---------------- DS18B20 ----------------
OneWire oneWire(DS18B20_PIN);
DallasTemperature ds18b20(&oneWire);

// ---------------- MAX30102 ----------------
MAX30105 particleSensor;

float temperatureC = 0.0;
long irValue = 0;
long redValue = 0;
int heartRateValue = 0;
int spo2Value = 0;

const byte RATE_SIZE = 4;
byte rates[RATE_SIZE];
byte rateSpot = 0;
long lastBeat = 0;
float beatsPerMinute;
int beatAvg;

uint32_t irBuffer[100];
uint32_t redBuffer[100];
int32_t bufferLength = 100;
int32_t spo2;
int8_t validSPO2;
int32_t heartRate;
int8_t validHeartRate;

String makeJSON() {
  StaticJsonDocument<256> doc;
  doc["temperatureC"] = temperatureC;
  doc["heartRate"] = heartRateValue;
  doc["spo2"] = spo2Value;
  doc["ir"] = irValue;
  doc["red"] = redValue;

  String json;
  serializeJson(doc, json);
  return json;
}

void readDS18B20() {
  ds18b20.requestTemperatures();
  temperatureC = ds18b20.getTempCByIndex(0);

  if (temperatureC == -127.0 || temperatureC == 85.0) {
    temperatureC = 0.0;
  }
}

void readMAX30102() {
  irValue = particleSensor.getIR();
  redValue = particleSensor.getRed();

  if (irValue < 50000) {
    heartRateValue = 0;
    spo2Value = 0;
    return;
  }

  if (checkForBeat(irValue)) {
    long delta = millis() - lastBeat;
    lastBeat = millis();

    beatsPerMinute = 60 / (delta / 1000.0);

    if (beatsPerMinute < 255 && beatsPerMinute > 20) {
      rates[rateSpot++] = (byte)beatsPerMinute;
      rateSpot %= RATE_SIZE;

      beatAvg = 0;
      for (byte x = 0; x < RATE_SIZE; x++) {
        beatAvg += rates[x];
      }
      beatAvg /= RATE_SIZE;
      heartRateValue = beatAvg;
    }
  }

  for (byte i = 0; i < 100; i++) {
    while (!particleSensor.available()) {
      particleSensor.check();
    }

    redBuffer[i] = particleSensor.getRed();
    irBuffer[i] = particleSensor.getIR();
    particleSensor.nextSample();
  }

  maxim_heart_rate_and_oxygen_saturation(
    irBuffer,
    bufferLength,
    redBuffer,
    &spo2,
    &validSPO2,
    &heartRate,
    &validHeartRate);

  if (validSPO2) {
    spo2Value = spo2;
  } else {
    spo2Value = 0;
  }

  if (validHeartRate) {
    heartRateValue = heartRate;
  }
}

const char MAIN_page[] PROGMEM = R"rawliteral(
<!DOCTYPE html>
<html>
<head>
  <meta name="viewport" content="width=device-width, initial-scale=1">
  <title>ESP32S3 Health Monitor</title>
  <style>
    body { font-family: Arial; text-align: center; margin-top: 30px; }
    .box { font-size: 22px; margin: 10px; }
  </style>
</head>
<body>
  <h2>ESP32-S3 Sensor Data</h2>
  <div class="box">Temperature: <span id="temp">--</span> °C</div>
  <div class="box">Heart Rate: <span id="hr">--</span> BPM</div>
  <div class="box">SpO2: <span id="spo2">--</span> %</div>
  <div class="box">IR: <span id="ir">--</span></div>
  <div class="box">Red: <span id="red">--</span></div>

  <script>
    setInterval(() => {
      fetch('/data')
        .then(response => response.json())
        .then(data => {
          document.getElementById('temp').innerText = data.temperatureC;
          document.getElementById('hr').innerText = data.heartRate;
          document.getElementById('spo2').innerText = data.spo2;
          document.getElementById('ir').innerText = data.ir;
          document.getElementById('red').innerText = data.red;
        });
    }, 1000);
  </script>
</body>
</html>
)rawliteral";

void handleRoot() {
  server.send(200, "text/html", MAIN_page);
}

void handleData() {
  String json = makeJSON();
  server.send(200, "application/json", json);
}

void setup() {
  Serial.begin(115200);

  Wire.begin(I2C_SDA, I2C_SCL);
  Wire.setClock(400000);

  ds18b20.begin();

  if (!particleSensor.begin(Wire, I2C_SPEED_FAST)) {
    Serial.println("MAX30102 not found. Check wiring.");
    while (1)
      ;
  }

  byte ledBrightness = 50;
  byte sampleAverage = 4;
  byte ledMode = 2;
  int sampleRate = 100;
  int pulseWidth = 411;
  int adcRange = 4096;

  particleSensor.setup(ledBrightness, sampleAverage, ledMode, sampleRate, pulseWidth, adcRange);
  particleSensor.setPulseAmplitudeRed(0x1F);
  particleSensor.setPulseAmplitudeIR(0x1F);
  particleSensor.setPulseAmplitudeGreen(0);

  WiFi.softAP(apSSID, apPassword);
  Serial.println("Access Point Started");
  Serial.print("AP IP address: ");
  Serial.println(WiFi.softAPIP());

  server.on("/", handleRoot);
  server.on("/data", handleData);
  server.begin();
}

void loop() {
  readDS18B20();
  readMAX30102();
  server.handleClient();
}