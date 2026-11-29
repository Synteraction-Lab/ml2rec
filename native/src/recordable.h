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

class StreamBase : public vrs::Recordable {
 public:
  StreamBase(vrs::RecordableTypeId typeId, const std::string& flavor, std::string label)
      : vrs::Recordable(typeId, flavor), label_(std::move(label)) {
    setTag("label", label_);
  }

  const std::string& label() const { return label_; }
  StreamCounters& counters() { return counters_; }

  // Called after the file is created and before data flows; stop() before the file closes.
  virtual int start() { counters_.state = 1; return ML2REC_OK; }
  virtual void stop() { counters_.state = 0; }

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
  std::string label_;
  StreamCounters counters_;
};

}  // namespace ml2rec
