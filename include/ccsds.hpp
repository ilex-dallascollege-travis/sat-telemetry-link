#ifndef CCSDS_HPP
#define CCSDS_HPP

#include <cstddef>
#include <cstdint>
#include <vector>

namespace sat {

constexpr size_t PRIMARY_HEADER_BYTES = 6;
constexpr size_t CRC_BYTES = 2;

struct PrimaryHeader {
    uint8_t  version         = 0;  // 3 bits (CCSDS Version 1 = 0)
    uint8_t  type            = 0;  // 1 bit  (0 = Telemetry, 1 = Telecommand)
    uint8_t  sec_header_flag = 0;  // 1 bit  (0 = absent, 1 = present)
    uint16_t apid            = 0;  // 11 bits (0..2047)
    uint8_t  seq_flags       = 3;  // 2 bits (3 = unsegmented standalone packet)
    uint16_t seq_count       = 0;  // 14 bits (0..16383)
    uint16_t data_length     = 0;  // 16 bits (bytes in data field minus 1)
};

struct TelemetryPacket {
    PrimaryHeader        header;
    std::vector<uint8_t> payload;
    uint16_t             crc = 0;
};

enum class ParseStatus {
    OK,
    TOO_SHORT,
    INVALID_VERSION,
    LENGTH_MISMATCH,
    CRC_MISMATCH
};

uint16_t compute_crc16(const uint8_t* data, size_t length);

std::vector<uint8_t> encode_packet(const PrimaryHeader& header,
                                   const std::vector<uint8_t>& payload);

ParseStatus decode_packet(const std::vector<uint8_t>& raw, TelemetryPacket& out);

const char* status_to_string(ParseStatus status);

}  // namespace sat

#endif  // CCSDS_HPP
