/*
 * Copyright (C) 2026 The LineageOS Project
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace marble_udals {

struct CalibrationPoint {
    float dbv = 0.0f;
    float ch[4] = {0.0f, 0.0f, 0.0f, 0.0f};  // C, R, G, B
};

struct RoiRect {
    int left = 0;
    int top = 0;
    int right = 0;
    int bottom = 0;

    int width() const { return right - left; }
    int height() const { return bottom - top; }
};

struct UdalsConfig {
    int centerX = 745;
    int centerY = 51;
    int radii[3] = {18, 34, 47};
    double channelCoef[5] = {424.993, 8.712, -5.631, 5.99, -10.11};
    double channelScale[4] = {1.0, 1.0, 1.0, 1.0};  // Per-unit factory C, R, G, B gain
    std::vector<CalibrationPoint> lutW;
    std::vector<CalibrationPoint> lutR;
    std::vector<CalibrationPoint> lutG;
    std::vector<CalibrationPoint> lutB;
    // Optional per-unit factory white-screen bleed calibration (ver_w != 0).
    // Used as a per-channel scale ratio caliLutW(dbv) / lutW(dbv), matching stock.
    std::vector<CalibrationPoint> caliLutW;

    RoiRect computeCwbRoi(int panelWidth = 1080, int panelHeight = 2400) const;
};

// Loads the "Als" section (cwbInfo, panel_Info_cali_ori for sns_tcs3701,
// channel_coef) from lightSensorConfig.json. Returns true on success.
bool loadUdalsConfig(const std::string& path, UdalsConfig* out);

// Loads optional per-unit factory calibration (panel_Info_cali.data_w when
// ver_w != "0" and channel_scale.scale_data) from lightSensorCali.json.
// Returns true if either calibration table or channel scales were loaded.
bool loadUdalsCalibration(const std::string& path, UdalsConfig* cfg);

// Populates built-in fallback marble calibration if JSON is unavailable.
UdalsConfig makeFallbackMarbleConfig();

class UdalsProcessor {
  public:
    explicit UdalsProcessor(const UdalsConfig& config, int panelWidth = 1080,
                            int panelHeight = 2400);

    const RoiRect& roi() const { return mRoi; }
    const UdalsConfig& config() const { return mConfig; }
    size_t samplePixelCount() const { return mSamplePixelCount; }

    // Samples linear (gamma 2.2 decoded) weighted average RGB in [0, 1]^3
    // from an RGBA_8888 ROI buffer whose (0, 0) maps to (roi.left, roi.top).
    bool sampleRgbaBuffer(const uint8_t* data, uint32_t width, uint32_t height,
                          uint32_t stridePixels, float* outR, float* outG, float* outB) const;

    // Estimates OLED bleed counts [C, R, G, B] for the given DBV and linear RGB.
    void estimateBleed(float dbv, float r, float g, float b, double outBleed[4]) const;

    // Computes compensated ambient lux from raw SLPI [nor_C, nor_R, nor_G, nor_B]
    // and estimated bleed [C, R, G, B].
    float computeLux(const float raw[4], const double bleed[4]) const;

    // Resets median filter and hysteresis state (call on screen off/AOD/wake).
    void resetFilter();

    // Applies 3-sample median filter and 5% hysteresis gate. Returns true if
    // the new lux should be reported to SLPI.
    bool filterAndCheckReport(float rawLux, float* outLux);

  private:
    struct SampleBlock {
        int16_t x0;
        int16_t y0;
        int8_t w;
        int8_t h;
        float wR;
        float wG;
        float wB;
    };

    static void interpolateLut(const std::vector<CalibrationPoint>& lut, float dbv,
                               double outCh[4]);
    static double interpolateChannel(const std::vector<CalibrationPoint>& lut, float dbv,
                                     int channel);

    UdalsConfig mConfig;
    RoiRect mRoi;
    std::array<float, 256> mGammaLut{};
    std::vector<SampleBlock> mBlocks;
    size_t mSamplePixelCount = 0;
    double mTotalWeightR = 0.0;
    double mTotalWeightG = 0.0;
    double mTotalWeightB = 0.0;
    bool mHasCalOverlap = false;
    float mCalMaxDbv = 0.0f;
    std::array<float, 4> mCalMinDbv{{-1.0f, -1.0f, -1.0f, -1.0f}};

    float mWindow[3] = {0.0f, 0.0f, 0.0f};
    int mWindowCount = 0;
    int mWindowIdx = 0;
    float mLastReportedLux = -1.0f;
};

}  // namespace marble_udals
