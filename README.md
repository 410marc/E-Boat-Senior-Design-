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

This walks from a fresh Windows PC to a working bench setup. Do the steps in order. Each step ends with a **Check** so you know it worked before moving on. Commands are for Windows Command Prompt, and every command says which folder to run it from.

### 0. What you need

**Hardware**
- 2x ESP32-S3 boards with a CAN transceiver, plus 2x USB **data** cables (charge-only cables won't work)
- SH-C31G USB-to-CAN adapter and its USB cable
- Jumper wires, and 120 ohm resistors if your boards or adapter don't already terminate the bus
- Simrad GO XSE chartplotter and an NMEA 2000 backbone (only needed for the final end-to-end test in [Usage](#usage))

**Software** (installed in the steps below): Arduino IDE 2, the ESP32 board package, Python 3 with `pyserial`, and optionally Git.

### 1. Get the project files

**Option A: Git.** Open Command Prompt and run:

```
cd %USERPROFILE%\Documents
git clone <repo-url>
cd <repo-folder-name>
```

Replace `<repo-url>` with this repository's URL and `<repo-folder-name>` with the folder Git creates.

**Option B: ZIP.** On the GitHub page click **Code > Download ZIP**, then extract it.

**Check:** run `dir` from the repository folder. You should see `PGN_TransmitterReceiver_sketch.ino`, `BMS_simulator.ino` and `can_live_monitor.py`.

### 2. Put each sketch in its own folder

The Arduino IDE only opens a sketch whose folder has the same name as the `.ino` file. From the **repository folder** (the one containing the `.ino` files), run:

```
mkdir PGN_TransmitterReceiver_sketch
move PGN_TransmitterReceiver_sketch.ino PGN_TransmitterReceiver_sketch\
mkdir BMS_simulator
move BMS_simulator.ino BMS_simulator\
```

`can_live_monitor.py` stays where it is.

**Check:** each new folder contains exactly one `.ino` file.

### 3. Install the Arduino IDE and ESP32 support

1. Download **Arduino IDE 2** from [arduino.cc/en/software](https://www.arduino.cc/en/software) and install it with the default options.
2. Open it and go to **File > Preferences**. In **Additional boards manager URLs**, add:
   ```
   https://espressif.github.io/arduino-esp32/package_esp32_index.json
   ```
   Click **OK**.
3. Go to **Tools > Board > Boards Manager**, search for `esp32`, and install **esp32 by Espressif Systems**. This can take several minutes.

**Check:** **Tools > Board > esp32** lists **ESP32S3 Dev Module**.

### 4. Flash the hub (board 1)

1. Plug board 1 into the PC. If the board has two USB ports and no COM port appears, try the other port.
2. In the Arduino IDE, go to **File > Open** and open `PGN_TransmitterReceiver_sketch\PGN_TransmitterReceiver_sketch.ino`.
3. Under **Tools**, set:
   - Board: **ESP32S3 Dev Module**
   - USB CDC On Boot: **Enabled**
   - Flash Size: **8MB**
   - PSRAM: **OPI PSRAM**
4. Under **Tools > Port**, select the board's COM port. To work out which one it is, see [Finding your COM ports in Device Manager](#finding-your-com-ports-in-device-manager).
5. Click **Upload** (the right-arrow button) and wait for `Done uploading`.
6. Open **Tools > Serial Monitor** and set the baud rate (bottom right) to **115200**.

**Check:** the serial monitor shows:

```
TRANSMITTER starting
18EE0015
Address claim sent
TWAI driver started at 250 kbit/s on GPIO 10/11
```

After that you'll see a `Queued temp value:` line once per second. With the board alone on the bench, also expect `TX failed` or `error-passive` messages and eventually `Queue full`. That is normal, because no other node is acknowledging its frames yet. Label this board **HUB**.

If the upload fails or no port shows up, put the board in download mode: hold **BOOT**, tap **RESET**, release **BOOT**, then try the upload again.

The sketches call `Serial.setTxTimeoutMs(0)` in `setup()`. This keeps the node running when no serial monitor is attached; without it, the USB-CDC print buffer can block the main loop.

### 5. Flash the simulator (board 2)

Repeat step 4 with board 2, opening `BMS_simulator\BMS_simulator.ino` instead. Leave `SEND_N2K` as `false` for now.

**Check:** the serial monitor (115200 baud) shows `BMS Simulator starting`, then `Queued 0x2F4.` about five times per second, `Queued 0x5F4.` once per second, and `State: 1` after 30 seconds (then 2, then back to 0). As with the hub, a lone board will also show `Queue full` messages. Label this board **SIM**.

### 6. Wire the bench CAN bus

Unplug USB from both boards before wiring. Connect:

| From | To |
|---|---|
| HUB CAN-H | SIM CAN-H |
| HUB CAN-L | SIM CAN-L |
| HUB GND | SIM GND |

Connect the SH-C31G adapter's CAN-H and CAN-L (and GND) to the same pair of wires.

A CAN bus needs exactly two 120 ohm terminators, one at each physical end. Check whether your boards or adapter already include one (often a jumper or switch) before adding resistors. With everything unpowered, measure the resistance between CAN-H and CAN-L: about **60 ohms** means the termination is correct.

Power both boards from USB. If you later connect the hub to a real NMEA 2000 backbone, check your board's documentation before powering it from both USB and the backbone at once.

**Check:** both serial monitors stop showing `TX failed` and `Queue full`, and the hub prints `ACKed by another node - frame is on the bus`.

### 7. Install Python and pyserial

1. Download Python 3 from [python.org/downloads](https://www.python.org/downloads/) and install it. On the first screen, tick **Add python.exe to PATH**.
2. Open a **new** Command Prompt and run these (any folder works):

```
python --version
pip install pyserial
```

**Check:** `python --version` prints a version number and `pip` finishes without errors.

### 8. Capture the bus with the SH-C31G

1. Plug in the SH-C31G adapter.
2. Find the adapter's COM port (for example `COM8`) using [Finding your COM ports in Device Manager](#finding-your-com-ports-in-device-manager).
3. In Command Prompt, `cd` into the **repository folder** (the one containing `can_live_monitor.py`) and run:

```
python can_live_monitor.py COM8 250 bench
```

Replace `COM8` with your port.

**Check:** frames scroll by. With the hub and simulator both running you should see:
- `130312  Temperature` rows once per second from SA `21` (the hub's address, `0x15`), with a decoded value stepping from 20 to 40 C
- ` 2F4h` rows about five times per second and ` 5F4h` rows once per second (the simulator's 11-bit battery frames)

Press **Ctrl+C** to stop. A file named `logs\capture_<timestamp>_bench.csv` is created next to the script.

### Finding your COM ports in Device Manager

This setup uses three USB serial devices: the HUB board, the SIM board, and the SH-C31G adapter. Windows gives each one a COM port number, and you need to know which is which. The numbers differ from PC to PC, so don't copy anyone else's.

**Open Device Manager**

Right-click the **Start** button and choose **Device Manager**. (Alternatively, press **Win + X** and pick it from the menu, or type `Device Manager` into the Start search box.)

**Find the port**

1. In Device Manager, expand **Ports (COM & LPT)**. Note every entry already in the list.
2. Plug in **one** device. Within a few seconds a new entry appears, such as `USB Serial Device (COM6)`. The number in parentheses is the port. If nothing appears, click **Action > Scan for hardware changes**.
3. Write the port down, then unplug that device and repeat for the next one.

Plugging in one device at a time is the most reliable method. The ESP32-S3 boards and the SH-C31G adapter can all show up with similar generic names such as `USB Serial Device`, so the name alone won't tell you which is which.

Keep a record like this:

| Device | Port | Used for |
|---|---|---|
| HUB board | `COM_` | Arduino upload and serial monitor |
| SIM board | `COM_` | Arduino upload and serial monitor |
| SH-C31G adapter | `COM_` | `can_live_monitor.py` |

**Confirm what a port belongs to (optional)**

Right-click the entry, choose **Properties > Details**, and set the **Property** dropdown to **Hardware Ids**. An ESP32-S3 board using its native USB shows `VID_303A` (Espressif's vendor ID).

**Where to use the port numbers**
- Arduino IDE: **Tools > Port** lists the same `COM` numbers.
- Python monitor: pass the adapter's port as the first argument, for example `python can_live_monitor.py COM8 250`.

**Good to know**
- Port numbers can change if you plug a device into a different USB port. Recheck Device Manager after moving anything.
- Only one program can hold a port at a time. Close the Arduino serial monitor before uploading to that board, and close the Python monitor before using the adapter elsewhere.

**If nothing appears under Ports (COM & LPT)**
- Look for an **Other devices** or **Unknown device** entry with a yellow warning triangle. Right-click it and choose **Update driver > Search automatically for drivers**.
- Try a different USB cable (it must carry data) and a different USB port on the PC.
- For an ESP32-S3 board, put it in download mode: hold **BOOT**, tap **RESET**, then release **BOOT**. A new port should appear.
- For the SH-C31G, `can_live_monitor.py` needs the adapter to appear as a virtual COM port running slcan (LAWICEL) firmware. If it shows up under **Universal Serial Bus devices** instead of **Ports**, it is probably running different firmware and the monitor won't be able to talk to it.

### Troubleshooting

| Symptom | Likely cause and fix |
|---|---|
| No COM port when plugging in an ESP32 | Charge-only cable, wrong USB port on the board, or the board needs download mode (BOOT + RESET, see step 4) |
| Upload fails | Wrong board settings, or another program (such as an open serial monitor) is holding the port |
| Garbled text in the serial monitor | Baud rate is not set to 115200 |
| Hub keeps printing `TX failed` / `Queue full` | No other node is acknowledging. Check wiring, GND, termination and that both nodes run at 250 kbit/s |
| Monitor shows no frames | Wrong COM port, bitrate not 250, CAN-H and CAN-L swapped, or termination wrong (should read about 60 ohms) |
| Monitor says the port is busy | Another program is holding the adapter's COM port. Close it and retry |

Once all eight checks pass, continue to [Usage](#usage).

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
