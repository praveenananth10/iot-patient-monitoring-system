# Bug Log — Smart IoT Patient Risk Monitoring System

**Project:** ESP32 + FreeRTOS + ThingsBoard Cloud (EU) Patient Monitoring System  
**Author:** Praveen Ananth K  
**Last Updated:** December 26, 2026

This log documents the key technical, simulation, and documentation issues encountered across Tasks 1–6 and how each was resolved.

| ID | Task / Area | Issue Description | Root Cause | Resolution | Status |
| :--- | :--- | :--- | :--- | :--- | :--- |
| BUG-01 | Task 2 — MQTT Role Isolation | ThingsBoard Cloud requires every device to publish to the fixed topic `v1/devices/me/telemetry`, which initially made a single MQTT client mix medical and facility data. | Single-session publishing could not isolate `Medical_Staff` and `Facility_Management` telemetry streams. | Implemented two independent MQTT client instances (`medicalClient` and `facilityClient`) authenticated with separate device Access Tokens. | Resolved |
| BUG-02 | Task 2 / GitHub Security | Real ThingsBoard Access Tokens were present in the local exported `sketch.ino`, risking accidental exposure in a public GitHub repository. | Wokwi requires live tokens in the browser simulation to connect directly to ThingsBoard Cloud (EU). | Scrubbed both real tokens from the local/GitHub copy of `sketch.ino` using placeholders (`YOUR_MEDICAL_STAFF_ACCESS_TOKEN`, `YOUR_FACILITY_MANAGEMENT_ACCESS_TOKEN`) while keeping active tokens in the live Wokwi project for evaluation. | Resolved |
| BUG-03 | Task 6 — Serial Output Consistency | Earlier single-client logs printed `MQTT CONNECTED!` and `MQTT: All data published` before dual-client migration, creating inconsistent output wording. | Output format had not yet been updated across all reconnect code paths. | Updated logging to clearly indicate dual-device publishing (`TB: Published to Medical_Staff & Facility_Management`) and buffered replay (`[SYNC] Replayed #...`). | Resolved |
| BUG-04 | Task 6 — Simulated Sensor Spike | During one offline-recovery test capture (`serialmonitor_dual_publish_task6`), the DHT22 room temperature read `75.10 C`, which is unrealistic for a hospital ward. | Slider was pushed to an extreme value while testing alerts in Wokwi. | Documented the test artifact and captured a realistic baseline recovery log (`Room: 24.00 C`) in `serialmonitor_backoff_sync_task6`. | Resolved |
| BUG-05 | Local Project Organization | Extracting `sketch.ino` after opening it in Arduino IDE wrapped it inside a `sketch/` subfolder instead of the repository root. | Arduino IDE auto-creates a matching parent folder when opening standalone `.ino` files. | Moved `sketch.ino` up one level to `iot-patient-monitoring-system/` and deleted the empty `sketch/` folder. | Resolved |
| BUG-06 | Documentation / Assets | Minor typos appeared in early screenshot filenames (`system_architecture_aiagram`, `serialmoniter_task4`, `serialmonitor_recovery_task`). | Manual renaming after capturing 24 screenshots. | Aligned `README.md` image links to match the exact filenames in `screenshots/` so all assets render properly on GitHub. | Resolved |
