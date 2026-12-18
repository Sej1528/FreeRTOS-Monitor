#include <Arduino.h>
#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include <math.h>

// ---------------- PIN DEFINITIONS ----------------
#define PIN_TEMP_ADC   34   // NTC sensor connected to ADC1_CH6
#define PIN_FAN_PWM    18   // PWM output (Green LED = Fan speed)
#define PIN_FAULT_LED  19   // Red LED = Watchdog Safe State

// ---------------- OLED SETUP ---------------------
#define SCREEN_WIDTH   128
#define SCREEN_HEIGHT  64
Adafruit_SSD1306 display(SCREEN_WIDTH, SCREEN_HEIGHT, &Wire, -1);

// ---------------- FREERTOS OBJECTS ---------------
QueueHandle_t tempQueue;       // Sends raw temperature from Sensor -> Control
SemaphoreHandle_t dataMutex;   // Protects shared system state struct

// Shared data structure protected by dataMutex
struct SystemData {
  float temperature;
  int fanDutyPercent;          // 0 - 100%
  bool faultActive;            // True if watchdog triggered safe state
};

SystemData sharedData = {25.0, 0, false};

// Software watchdog heartbeat timestamps (in ms)
volatile unsigned long sensorLastBeat = 0;
volatile unsigned long controlLastBeat = 0;
const unsigned long WDT_TIMEOUT_MS = 3000; // 3 seconds timeout

// ---------------- HELPER: NTC TO CELSIUS ---------
float readTemperatureCelsius() {
  int adcValue = analogRead(PIN_TEMP_ADC);
  // Protect against divide-by-zero at extreme ends
  if (adcValue <= 0) adcValue = 1;
  if (adcValue >= 4095) adcValue = 4094;

  // Wokwi NTC sensor Beta equation (Beta = 3950)
  const float BETA = 3950.0;
  float celsius = 1.0 / (log(1.0 / (4095.0 / adcValue - 1.0)) / BETA + 1.0 / 298.15) - 273.15;
  return celsius;
}

// ---------------- TASK 1: SENSOR TASK ------------
// Reads ADC every 500ms and sends temperature into tempQueue
void TaskSensor(void *pvParameters) {
  for (;;) {
    float temp = readTemperatureCelsius();

    // Send latest temperature to the queue (overwrite if full or wait 10 ticks)
    xQueueSend(tempQueue, &temp, pdMS_TO_TICKS(10));

    // Feed software watchdog
    sensorLastBeat = millis();

    vTaskDelay(pdMS_TO_TICKS(500));
  }
}

// ---------------- TASK 2: CONTROL TASK -----------
// Receives temp from queue, calculates PWM fan speed, updates sharedData
void TaskControl(void *pvParameters) {
  float currentTemp = 25.0;

  for (;;) {
    if (xQueueReceive(tempQueue, &currentTemp, pdMS_TO_TICKS(200)) == pdTRUE) {
      int fanPercent = 0;

      // Simple proportional fan curve
      if (currentTemp < 25.0) {
        fanPercent = 0;
      } else if (currentTemp >= 45.0) {
        fanPercent = 100;
      } else {
        fanPercent = (int)((currentTemp - 25.0) * 5.0); // 25°C=0%, 45°C=100%
      }

      // Take mutex before updating sharedData
      if (xSemaphoreTake(dataMutex, pdMS_TO_TICKS(100)) == pdTRUE) {
        sharedData.temperature = currentTemp;
        if (!sharedData.faultActive) {
          sharedData.fanDutyPercent = fanPercent;
          int pwmValue = map(fanPercent, 0, 100, 0, 255);
          analogWrite(PIN_FAN_PWM, pwmValue);
        }
        xSemaphoreGive(dataMutex);
      }
    }

    // Feed software watchdog
    controlLastBeat = millis();

    vTaskDelay(pdMS_TO_TICKS(100));
  }
}

// ---------------- TASK 3: OLED DISPLAY TASK ------
// Reads sharedData safely and updates I2C OLED every 500ms
void TaskDisplay(void *pvParameters) {
  SystemData localCopy;

  for (;;) {
    if (xSemaphoreTake(dataMutex, pdMS_TO_TICKS(100)) == pdTRUE) {
      localCopy = sharedData;
      xSemaphoreGive(dataMutex);
    }

    display.clearDisplay();
    display.setTextSize(1);
    display.setTextColor(SSD1306_WHITE);

    display.setCursor(0, 0);
    display.println("FreeRTOS Temp Monitor");
    display.drawLine(0, 10, 128, 10, SSD1306_WHITE);

    display.setTextSize(2);
    display.setCursor(0, 18);
    display.printf("%.1f C", localCopy.temperature);

    display.setTextSize(1);
    display.setCursor(0, 42);
    display.printf("Fan Speed: %d%%", localCopy.fanDutyPercent);

    display.setCursor(0, 54);
    if (localCopy.faultActive) {
      display.println("STATUS: FAULT (SAFE)");
    } else {
      display.println("STATUS: NORMAL");
    }

    display.display();
    vTaskDelay(pdMS_TO_TICKS(500));
  }
}

// ---------------- TASK 4: UART LOGGER TASK -------
// Prints structured telemetry to Serial Monitor every 1 second
void TaskLogger(void *pvParameters) {
  SystemData localCopy;

  for (;;) {
    if (xSemaphoreTake(dataMutex, pdMS_TO_TICKS(100)) == pdTRUE) {
      localCopy = sharedData;
      xSemaphoreGive(dataMutex);
    }

    Serial.printf("[LOG] Temp: %.2f C | Fan: %d%% | Fault: %s\n",
                  localCopy.temperature,
                  localCopy.fanDutyPercent,
                  localCopy.faultActive ? "YES (SAFE STATE)" : "NO");

    vTaskDelay(pdMS_TO_TICKS(1000));
  }
}

// ---------------- TASK 5: WATCHDOG TASK ----------
// Monitors task heartbeats and triggers Safe State if a task hangs
void TaskWatchdog(void *pvParameters) {
  for (;;) {
    unsigned long now = millis();
    bool sensorHung  = (now - sensorLastBeat)  > WDT_TIMEOUT_MS;
    bool controlHung = (now - controlLastBeat) > WDT_TIMEOUT_MS;

    if (sensorHung || controlHung) {
      if (xSemaphoreTake(dataMutex, pdMS_TO_TICKS(100)) == pdTRUE) {
        sharedData.faultActive = true;
        sharedData.fanDutyPercent = 100; // Safe state: full cooling
        xSemaphoreGive(dataMutex);
      }
      analogWrite(PIN_FAN_PWM, 255);     // Fan 100% ON
      digitalWrite(PIN_FAULT_LED, HIGH); // Red alarm LED ON
      Serial.println("[ALERT] WATCHDOG TRIGGERED! Entering Safe State.");
    }

    vTaskDelay(pdMS_TO_TICKS(500));
  }
}

// ---------------- SETUP & LOOP -------------------
void setup() {
  Serial.begin(115200);
  pinMode(PIN_FAN_PWM, OUTPUT);
  pinMode(PIN_FAULT_LED, OUTPUT);
  digitalWrite(PIN_FAULT_LED, LOW);

  // Initialize OLED
  if (!display.begin(SSD1306_SWITCHCAPVCC, 0x3C)) {
    Serial.println("SSD1306 allocation failed");
    for (;;);
  }
  display.clearDisplay();
  display.display();

  // Create Queue (holds up to 5 floats) and Mutex
  tempQueue = xQueueCreate(5, sizeof(float));
  dataMutex = xSemaphoreCreateMutex();

  // Initialize watchdog timestamps
  sensorLastBeat = millis();
  controlLastBeat = millis();

  // Create FreeRTOS Tasks
  xTaskCreate(TaskSensor,   "Sensor",   2048, NULL, 2, NULL);
  xTaskCreate(TaskControl,  "Control",  2048, NULL, 2, NULL);
  xTaskCreate(TaskDisplay,  "Display",  4096, NULL, 1, NULL);
  xTaskCreate(TaskLogger,   "Logger",   2048, NULL, 1, NULL);
  xTaskCreate(TaskWatchdog, "Watchdog", 2048, NULL, 3, NULL); // Highest priority

  Serial.println("FreeRTOS Temperature Monitor Started.");
}

void loop() {
  // FreeRTOS scheduler runs all tasks; loop() stays idle
  vTaskDelay(pdMS_TO_TICKS(1000));
}
