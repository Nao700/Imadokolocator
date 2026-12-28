#include "alert_log.h"

#include <algorithm>

using imdk::AlertLevel;
using imdk::AreaMatch;

namespace {
constexpr size_t kKeep = 30;
constexpr uint32_t kCurrentMs = 10 * 60 * 1000;
}  // namespace

const char* alert_label(const imdk::L1sReport& r) {
    if (r.test) return "訓練";
    if (r.cancelled) return "解除";
    if (r.level == AlertLevel::Emergency) return "緊急";
    return r.level == AlertLevel::Warning ? "警報" : "情報";
}

const char* match_label(AreaMatch m) {
    switch (m) {
        case AreaMatch::Here: return "対象";
        case AreaMatch::Near: return "周辺";
        case AreaMatch::Elsewhere: return "対象外";
        case AreaMatch::Unknown: break;
    }
    return "";
}

bool AlertLog::add(const imdk::L1sReport& r, const std::string& received, uint32_t now) {
    for (Alert& a : alerts_) {
        if (a.report.key != r.key) continue;
        a.last_ms = now;
        a.superseded = false;
        // Pages may arrive again in any order; the longest text is the most complete.
        if (r.text.size() < a.report.text.size() || r.text == a.report.text) return false;
        a.report = r;
        return true;
    }
    if (r.cancelled && !r.test)
        for (Alert& a : alerts_)
            if (a.report.kind == r.kind && !a.report.test) a.superseded = true;
    Alert a;
    a.report = r;
    a.received = received;
    a.last_ms = now;
    if (place_known_) a.match = match_area(r, municipality_, lat_, lon_);
    alerts_.insert(alerts_.begin(), std::move(a));
    if (alerts_.size() > kKeep) alerts_.pop_back();
    return true;
}

void AlertLog::expire(uint32_t now) {
    for (Alert& a : alerts_)
        if (now - a.last_ms >= kCurrentMs) a.superseded = true;
}

void AlertLog::set_place(uint32_t municipality, double lat, double lon) {
    place_known_ = true;
    municipality_ = municipality;
    lat_ = lat;
    lon_ = lon;
    for (Alert& a : alerts_) a.match = match_area(a.report, municipality, lat, lon);
}

const Alert* AlertLog::take_news(bool everywhere) {
    const Alert* best = nullptr;
    for (Alert& a : alerts_) {
        if (a.notified || a.superseded || a.report.level == AlertLevel::Info) continue;
        if (a.match == AreaMatch::Elsewhere && !everywhere) continue;
        a.notified = true;
        if (!best || a.report.level > best->report.level) best = &a;
    }
    return best;
}

const Alert* AlertLog::top() const {
    const auto rank = [](const Alert& a) {
        return static_cast<int>(a.report.level) + (a.match == AreaMatch::Elsewhere ? 0 : 10);
    };
    const Alert* best = nullptr;
    for (const Alert& a : alerts_)
        if (!a.superseded && (!best || rank(a) > rank(*best))) best = &a;
    return best;
}
