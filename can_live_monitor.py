"""
CAN / NMEA 2000 live monitor for the SH-C31G (slcan / LAWICEL adapter).

Talks LAWICEL directly over the serial port -- no python-can needed.
Decodes 29-bit extended IDs into NMEA 2000 priority / PGN / source address.

Every received frame is also written to a CSV log in a "logs" folder next to
this script, so captures can be replayed later (e.g. by the simulator ESP).

Usage:
    python can_live_monitor.py                    # COM12 @ 250k, log name: capture_<timestamp>.csv
    python can_live_monitor.py COM9               # different port
    python can_live_monitor.py COM8 250 idle      # adds a label: capture_<timestamp>_idle.csv

Ctrl+C stops cleanly (closes the CAN channel and the log file).
Only one program can hold the port -- close anything else using it first.
"""

import csv
import os
import serial
import sys
import time
from datetime import datetime

# LAWICEL nominal-bitrate command codes (Sx)
BITRATE_CMD = {
    10: "S0", 20: "S1", 50: "S2", 100: "S3", 125: "S4",
    250: "S5", 500: "S6", 750: "S7", 1000: "S8", 83: "S9",
}

# A few PGNs worth naming; extend as your project grows
PGN_NAMES = {
    126992: "System Time",
    127488: "Engine Parameters, Rapid",
    127489: "Engine Parameters, Dynamic",
    128267: "Water Depth",
    129025: "Position, Rapid Update",
    130306: "Wind Data",
    130312: "Temperature",
    130316: "Temperature, Extended Range",
}

LOG_DIR = os.path.join(os.path.dirname(os.path.abspath(__file__)), "logs")


def decode_j1939(can_id):
    """Split a 29-bit CAN ID into NMEA 2000 / J1939 fields."""
    sa = can_id & 0xFF
    ps = (can_id >> 8) & 0xFF
    pf = (can_id >> 16) & 0xFF
    dp = (can_id >> 24) & 0x01
    edp = (can_id >> 25) & 0x01
    priority = (can_id >> 26) & 0x07

    if pf < 240:  # PDU1: PS is a destination address, not part of the PGN
        pgn = (edp << 17) | (dp << 16) | (pf << 8)
        dest = ps
    else:         # PDU2: PS is a group extension, part of the PGN
        pgn = (edp << 17) | (dp << 16) | (pf << 8) | ps
        dest = None

    return priority, pgn, sa, dest


def parse_lawicel(rec):
    """Parse one LAWICEL record. Returns (extended, can_id, data_bytes) or None."""
    kind = rec[:1]
    if kind == "T":          # extended data frame
        can_id = int(rec[1:9], 16)
        dlc = int(rec[9:10], 16)
        payload = rec[10:10 + dlc * 2]
        ext = True
    elif kind == "t":        # standard data frame
        can_id = int(rec[1:4], 16)
        dlc = int(rec[4:5], 16)
        payload = rec[5:5 + dlc * 2]
        ext = False
    else:                    # r/R (remote), version, error, etc. -- skip
        return None
    data = bytes.fromhex(payload) if payload else b""
    return ext, can_id, data


def open_channel(ser, bitrate_kbit):
    cmd = BITRATE_CMD.get(bitrate_kbit)
    if cmd is None:
        raise ValueError(f"Unsupported bitrate {bitrate_kbit}k; "
                         f"choose from {sorted(BITRATE_CMD)}")
    # close, set bitrate, normal mode, auto-retransmit on, open
    for c in ["C", cmd, "M0", "A1", "O"]:
        ser.write((c + "\r").encode())
        time.sleep(0.2)
    ser.reset_input_buffer()


def open_log(label):
    """Create logs/capture_<timestamp>[_label].csv and return (file, writer, path)."""
    os.makedirs(LOG_DIR, exist_ok=True)
    stamp = datetime.now().strftime("%Y%m%d_%H%M%S")
    name = f"capture_{stamp}" + (f"_{label}" if label else "") + ".csv"
    path = os.path.join(LOG_DIR, name)
    f = open(path, "w", newline="")
    writer = csv.writer(f)
    # elapsed_s: seconds since capture start (replay uses this for timing)
    # ext: 1 = 29-bit extended ID, 0 = 11-bit standard ID (JK BMS frames are 0)
    writer.writerow(["elapsed_s", "ext", "can_id_hex", "dlc", "data_hex"])
    f.flush()
    return f, writer, path


def main():
    port = sys.argv[1] if len(sys.argv) > 1 else "COM12"
    bitrate = int(sys.argv[2]) if len(sys.argv) > 2 else 250
    label = sys.argv[3] if len(sys.argv) > 3 else ""

    print(f"Opening {port} at {bitrate} kbit/s (LAWICEL/slcan)...")
    try:
        ser = serial.Serial(port, 115200, timeout=0.2)
    except serial.SerialException as e:
        msg = str(e)
        if "Access is denied" in msg or "PermissionError" in msg:
            print(f"\n{port} is busy. Close whatever program is holding it and retry.")
        else:
            print(f"\nCould not open {port}: {e}")
        sys.exit(1)

    try:
        open_channel(ser, bitrate)
    except Exception as e:
        print(f"Failed to configure adapter: {e}")
        ser.close()
        sys.exit(1)

    log_file, log_writer, log_path = open_log(label)
    print(f"Logging to {log_path}")
    print("Listening. Press Ctrl+C to stop.\n")
    header = f"{'time':>8}  {'PGN':>6}  {'name':<22}  {'SA':>3}  {'pri':>3}  {'len':>3}  data / decoded"
    print(header)
    print("-" * len(header))

    start = time.time()
    count = 0
    per_pgn = {}
    buf = b""

    try:
        while True:
            chunk = ser.read(256)
            if not chunk:
                continue
            buf += chunk
            while b"\r" in buf:
                rec, buf = buf.split(b"\r", 1)
                if not rec:
                    continue
                parsed = parse_lawicel(rec.decode("ascii", "replace"))
                if parsed is None:
                    continue
                ext, can_id, data = parsed
                count += 1
                elapsed = time.time() - start

                # ---- write the raw frame to the log (flushed so Ctrl+C loses nothing)
                id_width = 8 if ext else 3
                log_writer.writerow([
                    f"{elapsed:.4f}",
                    1 if ext else 0,
                    f"{can_id:0{id_width}X}",
                    len(data),
                    data.hex(" ").upper(),
                ])
                log_file.flush()

                # ---- live display
                if ext:
                    pri, pgn, sa, dest = decode_j1939(can_id)
                    name = PGN_NAMES.get(pgn, "")
                    per_pgn[pgn] = per_pgn.get(pgn, 0) + 1
                    idstr, prstr, sastr = f"{pgn:6d}", f"{pri:3d}", f"{sa:3d}"
                else:
                    name = ""
                    per_pgn[can_id] = per_pgn.get(can_id, 0) + 1
                    idstr = f" {can_id:03X}h"
                    prstr, sastr = "  -", "  -"

                data_hex = " ".join(f"{b:02X}" for b in data)
                decoded = ""
                if ext and pgn == 130312 and len(data) >= 5:
                    raw = data[3] | (data[4] << 8)
                    temp_c = raw * 0.01 - 273.15
                    decoded = f"   -> {temp_c:.2f} C"
                print(f"{elapsed:8.1f}  {idstr}  {name:<22}  {sastr}  {prstr}  "
                      f"{len(data):3d}  {data_hex}{decoded}")
    except KeyboardInterrupt:
        pass
    finally:
        try:
            ser.write(b"C\r")   # close the CAN channel politely
            ser.close()
        except Exception:
            pass
        try:
            log_file.close()
        except Exception:
            pass
        dur = time.time() - start
        rate = count / dur if dur > 0 else 0
        print(f"\n\nStopped. {count} frames in {dur:.1f}s ({rate:.1f}/s).")
        print(f"Log saved: {log_path}")
        if per_pgn:
            print("By PGN/ID:")
            for key, n in sorted(per_pgn.items(), key=lambda kv: -kv[1]):
                label_name = PGN_NAMES.get(key, "")
                print(f"  {key:>8}  {label_name:<22}  {n}")


if __name__ == "__main__":
    main()
