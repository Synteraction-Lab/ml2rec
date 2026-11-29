// A VRS recordable with one configuration layout and one data layout.
#pragma once

#include <atomic>
#include <string>

#include <vrs/Recordable.h>

#include "clock.h"
#include "ml2rec/ml2rec.h"

namespace ml2rec {

// Counters every stream keeps. Written by the stream's producer thread, read by anyone.
struct StreamCounters {
  std::atomic<uint64_t> framesIn{0};
  std::atomic<uint64_t> framesWritten{0};
  std::atomic<uint64_t> framesDropped{0};
  std::atomic<uint64_t> bytesWritten{0};
  std::atomic<int64_t> lastTNs{0};
  std::atomic<uint32_t> state{0};

  void fill(ml2rec_stream_stats* out) const {
    out->frames_in = framesIn.load();
    out->frames_written = framesWritten.load();
    out->frames_dropped = framesDropped.load();
    out->bytes_written = bytesWritten.load();
    out->last_t_ns = lastTNs.load();
    out->state = state.load();
    out->reserved0 = 0;
  }
};

// A stream that writes nothing for this long has no data.
constexpr int64_t kNoDataNs = 2000000000LL;

class StreamBase : public vrs::Recordable {
 public:
  StreamBase(vrs::RecordableTypeId typeId, const std::string& flavor, std::string label)
      : vrs::Recordable(typeId, flavor), label_(std::move(label)) {
    setTag("label", label_);
  }

  const std::string& label() const { return label_; }
  StreamCounters& counters() { return counters_; }

  // Called after the file is created and before data flows; stop() before the file closes.
  virtual int start() { counters_.state = ML2REC_STREAM_RUNNING; return ML2REC_OK; }
  // A stream that failed or gave no data still says so afterwards.
  virtual void stop() {
    uint32_t running = ML2REC_STREAM_RUNNING;
    counters_.state.compare_exchange_strong(running, ML2REC_STREAM_IDLE);
  }

  // Any thread. Final: nothing sets a failed stream running again.
  void fail() { counters_.state = ML2REC_STREAM_FAILED; }

  // Called about once a second while recording, by one thread. Tells a running stream that stopped
  // writing from one that writes.
  void updateHealth(int64_t nowNs) {
    const uint64_t written = counters_.framesWritten.load();
    if (written != healthWritten_ || healthNs_ == 0) {
      healthWritten_ = written;
      healthNs_ = written > 0 ? nowNs : configTNs_;
    }
    // Exchanges, so a failure on another thread is not overwritten.
    const bool noData = nowNs - healthNs_ > kNoDataNs;
    uint32_t from = noData ? ML2REC_STREAM_RUNNING : ML2REC_STREAM_NO_DATA;
    counters_.state.compare_exchange_strong(
        from, noData ? ML2REC_STREAM_NO_DATA : ML2REC_STREAM_RUNNING);
  }

  // Time of the configuration record: the session start.
  void setConfigTime(int64_t tNs) {
    configTNs_ = tNs;
    configTimeS_ = nsToSeconds(tNs);
  }

 protected:
  const vrs::Record* createStateRecord() override {
    return createRecord(configTimeS_, vrs::Record::Type::STATE, 0);
  }

  // A sensor sample taken before the session started would sort ahead of the configuration
  // record, where readers cannot decode it. Such samples are not part of the recording.
  bool beforeStart(int64_t tNs) const { return tNs < configTNs_; }

  int64_t configTNs_ = 0;
  double configTimeS_ = 0;
  uint64_t healthWritten_ = 0;
  int64_t healthNs_ = 0;
  std::string label_;
  StreamCounters counters_;
};

}  // namespace ml2rec
