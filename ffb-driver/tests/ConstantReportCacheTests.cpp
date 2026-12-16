#include <iostream>
#include "../shared/ConstantReportCache.h"

int main() {
    using namespace dfgt::reports;
    ConstantReportCache cache;
    const auto force = Constant(1000);
    const auto sameEncoding = Constant(1001);
    const auto otherForce = Constant(2000);
    if (force != sameEncoding || force == otherForce) return 1;
    if (cache.CanSkip(force, 100)) return 2;
    cache.RecordSuccess(force, 100);
    if (!cache.CanSkip(force, 100) || !cache.CanSkip(sameEncoding, 119)) return 3;
    if (cache.CanSkip(force, 120) || cache.CanSkip(force, 99) ||
        cache.CanSkip(otherForce, 101)) return 4;
    // A skip never refreshes the deadline; only a successful actual write does.
    if (!cache.CanSkip(force, 119) || cache.CanSkip(force, 120)) return 5;
    cache.RecordSuccess(force, 120);
    if (!cache.CanSkip(force, 139)) return 6;
    cache.Invalidate();
    if (cache.CanSkip(force, 121)) return 7;
    const OutputReport nonConstant[] = {
        StopAll(), StopSlotOne(), StopSlotTwo(), StopSlotThree(), StopSlotFour(),
        DisableAutoCenter(), Range(900), Constant(0), Spring(1000,1000,0,0,1000,1000),
        Damper(1000,1000,1000,1000), Friction(1000,1000,1000,1000)
    };
    for (const auto& report : nonConstant) {
        cache.RecordSuccess(report, 100);
        if (cache.CanSkip(report, 101) || cache.CanSkip(force, 101)) return 8;
    }
    std::cout << "Constant report cache checks passed\n";
    return 0;
}
