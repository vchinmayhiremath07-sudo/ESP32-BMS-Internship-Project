 
#define BLYNK_TEMPLATE_ID "TMPL30jkDXzZU"
#define BLYNK_TEMPLATE_NAME "ELE."
#define BLYNK_AUTH_TOKEN "g3VQbtEcyimut6jFux_FjMuuaKnD9Ur_"

#define BLYNK_PRINT Serial

#include <WiFi.h>
#include <BlynkSimpleEsp32.h>
#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>

// ==================================================
// HARDWARE CONFIGURATION
// ==================================================

#define NUM_CELLS 4

#define OLED_WIDTH 128
#define OLED_HEIGHT 64
#define OLED_ADDRESS 0x3C

#define RELAY_LED_PIN 25

const int cellPins[NUM_CELLS] = {32, 33, 34, 35};

Adafruit_SSD1306 display(OLED_WIDTH, OLED_HEIGHT, &Wire, -1);

bool displayReady = false;

// ==================================================
// WIFI CONFIGURATION
// ==================================================

char ssid[] = "Wokwi-GUEST";
char pass[] = "";

// ==================================================
// BMS CONFIGURATION
// ==================================================

const float MIN_CELL_VOLTAGE = 3.00;
const float MAX_CELL_VOLTAGE = 4.20;

const float DISCHARGE_RATE_C = 0.5;

const float RECOVERY_MAX_VOLTAGE = 4.15;
const float RECOVERY_MIN_VOLTAGE = 3.10;

const unsigned long UPDATE_INTERVAL = 1000;
const unsigned long RECOVERY_TIME = 5000;

const unsigned long WIFI_RETRY_INTERVAL = 10000;
const unsigned long BLYNK_RETRY_INTERVAL = 10000;

// ==================================================
// BMS DATA
// ==================================================

int adcReadings[NUM_CELLS];

float cellVoltage[NUM_CELLS];

float weakestVoltage = 0;
float strongestVoltage = 0;
float averageVoltage = 0;
float imbalance = 0;
float soc = 0;
float adaptiveThreshold = 0;

int weakestCell = 0;
int strongestCell = 0;

float previousImbalance = -1;

String trend = "STABLE";

// ==================================================
// FAULT STATES
// ==================================================

enum BMSState {
  NORMAL,
  FAULT_ACTIVE,
  SENSOR_FAULT,
  RECOVERY_VERIFYING
};

enum FaultReason {
  NO_FAULT,
  CELL_IMBALANCE,
  OVERVOLTAGE,
  UNDERVOLTAGE,
  SENSOR_ERROR
};

BMSState bmsState = NORMAL;
FaultReason faultReason = NO_FAULT;

bool relayStatus = true;

unsigned long recoveryStartTime = 0;

// ==================================================
// TASK 6: ENTERPRISE ANALYTICS DATA
// ==================================================

float riskScore = 0;
float batteryHealth = 100;

unsigned long faultCount = 0;
unsigned long projectStartTime = 0;

FaultReason previousFaultReason = NO_FAULT;

String operatingState = "NORMAL";
String maintenanceAdvice = "No Advice";

// ==================================================
// TIMERS
// ==================================================

unsigned long lastUpdateTime = 0;
unsigned long lastWiFiAttempt = 0;
unsigned long lastBlynkAttempt = 0;

BlynkTimer blynkTimer;

// ==================================================
// OLED DISPLAY CACHE
// ==================================================

String oldLines[8];

// ==================================================
// FUNCTION DECLARATIONS
// ==================================================

void readCells();
void calculateBMS();
void updateTrend();
void updateProtection();
void updateRelay();
void updateOLED();
void printSerialData();
void manageConnections();
void sendBlynkTelemetry();
void updateAnalytics();

FaultReason detectFault();
bool isRecoverySafe();

String getStateName();
String getFaultName();

int getFaultCode();

// ==================================================
// SETUP
// ==================================================

void setup() {

  Serial.begin(115200);

  pinMode(RELAY_LED_PIN, OUTPUT);
  digitalWrite(RELAY_LED_PIN, LOW);

  analogReadResolution(12);

  Wire.begin(21, 22);

  if (display.begin(
        SSD1306_SWITCHCAPVCC,
        OLED_ADDRESS
      )) {

    displayReady = true;

    display.clearDisplay();
    display.setTextSize(1);
    display.setTextColor(SSD1306_WHITE);
    display.setCursor(0, 0);
    display.println("MODULAR BMS");
    display.println("Starting...");
    display.display();
  }

  Serial.println();
  Serial.println("MODULAR BMS STARTED");

  projectStartTime = millis();

  // Connect to Wokwi WiFi
  WiFi.mode(WIFI_STA);
  WiFi.begin(ssid, pass, 6);

  // Configure Blynk
  Blynk.config(BLYNK_AUTH_TOKEN);

  // Send telemetry every second
  blynkTimer.setInterval(
    1000L,
    sendBlynkTelemetry
  );

  Serial.println("Connecting to WiFi...");
}

// ==================================================
// MAIN LOOP
// ==================================================

void loop() {

  manageConnections();

  if (Blynk.connected()) {
    Blynk.run();
  }

  blynkTimer.run();

  unsigned long currentTime = millis();

  if (currentTime - lastUpdateTime >= UPDATE_INTERVAL) {

    lastUpdateTime = currentTime;

    readCells();
    calculateBMS();
    updateTrend();
    updateProtection();
    updateAnalytics();
    updateRelay();
    updateOLED();
    printSerialData();
  }
}

// ==================================================
// TASK 1: READ CELL VOLTAGES
// ==================================================

void readCells() {

  for (int i = 0; i < NUM_CELLS; i++) {

    adcReadings[i] = analogRead(cellPins[i]);

    cellVoltage[i] =
      MIN_CELL_VOLTAGE +
      ((float)adcReadings[i] / 4095.0) *
      (MAX_CELL_VOLTAGE - MIN_CELL_VOLTAGE);
  }
}

// ==================================================
// TASK 1: MODULAR BMS CALCULATION
// ==================================================

void calculateBMS() {

  weakestVoltage = cellVoltage[0];
  strongestVoltage = cellVoltage[0];

  weakestCell = 1;
  strongestCell = 1;

  float totalVoltage = 0;

  for (int i = 0; i < NUM_CELLS; i++) {

    totalVoltage += cellVoltage[i];

    if (cellVoltage[i] < weakestVoltage) {
      weakestVoltage = cellVoltage[i];
      weakestCell = i + 1;
    }

    if (cellVoltage[i] > strongestVoltage) {
      strongestVoltage = cellVoltage[i];
      strongestCell = i + 1;
    }
  }

  averageVoltage = totalVoltage / NUM_CELLS;

  imbalance = strongestVoltage - weakestVoltage;

  // Simplified voltage-based SoC estimate
  soc =
    ((averageVoltage - MIN_CELL_VOLTAGE) /
    (MAX_CELL_VOLTAGE - MIN_CELL_VOLTAGE)) * 100.0;

  soc = constrain(soc, 0.0, 100.0);

  // Adaptive imbalance threshold
  adaptiveThreshold =
    0.02 +
    (soc / 100.0) * 0.01 -
    (DISCHARGE_RATE_C * 0.012);

  adaptiveThreshold = constrain(
    adaptiveThreshold,
    0.01,
    0.04
  );
}

// ==================================================
// TASK 1: IMBALANCE TREND
// ==================================================

void updateTrend() {

  if (previousImbalance < 0) {

    trend = "STABLE";

  } else {

    float difference = imbalance - previousImbalance;

    if (difference > 0.002) {
      trend = "INCREASING";
    }
    else if (difference < -0.002) {
      trend = "DECREASING";
    }
    else {
      trend = "STABLE";
    }
  }

  previousImbalance = imbalance;
}

// ==================================================
// TASK 2: FAULT DETECTION
// ==================================================

FaultReason detectFault() {

  // Sensor fault detection
  for (int i = 0; i < NUM_CELLS; i++) {

    if (adcReadings[i] <= 2 ||
        adcReadings[i] >= 4093) {

      return SENSOR_ERROR;
    }
  }

  // Overvoltage detection
  for (int i = 0; i < NUM_CELLS; i++) {

    if (cellVoltage[i] > MAX_CELL_VOLTAGE) {
      return OVERVOLTAGE;
    }
  }

  // Undervoltage detection
  for (int i = 0; i < NUM_CELLS; i++) {

    if (cellVoltage[i] < MIN_CELL_VOLTAGE) {
      return UNDERVOLTAGE;
    }
  }

  // Cell imbalance detection
  if (imbalance > adaptiveThreshold) {
    return CELL_IMBALANCE;
  }

  return NO_FAULT;
}

// ==================================================
// TASK 4: RECOVERY VERIFICATION
// ==================================================

bool isRecoverySafe() {

  for (int i = 0; i < NUM_CELLS; i++) {

    if (cellVoltage[i] < RECOVERY_MIN_VOLTAGE ||
        cellVoltage[i] > RECOVERY_MAX_VOLTAGE) {

      return false;
    }
  }

  if (imbalance > adaptiveThreshold * 0.7) {
    return false;
  }

  return true;
}

// ==================================================
// TASK 4: FAULT STATE MACHINE
// ==================================================

void updateProtection() {

  FaultReason detectedFault = detectFault();

  // New fault detected
  if (detectedFault != NO_FAULT) {

    faultReason = detectedFault;

    if (detectedFault == SENSOR_ERROR) {
      bmsState = SENSOR_FAULT;
    }
    else {
      bmsState = FAULT_ACTIVE;
    }

    recoveryStartTime = 0;

    return;
  }

  // Start recovery verification
  if (bmsState == FAULT_ACTIVE ||
      bmsState == SENSOR_FAULT) {

    if (isRecoverySafe()) {

      bmsState = RECOVERY_VERIFYING;
      recoveryStartTime = millis();
    }

    return;
  }

  // Verify recovery for five seconds
  if (bmsState == RECOVERY_VERIFYING) {

    if (!isRecoverySafe()) {

      bmsState = FAULT_ACTIVE;
      recoveryStartTime = 0;

      return;
    }

    if (millis() - recoveryStartTime >= RECOVERY_TIME) {

      bmsState = NORMAL;
      faultReason = NO_FAULT;

      recoveryStartTime = 0;
    }

    return;
  }

  // Normal operation
  bmsState = NORMAL;
  faultReason = NO_FAULT;
}

// ==================================================
// TASK 2: RELAY CONTROL
// ==================================================

void updateRelay() {

  relayStatus = (bmsState == NORMAL);

  digitalWrite(
    RELAY_LED_PIN,
    relayStatus ? HIGH : LOW
  );
}

// ==================================================
// TASK 3: FLICKER-REDUCED OLED DISPLAY
// ==================================================

void updateOLED() {

  if (!displayReady) {
    return;
  }

  String lines[8];

  lines[0] = "MODULAR BMS";

  lines[1] =
    "C1:" + String(cellVoltage[0], 2) +
    " C2:" + String(cellVoltage[1], 2);

  lines[2] =
    "C3:" + String(cellVoltage[2], 2) +
    " C4:" + String(cellVoltage[3], 2);

  lines[3] =
    "SOC:" + String(soc, 1) +
    "% IMB:" + String(imbalance, 3);

  lines[4] = "STATE: " + getStateName();

  lines[5] = "FAULT: " + getFaultName();

  lines[6] =
    relayStatus ? "RELAY: ON" : "RELAY: OFF";

  lines[7] = "TREND: " + trend;

  bool changed = false;

  for (int i = 0; i < 8; i++) {

    if (lines[i] != oldLines[i]) {
      changed = true;
      break;
    }
  }

  if (!changed) {
    return;
  }

  display.clearDisplay();

  display.setTextSize(1);
  display.setTextColor(SSD1306_WHITE);

  for (int i = 0; i < 8; i++) {

    display.setCursor(0, i * 8);
    display.println(lines[i]);

    oldLines[i] = lines[i];
  }

  display.display();
}

// ==================================================
// SERIAL MONITOR OUTPUT
// ==================================================

void printSerialData() {

  Serial.println();
  Serial.println("========== MODULAR BMS ==========");

  for (int i = 0; i < NUM_CELLS; i++) {

    Serial.print("Cell ");
    Serial.print(i + 1);
    Serial.print(": ");
    Serial.print(cellVoltage[i], 3);
    Serial.println(" V");
  }

  Serial.print("Weakest Cell: ");
  Serial.println(weakestCell);

  Serial.print("Strongest Cell: ");
  Serial.println(strongestCell);

  Serial.print("Imbalance: ");
  Serial.println(imbalance, 3);

  Serial.print("Average Voltage: ");
  Serial.println(averageVoltage, 3);

  Serial.print("SoC: ");
  Serial.println(soc, 1);

  Serial.print("Adaptive Threshold: ");
  Serial.println(adaptiveThreshold, 3);

  Serial.print("Trend: ");
  Serial.println(trend);

  Serial.print("BMS STATE: ");
  Serial.println(getStateName());

  Serial.print("FAULT REASON: ");
  Serial.println(getFaultName());

  Serial.print("RELAY: ");
  Serial.println(relayStatus ? "ON" : "OFF");

  Serial.print("RISK SCORE: ");
  Serial.println(riskScore, 1);

  Serial.print("BATTERY HEALTH INDICATOR: ");
  Serial.println(batteryHealth, 1);

  Serial.print("FAULT COUNT: ");
  Serial.println(faultCount);

  Serial.print("OPERATING STATE: ");
  Serial.println(operatingState);

  Serial.print("MAINTENANCE ADVICE: ");
  Serial.println(maintenanceAdvice);

  Serial.println("================================");
}

// ==================================================
// TASK 5: WIFI AND BLYNK CONNECTION
// ==================================================

void manageConnections() {

  unsigned long currentTime = millis();

  // WiFi reconnection
  if (WiFi.status() != WL_CONNECTED) {

    if (currentTime - lastWiFiAttempt >=
        WIFI_RETRY_INTERVAL) {

      lastWiFiAttempt = currentTime;

      Serial.println("WiFi disconnected. Reconnecting...");

      WiFi.begin(ssid, pass, 6);
    }

    return;
  }

  // Blynk reconnection
  if (!Blynk.connected()) {

    if (currentTime - lastBlynkAttempt >=
        BLYNK_RETRY_INTERVAL) {

      lastBlynkAttempt = currentTime;

      Serial.println("Connecting to Blynk...");

      bool connected = Blynk.connect(3000);

      if (connected) {
        Serial.println("Connected to Blynk!");
      }
      else {
        Serial.println("Blynk connection failed. Retrying...");
      }
    }
  }
}

// ==================================================
// TASK 5 + TASK 6: BLYNK TELEMETRY
// ==================================================

void sendBlynkTelemetry() {

  if (!Blynk.connected()) {
    return;
  }

  // Original BMS data: V0-V7

  Blynk.virtualWrite(V0, cellVoltage[0]);
  Blynk.virtualWrite(V1, cellVoltage[1]);
  Blynk.virtualWrite(V2, cellVoltage[2]);
  Blynk.virtualWrite(V3, cellVoltage[3]);

  Blynk.virtualWrite(V4, soc);
  Blynk.virtualWrite(V5, imbalance);

  // Relay: 1 = ON, 0 = OFF
  Blynk.virtualWrite(V6, relayStatus ? 1 : 0);

  // Fault code: 0 to 4
  Blynk.virtualWrite(V7, getFaultCode());

  // Task 6 analytics: V8-V13

  Blynk.virtualWrite(V8, riskScore);
  Blynk.virtualWrite(V9, batteryHealth);

  Blynk.virtualWrite(
    V10,
    (millis() - projectStartTime) / 1000
  );

  Blynk.virtualWrite(V11, faultCount);

  Blynk.virtualWrite(V12, operatingState);

  Blynk.virtualWrite(V13, maintenanceAdvice);

  Serial.println("Blynk telemetry sent");
}

// ==================================================
// TASK 6: ENTERPRISE ANALYTICS ENGINE
// ==================================================

void updateAnalytics() {

  // Count transitions from no fault to a fault
  if (faultReason != NO_FAULT &&
      previousFaultReason == NO_FAULT) {

    faultCount++;
  }

  previousFaultReason = faultReason;

  // Imbalance risk component
  float imbalanceRisk =
    (imbalance / (adaptiveThreshold * 3.0)) * 50.0;

  // State of charge risk component
  float socRisk =
    ((100.0 - soc) / 100.0) * 25.0;

  // Fault-state risk component
  float faultRisk =
    (bmsState == NORMAL) ? 0.0 : 25.0;

  // Composite risk score
  riskScore =
    imbalanceRisk +
    socRisk +
    faultRisk;

  riskScore = constrain(
    riskScore,
    0.0,
    100.0
  );

  // Educational battery health indicator
  batteryHealth = 100.0 - riskScore;

  batteryHealth = constrain(
    batteryHealth,
    0.0,
    100.0
  );

  // Operating state
  switch (bmsState) {

    case NORMAL:
      operatingState = "NORMAL";
      break;

    case FAULT_ACTIVE:
      operatingState = "FAULT_ACTIVE";
      break;

    case SENSOR_FAULT:
      operatingState = "SENSOR_FAULT";
      break;

    case RECOVERY_VERIFYING:
      operatingState = "RECOVERY_VERIFYING";
      break;
  }

  // Maintenance recommendation
  if (bmsState == SENSOR_FAULT) {

    maintenanceAdvice = "Check sensor readings";
  }
  else if (bmsState == FAULT_ACTIVE) {

    maintenanceAdvice = "Inspect battery fault";
  }
  else if (bmsState == RECOVERY_VERIFYING) {

    maintenanceAdvice = "Recovery verification";
  }
  else if (riskScore >= 60) {

    maintenanceAdvice = "High risk - inspect";
  }
  else if (riskScore >= 30) {

    maintenanceAdvice = "Monitor battery";
  }
  else {

    maintenanceAdvice = "System operating normally";
  }
}

// ==================================================
// STATE NAME
// ==================================================

String getStateName() {

  switch (bmsState) {

    case NORMAL:
      return "NORMAL";

    case FAULT_ACTIVE:
      return "FAULT ACTIVE";

    case SENSOR_FAULT:
      return "SENSOR FAULT";

    case RECOVERY_VERIFYING:
      return "RECOVERY VERIFY";
  }

  return "UNKNOWN";
}

// ==================================================
// FAULT NAME
// ==================================================

String getFaultName() {

  switch (faultReason) {

    case NO_FAULT:
      return "NO FAULT";

    case CELL_IMBALANCE:
      return "CELL IMBALANCE";

    case OVERVOLTAGE:
      return "OVERVOLTAGE";

    case UNDERVOLTAGE:
      return "UNDERVOLTAGE";

    case SENSOR_ERROR:
      return "SENSOR FAULT";
  }

  return "UNKNOWN";
}

// ==================================================
// BLYNK FAULT CODE
// ==================================================

int getFaultCode() {

  switch (faultReason) {

    case NO_FAULT:
      return 0;

    case CELL_IMBALANCE:
      return 1;

    case OVERVOLTAGE:
      return 2;

    case UNDERVOLTAGE:
      return 3;

    case SENSOR_ERROR:
      return 4;
  }

  return 0;
}
 
