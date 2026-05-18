#include "call_history.hpp"

#include <fstream>
#include <sstream>

void CallHistory::load() {
    std::ifstream f(filePath());
    if (!f) return;

    records_.clear();
    std::string line;
    while (std::getline(f, line)) {
        if (line.empty()) continue;
        std::istringstream ss(line);
        std::string dir, res, uri, ts, dur;
        if (!std::getline(ss, dir, '\t')) continue;
        if (!std::getline(ss, res, '\t')) continue;
        if (!std::getline(ss, uri, '\t')) continue;
        if (!std::getline(ss, ts,  '\t')) continue;
        if (!std::getline(ss, dur, '\t')) continue;

        CallRecord r;
        r.direction = (dir == "OUT") ? CallRecord::Dir::OUTGOING : CallRecord::Dir::INCOMING;
        r.result    = (res == "CON") ? CallRecord::Res::CONNECTED : CallRecord::Res::MISSED;
        r.peerUri   = uri;
        try { r.timestamp = static_cast<std::time_t>(std::stoll(ts)); } catch (...) { continue; }
        try { r.duration  = static_cast<unsigned>(std::stoul(dur));   } catch (...) { r.duration = 0; }
        records_.push_back(r);
    }
}

void CallHistory::save() const {
    std::ofstream f(filePath(), std::ios::trunc);
    if (!f) return;
    for (const auto& r : records_) {
        f << (r.direction == CallRecord::Dir::OUTGOING ? "OUT" : "IN") << '\t'
          << (r.result    == CallRecord::Res::CONNECTED ? "CON" : "MIS") << '\t'
          << r.peerUri    << '\t'
          << r.timestamp  << '\t'
          << r.duration   << '\n';
    }
}

void CallHistory::addOutgoing(const std::string& uri) {
    if (pending_) return;
    CallRecord r;
    r.direction = CallRecord::Dir::OUTGOING;
    r.result    = CallRecord::Res::MISSED;
    r.peerUri   = uri;
    r.timestamp = std::time(nullptr);
    r.duration  = 0;
    records_.insert(records_.begin(), r);
    trim();
    pending_ = true;
    save();
}

void CallHistory::addIncoming(const std::string& uri) {
    if (pending_) return;
    CallRecord r;
    r.direction = CallRecord::Dir::INCOMING;
    r.result    = CallRecord::Res::MISSED;
    r.peerUri   = uri;
    r.timestamp = std::time(nullptr);
    r.duration  = 0;
    records_.insert(records_.begin(), r);
    trim();
    pending_ = true;
    save();
}

void CallHistory::confirmConnected() {
    if (!records_.empty())
        records_.front().result = CallRecord::Res::CONNECTED;
    // don't save yet — finalize() saves with the actual duration
}

void CallHistory::finalize(unsigned duration) {
    if (!records_.empty())
        records_.front().duration = duration;
    pending_ = false;
    save();
}

void CallHistory::trim() {
    while (static_cast<int>(records_.size()) > kMaxRecords)
        records_.pop_back();
}
