#pragma once

#include "tmp_path.hpp"
#include <ctime>
#include <string>
#include <vector>

struct CallRecord {
    enum class Dir { OUTGOING, INCOMING };
    enum class Res { CONNECTED, MISSED };
    Dir         direction;
    Res         result;
    std::string peerUri;
    std::time_t timestamp;
    unsigned    duration;  // seconds; 0 if not connected
};

class CallHistory {
public:
    static constexpr int kMaxRecords = 10;
    static std::string filePath() { return ipcall_tmp_path("ipcall_calllog.txt"); }

    void load();
    void save() const;

    // Add a new outgoing record (result=MISSED until confirmed).
    // Idempotent: does nothing if a record was already added for this leg.
    void addOutgoing(const std::string& uri);

    // Add a new incoming record (result=MISSED until confirmed).
    void addIncoming(const std::string& uri);

    // Mark the most-recent record as CONNECTED (call was answered).
    void confirmConnected();

    // Finalize the most-recent record with actual duration and save.
    void finalize(unsigned duration);

    const std::vector<CallRecord>& records() const { return records_; }

private:
    std::vector<CallRecord> records_;  // newest-first
    bool pending_ = false;             // a record is open (not yet finalized)

    void trim();
};
