// The disaster reports received so far. Follows the same rules as the Windows
// version, see docs/windows.md. Times are those of millis().
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "imdk/l1s.h"

struct Alert {
    imdk::L1sReport report;
    std::string received;     // local time of the first reception
    uint32_t last_ms = 0;     // of the last reception
    bool superseded = false;  // cancelled, or not broadcast for a while
    imdk::AreaMatch match = imdk::AreaMatch::Unknown;  // with the current position
    bool notified = false;
};

class AlertLog {
public:
    // True when the report is new or has more text than before.
    bool add(const imdk::L1sReport& r, const std::string& received, uint32_t now);
    // To be called from time to time: ends the reports that are no longer repeated.
    void expire(uint32_t now);
    void clear() { alerts_.clear(); }
    void set_place(uint32_t municipality, double lat, double lon);
    // The most serious report the user has to be told about, null when there is
    // none. It and all others are not returned again. Reports for elsewhere stay
    // untold unless `everywhere`: the position may move there.
    const Alert* take_news(bool everywhere);
    const std::vector<Alert>& all() const { return alerts_; }  // newest first
    // The most serious current report, those for elsewhere last; null when there is none.
    const Alert* top() const;

private:
    std::vector<Alert> alerts_;
    bool place_known_ = false;
    uint32_t municipality_ = 0;
    double lat_ = 0, lon_ = 0;
};

const char* alert_label(const imdk::L1sReport& r);  // "緊急", "警報", "情報", "訓練", "解除"
const char* match_label(imdk::AreaMatch m);         // "対象", "周辺", "対象外", ""
