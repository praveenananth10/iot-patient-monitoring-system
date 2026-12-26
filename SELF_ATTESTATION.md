# Self-Attestation Checklist — ElevanceSkills IoT Internship

**Intern Name:** Praveen Ananth K  
**Project Title:** Smart IoT Patient Risk Monitoring System (ESP32 + FreeRTOS + ThingsBoard)  
**Submission Target:** ElevanceSkills Final Portal Submission (One-Time)  
**Date:** December 26, 2026

---

## Mandatory Deliverables Checklist

- [x] **Integrated Wokwi Project (Tasks 1–6):** All six assigned tasks are implemented and demonstrated within one integrated ESP32 + FreeRTOS Wokwi simulation.
- [x] **Public Wokwi Simulation Link:** Verified in an Incognito browser window; opens without login and connects cleanly when running Play.
- [x] **Source & Configuration Files:** `sketch.ino`, `diagram.json`, and `libraries.txt` are included at the repository root.
- [x] **Token Security Check:** Real ThingsBoard Access Tokens have been scrubbed from the local/GitHub copy of `sketch.ino` and replaced with placeholders.
- [x] **Mandatory Documentation Files:**
  - [x] `README.md`
  - [x] `BUG_LOG.md`
  - [x] `ASSUMPTIONS.md`
  - [x] `SELF_ATTESTATION.md`
- [x] **Diagrams & Verification Screenshots:** 24 screenshots (including system architecture diagram, workflow diagram, dashboards, OLED outputs, and Serial Monitor logs for Tasks 1–6) are organized in `screenshots/`.
- [ ] **Public GitHub Repository:** Push all files and verify the repository URL in an Incognito browser window (no login required, all images rendering).
- [ ] **Complete Project Report (PDF):** Final PDF report assembled and uploaded/linked in the portal.

---

## Functional Verification Summary

- [x] **Task 1 (Core Sensing & FreeRTOS):** 8 FreeRTOS tasks, mutexes, binary semaphore, queues, 10 s WDT, and 7-page SSD1306 OLED verified.
- [x] **Task 2 (Dual-Role Cloud Monitoring):** Separate `Medical_Staff` and `Facility_Management` devices, dashboards, alarms, and 15-second rolling summaries verified.
- [x] **Task 3 (Medication Dosage Control):** RPC ramping (`2 mg/hr/s`) and safety hold above `80 mg/hr` requiring `confirmDosage` verified.
- [x] **Task 4 (Smart Bed Elevation):** Servo motor control (`0°–90°`), `AUTO`/`MANUAL` modes, and presets (`SLEEP`, `BREATH`, `EMERG`, `AUTO`) verified.
- [x] **Task 5 (Dynamic Adaptive Sampling):** Automatic `5 s` (abnormal) / `60 s` (normal) switching and `MANUAL` override (`5–60 s`) verified.
- [x] **Task 6 (Offline Fault Tolerance & Recovery):** `OFFLINE`/`DEGRADED` detection, up to 30-record buffering, exponential backoff (`2s–32s`), and `1.2 s` paced replay verified.

---

## Declaration

I hereby attest that the project work, firmware implementation, simulation setup, screenshots, and documentation submitted for the ElevanceSkills IoT Internship are my own work, completed and verified to the best of my knowledge prior to the one-time final submission.

**Name:** Praveen Ananth K  
**Date:** December 26, 2026
