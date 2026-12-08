# sat-telemetry-link

A multi-threaded C++17 satellite telemetry ingestion engine and Python ground-station pass tracker built on open aerospace standards (**CCSDS 133.0-B-2**, **CRC-16/CCITT-FALSE**, **SGP4**, and **WGS-84**).

![Ground-Station Pass Skyplot](docs/pass_skyplot.png)

## Capabilities

- **CCSDS Space Packet Protocol Core (C++17):** Big-endian bit-level packing and unpacking of the 6-byte primary header (Version, Type, Secondary Header Flag, 11-bit APID, Sequence Flags, 14-bit Sequence Count, Packet Data Length) plus 12-byte binary sensor payloads.
- **Integrity & Fault Detection:** CRC-16/CCITT-FALSE verification (validated against standard check vector `0x29B1`), frame-length checks, per-APID 14-bit sequence wrap-around tracking, and out-of-bounds thermal/power-bus alerting.
- **Concurrent Processing Pipeline:** Bounded, thread-safe producer-consumer queue (`std::mutex` + `std::condition_variable`) streaming packets into a dedicated validator thread that writes structured alerts to `logs/anomalies.jsonl`.
- **Ground-Station Line-of-Sight Tracker (Python):** Fetches live orbital elements from CelesTrak (with 6-hour local caching and offline fallback), computes Azimuth, Elevation, Slant Range, and S-band Doppler shift, predicts 24-hour pass windows (AOS/Max El/LOS), and exports a dark-mode polar skyplot.

## Repository Structure

```text
sat-telemetry-link/
??? include/
?   ??? ccsds.hpp                  # CCSDS primary header & CRC-16 interface
?   ??? thread_queue.hpp           # Bounded multi-threaded FIFO queue
?   ??? telemetry_processor.hpp    # Sequence tracking & sensor validation
??? src/
?   ??? ccsds.cpp                  # Big-endian bit-packing & CRC-16 engine
?   ??? telemetry_processor.cpp    # Frame validator & JSONL anomaly logger
?   ??? main.cpp                   # Unit tests & multi-threaded fault simulator
??? tracker/
?   ??? pass_tracker.py            # CelesTrak SGP4 pass & Doppler tracker
??? docs/
?   ??? pass_skyplot.png           # Polar radar pass visualization
??? requirements.txt
```

## Build & Run

### C++ Telemetry Engine
```powershell
g++ -std=c++17 -O2 -Wall -Wextra -pthread src/ccsds.cpp src/telemetry_processor.cpp src/main.cpp -Iinclude -o build/telemetry_engine.exe

# Run unit tests (CRC vector, round-trip packing, bit-flip, 14-bit wrap-around)
.\build\telemetry_engine.exe --test

# Run multi-threaded stream simulation with RF corruption, truncation, drops, replay, and sensor faults
.\build\telemetry_engine.exe --simulate --inject-faults
Get-Content logs/anomalies.jsonl
```

### Python Ground-Station Tracker
```powershell
pip install -r requirements.txt

# Track ISS over Grand Prairie, TX (default station)
python tracker/pass_tracker.py

# Track any NORAD catalog object from a custom ground station
python tracker/pass_tracker.py --norad 25544 --lat 32.7459 --lon -96.9978 --freq-mhz 2200
```

## Next Milestone

- **Phase 4 (Live UDP Binary Ingest):** Add a Winsock/POSIX UDP listener mode (`--listen <port>`) to ingest live CCSDS binary frames streamed directly from `flight-dynamics-sim`.
