#include <climits>
#include <cstdlib>
#include <iostream>

#include "../shared/DfgtReports.h"
#include "../shared/SteeringRange.h"
#include "../shared/DfgtNativeMode.h"
#include "../shared/FastStartGate.h"
#include "../shared/IdleScheduler.h"
#include "../shared/SampleCadence.h"

namespace {

void Expect(
    const char* name,
    const dfgt::reports::OutputReport& actual,
    const dfgt::reports::OutputReport& expected) {
    if (actual == expected) return;
    std::cerr << name << " report mismatch\n";
    std::exit(1);
}

} // namespace

int main() {
    using dfgt::reports::OutputReport;

    Expect(
        "stop-all",
        dfgt::reports::StopAll(),
        OutputReport{0x00, 0xF3, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00});
    Expect(
        "disable-auto-center",
        dfgt::reports::DisableAutoCenter(),
        OutputReport{0x00, 0xF5, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00});
    Expect(
        "stop-slot-one",
        dfgt::reports::StopSlotOne(),
        OutputReport{0x00, 0x13, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00});
    Expect(
        "stop-slot-two",
        dfgt::reports::StopSlotTwo(),
        OutputReport{0x00, 0x23, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00});
    Expect(
        "stop-slot-three",
        dfgt::reports::StopSlotThree(),
        OutputReport{0x00, 0x43, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00});
    Expect(
        "stop-slot-four",
        dfgt::reports::StopSlotFour(),
        OutputReport{0x00, 0x83, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00});
    Expect(
        "constant-negative-full",
        dfgt::reports::Constant(-10000),
        OutputReport{0x00, 0x11, 0x08, 0x01, 0x80, 0x00, 0x00, 0x00});
    Expect(
        "constant-positive-full",
        dfgt::reports::Constant(10000),
        OutputReport{0x00, 0x11, 0x08, 0xFF, 0x80, 0x00, 0x00, 0x00});
    Expect(
        "range-40",
        dfgt::reports::Range(40),
        OutputReport{0x00, 0xF8, 0x81, 0x28, 0x00, 0x00, 0x00, 0x00});
    Expect(
        "range-900",
        dfgt::reports::Range(900),
        OutputReport{0x00, 0xF8, 0x81, 0x84, 0x03, 0x00, 0x00, 0x00});
    Expect(
        "spring-below-first-step",
        dfgt::reports::Spring(-700, -700, 0, 0, 10000, 10000),
        OutputReport{0x00, 0x21, 0x0B, 0x7F, 0x7F, 0x00, 0xFF, 0xFF});
    Expect(
        "spring-first-low-step",
        dfgt::reports::Spring(-1500, -1500, 0, 0, 10000, 10000),
        OutputReport{0x00, 0x21, 0x0B, 0x7F, 0x7F, 0x11, 0xFF, 0xFF});
    Expect(
        "damper-low",
        dfgt::reports::Damper(-700, -700, 10000, 10000),
        OutputReport{0x00, 0x41, 0x0C, 0x01, 0x01, 0x01, 0x01, 0xFF});
    Expect(
        "friction-low",
        dfgt::reports::Friction(-700, -700, 10000, 10000),
        OutputReport{0x00, 0x81, 0x0E, 0x11, 0x11, 0xFF, 0x11, 0x00});
    Expect(
        "malicious-int-min-is-clamped",
        dfgt::reports::Damper(INT_MIN, INT_MIN, INT_MAX, INT_MAX),
        OutputReport{0x00, 0x41, 0x0C, 0x0F, 0x01, 0x0F, 0x01, 0xFF});

    Expect("spring-extreme-positive-input-clamped",
        dfgt::reports::Spring(-1500, -1500, INT_MAX, INT_MAX, 10000, 10000),
        dfgt::reports::Spring(-1500, -1500, 10000, 10000, 10000, 10000));
    Expect("spring-extreme-negative-input-clamped",
        dfgt::reports::Spring(-1500, -1500, INT_MIN, INT_MIN, 10000, 10000),
        dfgt::reports::Spring(-1500, -1500, -10000, 0, 10000, 10000));

    using dfgt::native_mode::Classify;
    using dfgt::native_mode::Identity;
    using dfgt::native_mode::BuildNativeModeReports;
    const auto require = [](bool condition, const char* name) {
        if (!condition) {
            std::cerr << name << " check failed\n";
            std::exit(1);
        }
    };
    require(Classify(0x046D, 0xC29A, 0x1300) == Identity::NativePid,
        "native-pid");
    require(Classify(0x046D, 0xC294, 0x1300) == Identity::CompatibilityCandidate,
        "dfgt-compatibility-dfex");
    require(Classify(0x046D, 0xC298, 0x1301) == Identity::CompatibilityCandidate,
        "dfgt-compatibility-dfp");
    require(!BuildNativeModeReports(0x046D, 0xC294, 0x0000), "unknown-revision");
    require(!BuildNativeModeReports(0x046D, 0xC294, 0x1230), "g27");
    require(!BuildNativeModeReports(0x046D, 0xC294, 0x1350), "g29-overlap-start");
    require(!BuildNativeModeReports(0x046D, 0xC298, 0x1357), "g29-overlap-end");
    require(!BuildNativeModeReports(0x046D, 0xC29A, 0x1300), "already-native");
    require(!BuildNativeModeReports(0x046D, 0xC08B, 0x1300), "unrelated-mouse");
    require(!BuildNativeModeReports(0x1234, 0xC294, 0x1300), "wrong-vendor");
    const auto mode = BuildNativeModeReports(0x046D, 0xC294, 0x1300);
    require(mode.has_value(), "candidate-reports");
    Expect("revert-identity", (*mode)[0],
        OutputReport{0x00, 0xF8, 0x0A, 0, 0, 0, 0, 0});
    Expect("select-dfgt-native", (*mode)[1],
        OutputReport{0x00, 0xF8, 0x09, 0x03, 0x01, 0, 0, 0});

    // Revision observed on physical DFGT hardware in native mode.
    require(Classify(0x046D, 0xC29A, 0x1322) == Identity::NativePid,
        "observed-native-revision");
    require(Classify(0x046D, 0xC294, 0x1322) == Identity::CompatibilityCandidate,
        "observed-revision-dfex-candidate");
    require(Classify(0x046D, 0xC298, 0x1322) == Identity::CompatibilityCandidate,
        "observed-revision-dfp-candidate");
    require(!BuildNativeModeReports(0x046D, 0xC29A, 0x1322),
        "observed-native-no-switch");

    using dfgt::native_mode::ReferenceProfile;
    using dfgt::native_mode::CanSwitchReference;
    using dfgt::native_mode::IsReferenceNative;
    const ReferenceProfile reference{0x046D, 0xC294, 0x1322, 1, 4,
        8, 8, 0, 0, 1, true, true};
    require(CanSwitchReference(reference), "reference-profile");
    for (auto member : {&ReferenceProfile::vendor, &ReferenceProfile::product,
            &ReferenceProfile::revision, &ReferenceProfile::usagePage,
            &ReferenceProfile::usage, &ReferenceProfile::inputBytes,
            &ReferenceProfile::outputBytes, &ReferenceProfile::featureBytes,
            &ReferenceProfile::outputButtons, &ReferenceProfile::outputValues}) {
        auto wrong = reference;
        wrong.*member ^= 1u;
        require(!CanSwitchReference(wrong), "reference-profile-mismatch");
    }
    auto wrong = reference;
    wrong.plainInstance = false;
    require(!CanSwitchReference(wrong), "composite-collection-rejected");
    wrong = reference;
    wrong.reportIdZero = false;
    require(!CanSwitchReference(wrong), "report-id-rejected");
    auto native = reference;
    native.product = 0xC29A;
    require(IsReferenceNative(native) && !CanSwitchReference(native), "native-no-switch");
    native.revision = 0x1350;
    require(!IsReferenceNative(native), "native-reference-revision-mismatch");
    using dfgt::native_mode::DecideDiscovery;
    using dfgt::native_mode::DiscoveryDecision;
    require(DecideDiscovery(0, nullptr) == DiscoveryDecision::Missing, "discovery-no-wheel");
    require(DecideDiscovery(2, &reference) == DiscoveryDecision::Ambiguous, "discovery-multiple");
    require(DecideDiscovery(1, nullptr) == DiscoveryDecision::Unavailable, "discovery-metadata");
    require(DecideDiscovery(1, &reference) == DiscoveryDecision::SwitchCandidate, "discovery-compat");
    auto ready = reference;
    ready.product = 0xC29A;
    require(DecideDiscovery(1, &ready) == DiscoveryDecision::NativeReady, "discovery-native");
    ready.revision = 0x1300;
    require(DecideDiscovery(1, &ready) == DiscoveryDecision::NativeReady, "discovery-other-native-revision");
    ready.outputBytes = 7;
    require(DecideDiscovery(1, &ready) == DiscoveryDecision::Unsupported, "discovery-invalid-report");
    ready = reference;
    ready.revision = 0x1350;
    require(DecideDiscovery(1, &ready) == DiscoveryDecision::Unsupported, "discovery-unknown-compat");
    ready = reference;
    ready.product = 0xC29A;
    ready.usage = 2;
    require(DecideDiscovery(1, &ready) == DiscoveryDecision::Unsupported, "discovery-non-wheel-usage");

    dfgt::timing::FastStartGate disabled(false);
    disabled.RecordStop(true, true);
    require(!disabled.Consume(true), "fast-start-disabled");
    dfgt::timing::FastStartGate fast(true);
    require(!fast.Consume(true), "fast-start-no-ack");
    fast.RecordStop(false, true);
    require(!fast.Consume(true), "fast-start-failed-stop");
    fast.RecordStop(true, false);
    require(!fast.Consume(true), "fast-start-not-idle");
    fast.RecordStop(true, true);
    require(!fast.Consume(false) && !fast.Consume(true), "fast-start-ineligible-consumes");
    fast.RecordStop(true, true);
    fast.Invalidate();
    require(!fast.Consume(true), "fast-start-invalidated");
    fast.RecordStop(true, true);
    require(fast.Consume(true) && !fast.Consume(true), "fast-start-one-use");

    using namespace dfgt::reports;
    SteeringRange range;
    require(!SteeringRange::ValidDegrees(39) && SteeringRange::ValidDegrees(40) &&
        SteeringRange::ValidDegrees(900) && !SteeringRange::ValidDegrees(901), "degrees");
    require(SteeringRange::ValidPosition(16383) && !SteeringRange::ValidPosition(16384) &&
        !SteeringRange::ValidPosition(UINT_MAX), "steering-axis");
    require(!range.Update(0, 3000) && !range.Update(16383, 3000), "full travel");
    require(!range.SetDegrees(40) && range.SetBase(500) == Constant(500), "base");
    require(!range.Update(257, 3000) && range.Update(256, 3000) == Constant(-3000) &&
        !range.Update(0, 3000) && !range.Update(1023, 3000), "left hysteresis");
    require(!range.SetBase(-750) && range.Update(1024, 3000) == Constant(-750) &&
        !range.Active(), "restore latest base");
    require(!range.Update(16126, 3000) && range.Update(16127, 3000) == Constant(3000) &&
        !range.Update(16383, 3000) && !range.Update(15360, 3000), "right hysteresis");
    require(!range.SetBase(0) && range.Update(15359, 3000) == StopSlotOne(), "zero restore");
    require(range.Update(0, INT_MAX) == Constant(-5000) &&
        range.Update(16383, 3000) == StopSlotOne() && !range.SetBase(650) &&
        range.Update(16383, 3000) == Constant(3000), "opposite edge");
    require(range.Update(0, 3000) == StopSlotOne() &&
        range.Update(8192, 3000) == Constant(650), "crossing to center");
    require(range.Update(0, 3000) && range.SetDegrees(900) == Constant(650) &&
        !range.SetDegrees(900) && !range.Active(), "release at 900");
    range.SetDegrees(540);
    require(range.Update(0, 3000).has_value(), "engage before stop");
    range.ClearOutput();
    require(!range.Active() && !range.Update(8192, 3000) && range.Degrees() == 540 &&
        range.Update(0, 3000) && range.Update(8192, 3000) == StopSlotOne(), "stop clears base");

    using dfgt::timing::NeedsTimerWork;
    require(!NeedsTimerWork(false, 0, 0), "idle-scheduler-idle");
    require(NeedsTimerWork(true, 0, 0), "idle-scheduler-playing-or-delayed");
    require(NeedsTimerWork(false, 1, 0), "idle-scheduler-constant-reconcile");
    require(NeedsTimerWork(false, 0, -1), "idle-scheduler-periodic-reconcile");

    // Deterministic phase arithmetic: a delayed reply never causes a
    // backlog replay and an exact boundary advances to the following tick.
    {
        using namespace std::chrono;
        using dfgt::timing::NextSampleDeadline;
        using Point = time_point<steady_clock, milliseconds>;
        const Point start{milliseconds(100)};
        const auto period = milliseconds(2);
        require(NextSampleDeadline(start, start, period) == start + period, "cadence-first");
        require(NextSampleDeadline(start, start + milliseconds(1), period) ==
            start + period, "cadence-subtract-work");
        require(NextSampleDeadline(start, start + milliseconds(9), period) ==
            start + milliseconds(10), "cadence-skip-missed");
        require(NextSampleDeadline(start, start + milliseconds(10), period) ==
            start + milliseconds(12), "cadence-no-burst");
        require(NextSampleDeadline(start, start - milliseconds(1), period) ==
            start + milliseconds(1), "cadence-clock-order");
    }

    std::cout << "{\"protocolVectors\":19,\"nativeModeIdentityChecks\":15,"
                 "\"referenceProfileChecks\":15,\"discoveryChecks\":9,\"fastStartChecks\":7,\"idleSchedulerChecks\":4,\"rangeChecks\":13,\"cadenceChecks\":5,\"passed\":true}\n";
    return 0;
}
