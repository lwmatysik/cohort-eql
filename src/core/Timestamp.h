#pragma once
#include <cstdint>
#include <string_view>

namespace eqb {

// Parses EverQuest's "Sun Jul 12 14:33:09 2026" stamp into Unix epoch seconds, interpreting it
// as host local time (the game writes local wall-clock time). Lines arrive in bursts inside the
// same second, so the previous stamp is memoised and most lines skip the conversion entirely; the C
// library is only asked once per hour.
class TimestampParser {
public:
    // Returns 0 if the stamp is not in the expected shape.
    int64_t parse(std::string_view stamp);

private:
    char last_[32] = {};
    size_t lastLen_ = 0;
    int64_t lastValue_ = 0;
    int64_t hourKey_ = -1, hourBase_ = 0;  // the last hour converted, and its epoch seconds
};

}  // namespace eqb
