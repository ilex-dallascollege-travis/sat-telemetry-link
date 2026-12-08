# sat-telemetry-link

A multi-threaded C++17 satellite telemetry ingestion engine and Python ground-station pass tracker built on open aerospace standards (**CCSDS 133.0-B-2**, **CRC-16/CCITT-FALSE**, **SGP4**, and **WGS-84**).

![Ground-Station Pass Skyplot](docs/pass_skyplot.png)

## Capabilities

- **CCSDS Space Packet Protocol Core (C++17):** Big-endian bit-level packing and unpacking of the 6-byte primary header (Version, Type, Secondary Header Flag, 11-bit APID, Sequence Flags, 14-bit Sequence Count, Packet Data Length) plus 12-byte binary sensor payloads.
- **Integrity & Fault Detection:** CRC-16/CCITT-FALSE verification (validated against standard check vector `0x29B1`), frame-length checks, per-APID 14-bit sequence wrap-around tracking, duplicate/replay detection, and out-of-bounds thermal/power-bus alerting.
- **Concurrent Processing & Live UDP Ingest:** Bounded, thread-safe producer-consumer queue (`std::mutex` + `std::condition_variable`) paired with a cross-platform UDP binary socket listener (Winsock2/POSIX) that logs structured anomalies to `logs/anomalies.jsonl`.
- **Ground-Station Line-of-Sight Tracker & Transmitter (Python):** Fetches live orbital elements from CelesTrak (with 6-hour local caching and offline fallback), computes Azimuth, Elevation, Slant Range, and S-band Doppler shift, exports a dark-mode polar skyplot, and includes a live CCSDS UDP transmitter for integration testing.

## Repository Structure

```text
sat-telemetry-link/
??? include/
?   ??? ccsds.hpp                  # CCSDS primary header & CRC-16 interface
?   ??? thread_queue.hpp           # Bounded multi-threaded FIFO queue
?   ??? telemetry_processor.hpp    # Sequence tracking & sensor validation
?   ??? udp_listener.hpp           # Cross-platform UDP socket wrapper
??? src/
?   ??? ccsds.cpp                  # Big-endian bit-packing & CRC-16 engine
?   ??? telemetry_processor.cpp    # Frame validator & JSONL anomaly logger
?   ??? udp_listener.cpp           # Winsock2 / POSIX UDP datagram receiver
?   ??? main.cpp                   # Unit tests, fault simulator, and UDP CLI
??? tracker/
?   ??? pass_tracker.py            # CelesTrak SGP4 pass & Doppler tracker
?   ??? udp_sender.py              # Live CCSDS binary UDP transmitter
??? docs/
?   ??? pass_skyplot.png           # Polar radar pass visualization
??? requirements.txt
```

## Build & Run

### C++ Telemetry Engine (Windows / MinGW-w64)
```powershell
g++ -std=c++17 -O2 -Wall -Wextra -pthread src/ccsds.cpp src/telemetry_processor.cpp src/udp_listener.cpp src/main.cpp -Iinclude -o build/telemetry_engine.exe -lws2_32

# Run unit tests (CRC vector, round-trip packing, bit-flip, 14-bit wrap-around)
.\build\telemetry_engine.exe --test

# Run local multi-threaded fault simulation
.\build\telemetry_engine.exe --simulate --inject-faults
```
*(On Linux/POSIX, drop `-lws2_32` and output to `build/telemetry_engine`.)*

### Live UDP Binary Telemetry Stream
Run in two terminals to stream live binary CCSDS frames over UDP:
```powershell
# Terminal 1: Start C++ ground-station listener
.\build\telemetry_engine.exe --listen 5005

# Terminal 2: Stream simulated ascent telemetry with injected RF/sensor faults
python tracker/udp_sender.py --port 5005 --count 50 --hz 20 --inject-faults
```
Inspect detected faults in `logs/anomalies.jsonl`.

### Python Ground-Station Tracker
```powershell
pip install -r requirements.txt

# Track ISS over Grand Prairie, TX (default station)
python tracker/pass_tracker.py

# Track any NORAD catalog object from a custom ground station
python tracker/pass_tracker.py --norad 25544 --lat 32.7459 --lon -96.9978 --freq-mhz 2200
```
