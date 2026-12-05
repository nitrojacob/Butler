# Butler Firmware Requirements

## Overview
Project Butler is a failsafe IoT actuator controller targeting ESP32 (`chip_esp32`) and ESP8266 (`chip_esp8266`), supporting:
- **Standalone Mode:** Local configuration and monitoring over the Wi-Fi SoftAP provisioning `sProbe` endpoint (e.g., via ButlerManager).
- **Network Mode:** Operation over local Wi-Fi with MQTT (`stateProbe`), SNTP time synchronization, and HTTPS FOTA updates.
- **Persistent Scheduling:** Cron schedules (`nvCron`) and logs (`nvLogRing`) stored in NVS flash across power cycles.

---

## Timekeeping

### REQ-TIME-01: 24-Hour RTC Mode
The external DS1307 RTC shall always be maintained in **24-hour mode** (bit 6 of register `0x02` cleared to `0`). Both reads and writes shall operate in 24-hour format (`00`–`23`).

### REQ-TIME-02: First-Boot RTC Configuration and Start
On first boot, firmware shall accurately configure the DS1307 RTC into the correct operating mode (24-hour mode, square-wave output disabled as configured) and ensure the RTC clock is started.

### REQ-TIME-03: Time Reference Priority (NTP / External Reference vs. RTC)
If a more accurate time reference than the DS1307 RTC is available (such as NTP/SNTP in Network Mode or an explicit time update via `time/set` in Standalone or Network Mode), that reference shall be used to set system time and update the RTC. Otherwise, valid RTC time shall be used to initialize system time on boot.

### REQ-TIME-04: Starting a Halted RTC on First Boot
Even if the DS1307 RTC is halted (`CH` bit 7 set to `1` in seconds register `0x00`, e.g., factory default or after backup battery loss), it shall be started on first boot. Halted or invalid register contents must not be loaded as valid system wall-clock time.

### REQ-TIME-05: Standalone and Explicit Time Persistence
When valid time (year `>= 2000`, i.e., `tm_year >= 100`) is set via `time/set` in Standalone or Network Mode, it shall be written to the DS1307 RTC immediately (not suppressed by same-day throttling) so that the updated time persists across power cycles.
