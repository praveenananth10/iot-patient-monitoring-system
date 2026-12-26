# Assumptions Document — Smart IoT Patient Risk Monitoring System

**Project:** ESP32 + FreeRTOS + ThingsBoard Cloud (EU) Patient Monitoring System  
**Author:** Praveen Ananth K  
**Last Updated:** December 26, 2026

This document outlines the technical, hardware, simulation, and cloud-platform assumptions made during the design and verification of Tasks 1–6.

## 1. Simulation & Hardware Assumptions
- **Simulated Environment:** All hardware components, wiring, and sensor readings are executed in **Wokwi** on an ESP32 rather than on physical clinical hardware.
- **Analog Vital Sign Simulation:** Because Wokwi does not include native clinical ECG, SpO₂, heart-rate, or blood-pressure sensors, four **potentiometers** (GPIO 34, 35, 32, 33) are mapped to simulate patient HR, SpO₂, BP, and ECG values.
- **Temperature Sensors:**
  - **DS18B20** (GPIO 16) represents patient body temperature with a `25–50 °C` filter range.
  - **DHT22** (GPIO 4) represents ward room temperature and humidity. Extreme slider values during testing (e.g., `75.10 °C`) are intentional simulation inputs used to trigger environmental alerts rather than realistic ward baselines.
- **Actuation & Indicators:**
  - The servo motor (GPIO 18) models mechanical hospital bed elevation (`0°–90°`).
  - The buzzer (GPIO 25) and red LED (GPIO 26) represent local bedside audio/visual alarms.
- **Non-Clinical Disclaimer:** This prototype is strictly for **educational and internship demonstration purposes** and is not certified or calibrated for real medical diagnosis or patient care.

## 2. Connectivity & Cloud Assumptions
- **Wi-Fi:** The simulation assumes Wokwi's virtual open network (`Wokwi-GUEST`) is available for outbound MQTT traffic.
- **Cloud Platform:** Telemetry, dashboards, alarms, and RPC commands rely on **ThingsBoard Cloud (EU)** (`eu.thingsboard.cloud`) remaining accessible and within free-tier rate limits.
- **Role-Based Isolation:** Because ThingsBoard Cloud mandates `v1/devices/me/telemetry` per device, role isolation assumes two separate ThingsBoard devices (`Medical_Staff` and `Facility_Management`) with independent MQTT sessions (`medicalClient` and `facilityClient`).
- **Token Handling for Evaluation:**
  - The **public GitHub copy** of `sketch.ino` intentionally uses placeholder Access Tokens for security.
  - The **live Wokwi project link** retains the active device tokens so evaluators can run the simulation immediately without logging in or editing code. Active tokens will only be rotated after evaluation is complete.

## 3. Firmware & Fault-Tolerance Assumptions
- **Offline Buffering:** The in-memory FreeRTOS buffer holds up to **30 records** while `OFFLINE` or `DEGRADED`. If an outage exceeds 30 buffered samples, older/overflow data cannot be retained indefinitely due to RAM constraints.
- **Simulated Fault Commands:** Network failures for Task 6 verification are triggered deterministically via Serial Monitor commands (`SIM OFFLINE WIFI`, `SIM OFFLINE MQTT`, `SIM ONLINE`).
- **Replay Pacing:** Buffered records are replayed at **1.2 s** intervals upon reconnection to avoid flooding ThingsBoard Cloud rate limits.
- **Safety Override Threshold:** Medication dosage ramping (`2 mg/hr/s`) enforces a safety hold above `80 mg/hr` assuming an authorized operator issues `confirmDosage` via ThingsBoard RPC.
