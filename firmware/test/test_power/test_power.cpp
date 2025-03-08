// Unit tests for supply-state classification and shutdown decisions.
#include <unity.h>

#include "power.h"

using namespace shedwatch;

namespace {

struct Run {
  PowerMonitor pm;
  uint64_t t = 0;
  void feed(bool ext, float v, uint32_t ms, uint32_t step = 100) {
    for (uint32_t k = 0; k < ms / step; ++k) {
      t += step;
      PowerSample s;
      s.external_present = ext;
      s.battery_v = v;
      pm.update(t, s);
    }
  }
};

}  // namespace

void setUp() {}
void tearDown() {}

void test_thresholds_valid() {
  TEST_ASSERT_TRUE(PowerThresholds().isValid());
  PowerThresholds bad;
  bad.critical_v = 3.7f;
  TEST_ASSERT_FALSE(bad.isValid());
}

void test_divider_conversion() {
  TEST_ASSERT_FLOAT_WITHIN(1e-4f, 4.1f, batteryVoltsFromDivider(2050, 2.0f));
}

void test_external_supply_state() {
  Run r;
  r.feed(true, 4.1f, 1000);
  TEST_ASSERT_EQUAL(SupplyState::External, r.pm.state());
  TEST_ASSERT_TRUE(r.pm.externalPresent());
  SupplyState prev;
  TEST_ASSERT_TRUE(r.pm.consumeStateChange(prev));
  TEST_ASSERT_EQUAL(SupplyState::Unknown, prev);
  TEST_ASSERT_FALSE(r.pm.consumeStateChange(prev));
}

void test_external_loss_is_debounced() {
  Run r;
  r.feed(true, 4.1f, 1000);
  r.feed(false, 4.0f, 100);  // 100 ms: shorter than the 200 ms debounce
  TEST_ASSERT_EQUAL(SupplyState::External, r.pm.state());
  r.feed(true, 4.1f, 300);
  TEST_ASSERT_EQUAL(SupplyState::External, r.pm.state());
  r.feed(false, 4.0f, 500);
  TEST_ASSERT_EQUAL(SupplyState::Battery, r.pm.state());
}

void test_low_battery_hysteresis() {
  Run r;
  r.feed(false, 3.45f, 3000);
  TEST_ASSERT_EQUAL(SupplyState::BatteryLow, r.pm.state());
  r.feed(false, 3.55f, 3000);  // above low (3.50) but below clear (3.60)
  TEST_ASSERT_EQUAL(SupplyState::BatteryLow, r.pm.state());
  r.feed(false, 3.65f, 3000);
  TEST_ASSERT_EQUAL(SupplyState::Battery, r.pm.state());
}

void test_critical_requires_hold_before_shutdown() {
  Run r;
  r.feed(false, 3.7f, 1000);
  r.feed(false, 3.2f, 2000);  // filtered value falls below 3.30 V
  TEST_ASSERT_FALSE(r.pm.shutdownRequested());
  r.feed(false, 3.2f, 6000);
  TEST_ASSERT_TRUE(r.pm.shutdownRequested());
  TEST_ASSERT_EQUAL(SupplyState::BatteryCritical, r.pm.state());
}

void test_brief_load_dip_does_not_trigger_shutdown() {
  Run r;
  r.feed(false, 3.6f, 2000);
  r.feed(false, 2.9f, 200);  // SD write current spike
  r.feed(false, 3.6f, 10000);
  TEST_ASSERT_FALSE(r.pm.shutdownRequested());
}

void test_external_return_cancels_shutdown() {
  Run r;
  r.feed(false, 3.2f, 8000);
  TEST_ASSERT_TRUE(r.pm.shutdownRequested());
  r.feed(true, 3.25f, 500);
  TEST_ASSERT_FALSE(r.pm.shutdownRequested());
  TEST_ASSERT_EQUAL(SupplyState::External, r.pm.state());
}

void test_implausible_battery_reading_is_fault() {
  Run r;
  r.feed(true, 0.1f, 1000);  // cell absent or divider open
  TEST_ASSERT_TRUE(r.pm.batteryFault());
  TEST_ASSERT_EQUAL(SupplyState::External, r.pm.state());
  r.feed(false, 0.1f, 1000);
  TEST_ASSERT_EQUAL(SupplyState::Battery, r.pm.state());
  TEST_ASSERT_FALSE(r.pm.shutdownRequested());
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_thresholds_valid);
  RUN_TEST(test_divider_conversion);
  RUN_TEST(test_external_supply_state);
  RUN_TEST(test_external_loss_is_debounced);
  RUN_TEST(test_low_battery_hysteresis);
  RUN_TEST(test_critical_requires_hold_before_shutdown);
  RUN_TEST(test_brief_load_dip_does_not_trigger_shutdown);
  RUN_TEST(test_external_return_cancels_shutdown);
  RUN_TEST(test_implausible_battery_reading_is_fault);
  return UNITY_END();
}
