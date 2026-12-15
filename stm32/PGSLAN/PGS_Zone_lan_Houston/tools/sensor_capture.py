"""Query a Houston split sensor and print its raw/decoded UART responses."""

import argparse
import time

import serial


def request_frame(sensor_id: int) -> bytes:
    """Build the firmware query: FA, ID, command 01, XOR checksum."""
    frame = bytearray((0xFA, sensor_id, 0x01, 0x00))
    frame[3] = 0x03 ^ frame[0] ^ frame[1] ^ frame[2]
    return bytes(frame)


def extract_frames(buffer: bytearray):
    """Yield valid 4-byte F5 response frames, resynchronizing on bad bytes."""
    frames = []
    while True:
        try:
            start = buffer.index(0xF5)
        except ValueError:
            buffer.clear()
            break

        if start:
            del buffer[:start]
        if len(buffer) < 4:
            break

        frame = bytes(buffer[:4])
        expected_checksum = 0x03 ^ frame[0] ^ frame[1] ^ frame[2]
        if frame[3] == expected_checksum:
            frames.append(frame)
            del buffer[:4]
        else:
            # Shift one byte and look for the next F5 header.
            del buffer[0]
    return frames


def extract_protocol_frames(buffer: bytearray):
    """Extract known scan, sensor-query, and sensor-response frames."""
    frames = []
    scan_frames = {
        bytes((0xAA, 0x81, 0x16, 0x00, 0x3E)),
        bytes((0xAA, 0x82, 0x16, 0x00, 0x3D)),
        bytes((0xAA, 0x83, 0x16, 0x00, 0x3C)),
        bytes((0xAA, 0x80, 0x16, 0x00, 0x3F)),
    }
    while buffer:
        headers = [i for i, byte in enumerate(buffer) if byte in (0xAA, 0xFA, 0xF5)]
        if not headers:
            buffer.clear()
            break
        if headers[0]:
            del buffer[:headers[0]]
        header = buffer[0]
        frame_length = 5 if header == 0xAA else 4
        if len(buffer) < frame_length:
            break
        candidate = bytes(buffer[:frame_length])
        if header == 0xAA:
            valid = candidate in scan_frames
            kind = "SCAN"
        else:
            expected = 0x03 ^ candidate[0] ^ candidate[1] ^ candidate[2]
            valid = candidate[3] == expected
            kind = "QUERY" if header == 0xFA else "RESPONSE"
        if valid:
            frames.append((kind, candidate))
            del buffer[:frame_length]
        else:
            del buffer[0]
    return frames


def describe_status(status: int) -> str:
    if status == 0x01:
        return "ENGAGED / OCCUPIED (TO++)"
    if status == 0x02:
        return "DISENGAGED / VACANT"
    if status == 0x03:
        return "ERROR"
    return f"UNKNOWN STATUS 0x{status:02X}"


def main() -> None:
    parser = argparse.ArgumentParser(
        description="Send sensor queries and capture F5 status responses."
    )
    parser.add_argument("--port", default="COM7", help="Serial port (default: COM7)")
    parser.add_argument("--sensor-id", type=lambda v: int(v, 0), default=1,
                        help="Sensor ID, decimal or 0x-prefixed (default: 1)")
    parser.add_argument("--duration", type=float, default=180,
                        help="Capture duration in seconds (default: 180)")
    parser.add_argument("--interval", type=float, default=1.0,
                        help="Seconds between requests (default: 1)")
    parser.add_argument("--listen-only", action="store_true",
                        help="Passively capture COM traffic without transmitting")
    args = parser.parse_args()

    if not 1 <= args.sensor_id <= 0xFF:
        parser.error("sensor ID must be between 1 and 255")
    if args.duration <= 0 or args.interval <= 0:
        parser.error("duration and interval must be greater than zero")

    query = request_frame(args.sensor_id)
    rx_buffer = bytearray()
    rx_byte_count = 0
    stop_at = time.monotonic() + args.duration
    next_request = time.monotonic()
    print(f"Opening {args.port} at 9600 8N1; sensor ID {args.sensor_id}", flush=True)
    if args.listen_only:
        print("Listen-only mode: no bytes will be transmitted.", flush=True)
    else:
        print(f"TX query: {query.hex(' ').upper()}", flush=True)

    try:
        with serial.Serial(args.port, 9600, bytesize=8, parity="N", stopbits=1,
                           timeout=0.1, write_timeout=1) as port:
            # Match the zone controller's startup discovery sequence.
            scan_frames = (
                bytes((0xAA, 0x81, 0x16, 0x00, 0x3E)),
                bytes((0xAA, 0x82, 0x16, 0x00, 0x3D)),
                bytes((0xAA, 0x83, 0x16, 0x00, 0x3C)),
                bytes((0xAA, 0x80, 0x16, 0x00, 0x3F)),
            )
            for _ in range(2):
                if not args.listen_only:
                    for frame in scan_frames:
                        port.write(frame)
                        port.flush()
                        print(f"{time.strftime('%H:%M:%S')} TX SCAN {frame.hex(' ').upper()}", flush=True)
                        time.sleep(0.025)

            while time.monotonic() < stop_at:
                now = time.monotonic()
                if not args.listen_only and now >= next_request:
                    port.write(query)
                    port.flush()
                    print(f"{time.strftime('%H:%M:%S')} TX {query.hex(' ').upper()}")
                    next_request = now + args.interval

                waiting = port.in_waiting
                chunk = port.read(waiting if waiting else 1)
                if chunk:
                    rx_byte_count += len(chunk)
                    stamp = time.strftime("%H:%M:%S")
                    print(f"{stamp} RX RAW {chunk.hex(' ').upper()}", flush=True)
                    rx_buffer.extend(chunk)
                    frames = extract_protocol_frames(rx_buffer) if args.listen_only else [
                        ("RESPONSE", f) for f in extract_frames(rx_buffer)
                    ]
                    for kind, frame in frames:
                        if kind == "RESPONSE":
                            status = frame[2]
                            detail = f"ID={frame[1]} STATUS=0x{status:02X}: {describe_status(status)}"
                        elif kind == "QUERY":
                            detail = f"sensor ID={frame[1]} command=0x{frame[2]:02X}"
                        elif kind == "SCAN":
                            detail = f"scan command address=0x{frame[1]:02X}"
                        else:
                            detail = ""
                        print(f"{stamp} RX {kind} {frame.hex(' ').upper()}  {detail}", flush=True)
    except serial.SerialException as exc:
        raise SystemExit(f"Serial error: {exc}") from exc

    print(f"Capture finished; received {rx_byte_count} raw byte(s).", flush=True)


if __name__ == "__main__":
    main()
