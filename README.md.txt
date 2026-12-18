# FreeRTOS Temperature Monitor (ESP32)

A mini FreeRTOS project on ESP32 tested in Wokwi. It reads temperature from an NTC sensor, controls a PWM fan (green LED), shows status on an OLED display, prints logs to Serial, and turns on a safe state (red LED + 100% fan) if a task stops responding.

## What It Does
- **Sensor Task:** Reads ADC temperature and sends it via a FreeRTOS queue (`tempQueue`).
- **Control Task:** Adjusts PWM fan speed based on temperature and updates shared data under a mutex (`dataMutex`).
- **Display Task:** Shows temperature, fan %, and status on an I2C SSD1306 OLED.
- **Logger Task:** Prints status messages over UART.
- **Watchdog Task:** Checks task heartbeats and triggers safe mode if a task hangs.

## Pin Connections
| Part | Pin | ESP32 Pin |
| :--- | :--- | :--- |
| OLED (I2C) | SDA / SCL | GPIO 21 / GPIO 22 |
| NTC Sensor | OUT | GPIO 34 |
| Fan LED (Green) | + (via 220Ω) | GPIO 18 |
| Fault LED (Red) | + (via 220Ω) | GPIO 19 |

## How to Run in Wokwi
1. Open an **ESP32** project in Wokwi.
2. Install `Adafruit SSD1306` and `Adafruit GFX Library`.
3. Paste `sketch.ino` and `diagram.json`, then click **Start Simulation**.
4. Drag the NTC temperature slider to test fan speed changes.

## Future Improvements
- Add proper hysteresis so fan speed doesn't flicker near thresholds.
- Use ESP32 hardware task watchdog (`esp_task_wdt`) and a reset/acknowledge button.