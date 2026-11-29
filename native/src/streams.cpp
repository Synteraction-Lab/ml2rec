#include "streams.h"

#include <sys/resource.h>

#include <cstdlib>

#include "clock.h"

namespace ml2rec {

using vrs::Record;
using vrs::RecordableTypeId;

// ---- Time pairs -------------------------------------------------------------------------------

TimeSyncStream::TimeSyncStream(std::string domain)
    : StreamBase(RecordableTypeId::TimeRecordableClass, "magicleap2/time", "time_" + domain),
      domain_(std::move(domain)) {
  setTag("time_domain", domain_);
  addLayout(Record::Type::CONFIGURATION, config_);
  addLayout(Record::Type::DATA, data_);
}

const Record* TimeSyncStream::createConfigurationRecord() {
  config_.domain.stage(domain_);
  config_.sampleRateHz.set(1.0);
  return writeConfiguration(configTimeS_, config_);
}

void TimeSyncStream::write(int64_t mono, int64_t domainNs) {
  counters_.framesIn++;
  data_.monotonicTimestampNs.set(mono);
  data_.domainTimestampNs.set(domainNs);
  writeData(mono, data_);
}

// ---- Unity frames -----------------------------------------------------------------------------

UnityFrameStream::UnityFrameStream()
    : StreamBase(RecordableTypeId::EventRecordableClass, "ml2rec/unity_frame", "unity_frame") {
  addLayout(Record::Type::DATA, data_);
}

void UnityFrameStream::write(const ml2rec_frame_input& in, int64_t tNs, int64_t displayXrTime,
                             int64_t displayTNs, float nativeWriteMs) {
  counters_.framesIn++;
  data_.captureTimestampNs.set(tNs);
  data_.frameCount.set(in.unity_frame_count);
  data_.unityRealtimeS.set(in.unity_realtime_s);
  data_.deltaTimeS.set(in.unity_delta_time_s);
  data_.predictedDisplayTimestampNs.set(displayTNs);
  data_.predictedDisplayXrTimeNs.set(displayXrTime);
  data_.cpuMainThreadMs.set(in.cpu_main_thread_ms);
  data_.cpuRenderThreadMs.set(in.cpu_render_thread_ms);
  data_.gpuFrameMs.set(in.gpu_frame_ms);
  data_.mainThreadCaptureMs.set(in.main_thread_capture_ms);
  data_.nativeWriteFrameMs.set(nativeWriteMs);
  data_.gcAllocatedBytes.set(in.gc_allocated_bytes);
  writeData(tNs, data_);
}

// ---- Stats ------------------------------------------------------------------------------------

StatsStream::StatsStream()
    : StreamBase(RecordableTypeId::EventRecordableClass, "ml2rec/stats", "stats") {
  addLayout(Record::Type::CONFIGURATION, config_);
  addLayout(Record::Type::DATA, data_);
}

const Record* StatsStream::createConfigurationRecord() {
  config_.streamLabels.stage(labels_);
  return writeConfiguration(configTimeS_, config_);
}

void StatsStream::write(int64_t tNs, const std::vector<std::unique_ptr<StreamBase>>& streams,
                        uint64_t queueBytes, bool cleanStop) {
  std::vector<uint64_t> in, written, dropped, bytes;
  for (const auto& s : streams) {
    const StreamCounters& c = s->counters();
    in.push_back(c.framesIn.load());
    written.push_back(c.framesWritten.load());
    dropped.push_back(c.framesDropped.load());
    bytes.push_back(c.bytesWritten.load());
  }
  rusage usage{};
  getrusage(RUSAGE_SELF, &usage);
  data_.captureTimestampNs.set(tNs);
  data_.framesIn.stage(in);
  data_.framesWritten.stage(written);
  data_.framesDropped.stage(dropped);
  data_.bytesWritten.stage(bytes);
  data_.writerQueueBytes.set(queueBytes);
  data_.processUserCpuS.set(usage.ru_utime.tv_sec + usage.ru_utime.tv_usec * 1e-6);
  data_.processSystemCpuS.set(usage.ru_stime.tv_sec + usage.ru_stime.tv_usec * 1e-6);
  data_.processMaxRssKb.set(usage.ru_maxrss);
  data_.cleanStop.set(cleanStop);
  writeData(tNs, data_);
}

}  // namespace ml2rec
