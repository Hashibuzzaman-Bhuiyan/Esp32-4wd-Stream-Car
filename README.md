# ESP32 4WD Stream Car

A 4WD robot car built around an ESP32-CAM (AI-Thinker) module and an L298N motor driver — it streams live video and can be driven from any browser (computer or phone) on the same WiFi network via a built-in web control portal.

## Board used

ESP32-CAM (AI-Thinker)

## Components

| Component | Qty |
|---|---|
| ESP32-CAM (AI-Thinker, OV2640 camera) | 1 |
| L298N dual motor driver | 1 |
| DC gear motors | 4 |
| FTDI USB-to-serial adapter (for flashing) | 1 |
| Chassis, wheels, battery pack | 1 set |

## Wiring

| L298N Pin | ESP32-CAM GPIO | Role |
|---|---|---|
| IN1 | GPIO 12 | Left motor forward |
| IN2 | GPIO 13 | Left motor backward |
| IN3 | GPIO 14 | Right motor forward |
| IN4 | GPIO 15 | Right motor backward |
| GND | GND | Common ground |
| VCC (logic) | 5V | Logic supply |

The camera pins are the standard AI-Thinker OV2640 pinout and are wired internally on the module — no extra wiring needed for the camera itself.

## How it works

The firmware brings up the ESP32's camera driver and an HTTP server that serves both an MJPEG video stream and simple motion commands, so a phone or laptop browser becomes the remote control — no app install needed.

By default it starts its own WiFi Access Point:
- SSID: `ESP32-CAM-Robot`
- Password: `12345678`
- Control portal: `http://192.168.4.1`

It can instead be switched to Station (STA) mode to join your home WiFi — the controller device and the car just need to be on the **same network** either way.

## Setup

1. Wire the L298N to the ESP32-CAM per the table above.
2. In Arduino IDE, install ESP32 board support and select **AI Thinker ESP32-CAM**, partition scheme **Huge APP (3MB No OTA/1MB SPIFFS)**.
3. Open `ESP32_CAM_AI_Thinker_CODE/ESP32_CAM_AI_Thinker_CODE.ino`. If you want STA mode instead of the default AP, set:
   ```cpp
   const char* STA_SSID     = "YOUR_WIFI_NAME";
   const char* STA_PASSWORD = "YOUR_WIFI_PASSWORD";
   ```
4. Connect an FTDI adapter, ground GPIO0, and flash. Disconnect GPIO0 from GND and reset after flashing.
5. Connect your phone/computer to `ESP32-CAM-Robot` (or your home WiFi in STA mode) and browse to the printed IP to drive.

## Extensions

- Add PWM speed control instead of full-on/off motor driving
- Add an onboard ultrasonic sensor for auto-braking, similar to the Arduino "Smart Braking" car in this account's other repos
- Record video clips locally to an SD card in addition to live streaming

## Author

Hashibuzzaman Bhuiyan


## License

This project is licensed under the [PolyForm Strict License 1.0.0](LICENSE) -- viewable for noncommercial/personal use, but redistribution and derivative works are not permitted.

