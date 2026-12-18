# SolarWatch: IoT Solar Panel Monitoring System

**Author:** Muhammad Saad Naeem, Robotics Engineering
**Date:** December 2026

## 1. Abstract

SolarWatch is a low-cost system that monitors a solar panel in real time. An ESP32-S3 microcontroller reads sunlight intensity, panel voltage, current and temperature. From these it calculates power, energy and (optionally) efficiency. The readings are uploaded over Wi-Fi to the ThingSpeak cloud for live graphs, can be streamed over Bluetooth Low Energy (BLE) to a nearby device, and are shown on a custom web dashboard.

## 2. Objectives

- Measure the electrical output of a solar panel continuously.
- Measure the conditions that affect it: sunlight and panel temperature.
- Store and display the data remotely, with no cables to a computer.
- Build the system from low-cost, widely available parts.

## 3. Hardware

| Component | Purpose | Interface |
|---|---|---|
| ESP32-S3 | Main controller, Wi-Fi and BLE | n/a |
| INA219 | Panel voltage and current | I2C |
| BH1750 | Light intensity (lux) | I2C |
| DS18B20 (waterproof probe) | Panel temperature | 1-Wire |
| Solar panel and load | Source being measured | n/a |

### Pin connections

| Signal | ESP32-S3 pin |
|---|---|
| I2C SDA (INA219, BH1750) | GPIO 1 |
| I2C SCL (INA219, BH1750) | GPIO 2 |
| DS18B20 data | GPIO 4 (4.7 kΩ resistor from data to 3.3 V) |

The INA219 is connected in series with the panel and load. The power supply, sensors and ESP32 must share a common ground.

## 4. How it works

1. Every **1 second** the ESP32 reads all sensors.
2. It calculates:
   - **Power (mW)** = voltage (V) × current (mA)
   - **Energy (mWh)** = the sum of power × elapsed time
   - **Efficiency (%)** = electrical output ÷ estimated sunlight power on the panel, using lux ÷ 120 as an approximate W/m² for sunlight. This is only calculated when the panel area is set in the code.
3. Every **20 seconds** the values are uploaded to ThingSpeak (the free plan needs at least 15 seconds).
4. If Bluetooth is connected, the same readings are also sent to the phone or computer once per second.
5. If a sensor is missing, the system keeps running with the sensors it has. If Wi-Fi drops, it reconnects automatically.

### ThingSpeak channel fields

| Field | Quantity |
|---|---|
| 1 | Light (lux) |
| 2 | Voltage (V) |
| 3 | Current (mA) |
| 4 | Power (mW) |
| 5 | Temperature (°C) |
| 6 | Energy (mWh) |
| 7 | Efficiency (%) |

## 5. Software and setup

1. Install **Arduino IDE** and the ESP32 board package.
2. Install the libraries: Adafruit INA219, BH1750, OneWire and DallasTemperature.
3. Create a free ThingSpeak channel with the seven fields above and copy its **Write API Key**.
4. Open `ESP32_Solar_IoT.ino` and enter your Wi-Fi name (2.4 GHz only), password and the Write API Key.
5. Choose the ESP32-S3 board, upload, and open Serial Monitor at **115200**. `ThingSpeak: HTTP 200` means data is being uploaded.
6. If you see "Sketch too big", set **Tools → Partition Scheme → Huge APP**.

> **Security:** never publish your real Wi-Fi password or API key. This repository contains placeholders only.

## 6. Results

*(Replace the example row with your own measurements and add screenshots of your ThingSpeak graphs.)*

| Time | Light (lux) | Voltage (V) | Current (mA) | Power (mW) | Temp (°C) |
|---|---|---|---|---|---|
| e.g. 12:00 | | | | | |

Screenshot of the live graphs: `images/thingspeak_graphs.png`
Photo of the hardware: `images/hardware.jpg`

## 7. Limitations

- The efficiency value is an estimate, because converting lux to W/m² is approximate.
- The BH1750 is not a calibrated solar irradiance meter.
- The free ThingSpeak plan limits uploads to one every 15 seconds.
- The INA219 measures up to about 3.2 A with its standard shunt.

## 8. Future work

- Use a calibrated pyranometer or reference cell for accurate efficiency.
- Add a battery and charge-controller monitor.
- Send alerts when output drops (dirty or shaded panel).
- Store long-term data and compare days and seasons.

## 9. Conclusion

SolarWatch shows that a low-cost ESP32-based system can monitor a solar panel's output and operating conditions in real time and make the data available anywhere through the cloud.
