#include "telemetry_processor.hpp"

#include <filesystem>
#include <sstream>

namespace sat {

std::vector<uint8_t> pack_sensor_payload(const SensorPayload& data) {
    std::vector<uint8_t> out;
    out.reserve(SENSOR_PAYLOAD_BYTES);

    const uint32_t ts  = data.timestamp_ms;
    const uint16_t tmp = static_cast<uint16_t>(data.temp_deci_c);
    const uint16_t mv  = data.bus_mv;
    const uint32_t alt = static_cast<uint32_t>(data.altitude_m);

    out.push_back(static_cast<uint8_t>((ts >> 24) & 0xFF));
    out.push_back(static_cast<uint8_t>((ts >> 16) & 0xFF));
    out.push_back(static_cast<uint8_t>((ts >> 8) & 0xFF));
    out.push_back(static_cast<uint8_t>(ts & 0xFF));

    out.push_back(static_cast<uint8_t>((tmp >> 8) & 0xFF));
    out.push_back(static_cast<uint8_t>(tmp & 0xFF));

    out.push_back(static_cast<uint8_t>((mv >> 8) & 0xFF));
    out.push_back(static_cast<uint8_t>(mv & 0xFF));

    out.push_back(static_cast<uint8_t>((alt >> 24) & 0xFF));
    out.push_back(static_cast<uint8_t>((alt >> 16) & 0xFF));
    out.push_back(static_cast<uint8_t>((alt >> 8) & 0xFF));
    out.push_back(static_cast<uint8_t>(alt & 0xFF));

    return out;
}

bool unpack_sensor_payload(const std::vector<uint8_t>& bytes, SensorPayload& out) {
    if (bytes.size() != SENSOR_PAYLOAD_BYTES) {
        return false;
    }

    const uint32_t ts =
        (static_cast<uint32_t>(bytes[0]) << 24) |
        (static_cast<uint32_t>(bytes[1]) << 16) |
        (static_cast<uint32_t>(bytes[2]) << 8) |
        static_cast<uint32_t>(bytes[3]);

    const uint16_t tmp = static_cast<uint16_t>(
        (static_cast<uint16_t>(bytes[4]) << 8) | bytes[5]);

    const uint16_t mv = static_cast<uint16_t>(
        (static_cast<uint16_t>(bytes[6]) << 8) | bytes[7]);

    const uint32_t alt =
        (static_cast<uint32_t>(bytes[8]) << 24) |
        (static_cast<uint32_t>(bytes[9]) << 16) |
        (static_cast<uint32_t>(bytes[10]) << 8) |
        static_cast<uint32_t>(bytes[11]);

    out.timestamp_ms = ts;
    out.temp_deci_c  = static_cast<int16_t>(tmp);
    out.bus_mv       = mv;
    out.altitude_m   = static_cast<int32_t>(alt);
    return true;
}

TelemetryProcessor::TelemetryProcessor(const std::string& log_path) {
    if (!log_path.empty()) {
        std::filesystem::path p(log_path);
        if (p.has_parent_path()) {
            std::filesystem::create_directories(p.parent_path());
        }
        log_file_.open(log_path, std::ios::out | std::ios::trunc);
    }
}

void TelemetryProcessor::log_anomaly(const std::string& json_line) {
    if (log_file_.is_open()) {
        log_file_ << json_line << '\n';
    }
}

void TelemetryProcessor::process_frame(const std::vector<uint8_t>& raw) {
    ++stats_.total_frames;

    TelemetryPacket pkt;
    const ParseStatus status = decode_packet(raw, pkt);

    if (status != ParseStatus::OK) {
        if (status == ParseStatus::CRC_MISMATCH) {
            ++stats_.crc_errors;
        } else {
            ++stats_.framing_errors;
        }
        std::ostringstream oss;
        oss << "{\"frame\":" << stats_.total_frames
            << ",\"event\":\"FRAME_ERROR\""
            << ",\"reason\":\"" << status_to_string(status) << "\""
            << ",\"bytes\":" << raw.size() << "}";
        log_anomaly(oss.str());
        return;
    }

    ++stats_.valid_frames;

    const uint16_t apid = pkt.header.apid;
    const uint16_t seq  = pkt.header.seq_count;

    auto it = last_seq_.find(apid);
    if (it == last_seq_.end()) {
        last_seq_[apid] = seq;
    } else {
        const uint16_t prev     = it->second;
        const uint16_t expected = static_cast<uint16_t>((prev + 1) & 0x3FFF);
        const uint16_t diff     = static_cast<uint16_t>((seq - expected) & 0x3FFF);

        if (seq == prev) {
            ++stats_.duplicate_packets;
            std::ostringstream oss;
            oss << "{\"frame\":" << stats_.total_frames
                << ",\"event\":\"DUPLICATE_PACKET\""
                << ",\"apid\":" << apid
                << ",\"seq\":" << seq << "}";
            log_anomaly(oss.str());
        } else if (diff > 0 && diff < 8192) {
            stats_.dropped_packets += diff;
            it->second = seq;
            std::ostringstream oss;
            oss << "{\"frame\":" << stats_.total_frames
                << ",\"event\":\"SEQUENCE_GAP\""
                << ",\"apid\":" << apid
                << ",\"expected\":" << expected
                << ",\"received\":" << seq
                << ",\"dropped\":" << diff << "}";
            log_anomaly(oss.str());
        } else if (diff >= 8192) {
            ++stats_.out_of_order_frames;
            std::ostringstream oss;
            oss << "{\"frame\":" << stats_.total_frames
                << ",\"event\":\"OUT_OF_ORDER\""
                << ",\"apid\":" << apid
                << ",\"last_seq\":" << prev
                << ",\"received\":" << seq << "}";
            log_anomaly(oss.str());
        } else {
            it->second = seq;
        }
    }

    SensorPayload sensor;
    if (unpack_sensor_payload(pkt.payload, sensor)) {
        const bool temp_oob = (sensor.temp_deci_c < -400 || sensor.temp_deci_c > 850);
        const bool volt_oob = (sensor.bus_mv < 24000 || sensor.bus_mv > 32000);
        const bool alt_oob  = (sensor.altitude_m < 0);

        if (temp_oob || volt_oob || alt_oob) {
            ++stats_.sensor_alerts;
            std::ostringstream oss;
            oss << "{\"frame\":" << stats_.total_frames
                << ",\"event\":\"SENSOR_OUT_OF_BOUNDS\""
                << ",\"apid\":" << apid
                << ",\"seq\":" << seq
                << ",\"timestamp_ms\":" << sensor.timestamp_ms
                << ",\"temp_c\":" << (sensor.temp_deci_c / 10.0)
                << ",\"bus_mv\":" << sensor.bus_mv
                << ",\"altitude_m\":" << sensor.altitude_m << "}";
            log_anomaly(oss.str());
        }
    }
}

}  // namespace sat
