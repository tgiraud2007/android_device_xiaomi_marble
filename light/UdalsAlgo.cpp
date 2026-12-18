/*
 * Copyright (C) 2026 The LineageOS Project
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "UdalsAlgo.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <map>
#include <sstream>

namespace marble_udals {

namespace {

constexpr float kMaxLux = 200000.0f;
constexpr float kSaturationThreshold = 16774832.0f;
constexpr double kLuxDivisor = 51200.0;
constexpr float kMaxDbv = 4095.0f;
constexpr double kHbmDbvSpan = 2048.0;
constexpr double kMinCaliRatio = 0.25;
constexpr double kMaxCaliRatio = 2.5;
constexpr double kMinCaliRefFraction = 0.02;
constexpr double kMinChannelScale = 0.5;
constexpr double kMaxChannelScale = 2.0;

// Stock marble tcs3701 optical aperture (19x19 grid of 5x5 px blocks covering
// [centerX - 47 .. centerX + 47] x [centerY - 47 .. centerY + 47], centered on
// (745, 51)). Non-zero blocks only (133 of 361); strictly zero outside
// y in [24..78] (R/B) and [24..83] (G), staying inside the 94 px status bar.
struct ApertureBlockWeight {
    uint8_t row;
    uint8_t col;
    float wR;
    float wG;
    float wB;
};

constexpr int kApertureBlockSize = 5;
constexpr int kApertureHalfSpan = 47;  // (19 * 5 - 1) / 2

constexpr ApertureBlockWeight kStockApertureBlocks[] = {
        {4, 5, 0.000000f, 0.020833f, 0.000000f},   {4, 6, 0.022727f, 0.020833f, 0.000000f},
        {4, 7, 0.022727f, 0.020833f, 0.000000f},   {4, 8, 0.000000f, 0.020833f, 0.000000f},
        {4, 9, 0.000000f, 0.020833f, 0.000000f},   {4, 10, 0.000000f, 0.020833f, 0.000000f},
        {4, 11, 0.000000f, 0.020833f, 0.000000f},  {4, 12, 0.000000f, 0.020833f, 0.000000f},
        {5, 3, 0.000000f, 0.020833f, 0.000000f},   {5, 4, 0.000000f, 0.020833f, 0.000000f},
        {5, 5, 0.047728f, 0.041667f, 0.000000f},   {5, 6, 0.047728f, 0.077381f, 0.000000f},
        {5, 7, 0.047728f, 0.098214f, 0.062500f},   {5, 8, 0.047728f, 0.098214f, 0.062500f},
        {5, 9, 0.047728f, 0.098214f, 0.062500f},   {5, 10, 0.047728f, 0.077381f, 0.000000f},
        {5, 11, 0.022727f, 0.041667f, 0.000000f},  {5, 12, 0.000000f, 0.020833f, 0.000000f},
        {5, 13, 0.000000f, 0.020833f, 0.000000f},  {6, 3, 0.000000f, 0.020833f, 0.000000f},
        {6, 4, 0.047728f, 0.077381f, 0.000000f},   {6, 5, 0.047728f, 0.077381f, 0.062500f},
        {6, 6, 0.095454f, 0.098214f, 0.062500f},   {6, 7, 0.143182f, 0.238096f, 0.062500f},
        {6, 8, 0.143182f, 0.258929f, 0.062500f},   {6, 9, 0.143182f, 0.238096f, 0.062500f},
        {6, 10, 0.095454f, 0.202382f, 0.062500f},  {6, 11, 0.047728f, 0.098214f, 0.062500f},
        {6, 12, 0.047728f, 0.041667f, 0.062500f},  {6, 13, 0.000000f, 0.020833f, 0.000000f},
        {6, 14, 0.000000f, 0.020833f, 0.000000f},  {7, 3, 0.000000f, 0.020833f, 0.000000f},
        {7, 4, 0.047728f, 0.077381f, 0.000000f},   {7, 5, 0.095454f, 0.098214f, 0.062500f},
        {7, 6, 0.143182f, 0.294643f, 0.062500f},   {7, 7, 0.238636f, 0.497026f, 0.124999f},
        {7, 8, 0.309091f, 0.517859f, 0.208333f},   {7, 9, 0.286363f, 0.497026f, 0.208333f},
        {7, 10, 0.213636f, 0.315477f, 0.124999f},  {7, 11, 0.095454f, 0.238096f, 0.062500f},
        {7, 12, 0.047728f, 0.077381f, 0.062500f},  {7, 13, 0.022727f, 0.020833f, 0.000000f},
        {7, 14, 0.000000f, 0.020833f, 0.000000f},  {8, 2, 0.000000f, 0.020833f, 0.000000f},
        {8, 3, 0.022727f, 0.020833f, 0.000000f},   {8, 4, 0.047728f, 0.077381f, 0.062500f},
        {8, 5, 0.095454f, 0.238096f, 0.062500f},   {8, 6, 0.213636f, 0.372025f, 0.124999f},
        {8, 7, 0.356818f, 0.714286f, 0.270834f},   {8, 8, 0.452272f, 0.735120f, 0.270834f},
        {8, 9, 0.452272f, 0.714286f, 0.354166f},   {8, 10, 0.334091f, 0.657738f, 0.270834f},
        {8, 11, 0.143182f, 0.315477f, 0.062500f},  {8, 12, 0.047728f, 0.098214f, 0.062500f},
        {8, 13, 0.000000f, 0.041667f, 0.000000f},  {8, 14, 0.000000f, 0.020833f, 0.000000f},
        {9, 3, 0.000000f, 0.020833f, 0.000000f},   {9, 4, 0.047728f, 0.077381f, 0.000000f},
        {9, 5, 0.095454f, 0.238096f, 0.062500f},   {9, 6, 0.238636f, 0.574406f, 0.208333f},
        {9, 7, 0.404545f, 0.916666f, 0.270834f},   {9, 8, 0.477273f, 0.860119f, 0.666666f},
        {9, 9, 0.500000f, 1.000000f, 0.666666f},   {9, 10, 0.356818f, 0.895833f, 0.354166f},
        {9, 11, 0.190909f, 0.440478f, 0.124999f},  {9, 12, 0.095454f, 0.098214f, 0.062500f},
        {9, 13, 0.022727f, 0.041667f, 0.062500f},  {9, 14, 0.000000f, 0.020833f, 0.000000f},
        {10, 3, 0.000000f, 0.020833f, 0.000000f},  {10, 4, 0.047728f, 0.077381f, 0.000000f},
        {10, 5, 0.095454f, 0.238096f, 0.062500f},  {10, 6, 0.213636f, 0.497026f, 0.124999f},
        {10, 7, 0.381818f, 0.714286f, 0.270834f},  {10, 8, 0.477273f, 0.714286f, 0.666666f},
        {10, 9, 0.477273f, 0.735120f, 0.750000f},  {10, 10, 0.356818f, 0.693453f, 0.354166f},
        {10, 11, 0.190909f, 0.315477f, 0.124999f}, {10, 12, 0.095454f, 0.098214f, 0.062500f},
        {10, 13, 0.022727f, 0.077381f, 0.000000f}, {10, 14, 0.000000f, 0.020833f, 0.000000f},
        {11, 3, 0.000000f, 0.020833f, 0.000000f},  {11, 4, 0.025000f, 0.041667f, 0.000000f},
        {11, 5, 0.047728f, 0.098214f, 0.062500f},  {11, 6, 0.143182f, 0.238096f, 0.062500f},
        {11, 7, 0.238636f, 0.315477f, 0.208333f},  {11, 8, 0.309091f, 0.517859f, 0.270834f},
        {11, 9, 0.309091f, 0.497026f, 0.270834f},  {11, 10, 0.238636f, 0.315477f, 0.208333f},
        {11, 11, 0.143182f, 0.238096f, 0.062500f}, {11, 12, 0.047728f, 0.077381f, 0.062500f},
        {11, 13, 0.025000f, 0.020833f, 0.000000f}, {11, 14, 0.000000f, 0.020833f, 0.000000f},
        {12, 3, 0.000000f, 0.020833f, 0.000000f},  {12, 4, 0.000000f, 0.020833f, 0.000000f},
        {12, 5, 0.047728f, 0.041667f, 0.000000f},  {12, 6, 0.047728f, 0.098214f, 0.062500f},
        {12, 7, 0.118182f, 0.238096f, 0.062500f},  {12, 8, 0.143182f, 0.238096f, 0.062500f},
        {12, 9, 0.143182f, 0.238096f, 0.062500f},  {12, 10, 0.095454f, 0.154762f, 0.062500f},
        {12, 11, 0.047728f, 0.098214f, 0.062500f}, {12, 12, 0.047728f, 0.077381f, 0.062500f},
        {12, 13, 0.022727f, 0.020833f, 0.000000f}, {12, 14, 0.000000f, 0.020833f, 0.000000f},
        {13, 4, 0.000000f, 0.020833f, 0.000000f},  {13, 5, 0.000000f, 0.020833f, 0.000000f},
        {13, 6, 0.022727f, 0.020833f, 0.000000f},  {13, 7, 0.047728f, 0.077381f, 0.062500f},
        {13, 8, 0.047728f, 0.077381f, 0.062500f},  {13, 9, 0.047728f, 0.077381f, 0.062500f},
        {13, 10, 0.047728f, 0.077381f, 0.062500f}, {13, 11, 0.047728f, 0.077381f, 0.000000f},
        {13, 12, 0.047728f, 0.020833f, 0.000000f}, {13, 13, 0.022727f, 0.020833f, 0.000000f},
        {13, 14, 0.000000f, 0.020833f, 0.000000f}, {14, 5, 0.000000f, 0.020833f, 0.000000f},
        {14, 6, 0.000000f, 0.020833f, 0.000000f},  {14, 7, 0.000000f, 0.020833f, 0.000000f},
        {14, 8, 0.022727f, 0.020833f, 0.062500f},  {14, 9, 0.000000f, 0.020833f, 0.000000f},
        {14, 10, 0.022727f, 0.020833f, 0.000000f}, {14, 11, 0.022727f, 0.020833f, 0.000000f},
        {14, 12, 0.000000f, 0.020833f, 0.000000f}, {14, 13, 0.000000f, 0.020833f, 0.000000f},
        {14, 14, 0.000000f, 0.020833f, 0.000000f}, {15, 6, 0.000000f, 0.020833f, 0.000000f},
        {15, 7, 0.000000f, 0.020833f, 0.000000f},  {15, 8, 0.000000f, 0.020833f, 0.000000f},
        {15, 9, 0.000000f, 0.020833f, 0.000000f},  {15, 10, 0.000000f, 0.020833f, 0.000000f},
        {15, 11, 0.000000f, 0.020833f, 0.000000f}, {15, 12, 0.000000f, 0.020833f, 0.000000f},
        {15, 13, 0.000000f, 0.020833f, 0.000000f},
};

// Minimal self-contained JSON value/parser so UdalsAlgo stays dependency-free
// and testable on host without Android-only libraries.
struct JsonValue {
    enum class Type { Null, Bool, Number, String, Array, Object };
    Type type = Type::Null;
    std::string str;
    std::vector<JsonValue> arr;
    std::map<std::string, JsonValue> obj;

    const JsonValue* get(const std::string& key) const {
        if (type != Type::Object) return nullptr;
        auto it = obj.find(key);
        return (it != obj.end()) ? &it->second : nullptr;
    }
};

class JsonParser {
  public:
    explicit JsonParser(const std::string& input) : mIn(input) {}

    bool parse(JsonValue* out) {
        skipWs();
        if (!parseValue(out)) return false;
        skipWs();
        return mPos == mIn.size();
    }

  private:
    void skipWs() {
        while (mPos < mIn.size() && std::isspace(static_cast<unsigned char>(mIn[mPos]))) {
            ++mPos;
        }
    }

    bool parseValue(JsonValue* out) {
        skipWs();
        if (mPos >= mIn.size()) return false;
        char c = mIn[mPos];
        if (c == '{') return parseObject(out);
        if (c == '[') return parseArray(out);
        if (c == '"') {
            out->type = JsonValue::Type::String;
            return parseString(&out->str);
        }
        if (c == 't' && mIn.compare(mPos, 4, "true") == 0) {
            mPos += 4;
            out->type = JsonValue::Type::Bool;
            return true;
        }
        if (c == 'f' && mIn.compare(mPos, 5, "false") == 0) {
            mPos += 5;
            out->type = JsonValue::Type::Bool;
            return true;
        }
        if (c == 'n' && mIn.compare(mPos, 4, "null") == 0) {
            mPos += 4;
            out->type = JsonValue::Type::Null;
            return true;
        }
        if (c == '-' || std::isdigit(static_cast<unsigned char>(c))) {
            return parseNumber(out);
        }
        return false;
    }

    bool parseString(std::string* out) {
        if (mPos >= mIn.size() || mIn[mPos] != '"') return false;
        ++mPos;
        out->clear();
        while (mPos < mIn.size()) {
            char c = mIn[mPos++];
            if (c == '"') return true;
            if (c == '\\') {
                if (mPos >= mIn.size()) return false;
                char esc = mIn[mPos++];
                switch (esc) {
                    case '"':
                    case '\\':
                    case '/':
                        out->push_back(esc);
                        break;
                    case 'n':
                        out->push_back('\n');
                        break;
                    case 'r':
                        out->push_back('\r');
                        break;
                    case 't':
                        out->push_back('\t');
                        break;
                    default:
                        out->push_back(esc);
                        break;
                }
            } else {
                out->push_back(c);
            }
        }
        return false;
    }

    bool parseNumber(JsonValue* out) {
        size_t start = mPos;
        if (mIn[mPos] == '-') ++mPos;
        while (mPos < mIn.size() && std::isdigit(static_cast<unsigned char>(mIn[mPos]))) ++mPos;
        if (mPos < mIn.size() && mIn[mPos] == '.') {
            ++mPos;
            while (mPos < mIn.size() && std::isdigit(static_cast<unsigned char>(mIn[mPos]))) {
                ++mPos;
            }
        }
        if (mPos < mIn.size() && (mIn[mPos] == 'e' || mIn[mPos] == 'E')) {
            ++mPos;
            if (mPos < mIn.size() && (mIn[mPos] == '+' || mIn[mPos] == '-')) ++mPos;
            while (mPos < mIn.size() && std::isdigit(static_cast<unsigned char>(mIn[mPos]))) {
                ++mPos;
            }
        }
        out->type = JsonValue::Type::Number;
        out->str = mIn.substr(start, mPos - start);
        return mPos > start;
    }

    bool parseArray(JsonValue* out) {
        if (mIn[mPos] != '[') return false;
        ++mPos;
        out->type = JsonValue::Type::Array;
        out->arr.clear();
        skipWs();
        if (mPos < mIn.size() && mIn[mPos] == ']') {
            ++mPos;
            return true;
        }
        while (mPos < mIn.size()) {
            JsonValue elem;
            if (!parseValue(&elem)) return false;
            out->arr.push_back(std::move(elem));
            skipWs();
            if (mPos >= mIn.size()) return false;
            if (mIn[mPos] == ']') {
                ++mPos;
                return true;
            }
            if (mIn[mPos] != ',') return false;
            ++mPos;
        }
        return false;
    }

    bool parseObject(JsonValue* out) {
        if (mIn[mPos] != '{') return false;
        ++mPos;
        out->type = JsonValue::Type::Object;
        out->obj.clear();
        skipWs();
        if (mPos < mIn.size() && mIn[mPos] == '}') {
            ++mPos;
            return true;
        }
        while (mPos < mIn.size()) {
            skipWs();
            std::string key;
            if (!parseString(&key)) return false;
            skipWs();
            if (mPos >= mIn.size() || mIn[mPos] != ':') return false;
            ++mPos;
            JsonValue val;
            if (!parseValue(&val)) return false;
            out->obj.emplace(std::move(key), std::move(val));
            skipWs();
            if (mPos >= mIn.size()) return false;
            if (mIn[mPos] == '}') {
                ++mPos;
                return true;
            }
            if (mIn[mPos] != ',') return false;
            ++mPos;
        }
        return false;
    }

    const std::string& mIn;
    size_t mPos = 0;
};

bool parseCsvDoubles(const std::string& s, std::vector<double>* out) {
    out->clear();
    std::stringstream ss(s);
    std::string token;
    while (std::getline(ss, token, ',')) {
        size_t start = 0;
        while (start < token.size() &&
               std::isspace(static_cast<unsigned char>(token[start]))) {
            ++start;
        }
        if (start == token.size()) {
            // Allow trailing commas (e.g. "1.0,1.0,1.0,1.0," in lightSensorCali.json).
            continue;
        }
        char* end = nullptr;
        double val = std::strtod(token.c_str() + start, &end);
        if (end == token.c_str() + start || !std::isfinite(val)) return false;
        out->push_back(val);
    }
    return !out->empty();
}

bool parseCalibrationArray(const JsonValue* arrVal, std::vector<CalibrationPoint>* out) {
    if (!arrVal || arrVal->type != JsonValue::Type::Array || arrVal->arr.empty()) {
        return false;
    }
    out->clear();
    out->reserve(arrVal->arr.size());
    std::vector<double> vals;
    for (const auto& entry : arrVal->arr) {
        if (entry.type != JsonValue::Type::String) return false;
        if (!parseCsvDoubles(entry.str, &vals) || vals.size() < 5) return false;
        CalibrationPoint pt;
        pt.dbv = static_cast<float>(vals[0]);
        for (int i = 0; i < 4; ++i) {
            pt.ch[i] = static_cast<float>(vals[i + 1]);
        }
        out->push_back(pt);
    }
    std::sort(out->begin(), out->end(),
              [](const CalibrationPoint& a, const CalibrationPoint& b) { return a.dbv < b.dbv; });
    return !out->empty();
}

}  // namespace

RoiRect UdalsConfig::computeCwbRoi(int panelWidth, int panelHeight) const {
    int rMax = std::max({radii[0], radii[1], radii[2], 1});
    // Width multiple of 64 px (256B aligned for RGBA_8888), height multiple of 4 px.
    int width = ((2 * rMax + 4) + 63) & ~63;
    int height = ((2 * rMax + 4) + 3) & ~3;
    width = std::min(width, panelWidth);
    height = std::min(height, panelHeight);

    int left = (centerX - width / 2) & ~1;
    int top = (centerY - height / 2) & ~1;
    left = std::clamp(left, 0, std::max(0, panelWidth - width));
    top = std::clamp(top, 0, std::max(0, panelHeight - height));

    return RoiRect{left, top, left + width, top + height};
}

bool loadUdalsConfig(const std::string& path, UdalsConfig* out) {
    if (!out) return false;

    std::ifstream file(path);
    if (!file.is_open()) return false;
    std::stringstream buffer;
    buffer << file.rdbuf();
    std::string content = buffer.str();

    JsonValue root;
    JsonParser parser(content);
    if (!parser.parse(&root)) return false;

    const JsonValue* als = root.get("Als");
    if (!als) return false;

    UdalsConfig cfg;

    // 1. CWB center & radii
    if (const JsonValue* cwb = als->get("cwbInfo")) {
        std::vector<double> vals;
        if (const JsonValue* center = cwb->get("Center");
            center && center->type == JsonValue::Type::String &&
            parseCsvDoubles(center->str, &vals) && vals.size() >= 2) {
            cfg.centerX = static_cast<int>(std::lround(vals[0]));
            cfg.centerY = static_cast<int>(std::lround(vals[1]));
        }
        if (const JsonValue* radius = cwb->get("Radius");
            radius && radius->type == JsonValue::Type::String &&
            parseCsvDoubles(radius->str, &vals) && vals.size() >= 3) {
            cfg.radii[0] = static_cast<int>(std::lround(vals[0]));
            cfg.radii[1] = static_cast<int>(std::lround(vals[1]));
            cfg.radii[2] = static_cast<int>(std::lround(vals[2]));
            std::sort(cfg.radii, cfg.radii + 3);
        }
    }

    // 2. Calibration LUTs (sns_tcs3701)
    const JsonValue* cali = als->get("panel_Info_cali_ori");
    if (!cali) return false;
    if (!parseCalibrationArray(cali->get("data_w"), &cfg.lutW) ||
        !parseCalibrationArray(cali->get("data_r"), &cfg.lutR) ||
        !parseCalibrationArray(cali->get("data_g"), &cfg.lutG) ||
        !parseCalibrationArray(cali->get("data_b"), &cfg.lutB)) {
        return false;
    }

    // 3. Lux channel coefficients
    if (const JsonValue* coef = als->get("channel_coef")) {
        std::vector<double> vals;
        if (const JsonValue* coefData = coef->get("coef_data");
            coefData && coefData->type == JsonValue::Type::String &&
            parseCsvDoubles(coefData->str, &vals) && vals.size() >= 5) {
            for (int i = 0; i < 5; ++i) {
                cfg.channelCoef[i] = vals[i];
            }
        }
    }

    *out = std::move(cfg);
    return true;
}

bool loadUdalsCalibration(const std::string& path, UdalsConfig* cfg) {
    if (!cfg) return false;

    std::ifstream file(path);
    if (!file.is_open()) return false;
    std::stringstream buffer;
    buffer << file.rdbuf();
    std::string content = buffer.str();

    JsonValue root;
    JsonParser parser(content);
    if (!parser.parse(&root)) return false;

    const JsonValue* als = root.get("Als");
    if (!als) return false;

    bool loadedAny = false;

    // 1. Per-unit white-screen bleed calibration (data_w only, strictly when
    // ver_w != "0" and owner matches sns_tcs3701; data_{r,g,b} stay ver="0"
    // with uncalibrated tcs3720_fb placeholder values on marble).
    if (const JsonValue* cali = als->get("panel_Info_cali")) {
        const JsonValue* owner = cali->get("owner");
        const JsonValue* verW = cali->get("ver_w");
        const bool ownerOk =
                (!owner || (owner->type == JsonValue::Type::String && owner->str == "sns_tcs3701"));
        const bool verOk =
                (verW && verW->type == JsonValue::Type::String && !verW->str.empty() &&
                 verW->str != "0");
        if (ownerOk && verOk) {
            std::vector<CalibrationPoint> lutW;
            if (parseCalibrationArray(cali->get("data_w"), &lutW) && lutW.size() >= 2 &&
                lutW.back().dbv > 0.0f && lutW.back().ch[0] > 0.0f) {
                bool valid = true;
                for (const auto& pt : lutW) {
                    if (pt.dbv < 0.0f || pt.ch[0] < 0.0f || pt.ch[1] < 0.0f || pt.ch[2] < 0.0f ||
                        pt.ch[3] < 0.0f) {
                        valid = false;
                        break;
                    }
                }
                if (valid) {
                    cfg->caliLutW = std::move(lutW);
                    loadedAny = true;
                }
            }
        }
    }

    // 2. Per-channel factory gain scales (applied to compensated residual).
    if (const JsonValue* scaleObj = als->get("channel_scale")) {
        const JsonValue* owner = scaleObj->get("owner");
        const JsonValue* ver = scaleObj->get("ver");
        const bool ownerOk =
                (!owner || (owner->type == JsonValue::Type::String && owner->str == "sns_tcs3701"));
        const bool verOk = (!ver || (ver->type == JsonValue::Type::String && ver->str != "0"));
        if (ownerOk && verOk) {
            std::vector<double> vals;
            if (const JsonValue* scaleData = scaleObj->get("scale_data");
                scaleData && scaleData->type == JsonValue::Type::String &&
                parseCsvDoubles(scaleData->str, &vals) && vals.size() >= 4) {
                bool valid = true;
                for (int c = 0; c < 4; ++c) {
                    if (!std::isfinite(vals[c]) || vals[c] < kMinChannelScale ||
                        vals[c] > kMaxChannelScale) {
                        valid = false;
                        break;
                    }
                }
                if (valid) {
                    for (int c = 0; c < 4; ++c) {
                        cfg->channelScale[c] = vals[c];
                    }
                    loadedAny = true;
                }
            }
        }
    }

    return loadedAny;
}

UdalsConfig makeFallbackMarbleConfig() {
    UdalsConfig cfg;
    cfg.lutW = {
            {0.0f, {0.0f, 0.0f, 0.0f, 0.0f}},
            {2047.0f, {7605.258f, 3505.119f, 2955.100f, 1425.048f}},
    };
    cfg.lutR = {
            {0.0f, {0.0f, 0.0f, 0.0f, 0.0f}},
            {2047.0f, {2855.097f, 2720.092f, 250.008f, 125.004f}},
    };
    cfg.lutG = {
            {0.0f, {0.0f, 0.0f, 0.0f, 0.0f}},
            {2047.0f, {3895.132f, 770.026f, 2465.084f, 655.022f}},
    };
    cfg.lutB = {
            {0.0f, {0.0f, 0.0f, 0.0f, 0.0f}},
            {2047.0f, {1030.035f, 70.002f, 315.011f, 695.024f}},
    };
    return cfg;
}

UdalsProcessor::UdalsProcessor(const UdalsConfig& config, int panelWidth, int panelHeight)
    : mConfig(config), mRoi(config.computeCwbRoi(panelWidth, panelHeight)) {
    for (int i = 0; i < 256; ++i) {
        mGammaLut[i] = static_cast<float>(std::pow(static_cast<double>(i) / 255.0, 2.2));
    }

    const int r0 = mConfig.radii[0];
    const int r1 = mConfig.radii[1];
    const int r2 = mConfig.radii[2];

    if (r2 == kApertureHalfSpan) {
        const int originX = (mConfig.centerX - kApertureHalfSpan) - mRoi.left;
        const int originY = (mConfig.centerY - kApertureHalfSpan) - mRoi.top;
        mBlocks.reserve(sizeof(kStockApertureBlocks) / sizeof(kStockApertureBlocks[0]));
        for (const auto& blk : kStockApertureBlocks) {
            int bx0 = originX + static_cast<int>(blk.col) * kApertureBlockSize;
            int by0 = originY + static_cast<int>(blk.row) * kApertureBlockSize;
            int bx1 = std::min(bx0 + kApertureBlockSize, mRoi.width());
            int by1 = std::min(by0 + kApertureBlockSize, mRoi.height());
            bx0 = std::max(bx0, 0);
            by0 = std::max(by0, 0);
            if (bx0 >= bx1 || by0 >= by1) continue;

            const int bw = bx1 - bx0;
            const int bh = by1 - by0;
            const double pxCount = static_cast<double>(bw * bh);
            mBlocks.push_back(SampleBlock{static_cast<int16_t>(bx0), static_cast<int16_t>(by0),
                                          static_cast<int8_t>(bw), static_cast<int8_t>(bh), blk.wR,
                                          blk.wG, blk.wB});
            mSamplePixelCount += static_cast<size_t>(bw * bh);
            mTotalWeightR += pxCount * blk.wR;
            mTotalWeightG += pxCount * blk.wG;
            mTotalWeightB += pxCount * blk.wB;
        }
    } else {
        const int r0Sq = r0 * r0;
        const int r1Sq = r1 * r1;
        const int r2Sq = r2 * r2;
        mBlocks.reserve(static_cast<size_t>(3.2 * r2Sq));
        for (int dy = -r2; dy <= r2; ++dy) {
            int py = (mConfig.centerY + dy) - mRoi.top;
            if (py < 0 || py >= mRoi.height()) continue;
            for (int dx = -r2; dx <= r2; ++dx) {
                int dSq = dx * dx + dy * dy;
                if (dSq > r2Sq) continue;
                int px = (mConfig.centerX + dx) - mRoi.left;
                if (px < 0 || px >= mRoi.width()) continue;

                float weight = (dSq <= r0Sq) ? 3.0f : (dSq <= r1Sq) ? 2.0f : 1.0f;
                mBlocks.push_back(SampleBlock{static_cast<int16_t>(px), static_cast<int16_t>(py), 1,
                                              1, weight, weight, weight});
                ++mSamplePixelCount;
                mTotalWeightR += weight;
                mTotalWeightG += weight;
                mTotalWeightB += weight;
            }
        }
    }

    // Precompute the reliable DBV overlap for per-unit persist calibration.
    // Very low DBV rows (e.g. DBV 10 in marble's factory table) are coarsely
    // quantized in 5-count steps, so clamp the ratio lookup lower bound to the
    // first reference row reaching at least 2% of peak counts per channel.
    if (!mConfig.lutW.empty() && !mConfig.caliLutW.empty()) {
        const float overlapMin =
                std::max(mConfig.lutW.front().dbv, mConfig.caliLutW.front().dbv);
        const float overlapMax =
                std::min(mConfig.lutW.back().dbv, mConfig.caliLutW.back().dbv);
        if (overlapMin <= overlapMax && overlapMax > 0.0f) {
            mHasCalOverlap = true;
            mCalMaxDbv = overlapMax;
            for (int c = 0; c < 4; ++c) {
                float refPeak = 0.0f;
                for (const auto& pt : mConfig.lutW) {
                    refPeak = std::max(refPeak, pt.ch[c]);
                }
                const float minReliableRef = refPeak * static_cast<float>(kMinCaliRefFraction);
                for (const auto& pt : mConfig.lutW) {
                    if (pt.dbv >= overlapMin && pt.dbv <= overlapMax && pt.ch[c] > 0.0f &&
                        pt.ch[c] >= minReliableRef) {
                        mCalMinDbv[c] = pt.dbv;
                        break;
                    }
                }
            }
        }
    }
}

bool UdalsProcessor::sampleRgbaBuffer(const uint8_t* data, uint32_t width, uint32_t height,
                                      uint32_t stridePixels, float* outR, float* outG,
                                      float* outB) const {
    if (!data || !outR || !outG || !outB || mTotalWeightR <= 0.0 || mTotalWeightG <= 0.0 ||
        mTotalWeightB <= 0.0 || width < static_cast<uint32_t>(mRoi.width()) ||
        height < static_cast<uint32_t>(mRoi.height()) || stridePixels < width) {
        return false;
    }

    double sumR = 0.0;
    double sumG = 0.0;
    double sumB = 0.0;
    const size_t strideBytes = static_cast<size_t>(stridePixels) * 4u;

    for (const auto& b : mBlocks) {
        double bR = 0.0;
        double bG = 0.0;
        double bB = 0.0;
        const uint8_t* rowPtr =
                data + static_cast<size_t>(b.y0) * strideBytes + static_cast<size_t>(b.x0) * 4u;
        for (int dy = 0; dy < b.h; ++dy) {
            const uint8_t* px = rowPtr;
            for (int dx = 0; dx < b.w; ++dx) {
                bR += mGammaLut[px[0]];
                bG += mGammaLut[px[1]];
                bB += mGammaLut[px[2]];
                px += 4;
            }
            rowPtr += strideBytes;
        }
        sumR += static_cast<double>(b.wR) * bR;
        sumG += static_cast<double>(b.wG) * bG;
        sumB += static_cast<double>(b.wB) * bB;
    }

    *outR = static_cast<float>(std::clamp(sumR / mTotalWeightR, 0.0, 1.0));
    *outG = static_cast<float>(std::clamp(sumG / mTotalWeightG, 0.0, 1.0));
    *outB = static_cast<float>(std::clamp(sumB / mTotalWeightB, 0.0, 1.0));
    return true;
}

void UdalsProcessor::interpolateLut(const std::vector<CalibrationPoint>& lut, float dbv,
                                    double outCh[4]) {
    if (lut.empty() || dbv <= 0.0f) {
        outCh[0] = outCh[1] = outCh[2] = outCh[3] = 0.0;
        return;
    }

    if (dbv <= lut.front().dbv) {
        if (lut.front().dbv <= 0.0f) {
            for (int c = 0; c < 4; ++c) outCh[c] = lut.front().ch[c];
        } else {
            double frac = static_cast<double>(dbv) / static_cast<double>(lut.front().dbv);
            for (int c = 0; c < 4; ++c) outCh[c] = lut.front().ch[c] * frac;
        }
        return;
    }

    if (dbv >= lut.back().dbv) {
        // Above normal max DBV (2047 = 500 nits), marble HBM scales linearly up to
        // 4095 = 1000 nits (display_id_4630946370515662722.xml).
        double clamped = static_cast<double>(std::min(dbv, kMaxDbv));
        double scale = 1.0 + std::max(0.0, clamped - static_cast<double>(lut.back().dbv)) /
                                     kHbmDbvSpan;
        for (int c = 0; c < 4; ++c) {
            outCh[c] = static_cast<double>(lut.back().ch[c]) * scale;
        }
        return;
    }

    auto upper = std::lower_bound(
            lut.begin(), lut.end(), dbv,
            [](const CalibrationPoint& pt, float target) { return pt.dbv < target; });
    auto lower = upper - 1;
    double span = static_cast<double>(upper->dbv - lower->dbv);
    double t = (span > 0.0) ? (static_cast<double>(dbv - lower->dbv) / span) : 0.0;
    for (int c = 0; c < 4; ++c) {
        outCh[c] = static_cast<double>(lower->ch[c]) +
                   t * (static_cast<double>(upper->ch[c]) - static_cast<double>(lower->ch[c]));
    }
}

double UdalsProcessor::interpolateChannel(const std::vector<CalibrationPoint>& lut, float dbv,
                                          int channel) {
    double ch[4] = {0.0, 0.0, 0.0, 0.0};
    interpolateLut(lut, dbv, ch);
    return ch[channel];
}

void UdalsProcessor::estimateBleed(float dbv, float r, float g, float b, double outBleed[4]) const {
    if (dbv <= 0.0f || (r <= 0.0f && g <= 0.0f && b <= 0.0f)) {
        outBleed[0] = outBleed[1] = outBleed[2] = outBleed[3] = 0.0;
        return;
    }

    double lw[4], lr[4], lg[4], lb[4];
    interpolateLut(mConfig.lutW, dbv, lw);
    interpolateLut(mConfig.lutR, dbv, lr);
    interpolateLut(mConfig.lutG, dbv, lg);
    interpolateLut(mConfig.lutB, dbv, lb);

    // RGBW decomposition: exact on Black, White, R, G, B and all neutral grays.
    double cr = std::clamp(static_cast<double>(r), 0.0, 1.0);
    double cg = std::clamp(static_cast<double>(g), 0.0, 1.0);
    double cb = std::clamp(static_cast<double>(b), 0.0, 1.0);
    double w = std::min({cr, cg, cb});
    double rr = cr - w;
    double gg = cg - w;
    double bb = cb - w;

    for (int c = 0; c < 4; ++c) {
        outBleed[c] = w * lw[c] + rr * lr[c] + gg * lg[c] + bb * lb[c];
    }

    if (mHasCalOverlap) {
        for (int c = 0; c < 4; ++c) {
            if (mCalMinDbv[c] < 0.0f) {
                continue;
            }
            const float calDbv = std::clamp(dbv, mCalMinDbv[c], mCalMaxDbv);
            const double refVal = interpolateChannel(mConfig.lutW, calDbv, c);
            const double calVal = interpolateChannel(mConfig.caliLutW, calDbv, c);
            if (refVal > 1e-6 && calVal >= 0.0) {
                const double ratio = std::clamp(calVal / refVal, kMinCaliRatio, kMaxCaliRatio);
                outBleed[c] *= ratio;
            }
        }
    }
}

float UdalsProcessor::computeLux(const float raw[4], const double bleed[4]) const {
    if (raw[0] > kSaturationThreshold || raw[1] > kSaturationThreshold ||
        raw[2] > kSaturationThreshold) {
        return kMaxLux;
    }

    double corr[4];
    for (int c = 0; c < 4; ++c) {
        corr[c] = std::max(0.0, static_cast<double>(raw[c]) - bleed[c]) * mConfig.channelScale[c];
    }

    const double* coef = mConfig.channelCoef;
    double lux = coef[0] *
                 (coef[1] * corr[0] + coef[2] * corr[1] + coef[3] * corr[2] + coef[4] * corr[3]) /
                 kLuxDivisor;

    if (!std::isfinite(lux) || lux < 0.0) {
        return 0.0f;
    }
    if (lux > static_cast<double>(kMaxLux)) {
        return kMaxLux;
    }
    return static_cast<float>(std::round(lux * 10.0) / 10.0);
}

void UdalsProcessor::resetFilter() {
    mWindowCount = 0;
    mWindowIdx = 0;
    mLastReportedLux = -1.0f;
}

bool UdalsProcessor::filterAndCheckReport(float rawLux, float* outLux) {
    mWindow[mWindowIdx] = rawLux;
    mWindowIdx = (mWindowIdx + 1) % 3;
    if (mWindowCount < 3) {
        ++mWindowCount;
    }

    float filtered = rawLux;
    if (mWindowCount == 2) {
        filtered = static_cast<float>(std::round((mWindow[0] + mWindow[1]) * 5.0) / 10.0);
    } else if (mWindowCount == 3) {
        float a = mWindow[0];
        float b = mWindow[1];
        float c = mWindow[2];
        if (a > b) std::swap(a, b);
        if (b > c) std::swap(b, c);
        if (a > b) std::swap(a, b);
        filtered = b;
    }

    bool shouldReport = false;
    if (mLastReportedLux < 0.0f) {
        shouldReport = true;
    } else if (filtered == 0.0f && mLastReportedLux > 0.0f) {
        shouldReport = true;
    } else {
        float threshold = std::max(0.5f, mLastReportedLux * 0.05f);
        if (std::fabs(filtered - mLastReportedLux) >= threshold) {
            shouldReport = true;
        }
    }

    if (!shouldReport) {
        return false;
    }

    mLastReportedLux = filtered;
    if (outLux) {
        *outLux = filtered;
    }
    return true;
}

}  // namespace marble_udals
