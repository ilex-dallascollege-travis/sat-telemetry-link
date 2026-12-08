#include "ccsds.hpp"
#include "telemetry_processor.hpp"
#include "thread_queue.hpp"
#include "udp_listener.hpp"

#include <atomic>
#include <chrono>
#include <csignal>
#include <iomanip>
#include <iostream>
#include <string>
#include <thread>
#include <vector>

static std::atomic<bool> g_stop{false};

static void handle_sigint(int) {
    g_stop.store(true);
}

static void print_summary(const sat::StreamStats& s, long long elapsed_ms,
                          const std::string& log_path) {
    std::cout << "\n=== Telemetry Stream Summary (" << elapsed_ms << " ms) ===\n"
              << "  Frames Received : " << s.total_frames << '\n'
              << "  Valid Frames    : " << s.valid_frames << '\n'
              << "  CRC Errors      : " << s.crc_errors << '\n'
              << "  Framing Errors  : " << s.framing_errors << '\n'
              << "  Dropped Packets : " << s.dropped_packets << '\n'
              << "  Duplicates      : " << s.duplicate_packets << '\n'
              << "  Out-of-Order    : " << s.out_of_order_frames << '\n'
              << "  Sensor Alerts   : " << s.sensor_alerts << '\n'
              << "  Anomaly Log     : " << log_path << "\n";
}

static int run_unit_tests() {
    int failures = 0;

    const std::string check_str = "123456789";
    if (sat::compute_crc16(reinterpret_cast<const uint8_t*>(check_str.data()),
                           check_str.size()) == 0x29B1) {
        std::cout << "[PASS] CRC-16 standard test vector (0x29B1)\n";
    } else {
        std::cerr << "[FAIL] CRC-16 check vector mismatch\n";
        ++failures;
    }

    sat::PrimaryHeader hdr;
    hdr.apid      = 0x101;
    hdr.seq_count = 16383;

    sat::SensorPayload tx_sensor{125000, 245, 28150, 418500};
    auto frame = sat::encode_packet(hdr, sat::pack_sensor_payload(tx_sensor));

    sat::TelemetryPacket rx_pkt;
    sat::SensorPayload rx_sensor;
    if (sat::decode_packet(frame, rx_pkt) == sat::ParseStatus::OK &&
        sat::unpack_sensor_payload(rx_pkt.payload, rx_sensor) &&
        rx_sensor.timestamp_ms == tx_sensor.timestamp_ms &&
        rx_sensor.temp_deci_c == tx_sensor.temp_deci_c &&
        rx_sensor.bus_mv == tx_sensor.bus_mv &&
        rx_sensor.altitude_m == tx_sensor.altitude_m) {
        std::cout << "[PASS] CCSDS + binary sensor payload round trip\n";
    } else {
        std::cerr << "[FAIL] Round trip failed\n";
        ++failures;
    }

    auto corrupted = frame;
    corrupted[8] ^= 0x04;
    if (sat::decode_packet(corrupted, rx_pkt) == sat::ParseStatus::CRC_MISMATCH) {
        std::cout << "[PASS] Single-bit flip detected (CRC_MISMATCH)\n";
    } else {
        std::cerr << "[FAIL] Corrupted packet not detected\n";
        ++failures;
    }

    sat::TelemetryProcessor proc("");
    proc.process_frame(frame);
    hdr.seq_count = 0;
    proc.process_frame(sat::encode_packet(hdr, sat::pack_sensor_payload(tx_sensor)));
    if (proc.stats().dropped_packets == 0 && proc.stats().out_of_order_frames == 0) {
        std::cout << "[PASS] 14-bit sequence wrap-around (16383 -> 0)\n";
    } else {
        std::cerr << "[FAIL] Sequence wrap-around misclassified\n";
        ++failures;
    }

    std::cout << "Unit Tests: " << (4 - failures) << "/4 passed.\n\n";
    return failures;
}

static void run_simulation(bool inject_faults, size_t packet_count) {
    const std::string log_path = "logs/anomalies.jsonl";
    sat::ThreadQueue<std::vector<uint8_t>> queue(32);
    sat::TelemetryProcessor processor(log_path);

    auto start_time = std::chrono::steady_clock::now();

    std::thread consumer([&]() {
        std::vector<uint8_t> raw;
        while (queue.pop(raw)) {
            processor.process_frame(raw);
        }
    });

    std::thread producer([&]() {
        uint16_t seq_gnc = 0;
        uint16_t seq_eps = 0;

        for (size_t i = 0; i < packet_count; ++i) {
            const bool is_gnc = (i % 2 == 0);
            sat::PrimaryHeader hdr;
            hdr.apid = is_gnc ? 0x101 : 0x102;

            uint16_t& seq = is_gnc ? seq_gnc : seq_eps;
            hdr.seq_count = seq;

            sat::SensorPayload sensor;
            sensor.timestamp_ms = static_cast<uint32_t>(i * 100);
            sensor.temp_deci_c  = static_cast<int16_t>(220 + (i % 15));
            sensor.bus_mv       = static_cast<uint16_t>(28000 + (i % 50));
            sensor.altitude_m   = static_cast<int32_t>(410000 + i * 25);

            if (inject_faults && i == 30) {
                sensor.bus_mv = 35200;
            }
            if (inject_faults && i == 75) {
                sensor.temp_deci_c = 985;
            }
            if (inject_faults && i == 50) {
                seq = static_cast<uint16_t>((seq + 3) & 0x3FFF);
                hdr.seq_count = seq;
            }

            auto frame = sat::encode_packet(hdr, sat::pack_sensor_payload(sensor));

            if (inject_faults && i == 20) {
                frame[9] ^= 0x80;
            } else if (inject_faults && i == 40) {
                frame.resize(frame.size() - 3);
            }

            queue.push(frame);

            if (inject_faults && i == 60) {
                queue.push(frame);
            }

            seq = static_cast<uint16_t>((seq + 1) & 0x3FFF);
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }

        queue.close();
    });

    producer.join();
    consumer.join();

    auto elapsed_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - start_time).count();

    print_summary(processor.stats(), elapsed_ms, log_path);
}

static int run_udp_listener(uint16_t port, size_t max_packets) {
    sat::UdpListener listener;
    std::string err;
    if (!listener.bind(port, err)) {
        std::cerr << "[ERROR] " << err << '\n';
        return 1;
    }

    g_stop.store(false);
    std::signal(SIGINT, handle_sigint);

    const std::string log_path = "logs/anomalies.jsonl";
    sat::ThreadQueue<std::vector<uint8_t>> queue(128);
    sat::TelemetryProcessor processor(log_path);

    std::cout << "=== Live UDP Telemetry Ingest ===\n"
              << "  Listening on : 0.0.0.0:" << port << " (UDP)\n"
              << "  Anomaly Log  : " << log_path << '\n'
              << "  Stop Control : "
              << (max_packets > 0 ? ("auto-stop after " + std::to_string(max_packets) + " frames or Ctrl+C")
                                  : "Press Ctrl+C to stop")
              << "\n\n";

    auto start_time = std::chrono::steady_clock::now();

    std::thread consumer([&]() {
        std::vector<uint8_t> raw;
        size_t last_alerts = 0;

        while (queue.pop(raw)) {
            processor.process_frame(raw);
            const auto& s = processor.stats();
            const size_t total_alerts =
                s.crc_errors + s.framing_errors + s.dropped_packets +
                s.duplicate_packets + s.out_of_order_frames + s.sensor_alerts;

            if (total_alerts > last_alerts) {
                std::cout << "[ALERT] Frame #" << s.total_frames
                          << " | CRC=" << s.crc_errors
                          << " FrameErr=" << s.framing_errors
                          << " Drops=" << s.dropped_packets
                          << " Dups=" << s.duplicate_packets
                          << " Sensor=" << s.sensor_alerts << '\n';
                last_alerts = total_alerts;
            } else if (s.total_frames % 10 == 0) {
                std::cout << "[RX] Frames=" << s.total_frames
                          << " Valid=" << s.valid_frames << '\n';
            }
        }
    });

    std::thread producer([&]() {
        size_t rx_count = 0;
        std::vector<uint8_t> buf;

        while (!g_stop.load()) {
            const int n = listener.recv_datagram(buf);
            if (n > 0) {
                queue.push(std::move(buf));
                ++rx_count;
                if (max_packets > 0 && rx_count >= max_packets) {
                    break;
                }
            } else if (n < 0) {
                std::cerr << "[ERROR] UDP receive failed\n";
                break;
            }
        }

        queue.close();
    });

    producer.join();
    consumer.join();
    listener.close();

    auto elapsed_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - start_time).count();

    print_summary(processor.stats(), elapsed_ms, log_path);
    return 0;
}

int main(int argc, char* argv[]) {
    bool test_only      = false;
    bool inject_faults  = false;
    bool explicit_sim   = false;
    bool listen_mode    = false;
    uint16_t listen_port = 5005;
    size_t max_packets  = 0;

    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg == "--test") {
            test_only = true;
        } else if (arg == "--simulate") {
            explicit_sim = true;
        } else if (arg == "--inject-faults") {
            inject_faults = true;
            explicit_sim  = true;
        } else if (arg == "--listen") {
            listen_mode = true;
            if (i + 1 < argc && argv[i + 1][0] != '-') {
                listen_port = static_cast<uint16_t>(std::stoi(argv[++i]));
            }
        } else if (arg == "--max-packets" && i + 1 < argc) {
            max_packets = static_cast<size_t>(std::stoul(argv[++i]));
        }
    }

    if (listen_mode) {
        return run_udp_listener(listen_port, max_packets);
    }

    if (test_only) {
        return run_unit_tests() == 0 ? 0 : 1;
    }

    if (!explicit_sim) {
        if (run_unit_tests() != 0) {
            return 1;
        }
        run_simulation(true, 100);
        return 0;
    }

    run_simulation(inject_faults, 100);
    return 0;
}
