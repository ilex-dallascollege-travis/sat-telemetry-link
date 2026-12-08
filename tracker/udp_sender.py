import argparse
import socket
import struct
import time


def compute_crc16(data: bytes) -> int:
    crc = 0xFFFF
    for b in data:
        crc ^= b << 8
        for _ in range(8):
            if crc & 0x8000:
                crc = ((crc << 1) ^ 0x1021) & 0xFFFF
            else:
                crc = (crc << 1) & 0xFFFF
    return crc


def encode_ccsds_sensor_frame(
    apid: int,
    seq_count: int,
    timestamp_ms: int,
    temp_deci_c: int,
    bus_mv: int,
    altitude_m: int,
) -> bytearray:
    payload = struct.pack(">IhHi", timestamp_ms, temp_deci_c, bus_mv, altitude_m)
    data_field_len = len(payload) + 2 - 1  # payload + 2-byte CRC minus 1

    word0 = apid & 0x07FF  # version=0, type=0 (TM), sec_hdr=0
    word1 = (3 << 14) | (seq_count & 0x3FFF)  # seq_flags=3 (unsegmented)

    header = struct.pack(">HHH", word0, word1, data_field_len)
    body = header + payload
    crc = compute_crc16(body)
    return bytearray(body + struct.pack(">H", crc))


def main():
    parser = argparse.ArgumentParser(description="Live CCSDS Binary UDP Telemetry Transmitter")
    parser.add_argument("--host", default="127.0.0.1", help="Target IP (default: 127.0.0.1)")
    parser.add_argument("--port", type=int, default=5005, help="Target UDP port (default: 5005)")
    parser.add_argument("--count", type=int, default=50, help="Frames to transmit (default: 50)")
    parser.add_argument("--hz", type=float, default=10.0, help="Transmit rate in Hz (default: 10)")
    parser.add_argument("--inject-faults", action="store_true", help="Inject RF bit-flip, drop, replay, and sensor spike")
    args = parser.parse_args()

    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    interval = 1.0 / max(args.hz, 0.1)
    seq = 0
    sent = 0

    print(f"Streaming {args.count} CCSDS frames -> {args.host}:{args.port} at {args.hz:.1f} Hz")
    for i in range(args.count):
        ts_ms = i * 100
        temp_deci_c = 230 + (i % 12)       # 23.0 - 24.1 C
        bus_mv = 28050 + (i % 40)          # ~28.05 V
        altitude_m = int(i * i * 45)       # Simulated ascent altitude profile

        if args.inject_faults and i == 15:
            bus_mv = 34800                 # Over-voltage anomaly
        if args.inject_faults and i == 25:
            seq = (seq + 2) & 0x3FFF       # Simulate 2 dropped packets

        frame = encode_ccsds_sensor_frame(0x201, seq, ts_ms, temp_deci_c, bus_mv, altitude_m)

        if args.inject_faults and i == 10:
            frame[8] ^= 0x01               # RF bit-flip -> CRC_MISMATCH
        elif args.inject_faults and i == 35:
            del frame[-3:]                 # Truncated packet -> LENGTH_MISMATCH

        sock.sendto(frame, (args.host, args.port))
        sent += 1

        if args.inject_faults and i == 40:
            sock.sendto(frame, (args.host, args.port))  # Replay duplicate
            sent += 1

        seq = (seq + 1) & 0x3FFF
        time.sleep(interval)

    sock.close()
    print(f"Done. Transmitted {sent} UDP datagrams.")


if __name__ == "__main__":
    main()
