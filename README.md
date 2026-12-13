# Digital Spirometry System

An ESP32-based digital spirometry prototype designed for respiratory airflow measurement, lung function parameter estimation, and real-time monitoring.

## Project Overview

This project focuses on developing a low-cost digital spirometry system using an ESP32 microcontroller and an airflow sensor. The system measures airflow pulses, estimates respiratory parameters, and displays the measurements through an OLED display and a web-based interface.

## Hardware Components

- ESP32 DevKit V1
- YF-S401 Airflow Sensor
- MAX9814 Microphone Module
- SSD1306 OLED Display
- Green LED and Red LED
- Buzzer
- Push Button
- Slide Switch

## Measured Parameters

- Forced Vital Capacity (FVC) – estimated exhaled volume
- FEV1 – estimated volume at one second
- Peak Expiratory Flow (PEF)
- Real-time airflow and volume measurements

## Key Features

- Interrupt-based airflow pulse counting
- Sensor calibration
- Real-time respiratory measurement
- OLED display
- Web-based monitoring
- Respiratory test quality checks
- Data output through Serial Monitor

## Technology Stack

- Embedded C/C++
- Arduino IDE
- ESP32
- Sensor interfacing
- Web-based visualization

## Project Status

Prototype development and testing.

## Disclaimer

This is an educational biomedical engineering prototype and is not a certified medical device. Measurements are not intended for clinical diagnosis.

## Author

Shahana K
