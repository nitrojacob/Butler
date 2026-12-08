# Project Butler
![ESP8266 Build](https://github.com/niyogilabs/Butler/workflows/ESP8266_BUILD/badge.svg)
![ESP32 Build](https://github.com/niyogilabs/Butler/workflows/ESP32_BUILD/badge.svg)
![ESP8266 Tests](https://github.com/niyogilabs/Butler/workflows/ESP8266_TESTS/badge.svg)

Current IoT securty practices give devices full internet access through an IOT only VLAN. But these devices are not patched for vulnerabilities as frequently as most servers (or any linux machine) are patched. Most devices run some form fo RTOS with custom MQTT/TCP/IP stacks, which are not scrutinized that often for vulnerabilitites. So exposing these tiny devices directly to the internet is security vulnerability. Plus current devices have serious degradation of functionality if internet goes down.


Butler is an IoT device that adheres with fail safe IoT architecture (consisting of multiple butler devices, an iothub):
  * Full functionality of the device available if internet is available.
  * A subset of the functionality available, if the internet fails, but a local hub is available in the LAN.
  * Still limited functionality even if the hub/LAN also fails
  * Power resuming after power fail, with network down: Device moves to correct state if time source available. (RTC/Local NTP server/NTP)

In the fully hardened case, butler devices should have no internet access. They will connect to a vlan where a linux machine (named iothub) also listens. All internet access should be through this iothub machine (a raspberry pi with automatic updates enabled). The iothub acts as a firewall ensuring
   * Upstream cloud connection is secure
   * MQTT message formats and contents are screened

Unless otherwise specified, we assume a linux ubuntu 24.04 development environment.

## Features of Butler
* Stateful Execution - Traditional IOT devices have an event based behaviour. Events happen and the devices respond. If device misses the event due to power failure or internet failure, the device will be in the wrong state. Here we try to calculate the expected state at each instant and the calculated state is effected.
* Cron based on NVS Flash - Cron schedules are persistent across power cycles.
* Two modes of operation:
  * Standalone Mode: Configuration and monitoring over Provisioning Interface.
  * Network Mode: Configuration and monitoring over MQTT
* OTA - over the air firmware update handled through fota.c/h
* Meta Actuators - Through actuator.c/h you can define more complex functions that eg. produce PWM output.

## How to Build and flash
### ESP8266
Depends on ESP_8266_RTOS_SDK master/latest.

In the root folder of this repo, you can
* Clean: rm -rf build
* Config: cp chip_esp8266/sdkconfig .
* Build: make
* Flash: make flash
* Monitor: make monitor
* Configuring the project: make menuconfig

### ESP32
Depends on v6.0 of esp-idf master branch.
In the root folder of this repo, you can
  * Clean: rm -rf build
  * Set Target: idf.py set-target esp32
  * Config: cp chip_esp32/sdkconfig .
  * Build: idf.py build
  * Flash: idf.py flash
  * Monitor: idf.py monitor
  * Configuring: idf.py menuconfig

## How to flash using OTA
1. Make your changes.
2. make
3. cd www
4. cp ../build/butler.bin .
5. Start https server in current dir using command
   openssl s_server -WWW -key ../server_certs/ca_key.pem -cert ../server_certs/ca_cert.pem -port 8070
6. Send mqtt message butler/upgrade to the client to start the ota. (mqtt broker is iothub.local)
7. In case you forgot the passphrase for the certificate you need to generate a new certificate and key:
 a. cd ../server_certs
 b. openssl req -x509 -newkey rsa:2048 -keyout ca_key.pem -out ca_cert.pem -days 3660

## Configuring the Device
* Standalone Mode: [ButlerManager](https://github.com/nitrojacob/ButlerManager) Android app.  
* Network Mode: 
    * A set of python tools for interaction through MQTT is in tools directory.  
    * [ButlerManager](https://github.com/nitrojacob/ButlerManager) Android app.  
    * A web-ui is avialable at [ButlerWeb](https://github.com/nitrojacob/ButlerWeb). But is not very current and hence not recommended  

## Debug Builds
configUSE_TRACE_FACILITY (make menuconfig > Component config > FreeRTOS > Enable FreeRTOS trace facility) to dump stack utilization. Then the stack usage can be queries using the sysStat mqtt/provisioning/stateprobe endpoint.

## stateProbe Commands (endpoints)
Every stateProbe command is available over
1. Provisioning Interface
2. MQTT Interface
3. Serial Debug console (invoked through `make monitor`/`idf.py monitor`. Just type the command and press enter. No visual feedback when typing)
Available commands:
  * time/get - Read system time (ANSI C [asctime] time string. Like: `Mon Dec  7 18:51:43 2026`)
  * time/set - Set system time (and RTC if connected)
  * sysStat - Read thread stack statistics
  * plogRd - Read persistent Log circular buffer entries
  * version - Read the software version
  * cfgReset - Reset the NVS configuration (MQTT broker, NTP Server, OTA Host etc.)
  * nvCron/rd - Read all cron entries (Binary data automatically converted to integer)
  * nvCron/wr - Write all cron entries (Binary data: So not possible over UART)
  * butler/upgrade - Start FOTA upgrade. (After Late Init only. Device should be connected to network and FOTA host must be up.)

## Common Problems
### MQTT not connecting.
Most likely a mDNS resolution issue. See if you can ping from your laptop to the MQTT address.
If the MQTT broker is hosted locally on laptop do
sudo systemctl restart avahi-daemon

#### Mosquitto versions
Starting v2.x the behaviour of mosquitto server has drastically changed.
For legacy behaviour of unauthorized access create /etc/mosquitto/conf.d/iot.conf with following cofiguration
listener 1883
allow_anonymous true
then invoke mosquitto with mosquitto -c /etc/mosquitto/mosquitto.conf


### Issue with tty
Depending upon board you have to run 'make menuconfig' > 'Serial Flasher Config' > 'Default Serial Port' and change the value to /dev/ttyUSB0 or /dev/ttyACM0


### Issues faced with Over The Air (OTA) updates.
Many attempts were done (over 2 days effort) to get the OTA up and running. Primary issue was with the partition table csv.
The one that comes with SDK for two app had only 0x4000 NVS, which was insufficient for our application.
Then there were issues with partition alignment etc once NVS was made large enough.
At last https://docs.espressif.com/projects/esp8266-rtos-sdk/en/latest/api-guides/partition-tables.html came in handy,
and a correct partition table could be created as ./partition_two_ota_largeNVS.csv which solved all issues.
