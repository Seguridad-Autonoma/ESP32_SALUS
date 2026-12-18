"""Compare two existing ESP32 flash extracts against the reviewed SALUS reference."""
import argparse
import hashlib
from pathlib import Path

# Arduino 2.0.17, esp32dev DIO 40 MHz 4 MB. Never silently follow a changed SDK.
REFERENCE = {
    "bootloader": (0x1000, 17536, "3d234a7471f67b013686dabd4dee7c1fa915c9928463616a94bc9297acf1abf8"),
    "partitions": (0x8000, 3072, "148b959cbff1c38aa8e1d5c0ba9d612c54997b945e56a63f41223eef650653a1"),
}


def matches(name, data):
    _, length, digest = REFERENCE[name]
    return len(data) == length and hashlib.sha256(data).hexdigest() == digest


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name, (address, length, _) in REFERENCE.items():
        parser.add_argument(name, type=Path, help=f"Extract at {address:#x}, {length} bytes")
    args = parser.parse_args()
    ok = True
    for name in REFERENCE:
        match = matches(name, getattr(args, name).read_bytes())
        print(name, "MATCH" if match else "UNKNOWN")
        ok &= match
    if ok:
        print("Coincidencia exacta. Falta verificar imagen anterior y recuperación en banco.")
    return 0 if ok else 1


if __name__ == "__main__":
    raise SystemExit(main())
