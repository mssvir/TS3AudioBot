// TS3AudioBot contributors. Licensed under OSL-3.0.
#pragma once
#include <algorithm>
#include <cmath>
namespace mssv {
inline constexpr float human_volume_min=0.f,human_volume_max=100.f;
inline float human_volume_to_factor(float value) noexcept {
    constexpr float a=1e-2f,b=4.61512f;
    if(value<human_volume_min)return 0.f;
    if(value>human_volume_max)return 1.f;
    value=(value-human_volume_min)/(human_volume_max-human_volume_min);
    return std::clamp(static_cast<float>(static_cast<double>(a)*std::exp(static_cast<double>(b*value)))-a,0.f,1.f);
}
inline float factor_to_human_volume(float value) noexcept {
    constexpr float a=1e-2f,b=4.61512f;
    if(value<0.f)return human_volume_min;
    if(value>1.f)return human_volume_max;
    value=std::clamp(static_cast<float>(std::log(static_cast<double>((value+a)/a))/b),0.f,1.f);
    return value*(human_volume_max-human_volume_min)+human_volume_min;
}
}
