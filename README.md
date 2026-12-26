# Smart IoT Patient Risk Monitoring System

![Platform](https://img.shields.io/badge/Platform-ESP32-blue)
![RTOS](https://img.shields.io/badge/RTOS-FreeRTOS-orange)
![Cloud](https://img.shields.io/badge/Cloud-ThingsBoard_EU-1F77B4)
![Simulator](https://img.shields.io/badge/Simulator-Wokwi-brightgreen)
![Language](https://img.shields.io/badge/Language-C%2B%2B_%2F_Arduino-00599C)

An integrated **ESP32-based IoT Patient Monitoring System** powered by **FreeRTOS** and simulated in **Wokwi**, featuring dual direct-MQTT connections to **ThingsBoard Cloud (EU)** for role-based monitoring, automated alerting, dynamic sampling, remote RPC control, and offline fault tolerance.

- **Live Wokwi Simulation:** [https://wokwi.com/projects/484118327176181761](https://wokwi.com/projects/484118327176181761)
- **Cloud Platform:** ThingsBoard Cloud EU (`eu.thingsboard.cloud`)
- **Internship:** ElevanceSkills — IoT Domain (Tasks 1–6)
- **Author:** Praveen Ananth K

---

## Table of Contents

- [Project Overview](#project-overview)
- [Hardware & Pin Mapping](#hardware--pin-mapping)
- [System Architecture & Workflow](#system-architecture--workflow)
- [Repository Structure](#repository-structure)
- [Verification & Screenshots](#verification--screenshots)
- [Setup & Testing Instructions](#setup--testing-instructions)
- [Documentation & Compliance](#documentation--compliance)

---

## Project Overview

This project combines six progressive IoT engineering tasks into a single integrated Wokwi simulation:

| Task | Module | Key Implementation Details |
| :--- | :--- | :--- |
| **Task 1** | Core Sensing & FreeRTOS | 8 concurrent FreeRTOS tasks synchronized with mutexes, binary semaphore, queues, and a 10 s Watchdog Timer (WDT); 7-page SSD1306 OLED status display. |
| **Task 2** | Dual-Role Cloud Monitoring | Two independent MQTT clients (`medicalClient` and `facilityClient`) authenticated with separate device Access Tokens for role isolation (`Medical_Staff` vs. `Facility_Management`), 15 s rolling summaries, and alert status feeds. |
| **Task 3** | Medication Dosage Control | Remote dosage ramping (`2 mg/hr/s`) via ThingsBoard RPC with a safety hold above `80 mg/hr` requiring explicit `confirmDosage` confirmation. |
| **Task 4** | Smart Bed Elevation Control | Servo motor actuation (`0°–90°`) supporting `AUTO`/`MANUAL` modes and preset transitions (`SLEEP`, `BREATH`, `EMERG`, `AUTO`). |
| **Task 5** | Dynamic Adaptive Sampling | Automatic switching between `5 s` (abnormal vitals) and `60 s` (normal vitals) in `AUTO` mode, plus `MANUAL` override (`5–60 s`). |
| **Task 6** | Offline Fault Tolerance | Detects Wi-Fi/MQTT disconnects (`OFFLINE` / `DEGRADED`), triggers local buzzer/OLED fault alerts, buffers up to **30 records**, retries with exponential backoff (`2s–32s`), and replays buffered data (`1.2 s` pacing) on reconnect. |

---

## Hardware & Pin Mapping

| Component | ESP32 Pin | Simulated Purpose |
| :--- | :--- | :--- |
| **Potentiometers (×4)** | GPIO `34`, `35`, `32`, `33` | Patient HR, SpO₂, BP, and ECG analog inputs |
| **DS18B20** | GPIO `16` | Patient body temperature (`25–50 °C` filter range) |
| **DHT22** | GPIO `4` | Ward room temperature and humidity |
| **Servo Motor** | GPIO `18` | Hospital bed elevation (`0°–90°`) |
| **Buzzer** | GPIO `25` | Local audio alarm indicator |
| **Red LED** | GPIO `26` | Local visual alert indicator |
| **SSD1306 OLED** | I²C | 7-page local bedside telemetry and fault status display |

---

## System Architecture & Workflow

| System Architecture | Operational Workflow |
| :---: | :---: |
| ![System Architecture Diagram](screenshots/system_architecture_aiagram.jpeg) | ![Workflow Diagram](screenshots/workflow_diagram.jpeg) |

---

## Repository Structure

```text
iot-patient-monitoring-system/
├── sketch.ino              # Integrated ESP32 + FreeRTOS firmware (tokens scrubbed)
├── diagram.json            # Wokwi circuit schematic definition
├── libraries.txt           # Required Wokwi/Arduino library list
├── README.md               # Project documentation & verification index
├── BUG_LOG.md              # Logged issues, root causes, and resolutions
├── ASSUMPTIONS.md          # Hardware, simulation, and cloud assumptions
├── SELF_ATTESTATION.md     # Final submission self-attestation checklist
└── screenshots/            # 24 diagrams, dashboard captures, and Serial logs
```

---

## Verification & Screenshots

### Task 1 — Circuit, OLED & Initial MQTT
| Wokwi Circuit | OLED Output | MQTT Log |
| :---: | :---: | :---: |
| ![Wokwi Circuit](screenshots/wokwi_circuit_task_1.jpeg) | ![OLED Output](screenshots/task1_oled_output.jpeg) | ![MQTT Log](screenshots/mqtt_task1.jpeg) |

### Task 2 — Dual-Role Dashboards, Active Devices & Alarms
| Active Devices | Medical Staff Dashboard |
| :---: | :---: |
| ![Active Devices](screenshots/Device_activestatus_task_2.jpeg) | ![Medical Staff Dashboard](screenshots/Medical_staff_dashboard_task2.jpeg) |

| Facility Management Dashboard | Alarm Feed |
| :---: | :---: |
| ![Facility Management Dashboard](screenshots/Facility_dashboard_task_2.jpeg) | ![Alarm Feed](screenshots/alarm_task2.jpeg) |

### Task 3 — Medication Dosage Control & Safety Alerts
| Task 3 Dashboard | Dosage Alert Circuit |
| :---: | :---: |
| ![Task 3 Dashboard](screenshots/Dashboard_task3.jpeg) | ![Dosage Alert](screenshots/Dosage_alert_task3.jpeg) |

| OLED Safety Alert | Serial Monitor Output |
| :---: | :---: |
| ![OLED Alert](screenshots/Oled_alert_task3.jpeg) | ![Serial Monitor Output](screenshots/serialmonitor_output_task3.jpeg) |

### Task 4 — Smart Bed Elevation Control
| Task 4 Circuit | Task 4 Dashboard |
| :---: | :---: |
| ![Task 4 Circuit](screenshots/task4_circuit.jpeg) | ![Task 4 Dashboard](screenshots/dashboard_task4.jpeg) |

| Task 4 OLED | Task 4 Serial Monitor |
| :---: | :---: |
| ![Task 4 OLED](screenshots/oled_output_task4.jpeg) | ![Task 4 Serial Monitor](screenshots/serialmoniter_task4.jpeg) |

### Task 5 — Dynamic Adaptive Sampling
| Auto Mode (`5 s` / `60 s`) | Manual Mode Override |
| :---: | :---: |
| ![Task 5 Auto Mode](screenshots/automode_task5.jpeg) | ![Task 5 Manual Mode](screenshots/manualmode_out_task5.jpeg) |

| Task 5 Dashboard | Task 5 Serial Monitor |
| :---: | :---: |
| ![Task 5 Dashboard](screenshots/dashboard_task5.jpeg) | ![Task 5 Serial Monitor](screenshots/serialmonitor_task5.jpeg) |

### Task 6 — Offline Fault Tolerance & Dual-MQTT Sync
| Backoff & Buffered Sync | Dual-Device Publish | Recovery Log |
| :---: | :---: | :---: |
| ![Backoff and Sync](screenshots/serialmonitor_backoff_sync_task6.jpeg) | ![Dual Publish](screenshots/serialmonitor_dual_publish_task6.jpeg) | ![Recovery](screenshots/serialmonitor_recovery_task.jpeg) |

---

## Setup & Testing Instructions

### Run Live Simulation
1. Open the **Live Wokwi Simulation** link at the top of this README (no login required).
2. Click **Play** to connect automatically to `Wokwi-GUEST` Wi-Fi and ThingsBoard Cloud (EU).

### Run Your Own Copy
1. Import `sketch.ino`, `diagram.json`, and `libraries.txt` into a new Wokwi ESP32 project.
2. Replace the placeholder tokens in `sketch.ino` with your own ThingsBoard device Access Tokens:
   ```cpp
   const char* TB_MEDICAL_TOKEN  = "YOUR_MEDICAL_STAFF_ACCESS_TOKEN";
   const char* TB_FACILITY_TOKEN = "YOUR_FACILITY_MANAGEMENT_ACCESS_TOKEN";
   ```
   > **Security Note:** Real device Access Tokens are intentionally scrubbed from this public repository. Active tokens remain strictly inside the live Wokwi browser project for evaluation.

### Task 6 Fault-Injection Commands (Serial Monitor)
| Command | Action |
| :--- | :--- |
| `SIM OFFLINE WIFI` | Simulates a Wi-Fi disconnect and triggers offline buffering |
| `SIM OFFLINE MQTT` | Simulates an MQTT broker disconnect with exponential backoff |
| `SIM ONLINE` | Restores connectivity and replays buffered records (`1.2 s` pacing) |

---

## Documentation & Compliance

- [`BUG_LOG.md`](BUG_LOG.md) — Key issues encountered during development and how they were resolved.
- [`ASSUMPTIONS.md`](ASSUMPTIONS.md) — Simulation, hardware, networking, and security assumptions.
- [`SELF_ATTESTATION.md`](SELF_ATTESTATION.md) — Final ElevanceSkills submission checklist and declaration.

