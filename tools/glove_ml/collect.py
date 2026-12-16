#!/usr/bin/env python3
"""Record labeled glove data for train.py.

    python3 tools/glove_ml/collect.py --person alex --session 1
    python3 tools/glove_ml/collect.py --person alex --session 2 --letters OP

The glove must be plugged in over USB and in ASL keyboard mode. The script
calibrates the glove for the person wearing it, then asks for each letter:
form it, press Enter, and hold it for 5 s while moving the wrist a little.
Rows are saved to tools/glove_ml/data/<person>_s<session>.csv.
"""
import argparse
import csv
import glob
import os
import sys
import time

import serial

LETTERS = "ABCDEFGHIKLOPQRTVWXY"   # S left out: it overlaps E and X
REST = "_"                         # "not a letter": relaxed hand, moving around
SECONDS = 5
DATA_DIR = os.path.join(os.path.dirname(os.path.abspath(__file__)), "data")

# Columns of the firmware's CSV stream (serial key 'o', see print_asl_line()).
FW_COLUMNS = [
    "time_ms",
    "raw_thumb", "raw_index", "raw_middle", "raw_ring", "raw_pinky",
    "norm_thumb", "norm_index", "norm_middle", "norm_ring", "norm_pinky",
    "filt_thumb", "filt_index", "filt_middle", "filt_ring", "filt_pinky",
    "grav_x", "grav_y", "grav_z", "still",
    "best_letter", "best_pct", "accepted_letter", "stable_letter",
]


def read_lines(ser, seconds):
    """Yields the glove's serial lines for `seconds`."""
    end = time.time() + seconds
    while time.time() < end:
        line = ser.readline().decode(errors="replace").strip()
        if line:
            yield line


def wait_for(ser, texts, seconds, show=False):
    """Returns the first line containing one of `texts`, or None on timeout."""
    for line in read_lines(ser, seconds):
        if show and line.startswith("#"):
            print("   ", line.lstrip("# "))
        if any(t in line for t in texts):
            return line
    return None


def record(ser):
    """One take: the CSV rows streamed in SECONDS, with time since the start."""
    ser.reset_input_buffer()
    start, rows = time.time(), []
    for line in read_lines(ser, SECONDS):
        parts = line.split(",")
        if len(parts) == len(FW_COLUMNS) and all(p.isdigit() for p in parts):
            rows.append([round(time.time() - start, 2)] + [int(p) for p in parts])
    return rows


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--person", required=True)
    ap.add_argument("--session", type=int, default=1, help="new number each time the glove is put back on")
    ap.add_argument("--letters", default=LETTERS, help=f"letters to record (default {LETTERS})")
    ap.add_argument("--port", help="serial port (default: first /dev/cu.usbmodem*)")
    args = ap.parse_args()

    path = os.path.join(DATA_DIR, f"{args.person}_s{args.session}.csv")
    if os.path.exists(path):
        sys.exit(f"{path} already exists - use another --session number.")
    ports = sorted(glob.glob("/dev/cu.usbmodem*"))
    port = args.port or (ports[0] if ports else sys.exit("No glove found - plug it in or pass --port."))
    ser = serial.Serial(port, 115200, timeout=0.1)

    # CSV stream on ('o' toggles between text and CSV).
    ser.write(b"o")
    if "text" in (wait_for(ser, ["Output format"], 2) or "text"):
        ser.write(b"o")
        if "CSV" not in (wait_for(ser, ["Output format"], 2) or ""):
            sys.exit("Glove did not switch to CSV output. Is it in ASL keyboard mode?")

    input("Press Enter to calibrate (EXTEND all fingers, then make a FIST)... ")
    ser.write(b"c")
    if "done" not in (wait_for(ser, ["Calibration done", "kept"], 30, show=True) or ""):
        sys.exit("Calibration failed - run again.")

    labels = [c for c in args.letters.upper() if c.isalpha()] + [REST]
    os.makedirs(DATA_DIR, exist_ok=True)
    with open(path, "w", newline="") as f:
        out = csv.writer(f)
        out.writerow(["person", "session", "label", "t"] + FW_COLUMNS)
        i = 0
        while i < len(labels):
            label = labels[i]
            what = "NOT a letter (relax, shake, drift between letters)" if label == REST else f"letter {label}"
            if input(f"[{i + 1}/{len(labels)}] Form {what}, then Enter (q = quit) ").strip().lower() == "q":
                break
            print(f"    recording {SECONDS} s - hold it, but tilt the wrist and re-form it a little...")
            rows = record(ser)
            if len(rows) < SECONDS * 5:
                print(f"    only {len(rows)} samples - is the glove in ASL mode? Try again.")
                continue
            if input(f"    {len(rows)} samples. Keep? [Enter = yes, n = redo] ").strip().lower() == "n":
                continue
            for row in rows:
                out.writerow([args.person, args.session, label] + row)
            f.flush()
            i += 1

    ser.write(b"o")   # back to the text stream
    print(f"Saved to {path}")


if __name__ == "__main__":
    main()
