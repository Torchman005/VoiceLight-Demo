# VoiceLight Demo

An ESP32-S3 offline voice-controlled physical light-switch prototype. This repository contains the currently tested firmware source for the microphone, wake-word/command recognition, SG90 servo, MAX98357A audio prompts, and BLE phone control.

## Current behavior

- Wake word: “嗨，乐鑫” (ESP-SR WakeNet model `wn9_hilexin`)
- Voice commands: “开灯” and “关灯” (ESP-SR Chinese MultiNet)
- BLE device name: `VoiceLight`
- BLE service `FFF0`, write characteristic `FFF1`
- Write one byte: ASCII `1` to open, ASCII `0` to close
- Plays a short startup tone and a different wake acknowledgement tone. These are tones, not spoken Chinese responses.
- Voice and BLE commands share a queue so they cannot drive the servo simultaneously.
- Drives the servo for a timed movement and reverse return. Values were tuned on one physical unit; they are not angle feedback and may need calibration on another servo.

## Phone test

Use a BLE GATT client app such as nRF Connect for Mobile:

1. Scan and connect to `VoiceLight`.
2. Open service `FFF0` and its characteristic `FFF1`.
3. Write one byte with response: hex `31` means open; hex `30` means close.
4. Watch the servo unloaded during the first tests.

This is local BLE control while the phone is nearby, not internet remote control. The first firmware has no BLE pairing or authentication; use it only in a trusted nearby environment.

## Pin map

| Device | Pin | ESP32-S3 |
| --- | --- | --- |
| INMP441 | SCK | GPIO5 |
| INMP441 | WS | GPIO6 |
| INMP441 | SD | GPIO7 |
| INMP441 | VDD / GND | 3V3 / GND |
| SG90 | Signal | GPIO4 |
| MAX98357A | BCLK | GPIO15 |
| MAX98357A | LRC | GPIO16 |
| MAX98357A | DIN | GPIO17 |
| MAX98357A | VIN / GND | 3V3 / GND (current tested setup) |
| Speaker | SPK+ / SPK- | Connect only across the amplifier speaker outputs; neither speaker lead goes to GND |

Power the SG90 from a suitable separate 5 V supply. Connect that supply ground to ESP32 GND. Do not feed the servo supply into the ESP32 3V3 pin. Check your exact development-board pin labels before wiring.

## Build

Requires ESP-IDF 6.1.1, ESP32-S3 target, and network access on the first dependency resolve.

```powershell
idf.py set-target esp32s3
idf.py build
idf.py -p COMx flash monitor
```

The `espressif/esp-sr` component is declared in `main/idf_component.yml`. The project uses a custom partition table with a model partition; ESP-SR model assets are provided by the component build.

## Calibration and safety

- Keep the servo unloaded while adjusting its timed motion.
- Keep the speaker at a comfortable distance during first power-up.
- Confirm the board's actual 3V3, GND, and GPIO labels before connecting anything.
- This is a prototype for an external mechanical actuator. Do not connect it to exposed mains wiring.
