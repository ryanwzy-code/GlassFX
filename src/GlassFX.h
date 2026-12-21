#pragma once

namespace glassfx {

constexpr const char* kPluginName      = "GlassFX";
constexpr const char* kPluginMatchName = "GLASSFX_AE_Refraction";
constexpr const char* kPluginCategory  = "GlassFX";
constexpr const char* kPluginURL       = "https://github.com/ryanwzy-code/GlassFX";

constexpr int kMajorVersion = 1;
constexpr int kMinorVersion = 0;
constexpr int kBugVersion   = 0;

enum ParamID : int {
    PARAM_INPUT = 0,

    // Refraction Group
    PARAM_REFRACTION_GROUP_START,
    PARAM_MAGNIFY,
    PARAM_DEPTH,
    PARAM_SPLAY,
    PARAM_FROST,
    PARAM_DISPERSION,
    PARAM_REFRACTION_GROUP_END,

    // Light Group
    PARAM_LIGHT_GROUP_START,
    PARAM_LIGHT_ANGLE,
    PARAM_LIGHT_INTENSITY,
    PARAM_LIGHT_GROUP_END,

    // Adjustments Group
    PARAM_ADJUSTMENTS_GROUP_START,
    PARAM_EFFECT_SCALE,
    PARAM_RIM_SCALE,
    PARAM_ADJUSTMENTS_GROUP_END,

    PARAM_NUM_PARAMS
};

} // namespace glassfx
