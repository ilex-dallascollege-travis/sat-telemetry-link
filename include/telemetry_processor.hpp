#ifndef TELEMETRY_PROCESSOR_HPP
#define TELEMETRY_PROCESSOR_HPP

#include "ccsds.hpp"

#include <cstddef>
#include <cstdint>
#include <fstream>
#include <string>
#include <unordered_map>
#include <vector>

namespace sat {

constexpr size_t SENSOR_PAYLOAD_BYTES = 12;

struct SensorPayload {
    uint32_t timestamp_ms = 0;
    int16_t  temp_deci_c  = 0;  // Tenths of deg C (e.g., 245 = 24.5 C)
    uint16_t bus_mv       = 0;  // Spacecraft power bus in mV (nominal 28000)
    int32_t  altitude_m   = 0;  // Altitude in meters
};

struct StreamStats {
    size_t total_frames        = 0;
    size_t valid_frames        = 0;
    size_t crc_errors          = 0;
    size_t framing_errors      = 0;
    size_t dropped_packets     = 0;
    size_t duplicate_packets   = 0;
    size_t out_of_order_frames = 0;
    size_t sensor_alerts       = 0;
};

std::vector<uint8_t> pack_sensor_payload(const SensorPayload& data);
bool unpack_sensor_payload(const std::vector<uint8_t>& bytes, SensorPayload& out);

class TelemetryProcessor {
public:
    explicit TelemetryProcessor(const std::string& log_path);

    void process_frame(const std::vector<uint8_t>& raw);
    const StreamStats& stats() const { return stats_; }

private:
    void log_anomaly(const std::string& json_line);

    std::ofstream                        log_file_;
    std::unordered_map<uint16_t, uint16_t> last_seq_;
    StreamStats                          stats_;
};

}  // namespace sat

#endif  // TELEMETRY_PROCESSOR_HPP
