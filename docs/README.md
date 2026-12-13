# Project Working Principle

## Overview

The Digital Spirometry System is an ESP32-based prototype designed to measure and monitor respiratory airflow parameters.

## Working Process

1. **Airflow Input:** The user blows into the spirometer through the airflow sensor.
2. **Flow Measurement:** The YF-S401 sensor generates pulses corresponding to airflow.
3. **Data Processing:** The ESP32 processes the sensor signals and estimates respiratory parameters.
4. **Parameter Estimation:** The system estimates:
   - Forced Vital Capacity (FVC)
   - Forced Expiratory Volume in 1 second (FEV1)
   - Peak Expiratory Flow (PEF)
5. **Data Display:** Results are displayed on the OLED screen.
6. **Web Dashboard:** The ESP32 hosts a web interface to visualize readings and test information.

## System Components

- ESP32 DevKit V1
- YF-S401 Airflow Sensor
- MAX9814 Microphone (optional)
- SSD1306 OLED Display
- LED indicators and buzzer

## Note

This is an academic prototype. Its measurements are estimates and have not been clinically validated. It is not intended for medical diagnosis.
