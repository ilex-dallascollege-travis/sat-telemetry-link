#include "ccsds.hpp"

#include <iomanip>
#include <iostream>
#include <string>
#include <vector>

static void print_hex(const std::vector<uint8_t>& bytes) {
    for (uint8_t b : bytes) {
        std::cout << std::hex << std::uppercase << std::setw(2)
                  << std::setfill('0') << static_cast<int>(b) << ' ';
    }
    std::cout << std::dec << '\n';
}

int main() {
    int failures = 0;

    // Test 1: Standard CRC-16/CCITT-FALSE check vector ("123456789" -> 0x29B1)
    const std::string check_str = "123456789";
    const uint16_t check_crc = sat::compute_crc16(
        reinterpret_cast<const uint8_t*>(check_str.data()), check_str.size());

    if (check_crc == 0x29B1) {
        std::cout << "[PASS] CRC-16 standard test vector (0x29B1)\n";
    } else {
        std::cerr << "[FAIL] CRC-16 expected 0x29B1, got 0x"
                  << std::hex << check_crc << std::dec << '\n';
        ++failures;
    }

    // Test 2: Encode and decode a valid telemetry frame
    sat::PrimaryHeader tx_header;
    tx_header.version   = 0;
    tx_header.type      = 0;
    tx_header.apid      = 0x101;
    tx_header.seq_flags = 3;
    tx_header.seq_count = 42;

    std::vector<uint8_t> payload = {0xDE, 0xAD, 0xBE, 0xEF, 0x12, 0x34};
    std::vector<uint8_t> frame = sat::encode_packet(tx_header, payload);

    std::cout << "Encoded CCSDS Frame (" << frame.size() << " bytes): ";
    print_hex(frame);

    sat::TelemetryPacket rx_packet;
    sat::ParseStatus status = sat::decode_packet(frame, rx_packet);

    if (status == sat::ParseStatus::OK &&
        rx_packet.header.apid == tx_header.apid &&
        rx_packet.header.seq_count == tx_header.seq_count &&
        rx_packet.payload == payload) {
        std::cout << "[PASS] Round-trip encode/decode (APID=0x" << std::hex
                  << rx_packet.header.apid << std::dec
                  << ", Seq=" << rx_packet.header.seq_count
                  << ", CRC=0x" << std::hex << rx_packet.crc << std::dec << ")\n";
    } else {
        std::cerr << "[FAIL] Round-trip decode returned "
                  << sat::status_to_string(status) << '\n';
        ++failures;
    }

    // Test 3: Flip 1 bit in payload to simulate RF noise or tampering
    std::vector<uint8_t> corrupted = frame;
    corrupted[7] ^= 0x01;
    status = sat::decode_packet(corrupted, rx_packet);

    if (status == sat::ParseStatus::CRC_MISMATCH) {
        std::cout << "[PASS] Single-bit flip detected (CRC_MISMATCH)\n";
    } else {
        std::cerr << "[FAIL] Corrupted frame returned "
                  << sat::status_to_string(status) << '\n';
        ++failures;
    }

    // Test 4: Truncated packet rejection
    std::vector<uint8_t> truncated(frame.begin(), frame.end() - 2);
    status = sat::decode_packet(truncated, rx_packet);

    if (status == sat::ParseStatus::LENGTH_MISMATCH) {
        std::cout << "[PASS] Truncated frame rejected (LENGTH_MISMATCH)\n";
    } else {
        std::cerr << "[FAIL] Truncated frame returned "
                  << sat::status_to_string(status) << '\n';
        ++failures;
    }

    std::cout << "\nSummary: " << (4 - failures) << "/4 checks passed.\n";
    return failures == 0 ? 0 : 1;
}
