// Unit tests for runtime configuration parsing and serial commands.
#include <string.h>
#include <unity.h>

#include "settings.h"

using namespace shedwatch;

void setUp() {}
void tearDown() {}

void test_logger_id_validation() {
  TEST_ASSERT_TRUE(isValidLoggerId("SW-L03"));
  TEST_ASSERT_TRUE(isValidLoggerId("SYN-L01"));
  TEST_ASSERT_FALSE(isValidLoggerId(""));
  TEST_ASSERT_FALSE(isValidLoggerId("sw-l03"));
  TEST_ASSERT_FALSE(isValidLoggerId("SW L03"));
  TEST_ASSERT_FALSE(isValidLoggerId("SW-L0123456789AB"));  // 16 characters
}

void test_parse_complete_config() {
  const char* text =
      "# Shedwatch logger configuration\n"
      "logger_id = SW-L07\r\n"
      "gain_v_per_mv=0.4071\n"
      "quadratic_v_per_mv2=0.0000012\n"
      "\n"
      "noise_floor_mv=2.6\n";
  RuntimeConfig c;
  char err[64] = "";
  TEST_ASSERT_TRUE_MESSAGE(parseRuntimeConfig(text, c, err, sizeof(err)), err);
  TEST_ASSERT_EQUAL_STRING("SW-L07", c.logger_id);
  TEST_ASSERT_TRUE(c.logger_id_set);
  TEST_ASSERT_TRUE(c.calibration_set);
  TEST_ASSERT_FLOAT_WITHIN(1e-6f, 0.4071f, c.calibration.gain_v_per_mv);
  TEST_ASSERT_FLOAT_WITHIN(1e-9f, 1.2e-6f, c.calibration.quadratic_v_per_mv2);
  TEST_ASSERT_FLOAT_WITHIN(1e-6f, 2.6f, c.calibration.noise_floor_mv);
}

void test_identifier_only_keeps_default_calibration() {
  RuntimeConfig c;
  char err[64];
  TEST_ASSERT_TRUE(parseRuntimeConfig("logger_id=SW-L01", c, err, sizeof(err)));
  TEST_ASSERT_FALSE(c.calibration_set);
  TEST_ASSERT_FLOAT_WITHIN(1e-6f, cfg::kDefaultGainVPerMv, c.calibration.gain_v_per_mv);
}

void test_errors_leave_config_unchanged() {
  RuntimeConfig c;
  char err[64];
  TEST_ASSERT_FALSE(parseRuntimeConfig("logger_id=SW-L02\ngain_v_per_mv=abc\n", c, err, sizeof(err)));
  TEST_ASSERT_EQUAL_STRING("SW-L00", c.logger_id);
  TEST_ASSERT_TRUE(strstr(err, "line 2") != nullptr);
  TEST_ASSERT_FALSE(parseRuntimeConfig("colour=blue\n", c, err, sizeof(err)));
  TEST_ASSERT_FALSE(parseRuntimeConfig("logger_id=bad id\n", c, err, sizeof(err)));
  TEST_ASSERT_FALSE(parseRuntimeConfig("gain_v_per_mv=-0.4\n", c, err, sizeof(err)));
  TEST_ASSERT_FALSE(parseRuntimeConfig("noise_floor_mv\n", c, err, sizeof(err)));
}

void test_serial_commands() {
  Command c = parseCommand("T1740787200");
  TEST_ASSERT_EQUAL(CommandType::SetTime, c.type);
  TEST_ASSERT_EQUAL_INT64(1740787200LL, c.epoch_s);
  TEST_ASSERT_EQUAL(CommandType::Invalid, parseCommand("T").type);
  TEST_ASSERT_EQUAL(CommandType::Invalid, parseCommand("T17x").type);
  TEST_ASSERT_EQUAL(CommandType::Invalid, parseCommand("T-5").type);
  TEST_ASSERT_EQUAL(CommandType::Status, parseCommand("S").type);
  TEST_ASSERT_EQUAL(CommandType::Flush, parseCommand("F").type);
  TEST_ASSERT_EQUAL(CommandType::Invalid, parseCommand("Sx").type);
  TEST_ASSERT_EQUAL(CommandType::None, parseCommand("").type);
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_logger_id_validation);
  RUN_TEST(test_parse_complete_config);
  RUN_TEST(test_identifier_only_keeps_default_calibration);
  RUN_TEST(test_errors_leave_config_unchanged);
  RUN_TEST(test_serial_commands);
  return UNITY_END();
}
