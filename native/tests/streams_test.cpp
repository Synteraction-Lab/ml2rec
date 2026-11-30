#include "streams.h"

#include <gtest/gtest.h>

namespace ml2rec {

TEST(TimeSyncStream, WritesOnlyPairsThatAreLaterThanTheLast) {
  TimeSyncStream stream("TEST");
  WriterBacklog backlog({}, 0, [] { return 0; });
  stream.setBacklog(&backlog);
  stream.start();
  const StreamCounters& c = stream.counters();
  stream.write(1000, 1);
  stream.write(1000, 2);
  stream.write(999, 3);
  EXPECT_EQ(c.framesIn.load(), 1u);
  EXPECT_EQ(c.framesWritten.load(), 1u);
  stream.write(1001, 4);
  EXPECT_EQ(c.framesWritten.load(), 2u);
}

}  // namespace ml2rec
