// Synthetic waveform generation for host tests.
//
// Produces ADC-pin millivolt samples for a mains voltage profile using the
// nominal front-end model: x[mV] = bias + v(t) / gain, rounded to 1 mV and
// clamped to the ADC range. Gaussian noise can be added at the ADC pin.
// These are software tests of the signal path; they say nothing about the
// accuracy of any physical front end.
#pragma once

#include <math.h>
#include <stdint.h>

#include <vector>

#include "config.h"
#include "pipeline.h"
#include "sampler.h"

namespace testsupport {

constexpr double kPi = 3.14159265358979323846;

class Lcg {
 public:
  explicit Lcg(uint64_t seed) : s_(seed ? seed : 1) {}
  double uniform() {
    s_ = s_ * 6364136223846793005ULL + 1442695040888963407ULL;
    return static_cast<double>((s_ >> 11) + 1) / 9007199254740993.0;  // (0, 1]
  }
  double gaussian() {
    const double u1 = uniform();
    const double u2 = uniform();
    return sqrt(-2.0 * log(u1)) * cos(2.0 * kPi * u2);
  }

 private:
  uint64_t s_;
};

struct FrontEnd {
  double gain_v_per_mv = shedwatch::cfg::kDefaultGainVPerMv;
  double bias_mv = shedwatch::cfg::kAdcBiasNominalMv;
};

struct WaveParams {
  double freq_hz = 50.0;
  double phase_rad = 0.0;
  double noise_mv = 0.0;
  double third_harmonic_pu = 0.0;  // amplitude relative to fundamental
  uint64_t seed = 12345;
  FrontEnd fe;
};

class WaveSource {
 public:
  explicit WaveSource(const WaveParams& p = WaveParams()) : p_(p), rng_(p.seed) {}

  // Sample `index` (at the configured sample rate) of a waveform whose
  // fundamental RMS is `rms_v`. Phase is continuous across amplitude changes.
  uint16_t sample(uint64_t index, double rms_v) {
    const double t = static_cast<double>(index) / shedwatch::cfg::kSampleRateHz;
    const double w = 2.0 * kPi * p_.freq_hz * t + p_.phase_rad;
    const double peak = sqrt(2.0) * rms_v;
    const double v = peak * (sin(w) + p_.third_harmonic_pu * sin(3.0 * w));
    double mv = p_.fe.bias_mv + v / p_.fe.gain_v_per_mv;
    if (p_.noise_mv > 0.0) mv += p_.noise_mv * rng_.gaussian();
    mv = floor(mv + 0.5);
    if (mv < 0.0) mv = 0.0;
    if (mv > 3300.0) mv = 3300.0;
    return static_cast<uint16_t>(mv);
  }

  void fill(uint16_t* out, size_t n, uint64_t first_index, double rms_v) {
    for (size_t i = 0; i < n; ++i) out[i] = sample(first_index + i, rms_v);
  }

  WaveParams& params() { return p_; }

 private:
  WaveParams p_;
  Lcg rng_;
};

struct Segment {
  double seconds;
  double rms_v;
};

// Drives the full acquisition + processing chain sample by sample.
struct Harness {
  shedwatch::FrameRing ring;
  shedwatch::FrameAssembler assembler;
  shedwatch::Sampler sampler;
  shedwatch::MeasurementPipeline pipeline;
  WaveSource source;
  std::vector<shedwatch::VoltageEvent> events;
  std::vector<shedwatch::MinuteSummary> summaries;
  uint64_t index = 0;

  explicit Harness(const WaveParams& p = WaveParams(),
                   const shedwatch::EventThresholds& th = shedwatch::EventThresholds(),
                   const shedwatch::RmsCalibration& cal = shedwatch::RmsCalibration())
      : assembler(ring), sampler(ring), pipeline(th, cal), source(p) {}

  uint64_t nowUs() const { return index * shedwatch::cfg::kSamplePeriodUs; }
  double nowS() const { return static_cast<double>(index) / shedwatch::cfg::kSampleRateHz; }

  void pushRaw(uint16_t mv, bool ok = true) {
    assembler.pushSample(mv, ok, nowUs());
    ++index;
    drain();
  }

  void run(const std::vector<Segment>& segments) {
    for (const Segment& s : segments) {
      const uint64_t n = static_cast<uint64_t>(llround(s.seconds * shedwatch::cfg::kSampleRateHz));
      for (uint64_t i = 0; i < n; ++i) pushRaw(source.sample(index, s.rms_v));
    }
  }

  // Simulates lost sampling instants: time advances, nothing is pushed.
  void skip(uint64_t samples) { index += samples; }

  void drain() {
    shedwatch::SampleFrame f;
    bool valid = false;
    while (sampler.next(f, valid)) pipeline.processFrame(f, valid);
    shedwatch::VoltageEvent e;
    while (pipeline.popEvent(e)) events.push_back(e);
    shedwatch::MinuteSummary s;
    while (pipeline.popSummary(s)) summaries.push_back(s);
  }

  void finish() {
    pipeline.forceClose(nowUs() / 1000);
    drain();
  }
};

}  // namespace testsupport
