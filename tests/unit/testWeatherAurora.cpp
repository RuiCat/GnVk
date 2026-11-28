// testWeatherAurora.cpp — 天气极光扩展：既有预设回归（aurora 恒 0）、新预设、过渡、限幅。
#include "testFramework.h"

#include "weather.h"

#include <cmath>
#include <limits>

using namespace GN3d;

TEST_CASE(weatherExistingPresetsAuroraZero) {
    // 回归守卫：6 个既有预设 aurora 恒 0，output 透传 0。
    const WeatherPreset presets[] = {WeatherPreset::CLEAR, WeatherPreset::CLOUDY,
                                     WeatherPreset::RAIN, WeatherPreset::SNOW,
                                     WeatherPreset::FOG, WeatherPreset::STORM};
    for (WeatherPreset p : presets) {
        CHECK_NEAR(weatherPresetState(p).aurora, 0.0f, 1e-6);
        WeatherSystem w;
        w.reset(p);
        CHECK_NEAR(w.output().aurora, 0.0f, 1e-6);
    }
}

TEST_CASE(weatherAuroraNightPreset) {
    const WeatherState st = weatherPresetState(WeatherPreset::AURORA_NIGHT);
    CHECK_NEAR(st.aurora, 0.8f, 1e-6);
    CHECK(st.snow > 0.0f && st.snow < 0.3f);
    CHECK(st.cloudCoverage < 0.2f);
    CHECK_NEAR(st.rain, 0.0f, 1e-6);
}

TEST_CASE(weatherAuroraTransition) {
    WeatherSystem w;
    w.reset(WeatherPreset::CLEAR);
    w.setPreset(WeatherPreset::AURORA_NIGHT, 2.0f);
    w.update(1.0f); // smoothstep(0.5)=0.5
    CHECK_NEAR(w.state().aurora, 0.4f, 1e-4);
    w.update(1.0f);
    CHECK_NEAR(w.state().aurora, 0.8f, 1e-5);
    CHECK_NEAR(w.output().aurora, 0.8f, 1e-5);
}

TEST_CASE(weatherAuroraClamp) {
    WeatherState st = weatherPresetState(WeatherPreset::CLEAR);
    st.aurora = std::numeric_limits<float>::quiet_NaN();
    WeatherSystem w;
    w.setState(st, 0.0f);
    CHECK_NEAR(w.state().aurora, 0.0f, 1e-6);
    st.aurora = 3.0f;
    w.setState(st, 0.0f);
    CHECK_NEAR(w.state().aurora, 1.0f, 1e-6);
}
