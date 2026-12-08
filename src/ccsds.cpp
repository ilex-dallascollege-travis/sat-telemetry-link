#include "ccsds.hpp"

namespace sat {

uint16_t compute_crc16(const uint8_t* data, size_t length) {
    uint16_t crc = 0xFFFF;
    for (size_t i = 0; i < length; ++i) {
        crc ^= static_cast<uint16_t>(data[i]) << 8;
        for (int bit = 0; bit < 8; ++bit) {
            if (crc & 0x8000) {
                crc = static_cast<uint16_t>((crc << 1) ^ 0x1021);
            } else {
                crc = static_cast<uint16_t>(crc << 1);
            }
        }
    }
    return crc;
}

std::vector<uint8_t> encode_packet(const PrimaryHeader& header,
                                   const std::vector<uint8_t>& payload) {
    const size_t data_field_bytes = payload.size() + CRC_BYTES;
    const uint16_t encoded_len = static_cast<uint16_t>(data_field_bytes - 1);

    const uint16_t word0 =
        static_cast<uint16_t>(((header.version & 0x07) << 13) |
                              ((header.type & 0x01) << 12) |
                              ((header.sec_header_flag & 0x01) << 11) |
                              (header.apid & 0x07FF));

    const uint16_t word1 =
        static_cast<uint16_t>(((header.seq_flags & 0x03) << 14) |
                              (header.seq_count & 0x3FFF));

    std::vector<uint8_t> raw;
    raw.reserve(PRIMARY_HEADER_BYTES + data_field_bytes);

    raw.push_back(static_cast<uint8_t>((word0 >> 8) & 0xFF));
    raw.push_back(static_cast<uint8_t>(word0 & 0xFF));
    raw.push_back(static_cast<uint8_t>((word1 >> 8) & 0xFF));
    raw.push_back(static_cast<uint8_t>(word1 & 0xFF));
    raw.push_back(static_cast<uint8_t>((encoded_len >> 8) & 0xFF));
    raw.push_back(static_cast<uint8_t>(encoded_len & 0xFF));

    raw.insert(raw.end(), payload.begin(), payload.end());

    const uint16_t crc = compute_crc16(raw.data(), raw.size());
    raw.push_back(static_cast<uint8_t>((crc >> 8) & 0xFF));
    raw.push_back(static_cast<uint8_t>(crc & 0xFF));

    return raw;
}

ParseStatus decode_packet(const std::vector<uint8_t>& raw, TelemetryPacket& out) {
    if (raw.size() < PRIMARY_HEADER_BYTES + CRC_BYTES) {
        return ParseStatus::TOO_SHORT;
    }

    const uint16_t word0 =
        static_cast<uint16_t>((static_cast<uint16_t>(raw[0]) << 8) | raw[1]);
    const uint16_t word1 =
        static_cast<uint16_t>((static_cast<uint16_t>(raw[2]) << 8) | raw[3]);
    const uint16_t word2 =
        static_cast<uint16_t>((static_cast<uint16_t>(raw[4]) << 8) | raw[5]);

    out.header.version         = static_cast<uint8_t>((word0 >> 13) & 0x07);
    out.header.type            = static_cast<uint8_t>((word0 >> 12) & 0x01);
    out.header.sec_header_flag = static_cast<uint8_t>((word0 >> 11) & 0x01);
    out.header.apid            = static_cast<uint16_t>(word0 & 0x07FF);
    out.header.seq_flags       = static_cast<uint8_t>((word1 >> 14) & 0x03);
    out.header.seq_count       = static_cast<uint16_t>(word1 & 0x3FFF);
    out.header.data_length     = word2;

    if (out.header.version != 0) {
        return ParseStatus::INVALID_VERSION;
    }

    const size_t expected_total = PRIMARY_HEADER_BYTES + static_cast<size_t>(word2) + 1;
    if (expected_total < PRIMARY_HEADER_BYTES + CRC_BYTES || raw.size() != expected_total) {
        return ParseStatus::LENGTH_MISMATCH;
    }

    const size_t crc_offset = raw.size() - CRC_BYTES;
    const uint16_t rx_crc = static_cast<uint16_t>(
        (static_cast<uint16_t>(raw[crc_offset]) << 8) | raw[crc_offset + 1]);
    const uint16_t calc_crc = compute_crc16(raw.data(), crc_offset);

    if (rx_crc != calc_crc) {
        return ParseStatus::CRC_MISMATCH;
    }

    out.payload.assign(raw.begin() + PRIMARY_HEADER_BYTES, raw.begin() + crc_offset);
    out.crc = rx_crc;
    return ParseStatus::OK;
}

const char* status_to_string(ParseStatus status) {
    switch (status) {
        case ParseStatus::OK:              return "OK";
        case ParseStatus::TOO_SHORT:       return "TOO_SHORT";
        case ParseStatus::INVALID_VERSION: return "INVALID_VERSION";
        case ParseStatus::LENGTH_MISMATCH: return "LENGTH_MISMATCH";
        case ParseStatus::CRC_MISMATCH:    return "CRC_MISMATCH";
    }
    return "UNKNOWN";
}

}  // namespace sat
