# DeskBuddy

DeskBuddy is an ESP32-based desktop control panel for monitoring and managing a home server. It provides a local hardware interface to view system information, check Docker service status, and send management commands through MQTT.

The project combines embedded firmware with a separate Python backend running on the home server.

## Features

- **System monitoring:** Displays CPU and RAM usage, uptime, and other available server information.
- **Docker management:** Lists configured services and supports start, stop, restart, inspection, and container statistics.
- **Virtual machine management:** Supports stop, restart, and details requests for the configured server VM.
- **Hardware controls:** Uses a rotary encoder, a back button, and a touch input to navigate the interface.
- **Status feedback:** Displays server and service status, along with telemetry freshness information.
- **MQTT communication:** Exchanges telemetry and commands with the backend over MQTT.

## Hardware

The current hardware configuration includes:

- ESP32-S3 N16R8 development board
- 2.8-inch ST7789 TFT display
- Rotary encoder
- Back button
- TTP223 touch sensor
- 12-LED NeoPixel ring

## Technologies

- C++ and Arduino framework
- ESP32-S3
- MQTT
- Wi-Fi
- ST7789 display
- NeoPixel LEDs
- Python backend (maintained in a separate repository)

## System Architecture

DeskBuddy uses a client-server architecture:

1. The ESP32 connects to the local Wi-Fi network.
2. The firmware establishes an MQTT connection to the configured broker.
3. The Python backend monitors the server and publishes telemetry.
4. DeskBuddy receives telemetry and displays the available information.
5. When the user selects an operation, the ESP32 publishes an MQTT command.
6. The backend processes the command and performs the corresponding server operation.

The firmware and backend are maintained separately. This repository contains the ESP32 firmware only.

## Project Structure

| File | Description |
|---|---|
| `DeskBuddy.ino` | Main Arduino sketch and application entry point |
| `Config.h` | Main configuration definitions |
| `Config.local.h.example` | Example of the local configuration file |
| `Comunicaciones.ino` | Wi-Fi and MQTT communication handling |
| `Controles.ino` | User input and navigation logic |
| `Pantalla.ino` | TFT display rendering and interface |

Create your own `Config.local.h` from the example file and provide your local network and MQTT settings there. This file is intentionally excluded from version control.

## Requirements

- Arduino IDE 2.x
- ESP32 board package
- Required libraries for the project, including the display, NeoPixel, and MQTT dependencies
- ESP32-S3 N16R8 board

## Build Configuration

In Arduino IDE, select **ESP32S3 Dev Module** and use the following board settings:

| Setting | Value |
|---|---|
| Flash Mode | QIO |
| Flash Size | 16MB |
| Partition Scheme | `app3M_fat9M_16MB` |
| PSRAM | OPI |
| CPU Frequency | 240MHz |
| USB Mode | Hardware CDC and JTAG |

Before compiling, make sure that `Config.local.h` exists and contains the required local configuration values.

Open `DeskBuddy.ino` in Arduino IDE and compile the sketch.

## Project Status

The current firmware has been compiled and tested on the target hardware.

The TFT display, rotary encoder, touch input, navigation, MQTT communication, telemetry display, and supported server-management operations have been tested.

The project is being developed as a personal home-server monitoring and management interface.