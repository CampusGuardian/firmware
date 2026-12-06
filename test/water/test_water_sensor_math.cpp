#include <cassert>
#include <cmath>
#include <iostream>
#include "cg/water_sensor_math.h"

int main()
{
    assert(std::fabs(CGWaterMath::flowLitresPerMinute(0, 1000)) < 0.0001f);
    assert(std::fabs(CGWaterMath::flowLitresPerMinute(15, 2000) - 1.0f) < 0.001f);
    assert(std::fabs(CGWaterMath::flowLitresPerMinute(450, 60000) - 1.0f) < 0.001f);
    assert(std::fabs(CGWaterMath::totalLitres(450) - 1.0f) < 0.001f);
    assert(std::fabs(CGWaterMath::flowLitresPerMinute(100, 0)) < 0.0001f);
    assert(std::fabs(CGWaterMath::flowLitresPerMinute(100, 1000, 0.0f)) < 0.0001f);
    std::cout << "Water sensor flow conversion tests passed\n";
    return 0;
}
