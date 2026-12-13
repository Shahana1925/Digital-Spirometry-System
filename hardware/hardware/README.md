# Hardware Components

The Digital Spirometry System is developed using the following components:

| Component | Purpose |
|---|---|
| ESP32 DevKit V1 | Main microcontroller |
| YF-S401 Flow Sensor | Measures airflow |
| MAX9814 Microphone | Detects breathing-related sound activity |
| SSD1306 OLED Display | Displays spirometry readings |
| LEDs | Visual status indication |
| Buzzer | Audio feedback |
| Push Button | User input |
| Power Supply | Powers the system |

## Working Principle

The YF-S401 airflow sensor measures airflow during forced expiration. The ESP32 processes the sensor readings to estimate respiratory parameters such as:

- Forced Vital Capacity (FVC)
- Forced Expiratory Volume in 1 second (FEV1)
- Peak Expiratory Flow (PEF)

The processed readings are displayed on an OLED screen and through a web-based dashboard.

**Note:** This is an academic prototype and has not been clinically validated. The measurements are not intended for medical diagnosis.
