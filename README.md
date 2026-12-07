# E-Boat-Senior-Design-
# Electric Boat CAN-to-NMEA 2000 Hub

An ESP32-S3 based hub that joins an NMEA 2000 marine network and publishes electric-boat data (battery voltage and temperature) as standard NMEA 2000 messages, so it can be displayed on a marine chartplotter. Built as a senior design (capstone) project.

The repo contains the firmware for the hub, a battery-bus simulator used to test it without a physical battery pack, and a Python tool for capturing and decoding live CAN traffic.

## How it works

```
 Battery CAN frames          ESP32-S3 hub              NMEA 2000 network
 (11-bit IDs, 0x2F4/0x5F4)   (translate + retransmit)  (29-bit IDs, 250 kbit/s)
 ───────────────────────►  ─────────────────────────►  ───────────────────►  Chartplotter
        ▲                                                       │
        │                                                       ▼
 BMS simulator (ESP32-S3)                         SH-C31G USB-CAN sniffer + Python monitor
```

The hub is a compliant NMEA 2000 node: it claims its own source address (PGN 60928), answers ISO Requests (PGN 59904), and sends data PGNs with correctly assembled 29-bit CAN identifiers. The simulator stands in for the battery system by emitting the same style of CAN frames, so the whole receive, translate and retransmit pipeline can be tested on a bench.

## Hardware

| Part | Role |
|---|---|
| ESP32-S3 dev board with CAN transceiver (x2) | Node 1: hub. Node 2: battery simulator |
| USB-to-CAN adapter (SH-C31G, CANable 2.0 / slcan) | Sniffer connected to a laptop |
| Simrad GO XSE chartplotter | Displays the NMEA 2000 data |
| Laptop | Programming, serial monitor, CAN capture |

**Pin assignments (both ESP32-S3 nodes)**

| Signal | GPIO |
|---|---|
| CAN TX (TWAI) | 10 |
| CAN RX (TWAI) | 11 |

**NMEA 2000 Micro-C connector pinout**

| Pin | Signal |
|---|---|
| 1 | Shield |
| 2 | NET-S (+12 V) |
| 3 | NET-C (GND) |
| 4 | CAN-H |
| 5 | CAN-L |

The bus runs at **250 kbit/s**, as NMEA 2000 requires.

## Repository contents

| File | Description |
|---|---|
| `PGN_TransmitterReceiver_sketch.ino` | Hub firmware. Claims an address, answers ISO Requests, and transmits PGN 130312 (Temperature) once per second. Also prints TWAI driver status and bus alerts (ACK, error-passive, bus-off recovery). |
| `BMS_simulator.ino` | Battery simulator. Emits battery voltage/current and temperature CAN frames, and can optionally join the NMEA 2000 network itself. |
| `can_live_monitor.py` | Live CAN / NMEA 2000 monitor for slcan (LAWICEL) adapters. Decodes priority, PGN and source address, and logs every frame to CSV. |

## Setup

### Firmware (Arduino IDE)

1. Install the Arduino IDE and add ESP32 board support (Espressif's `esp32` package).
2. Arduino requires each sketch to live in a folder with the same name. Put each file in its own folder:
   - `PGN_TransmitterReceiver_sketch/PGN_TransmitterReceiver_sketch.ino`
   - `BMS_simulator/BMS_simulator.ino`
3. Open a sketch and set **Tools** to:
   - Board: **ESP32S3 Dev Module**
   - USB CDC On Boot: **Enabled**
   - Flash Size: **8MB**
   - PSRAM: **OPI PSRAM**
4. Select the board's COM port and upload. Repeat for the second board with the other sketch.

The sketches call `Serial.setTxTimeoutMs(0)` in `setup()`. This keeps the node running when no serial monitor is attached; without it, the USB-CDC print buffer can block the main loop.

### CAN monitor (Python)

Requires Python 3 and `pyserial`. From any folder:

```
pip install pyserial
```

## Usage

### Run the hub on a real NMEA 2000 network

1. Wire the hub's CAN-H / CAN-L to the network backbone (see the pinout above).
2. Power the hub and open the Arduino serial monitor at **115200 baud**. You should see `Address claim sent` followed by one `Queued temp value` line per second.
3. On the chartplotter, the hub appears as a new device and its temperature reading shows up in the data sources. The hub re-sends its address claim whenever the plotter asks, so the binding survives a plotter reboot.

### Run the simulator

By default the simulator sends only the battery frames on the bus, so anything that appears on the plotter must have come through the hub.

| Frame | CAN ID | Rate | Contents |
|---|---|---|---|
| Battery status | `0x2F4` (11-bit) | 200 ms | Pack voltage, 0.1 V per count (little-endian, bytes 0-1); current with a 4000 = 0 A offset (bytes 2-3). Cycles through idle, light and heavy load states every 30 s. |
| Temperature | `0x5F4` (11-bit) | 1 s | Temperature in byte 4 as raw minus 50 (deg C), sweeping 20 to 40 deg C. |

To let the simulator also join the NMEA 2000 network directly (source address `0x16`, device function Battery), set this at the top of `BMS_simulator.ino` and re-upload:

```cpp
const bool SEND_N2K = true;
```

In that mode it sends PGN 127508 (Battery Status) and PGN 130312 (Temperature), claims its address, and answers ISO Requests.

### Capture and decode CAN traffic

Plug in the SH-C31G adapter and close anything else using its COM port (only one program can hold it). In a terminal, `cd` into the repository folder that contains `can_live_monitor.py`, then run:

```
python can_live_monitor.py COM8 250 idle
```

Arguments are `[port] [bitrate_kbit] [label]`:

| Argument | Default | Meaning |
|---|---|---|
| `port` | `COM12` | Serial port of the adapter. Check Device Manager for yours. |
| `bitrate_kbit` | `250` | CAN bitrate in kbit/s |
| `label` | none | Optional tag added to the log file name |

The monitor prints each frame with its PGN, name, source address, priority and data bytes, and decodes PGN 130312 temperature values to degrees Celsius. Every frame is also written to `logs/capture_<timestamp>[_label].csv` (created next to the script) with the columns `elapsed_s, ext, can_id_hex, dlc, data_hex`. Press **Ctrl+C** to stop; it closes the CAN channel and prints a per-PGN frame count.

## NMEA 2000 messages

| PGN | Name | Used by |
|---|---|---|
| 60928 | ISO Address Claim | Hub, simulator (N2K mode) |
| 59904 | ISO Request | Received; triggers an address-claim reply |
| 130312 | Temperature | Hub, simulator (N2K mode) |
| 127508 | Battery Status | Simulator (N2K mode) |

The 29-bit CAN ID is built as `(priority << 26) | (PGN << 8) | source_address`. Temperatures are encoded as Kelvin x 100 in little-endian order.

## Status

**Working**
- Hub is a functioning NMEA 2000 node with address claiming and ISO Request handling.
- Temperature (PGN 130312) displays on the chartplotter, and the binding persists across a plotter reboot.
- Hub runs headless with no serial monitor attached.
- Live bus traffic captured and decoded with the Python monitor.
- Battery simulator emitting voltage, current and temperature frames.

**Planned**
- Full three-node pipeline: simulator to hub to chartplotter, with battery voltage shown on the plotter.
- PGN 126996 (Product Information) so the plotter shows a proper device name.

## Authors

Morgan State University senior design team: Marcus Bazemore II, Derrick Byron Cook II, Alyson Jones.
