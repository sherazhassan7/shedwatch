// Unit tests for frame assembly, buffering and consumer-side validation.
#include <unity.h>

#include "sampler.h"

using namespace shedwatch;

namespace {
constexpr uint32_t kN = SampleFrame::kCapacity;
constexpr uint32_t kP = cfg::kSamplePeriodUs;

void pushN(FrameAssembler& a, uint32_t n, uint64_t& t_us, uint16_t mv = 1650) {
  for (uint32_t i = 0; i < n; ++i) {
    a.pushSample(mv, true, t_us);
    t_us += kP;
  }
}
}  // namespace

void setUp() {}
void tearDown() {}

void test_frame_assembly_indices_and_timestamps() {
  FrameRing ring;
  FrameAssembler a(ring);
  Sampler s(ring);
  uint64_t t = 1000000;
  pushN(a, kN * 3, t);
  SampleFrame f;
  bool valid = false;
  for (uint32_t k = 0; k < 3; ++k) {
    TEST_ASSERT_TRUE(s.next(f, valid));
    TEST_ASSERT_TRUE(valid);
    TEST_ASSERT_EQUAL_UINT64(k * kN, f.first_index);
    TEST_ASSERT_EQUAL_UINT64((k + 1) * kN, f.end_index);
    TEST_ASSERT_EQUAL_UINT64(1000000 + k * kN * kP, f.start_us);
    TEST_ASSERT_EQUAL_UINT16(kN, f.count);
    TEST_ASSERT_EQUAL_UINT16(0, f.flags);
    TEST_ASSERT_EQUAL_UINT64(1000 + (k + 1) * 10, frameEndMs(f));
  }
  TEST_ASSERT_FALSE(s.next(f, valid));
  TEST_ASSERT_EQUAL_UINT32(3, s.stats().frames_valid);
}

void test_partial_frame_not_committed_until_full() {
  FrameRing ring;
  FrameAssembler a(ring);
  uint64_t t = 0;
  pushN(a, kN - 1, t);
  TEST_ASSERT_EQUAL_UINT32(0, ring.size());
  pushN(a, 1, t);
  TEST_ASSERT_EQUAL_UINT32(1, ring.size());
}

void test_flush_partial_marks_incomplete_and_invalid() {
  FrameRing ring;
  FrameAssembler a(ring);
  Sampler s(ring);
  uint64_t t = 0;
  pushN(a, 7, t);
  a.flushPartial();
  SampleFrame f;
  bool valid = true;
  TEST_ASSERT_TRUE(s.next(f, valid));
  TEST_ASSERT_FALSE(valid);
  TEST_ASSERT_TRUE(f.flags & kFrameIncomplete);
  TEST_ASSERT_EQUAL_UINT16(7, f.count);
}

void test_ring_overflow_drops_and_flags_gap() {
  FrameRing ring;
  FrameAssembler a(ring);
  Sampler s(ring);
  uint64_t t = 0;
  pushN(a, kN * (FrameRing::kCapacity + 2), t);  // consumer stalled
  TEST_ASSERT_EQUAL_UINT32(2, a.droppedFrames());
  SampleFrame f;
  bool valid = false;
  for (uint32_t k = 0; k < FrameRing::kCapacity; ++k) TEST_ASSERT_TRUE(s.next(f, valid));
  pushN(a, kN, t);  // next committed frame follows the dropped ones
  TEST_ASSERT_TRUE(s.next(f, valid));
  TEST_ASSERT_TRUE(f.flags & kFrameGapBefore);
  TEST_ASSERT_TRUE(valid);  // its own samples are fine
  TEST_ASSERT_EQUAL_UINT32(1, s.stats().gaps);
}

void test_missed_tick_inside_frame_invalidates_it() {
  FrameRing ring;
  FrameAssembler a(ring);
  Sampler s(ring);
  uint64_t t = 0;
  pushN(a, 5, t);
  t += kP;  // one sampling instant skipped
  pushN(a, kN - 5, t);
  SampleFrame f;
  bool valid = true;
  TEST_ASSERT_TRUE(s.next(f, valid));
  TEST_ASSERT_FALSE(valid);
  TEST_ASSERT_TRUE(f.flags & kFrameMissedTick);
  TEST_ASSERT_EQUAL_UINT64(kN + 1, f.end_index);
  TEST_ASSERT_EQUAL_UINT64(1, a.missedTicks());
}

void test_missed_tick_at_boundary_is_gap_before() {
  FrameRing ring;
  FrameAssembler a(ring);
  Sampler s(ring);
  uint64_t t = 0;
  pushN(a, kN, t);
  t += 3 * kP;  // three instants lost between frames
  pushN(a, kN, t);
  SampleFrame f;
  bool valid = false;
  TEST_ASSERT_TRUE(s.next(f, valid));
  TEST_ASSERT_TRUE(s.next(f, valid));
  TEST_ASSERT_TRUE(valid);
  TEST_ASSERT_TRUE(f.flags & kFrameGapBefore);
  TEST_ASSERT_EQUAL_UINT64(kN + 3, f.first_index);
}

void test_jitter_within_tolerance_is_clean_beyond_is_flagged() {
  FrameRing ring;
  FrameAssembler a(ring);
  Sampler s(ring);
  uint64_t t = 0;
  for (uint32_t i = 0; i < kN; ++i) {
    a.pushSample(1650, true, t);
    t += (i % 2 == 0) ? kP + 100 : kP - 100;  // +/-100 us: inside 150 us tolerance
  }
  SampleFrame f;
  bool valid = false;
  TEST_ASSERT_TRUE(s.next(f, valid));
  TEST_ASSERT_FALSE(f.flags & kFrameTimingJitter);
  for (uint32_t i = 0; i < kN; ++i) {
    a.pushSample(1650, true, t);
    t += (i == 3) ? kP + 200 : kP;  // late by 200 us, not a full period
  }
  TEST_ASSERT_TRUE(s.next(f, valid));
  TEST_ASSERT_TRUE(f.flags & kFrameTimingJitter);
  TEST_ASSERT_TRUE(valid);  // jitter is a warning only
}

void test_adc_error_and_implausible_values_invalidate() {
  FrameRing ring;
  FrameAssembler a(ring);
  Sampler s(ring);
  uint64_t t = 0;
  for (uint32_t i = 0; i < kN; ++i) {
    a.pushSample(i == 4 ? 0 : 1650, i != 4, t);
    t += kP;
  }
  for (uint32_t i = 0; i < kN; ++i) {
    a.pushSample(i == 9 ? 4000 : 1650, true, t);  // beyond 3.3 V: impossible
    t += kP;
  }
  SampleFrame f;
  bool valid = true;
  TEST_ASSERT_TRUE(s.next(f, valid));
  TEST_ASSERT_FALSE(valid);
  TEST_ASSERT_TRUE(f.flags & kFrameAdcError);
  TEST_ASSERT_TRUE(s.next(f, valid));
  TEST_ASSERT_FALSE(valid);
  TEST_ASSERT_EQUAL_UINT16(0, f.samples[9]);
  TEST_ASSERT_EQUAL_UINT32(2, s.stats().frames_invalid);
}

void test_consumer_detects_index_discontinuity() {
  FrameRing ring;
  Sampler s(ring);
  SampleFrame f = {};
  f.count = kN;
  f.first_index = 0;
  f.end_index = kN;
  ring.push(f);
  f.first_index = 5 * kN;  // e.g. producer restarted
  f.end_index = 6 * kN;
  ring.push(f);
  SampleFrame out;
  bool valid = false;
  TEST_ASSERT_TRUE(s.next(out, valid));
  TEST_ASSERT_FALSE(out.flags & kFrameGapBefore);
  TEST_ASSERT_TRUE(s.next(out, valid));
  TEST_ASSERT_TRUE(out.flags & kFrameGapBefore);
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_frame_assembly_indices_and_timestamps);
  RUN_TEST(test_partial_frame_not_committed_until_full);
  RUN_TEST(test_flush_partial_marks_incomplete_and_invalid);
  RUN_TEST(test_ring_overflow_drops_and_flags_gap);
  RUN_TEST(test_missed_tick_inside_frame_invalidates_it);
  RUN_TEST(test_missed_tick_at_boundary_is_gap_before);
  RUN_TEST(test_jitter_within_tolerance_is_clean_beyond_is_flagged);
  RUN_TEST(test_adc_error_and_implausible_values_invalidate);
  RUN_TEST(test_consumer_detects_index_discontinuity);
  return UNITY_END();
}
