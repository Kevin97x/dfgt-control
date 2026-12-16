#include <iostream>
#include "../shared/TimingSamples.h"
int main() {
    dfgt::timing::Samples<4> empty;
    if (empty.Finish().count != 0) return 1;
    dfgt::timing::Samples<4> samples;
    samples.Add(10, 40);
    samples.Add(10, 20);
    samples.Add(10, 50);
    samples.Add(10, 30);
    samples.Add(0, 1000);
    samples.Add(10, 9);
    samples.Add(-1, -1);
    const auto result = samples.Finish();
    if (result.count != 4 || result.dropped != 3 || result.mean != 25 ||
        result.p50 != 20 || result.p95 != 40 || result.p99 != 40 ||
        result.maximum != 40) return 2;
    dfgt::timing::Samples<2> zero;
    zero.Add(0, 0);
    zero.Add(2, 1);
    const auto one = zero.Finish();
    if (one.count != 1 || one.dropped != 1 || one.maximum != 0) return 3;
    std::cout << "Bounded timing statistics passed\n";
    return 0;
}
