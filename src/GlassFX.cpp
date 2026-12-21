#include "AE_PluginDataCompat.h"
#include "GlassFX.h"
#include "GlassFXEngine.h"

#include "AE_EffectCB.h"
#include "AE_EffectPixelFormat.h"
#include "AE_GeneralPlug.h"
#include "AE_Macros.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

namespace {

using namespace glassfx;

constexpr A_long kGlobalOutFlags =
    PF_OutFlag_DEEP_COLOR_AWARE;

constexpr A_long kGlobalOutFlags2 =
    PF_OutFlag2_SUPPORTS_THREADED_RENDERING;

static std::mutex    gPluginIdMutex;
static AEGP_PluginID gPluginId = 0;
static bool          gPluginIdReady = false;

inline void InitParamDef(PF_ParamDef& def) {
    std::memset(&def, 0, sizeof(PF_ParamDef));
}

// RAII suite holder so we never leak SPBasicSuite references
template <typename T>
struct SuiteGuard {
    SPBasicSuite* basic = nullptr;
    const char*   name  = nullptr;
    int32_t       ver   = 0;
    T*            ptr   = nullptr;

    SuiteGuard(SPBasicSuite* b, const char* n, int32_t v)
        : basic(b), name(n), ver(v)
    {
        if (basic) {
            const void* raw = nullptr;
            if (basic->AcquireSuite(name, ver, &raw) == kSPNoError && raw) {
                ptr = const_cast<T*>(static_cast<const T*>(raw));
            }
        }
    }

    ~SuiteGuard() {
        if (basic && ptr) {
            basic->ReleaseSuite(name, ver);
        }
    }

    SuiteGuard(const SuiteGuard&) = delete;
    SuiteGuard& operator=(const SuiteGuard&) = delete;

    explicit operator bool() const { return ptr != nullptr; }
    T* operator->() const { return ptr; }
};

AEGP_PluginID EnsurePluginID(SPBasicSuite* basic) {
    std::lock_guard<std::mutex> lock(gPluginIdMutex);
    if (gPluginIdReady) return gPluginId;
    SuiteGuard<AEGP_UtilitySuite6> util(basic, kAEGPUtilitySuite, kAEGPUtilitySuiteVersion6);
    if (util) {
        if (util->AEGP_RegisterWithAEGP(nullptr, "GlassFX", &gPluginId) == A_Err_NONE) {
            gPluginIdReady = true;
        }
    }
    return gPluginId;
}

// Helper to read a 1D or 2D stream value at compTime
bool ReadStreamOneD(
    AEGP_StreamSuite4* streamS, AEGP_PluginID pid,
    AEGP_StreamRefH streamH, const A_Time& compTime, float& outVal)
{
    AEGP_StreamValue2 val{};
    if (streamS->AEGP_GetNewStreamValue(pid, streamH, AEGP_LTimeMode_CompTime, &compTime, FALSE, &val) != A_Err_NONE) {
        return false;
    }
    outVal = static_cast<float>(val.val.one_d);
    streamS->AEGP_DisposeStreamValue(&val);
    return true;
}

bool ReadStreamTwoD(
    AEGP_StreamSuite4* streamS, AEGP_PluginID pid,
    AEGP_StreamRefH streamH, const A_Time& compTime, Vec2& outVal)
{
    AEGP_StreamValue2 val{};
    if (streamS->AEGP_GetNewStreamValue(pid, streamH, AEGP_LTimeMode_CompTime, &compTime, FALSE, &val) != A_Err_NONE) {
        return false;
    }
    outVal.x = static_cast<float>(val.val.two_d.x);
    outVal.y = static_cast<float>(val.val.two_d.y);
    streamS->AEGP_DisposeStreamValue(&val);
    return true;
}

// Convert AEGP_MaskOutlineValH into a PolyContour in transformed space
bool ExtractOutlineContour(
    AEGP_MaskOutlineSuite3* outlineS,
    AEGP_MaskOutlineValH outlineH,
    const Mat2D& xform,
    PolyContour& outContour)
{
    if (!outlineS || !outlineH) return false;
    A_long numSegs = 0;
    if (outlineS->AEGP_GetMaskOutlineNumSegments(outlineH, &numSegs) != A_Err_NONE || numSegs <= 0) {
        return false;
    }
    A_Boolean isOpen = FALSE;
    outlineS->AEGP_IsMaskOutlineOpen(outlineH, &isOpen);

    std::vector<BezierVertex> verts;
    verts.reserve(static_cast<size_t>(numSegs) + 1);
    for (A_long i = 0; i < numSegs; ++i) {
        AEGP_MaskVertex mv{};
        if (outlineS->AEGP_GetMaskOutlineVertexInfo(outlineH, i, &mv) != A_Err_NONE) {
            return false;
        }
        BezierVertex bv;
        bv.pos    = { static_cast<float>(mv.x), static_cast<float>(mv.y) };
        bv.inTan  = { static_cast<float>(mv.tan_in_x),  static_cast<float>(mv.tan_in_y) };
        bv.outTan = { static_cast<float>(mv.tan_out_x), static_cast<float>(mv.tan_out_y) };
        verts.push_back(bv);
    }
    outContour = BuildBezierContour(verts, !isOpen, xform);
    return outContour.points.size() >= 3;
}

// Read child stream by match name inside a named group
AEGP_StreamRefH GetChildByMatchName(
    AEGP_DynamicStreamSuite4* dynS, AEGP_PluginID pid,
    AEGP_StreamRefH parentH, const char* matchName)
{
    AEGP_StreamRefH childH = nullptr;
    if (dynS->AEGP_GetNewStreamRefByMatchname(pid, parentH, matchName, &childH) == A_Err_NONE) {
        return childH;
    }
    return nullptr;
}

// Read an ADBE Vector Transform Group into a Mat2D
Mat2D ReadVectorTransformGroup(
    AEGP_DynamicStreamSuite4* dynS, AEGP_StreamSuite4* streamS,
    AEGP_PluginID pid, AEGP_StreamRefH xformGroupH, const A_Time& compTime)
{
    Vec2 anchor{ 0.0f, 0.0f };
    Vec2 pos{ 0.0f, 0.0f };
    Vec2 scale{ 100.0f, 100.0f };
    float rot = 0.0f;

    if (auto s = GetChildByMatchName(dynS, pid, xformGroupH, "ADBE Vector Anchor")) {
        ReadStreamTwoD(streamS, pid, s, compTime, anchor);
        streamS->AEGP_DisposeStream(s);
    }
    if (auto s = GetChildByMatchName(dynS, pid, xformGroupH, "ADBE Vector Position")) {
        ReadStreamTwoD(streamS, pid, s, compTime, pos);
        streamS->AEGP_DisposeStream(s);
    }
    if (auto s = GetChildByMatchName(dynS, pid, xformGroupH, "ADBE Vector Scale")) {
        ReadStreamTwoD(streamS, pid, s, compTime, scale);
        streamS->AEGP_DisposeStream(s);
    }
    if (auto s = GetChildByMatchName(dynS, pid, xformGroupH, "ADBE Vector Rotation")) {
        ReadStreamOneD(streamS, pid, s, compTime, rot);
        streamS->AEGP_DisposeStream(s);
    }

    return Mat2D::FromAETransform(anchor, pos, scale, rot);
}

// Recursively collect and rasterize Shape Layer contents into a float alpha mask
void RasterizeVectorGroup(
    AEGP_DynamicStreamSuite4* dynS,
    AEGP_StreamSuite4*        streamS,
    AEGP_MaskOutlineSuite3*   outlineS,
    AEGP_PluginID             pid,
    AEGP_StreamRefH           groupH,
    const A_Time&             compTime,
    const Mat2D&              parentXform,
    int                       width,
    int                       height,
    std::vector<float>&       outAlpha)
{
    A_long numChildren = 0;
    if (dynS->AEGP_GetNumStreamsInGroup(groupH, &numChildren) != A_Err_NONE || numChildren <= 0) {
        return;
    }

    // Collect individual shape masks in this group so Merge Paths can combine them
    std::vector<std::vector<float>> itemMasks;
    int mergeMode = 0; // 0 = default union, 1 = Merge, 2 = Add, 3 = Subtract, 4 = Intersect, 5 = Exclude

    for (A_long i = 0; i < numChildren; ++i) {
        AEGP_StreamRefH childH = nullptr;
        if (dynS->AEGP_GetNewStreamRefByIndex(pid, groupH, i, &childH) != A_Err_NONE || !childH) {
            continue;
        }

        AEGP_DynStreamFlags dynFlags = 0;
        dynS->AEGP_GetDynamicStreamFlags(childH, &dynFlags);
        // Skip disabled / muted vector items
        if ((dynFlags & AEGP_DynStreamFlag_ACTIVE_EYEBALL) == 0) {
            streamS->AEGP_DisposeStream(childH);
            continue;
        }

        A_char matchName[AEGP_MAX_STREAM_MATCH_NAME_SIZE] = {};
        dynS->AEGP_GetMatchName(childH, matchName);

        if (std::strcmp(matchName, "ADBE Vector Group") == 0) {
            Mat2D localXform = Mat2D::Identity();
            if (auto xfH = GetChildByMatchName(dynS, pid, childH, "ADBE Vector Transform Group")) {
                localXform = ReadVectorTransformGroup(dynS, streamS, pid, xfH, compTime);
                streamS->AEGP_DisposeStream(xfH);
            }
            Mat2D combinedXform = parentXform.Multiply(localXform);
            if (auto contentsH = GetChildByMatchName(dynS, pid, childH, "ADBE Vectors Group")) {
                std::vector<float> subMask(static_cast<size_t>(width) * height, 0.0f);
                RasterizeVectorGroup(
                    dynS, streamS, outlineS, pid, contentsH, compTime,
                    combinedXform, width, height, subMask);
                itemMasks.push_back(std::move(subMask));
                streamS->AEGP_DisposeStream(contentsH);
            }
        } else if (std::strcmp(matchName, "ADBE Vector Shape - Rect") == 0) {
            Vec2 size{ 100.0f, 100.0f }, pos{ 0.0f, 0.0f };
            float roundness = 0.0f;
            if (auto s = GetChildByMatchName(dynS, pid, childH, "ADBE Vector Rect Size")) {
                ReadStreamTwoD(streamS, pid, s, compTime, size);
                streamS->AEGP_DisposeStream(s);
            }
            if (auto s = GetChildByMatchName(dynS, pid, childH, "ADBE Vector Rect Position")) {
                ReadStreamTwoD(streamS, pid, s, compTime, pos);
                streamS->AEGP_DisposeStream(s);
            }
            if (auto s = GetChildByMatchName(dynS, pid, childH, "ADBE Vector Rect Roundness")) {
                ReadStreamOneD(streamS, pid, s, compTime, roundness);
                streamS->AEGP_DisposeStream(s);
            }
            std::vector<PolyContour> cs = { BuildRoundedRectContour(pos, size, roundness, parentXform) };
            std::vector<float> m(static_cast<size_t>(width) * height, 0.0f);
            RasterizeContours(cs, m.data(), width, height);
            itemMasks.push_back(std::move(m));
        } else if (std::strcmp(matchName, "ADBE Vector Shape - Ellipse") == 0) {
            Vec2 size{ 100.0f, 100.0f }, pos{ 0.0f, 0.0f };
            if (auto s = GetChildByMatchName(dynS, pid, childH, "ADBE Vector Ellipse Size")) {
                ReadStreamTwoD(streamS, pid, s, compTime, size);
                streamS->AEGP_DisposeStream(s);
            }
            if (auto s = GetChildByMatchName(dynS, pid, childH, "ADBE Vector Ellipse Position")) {
                ReadStreamTwoD(streamS, pid, s, compTime, pos);
                streamS->AEGP_DisposeStream(s);
            }
            std::vector<PolyContour> cs = { BuildEllipseContour(pos, size, parentXform) };
            std::vector<float> m(static_cast<size_t>(width) * height, 0.0f);
            RasterizeContours(cs, m.data(), width, height);
            itemMasks.push_back(std::move(m));
        } else if (std::strcmp(matchName, "ADBE Vector Shape - Star") == 0) {
            float starType = 1.0f, numPts = 5.0f, rot = 0.0f;
            float outerR = 100.0f, outerRnd = 0.0f, innerR = 50.0f, innerRnd = 0.0f;
            Vec2 pos{ 0.0f, 0.0f };
            if (auto s = GetChildByMatchName(dynS, pid, childH, "ADBE Vector Star Type")) {
                ReadStreamOneD(streamS, pid, s, compTime, starType);
                streamS->AEGP_DisposeStream(s);
            }
            if (auto s = GetChildByMatchName(dynS, pid, childH, "ADBE Vector Star Points")) {
                ReadStreamOneD(streamS, pid, s, compTime, numPts);
                streamS->AEGP_DisposeStream(s);
            }
            if (auto s = GetChildByMatchName(dynS, pid, childH, "ADBE Vector Star Position")) {
                ReadStreamTwoD(streamS, pid, s, compTime, pos);
                streamS->AEGP_DisposeStream(s);
            }
            if (auto s = GetChildByMatchName(dynS, pid, childH, "ADBE Vector Star Rotation")) {
                ReadStreamOneD(streamS, pid, s, compTime, rot);
                streamS->AEGP_DisposeStream(s);
            }
            if (auto s = GetChildByMatchName(dynS, pid, childH, "ADBE Vector Star Outer Radius")) {
                ReadStreamOneD(streamS, pid, s, compTime, outerR);
                streamS->AEGP_DisposeStream(s);
            }
            if (auto s = GetChildByMatchName(dynS, pid, childH, "ADBE Vector Star Outer Roundess")) {
                ReadStreamOneD(streamS, pid, s, compTime, outerRnd);
                streamS->AEGP_DisposeStream(s);
            }
            if (auto s = GetChildByMatchName(dynS, pid, childH, "ADBE Vector Star Inner Radius")) {
                ReadStreamOneD(streamS, pid, s, compTime, innerR);
                streamS->AEGP_DisposeStream(s);
            }
            if (auto s = GetChildByMatchName(dynS, pid, childH, "ADBE Vector Star Inner Roundess")) {
                ReadStreamOneD(streamS, pid, s, compTime, innerRnd);
                streamS->AEGP_DisposeStream(s);
            }
            bool isStar = (static_cast<int>(std::round(starType)) == 1);
            std::vector<PolyContour> cs = {
                BuildPolystarContour(pos, isStar, static_cast<int>(std::round(numPts)),
                                     rot, outerR, outerRnd, innerR, innerRnd, parentXform)
            };
            std::vector<float> m(static_cast<size_t>(width) * height, 0.0f);
            RasterizeContours(cs, m.data(), width, height);
            itemMasks.push_back(std::move(m));
        } else if (std::strcmp(matchName, "ADBE Vector Shape - Group") == 0) {
            if (auto pathH = GetChildByMatchName(dynS, pid, childH, "ADBE Vector Shape")) {
                AEGP_StreamValue2 val{};
                if (streamS->AEGP_GetNewStreamValue(pid, pathH, AEGP_LTimeMode_CompTime, &compTime, FALSE, &val) == A_Err_NONE) {
                    PolyContour c;
                    if (ExtractOutlineContour(outlineS, val.val.mask, parentXform, c)) {
                        std::vector<PolyContour> cs = { std::move(c) };
                        std::vector<float> m(static_cast<size_t>(width) * height, 0.0f);
                        RasterizeContours(cs, m.data(), width, height);
                        itemMasks.push_back(std::move(m));
                    }
                    streamS->AEGP_DisposeStreamValue(&val);
                }
                streamS->AEGP_DisposeStream(pathH);
            }
        } else if (std::strcmp(matchName, "ADBE Vector Filter - Merge") == 0) {
            if (auto modeH = GetChildByMatchName(dynS, pid, childH, "ADBE Vector Merge Type")) {
                float mVal = 1.0f;
                if (ReadStreamOneD(streamS, pid, modeH, compTime, mVal)) {
                    mergeMode = static_cast<int>(std::round(mVal));
                }
                streamS->AEGP_DisposeStream(modeH);
            }
        }

        streamS->AEGP_DisposeStream(childH);
    }

    if (itemMasks.empty()) return;

    const int count = width * height;
    std::vector<float> groupMask = itemMasks[0];

    BoolOp op = BoolOp::Union;
    if (mergeMode == 3)      op = BoolOp::Subtract;
    else if (mergeMode == 4) op = BoolOp::Intersect;
    else if (mergeMode == 5) op = BoolOp::Exclude;

    for (size_t i = 1; i < itemMasks.size(); ++i) {
        CombineMasks(groupMask.data(), itemMasks[i].data(), count, op, false);
    }

    CombineMasks(outAlpha.data(), groupMask.data(), count, BoolOp::Union, false);
}

// Extract the glass shape alpha mask in output pixel coordinates.
// Returns true if an adjustment-layer shape matte was extracted, false to fall back to input alpha.
bool ExtractLayerShapeAlpha(
    PF_InData* in_data,
    int outW, int outH,
    std::vector<float>& outAlpha)
{
    SPBasicSuite* basic = in_data->pica_basicP;
    if (!basic) return false;

    SuiteGuard<AEGP_PFInterfaceSuite1> pfIf(basic, kAEGPPFInterfaceSuite, kAEGPPFInterfaceSuiteVersion1);
    SuiteGuard<AEGP_LayerSuite8>       layerS(basic, kAEGPLayerSuite, kAEGPLayerSuiteVersion8);
    if (!pfIf || !layerS) return false;

    AEGP_LayerH layerH = nullptr;
    if (pfIf->AEGP_GetEffectLayer(in_data->effect_ref, &layerH) != A_Err_NONE || !layerH) {
        return false;
    }

    AEGP_LayerFlags flags = 0;
    if (layerS->AEGP_GetLayerFlags(layerH, &flags) != A_Err_NONE) {
        return false;
    }

    // Only extract layer geometry when Adjustment Layer switch is ON.
    // When OFF, fall back cleanly to the layer's own input alpha.
    if ((flags & AEGP_LayerFlag_ADJUSTMENT_LAYER) == 0) {
        return false;
    }

    A_Time compTime{};
    if (pfIf->AEGP_ConvertEffectToCompTime(
            in_data->effect_ref, in_data->current_time, in_data->time_scale, &compTime) != A_Err_NONE) {
        return false;
    }

    // Layer-to-comp 2D transform * downsample scale
    A_Matrix4 m4{};
    if (layerS->AEGP_GetLayerToWorldXform(layerH, &compTime, &m4) != A_Err_NONE) {
        return false;
    }

    float dsX = (in_data->downsample_x.den > 0)
        ? (static_cast<float>(in_data->downsample_x.num) / static_cast<float>(in_data->downsample_x.den))
        : 1.0f;
    float dsY = (in_data->downsample_y.den > 0)
        ? (static_cast<float>(in_data->downsample_y.num) / static_cast<float>(in_data->downsample_y.den))
        : 1.0f;

    Mat2D layerToOut;
    layerToOut.a  = static_cast<float>(m4.mat[0][0]) * dsX;
    layerToOut.b  = static_cast<float>(m4.mat[1][0]) * dsX;
    layerToOut.tx = static_cast<float>(m4.mat[3][0]) * dsX;
    layerToOut.c  = static_cast<float>(m4.mat[0][1]) * dsY;
    layerToOut.d  = static_cast<float>(m4.mat[1][1]) * dsY;
    layerToOut.ty = static_cast<float>(m4.mat[3][1]) * dsY;

    AEGP_PluginID pid = EnsurePluginID(basic);
    outAlpha.assign(static_cast<size_t>(outW) * outH, 0.0f);
    bool hasBaseShape = false;

    AEGP_ObjectType objType = AEGP_ObjectType_NONE;
    layerS->AEGP_GetLayerObjectType(layerH, &objType);

    SuiteGuard<AEGP_StreamSuite4>        streamS(basic, kAEGPStreamSuite, kAEGPStreamSuiteVersion4);
    SuiteGuard<AEGP_DynamicStreamSuite4> dynS(basic, kAEGPDynamicStreamSuite, kAEGPDynamicStreamSuiteVersion4);
    SuiteGuard<AEGP_MaskSuite6>          maskS(basic, kAEGPMaskSuite, kAEGPMaskSuiteVersion6);
    SuiteGuard<AEGP_MaskOutlineSuite3>   outlineS(basic, kAEGPMaskOutlineSuite, kAEGPMaskOutlineSuiteVersion3);

    // 1. Shape Layer (Vector)
    if (objType == AEGP_ObjectType_VECTOR && streamS && dynS && outlineS) {
        AEGP_StreamRefH layerStreamH = nullptr;
        if (dynS->AEGP_GetNewStreamRefForLayer(pid, layerH, &layerStreamH) == A_Err_NONE && layerStreamH) {
            if (auto rootVecH = GetChildByMatchName(dynS.ptr, pid, layerStreamH, "ADBE Root Vectors Group")) {
                RasterizeVectorGroup(
                    dynS.ptr, streamS.ptr, outlineS.ptr, pid, rootVecH,
                    compTime, layerToOut, outW, outH, outAlpha);
                hasBaseShape = true;
                streamS->AEGP_DisposeStream(rootVecH);
            }
            streamS->AEGP_DisposeStream(layerStreamH);
        }
    }
    // 2. Text Layer (render plain layer alpha frame and warp to comp space)
    else if (objType == AEGP_ObjectType_TEXT) {
        SuiteGuard<AEGP_LayerRenderOptionsSuite2> optsS(basic, kAEGPLayerRenderOptionsSuite, kAEGPLayerRenderOptionsSuiteVersion2);
        SuiteGuard<AEGP_RenderSuite4>             rendS(basic, kAEGPRenderSuite, kAEGPRenderSuiteVersion4);
        SuiteGuard<AEGP_WorldSuite3>              worldS(basic, kAEGPWorldSuite, kAEGPWorldSuiteVersion3);
        if (optsS && rendS && worldS) {
            AEGP_LayerRenderOptionsH optsH = nullptr;
            if (optsS->AEGP_NewFromLayer(pid, layerH, &optsH) == A_Err_NONE && optsH) {
                optsS->AEGP_SetTime(optsH, compTime);
                optsS->AEGP_SetWorldType(optsH, AEGP_WorldType_8);
                A_short dsDenX = std::max<A_short>(1, static_cast<A_short>(std::round(1.0f / std::max(0.05f, dsX))));
                A_short dsDenY = std::max<A_short>(1, static_cast<A_short>(std::round(1.0f / std::max(0.05f, dsY))));
                optsS->AEGP_SetDownsampleFactor(optsH, dsDenX, dsDenY);

                AEGP_FrameReceiptH receiptH = nullptr;
                if (rendS->AEGP_RenderAndCheckoutLayerFrame(optsH, TRUE, nullptr, nullptr, &receiptH) == A_Err_NONE && receiptH) {
                    AEGP_WorldH worldH = nullptr;
                    if (rendS->AEGP_GetReceiptWorld(receiptH, &worldH) == A_Err_NONE && worldH) {
                        A_long rw = 0, rh = 0;
                        A_u_long rowBytes = 0;
                        PF_Pixel8* baseAddr = nullptr;
                        worldS->AEGP_GetSize(worldH, &rw, &rh);
                        worldS->AEGP_GetRowBytes(worldH, &rowBytes);
                        if (worldS->AEGP_GetBaseAddr8(worldH, &baseAddr) == A_Err_NONE && baseAddr && rw > 0 && rh > 0) {
                            // Invert layerToOut to sample plain layer alpha in layer coords
                            float det = layerToOut.a * layerToOut.d - layerToOut.b * layerToOut.c;
                            if (std::abs(det) > 1e-6f) {
                                float invDet = 1.0f / det;
                                for (int y = 0; y < outH; ++y) {
                                    for (int x = 0; x < outW; ++x) {
                                        float dx = static_cast<float>(x) - layerToOut.tx;
                                        float dy = static_cast<float>(y) - layerToOut.ty;
                                        float lx = ( layerToOut.d * dx - layerToOut.b * dy) * invDet * dsX;
                                        float ly = (-layerToOut.c * dx + layerToOut.a * dy) * invDet * dsY;
                                        if (lx >= 0.0f && lx < static_cast<float>(rw - 1) &&
                                            ly >= 0.0f && ly < static_cast<float>(rh - 1)) {
                                            int ix = static_cast<int>(lx);
                                            int iy = static_cast<int>(ly);
                                            float fx = lx - ix;
                                            float fy = ly - iy;
                                            const auto* r0 = reinterpret_cast<const PF_Pixel8*>(
                                                reinterpret_cast<const char*>(baseAddr) + iy * rowBytes);
                                            const auto* r1 = reinterpret_cast<const PF_Pixel8*>(
                                                reinterpret_cast<const char*>(baseAddr) + (iy + 1) * rowBytes);
                                            float a00 = r0[ix].alpha     / 255.0f;
                                            float a10 = r0[ix + 1].alpha / 255.0f;
                                            float a01 = r1[ix].alpha     / 255.0f;
                                            float a11 = r1[ix + 1].alpha / 255.0f;
                                            float a = (a00 * (1.0f - fx) + a10 * fx) * (1.0f - fy)
                                                    + (a01 * (1.0f - fx) + a11 * fx) * fy;
                                            outAlpha[static_cast<size_t>(y) * outW + x] = a;
                                        }
                                    }
                                }
                                hasBaseShape = true;
                            }
                        }
                    }
                    rendS->AEGP_CheckinFrame(receiptH);
                }
                optsS->AEGP_Dispose(optsH);
            }
        }
    }
    // 3. Solid / AV Layer
    else if (objType == AEGP_ObjectType_AV) {
        SuiteGuard<AEGP_ItemSuite8> itemS(basic, kAEGPItemSuite, kAEGPItemSuiteVersion8);
        AEGP_ItemH srcItemH = nullptr;
        A_long srcW = outW, srcH = outH;
        if (itemS && layerS->AEGP_GetLayerSourceItem(layerH, &srcItemH) == A_Err_NONE && srcItemH) {
            itemS->AEGP_GetItemDimensions(srcItemH, &srcW, &srcH);
        }
        Vec2 center{ static_cast<float>(srcW) * 0.5f, static_cast<float>(srcH) * 0.5f };
        Vec2 size{ static_cast<float>(srcW), static_cast<float>(srcH) };
        std::vector<PolyContour> cs = { BuildRoundedRectContour(center, size, 0.0f, layerToOut) };
        RasterizeContours(cs, outAlpha.data(), outW, outH);
        hasBaseShape = true;
    }

    // 4. Layer Masks (on any layer type)
    if (maskS && streamS && outlineS) {
        A_long numMasks = 0;
        if (maskS->AEGP_GetLayerNumMasks(layerH, &numMasks) == A_Err_NONE && numMasks > 0) {
            bool firstActiveMask = true;
            std::vector<float> maskAccum(static_cast<size_t>(outW) * outH, 0.0f);
            bool hasAnyActiveMask = false;

            for (A_long i = 0; i < numMasks; ++i) {
                AEGP_MaskRefH maskH = nullptr;
                if (maskS->AEGP_GetLayerMaskByIndex(layerH, i, &maskH) != A_Err_NONE || !maskH) {
                    continue;
                }
                PF_MaskMode mode = PF_MaskMode_NONE;
                maskS->AEGP_GetMaskMode(maskH, &mode);
                if (mode == PF_MaskMode_NONE) {
                    maskS->AEGP_DisposeMask(maskH);
                    continue;
                }

                A_Boolean inverted = FALSE;
                maskS->AEGP_GetMaskInvert(maskH, &inverted);

                AEGP_StreamRefH outlineStreamH = nullptr;
                if (streamS->AEGP_GetNewMaskStream(pid, maskH, AEGP_MaskStream_OUTLINE, &outlineStreamH) == A_Err_NONE && outlineStreamH) {
                    AEGP_StreamValue2 val{};
                    if (streamS->AEGP_GetNewStreamValue(pid, outlineStreamH, AEGP_LTimeMode_CompTime, &compTime, FALSE, &val) == A_Err_NONE) {
                        PolyContour c;
                        if (ExtractOutlineContour(outlineS.ptr, val.val.mask, layerToOut, c)) {
                            std::vector<PolyContour> cs = { std::move(c) };
                            std::vector<float> singleMask(static_cast<size_t>(outW) * outH, 0.0f);
                            RasterizeContours(cs, singleMask.data(), outW, outH);

                            const int count = outW * outH;
                            if (firstActiveMask) {
                                if (mode == PF_MaskMode_SUBTRACT) {
                                    // Subtract from base shape (or full frame if none)
                                    if (hasBaseShape) {
                                        maskAccum = outAlpha;
                                    } else {
                                        std::fill(maskAccum.begin(), maskAccum.end(), 1.0f);
                                    }
                                    CombineMasks(maskAccum.data(), singleMask.data(), count, BoolOp::Subtract, inverted != FALSE);
                                } else {
                                    // ADD / INTERSECT / DIFFERENCE starts the mask matte
                                    for (int k = 0; k < count; ++k) {
                                        maskAccum[k] = inverted ? (1.0f - singleMask[k]) : singleMask[k];
                                    }
                                }
                                firstActiveMask = false;
                                hasAnyActiveMask = true;
                            } else {
                                BoolOp op = BoolOp::Union;
                                if (mode == PF_MaskMode_SUBTRACT)        op = BoolOp::Subtract;
                                else if (mode == PF_MaskMode_INTERSECT)  op = BoolOp::Intersect;
                                else if (mode == PF_MaskMode_DIFFERENCE) op = BoolOp::Exclude;
                                CombineMasks(maskAccum.data(), singleMask.data(), count, op, inverted != FALSE);
                            }
                        }
                        streamS->AEGP_DisposeStreamValue(&val);
                    }
                    streamS->AEGP_DisposeStream(outlineStreamH);
                }
                maskS->AEGP_DisposeMask(maskH);
            }

            if (hasAnyActiveMask) {
                if (hasBaseShape && objType != AEGP_ObjectType_AV) {
                    // Intersect masks with vector/text shape
                    CombineMasks(outAlpha.data(), maskAccum.data(), outW * outH, BoolOp::Intersect, false);
                } else {
                    // On Solid/AV adjustment layers, masks define the glass shape directly
                    outAlpha = std::move(maskAccum);
                }
                hasBaseShape = true;
            }
        }
    }

    return hasBaseShape;
}

static PF_Err About(PF_InData* /*in_data*/, PF_OutData* out_data) {
    std::snprintf(
        out_data->return_msg,
        sizeof(out_data->return_msg),
        "%s v%d.%d.%d\rOptical Glass Refraction for Shape, Text, Mask & Solid Layers.\rTurn on the layer's Adjustment Layer switch to refract everything below.",
        kPluginName, kMajorVersion, kMinorVersion, kBugVersion
    );
    return PF_Err_NONE;
}

static PF_Err GlobalSetup(PF_InData* in_data, PF_OutData* out_data) {
    out_data->my_version = PF_VERSION(
        kMajorVersion, kMinorVersion, kBugVersion,
        PF_Stage_RELEASE, 0
    );
    out_data->out_flags  = kGlobalOutFlags;
    out_data->out_flags2 = kGlobalOutFlags2;

    if (in_data && in_data->pica_basicP) {
        EnsurePluginID(in_data->pica_basicP);
    }
    return PF_Err_NONE;
}

static PF_Err AddSlider(
    PF_InData* in_data, const char* name,
    float validMin, float validMax, float sliderMin, float sliderMax,
    float defVal, A_short precision, A_long id,
    PF_ValueDisplayFlags displayFlags = PF_ValueDisplayFlag_NONE)
{
    PF_ParamDef def;
    InitParamDef(def);
    def.param_type           = PF_Param_FLOAT_SLIDER;
    std::strncpy(def.name, name, sizeof(def.name) - 1);
    def.u.fs_d.valid_min     = validMin;
    def.u.fs_d.valid_max     = validMax;
    def.u.fs_d.slider_min    = sliderMin;
    def.u.fs_d.slider_max    = sliderMax;
    def.u.fs_d.value         = defVal;
    def.u.fs_d.dephault      = defVal;
    def.u.fs_d.precision     = precision;
    def.u.fs_d.display_flags = displayFlags;
    def.uu.id                = id;
    return in_data->inter.add_param(in_data->effect_ref, -1, &def);
}

static PF_Err AddAngle(PF_InData* in_data, const char* name, float defDeg, A_long id) {
    PF_ParamDef def;
    InitParamDef(def);
    def.param_type    = PF_Param_ANGLE;
    std::strncpy(def.name, name, sizeof(def.name) - 1);
    def.u.ad.value    = FLOAT2FIX(defDeg);
    def.u.ad.dephault = FLOAT2FIX(defDeg);
    def.uu.id         = id;
    return in_data->inter.add_param(in_data->effect_ref, -1, &def);
}

static PF_Err AddGroupStart(PF_InData* in_data, const char* name, A_long id, bool collapsed = false) {
    PF_ParamDef def;
    InitParamDef(def);
    def.param_type = PF_Param_GROUP_START;
    std::strncpy(def.name, name, sizeof(def.name) - 1);
    def.flags = collapsed ? PF_ParamFlag_START_COLLAPSED : 0;
    def.uu.id = id;
    return in_data->inter.add_param(in_data->effect_ref, -1, &def);
}

static PF_Err AddGroupEnd(PF_InData* in_data, A_long id) {
    PF_ParamDef def;
    InitParamDef(def);
    def.param_type = PF_Param_GROUP_END;
    def.uu.id = id;
    return in_data->inter.add_param(in_data->effect_ref, -1, &def);
}

static PF_Err ParamsSetup(PF_InData* in_data, PF_OutData* out_data) {
    PF_Err err = PF_Err_NONE;

    // Refraction Group
    if ((err = AddGroupStart(in_data, "Refraction", PARAM_REFRACTION_GROUP_START, false))) return err;
    if ((err = AddSlider(in_data, "Magnify",    -100.0f, 200.0f, -50.0f, 100.0f,  25.0f, 1, PARAM_MAGNIFY,    PF_ValueDisplayFlag_PERCENT))) return err;
    if ((err = AddSlider(in_data, "Depth",         0.0f, 200.0f,   0.0f, 100.0f,  40.0f, 1, PARAM_DEPTH,      PF_ValueDisplayFlag_PERCENT))) return err;
    if ((err = AddSlider(in_data, "Splay",         0.0f, 200.0f,   0.0f, 100.0f,  35.0f, 1, PARAM_SPLAY,      PF_ValueDisplayFlag_PERCENT))) return err;
    if ((err = AddSlider(in_data, "Frost",         0.0f, 100.0f,   0.0f,  50.0f,   8.0f, 1, PARAM_FROST,      PF_ValueDisplayFlag_NONE)))    return err;
    if ((err = AddSlider(in_data, "Dispersion",    0.0f, 100.0f,   0.0f,  50.0f,  20.0f, 1, PARAM_DISPERSION, PF_ValueDisplayFlag_PERCENT))) return err;
    if ((err = AddGroupEnd(in_data, PARAM_REFRACTION_GROUP_END))) return err;

    // Light Group
    if ((err = AddGroupStart(in_data, "Light", PARAM_LIGHT_GROUP_START, false))) return err;
    if ((err = AddAngle(in_data,  "Light Angle",     -45.0f, PARAM_LIGHT_ANGLE))) return err;
    if ((err = AddSlider(in_data, "Light Intensity",   0.0f, 300.0f, 0.0f, 150.0f, 60.0f, 1, PARAM_LIGHT_INTENSITY, PF_ValueDisplayFlag_PERCENT))) return err;
    if ((err = AddGroupEnd(in_data, PARAM_LIGHT_GROUP_END))) return err;

    // Adjustments Group
    if ((err = AddGroupStart(in_data, "Adjustments", PARAM_ADJUSTMENTS_GROUP_START, false))) return err;
    if ((err = AddSlider(in_data, "Effect Scale", 10.0f, 400.0f, 25.0f, 200.0f, 100.0f, 1, PARAM_EFFECT_SCALE, PF_ValueDisplayFlag_PERCENT))) return err;
    if ((err = AddSlider(in_data, "Rim Scale",    10.0f, 400.0f, 25.0f, 200.0f, 100.0f, 1, PARAM_RIM_SCALE,    PF_ValueDisplayFlag_PERCENT))) return err;
    if ((err = AddGroupEnd(in_data, PARAM_ADJUSTMENTS_GROUP_END))) return err;

    out_data->num_params = PARAM_NUM_PARAMS;
    return PF_Err_NONE;
}

static RenderParams ExtractRenderParams(PF_InData* in_data, PF_ParamDef* params[]) {
    RenderParams rp;
    rp.magnify        = static_cast<float>(params[PARAM_MAGNIFY]->u.fs_d.value);
    rp.depth          = static_cast<float>(params[PARAM_DEPTH]->u.fs_d.value);
    rp.splay          = static_cast<float>(params[PARAM_SPLAY]->u.fs_d.value);
    rp.frost          = static_cast<float>(params[PARAM_FROST]->u.fs_d.value);
    rp.dispersion     = static_cast<float>(params[PARAM_DISPERSION]->u.fs_d.value);
    rp.lightAngleDeg  = static_cast<float>(params[PARAM_LIGHT_ANGLE]->u.ad.value) / 65536.0f;
    rp.lightIntensity = static_cast<float>(params[PARAM_LIGHT_INTENSITY]->u.fs_d.value);
    rp.effectScale    = static_cast<float>(params[PARAM_EFFECT_SCALE]->u.fs_d.value);
    rp.rimScale       = static_cast<float>(params[PARAM_RIM_SCALE]->u.fs_d.value);

    float dsX = (in_data->downsample_x.den > 0)
        ? (static_cast<float>(in_data->downsample_x.num) / static_cast<float>(in_data->downsample_x.den))
        : 1.0f;
    float dsY = (in_data->downsample_y.den > 0)
        ? (static_cast<float>(in_data->downsample_y.num) / static_cast<float>(in_data->downsample_y.den))
        : 1.0f;
    rp.downsampleScale = 0.5f * (dsX + dsY);
    return rp;
}

static PF_Err Render(
    PF_InData*   in_data,
    PF_OutData*  /*out_data*/,
    PF_ParamDef* params[],
    PF_LayerDef* output)
{
    PF_LayerDef* input = &params[PARAM_INPUT]->u.ld;
    const int w = output->width;
    const int h = output->height;
    if (w <= 0 || h <= 0 || !input->data || !output->data) {
        return PF_Err_NONE;
    }

    const bool is16Bit = PF_WORLD_IS_DEEP(output);
    const size_t pixelCount = static_cast<size_t>(w) * h;

    std::vector<float> srcBuf(pixelCount * 4);
    std::vector<float> dstBuf(pixelCount * 4);

    // Unpack AE ARGB input -> straight float RGBA
    for (int y = 0; y < h; ++y) {
        const int sy = std::min(y, input->height - 1);
        if (is16Bit) {
            const auto* row = reinterpret_cast<const PF_Pixel16*>(
                reinterpret_cast<const char*>(input->data) + sy * input->rowbytes);
            for (int x = 0; x < w; ++x) {
                const int sx = std::min(x, input->width - 1);
                const PF_Pixel16& px = row[sx];
                float* d = &srcBuf[(static_cast<size_t>(y) * w + x) * 4];
                d[0] = static_cast<float>(px.red)   / 32768.0f;
                d[1] = static_cast<float>(px.green) / 32768.0f;
                d[2] = static_cast<float>(px.blue)  / 32768.0f;
                d[3] = static_cast<float>(px.alpha) / 32768.0f;
            }
        } else {
            const auto* row = reinterpret_cast<const PF_Pixel8*>(
                reinterpret_cast<const char*>(input->data) + sy * input->rowbytes);
            for (int x = 0; x < w; ++x) {
                const int sx = std::min(x, input->width - 1);
                const PF_Pixel8& px = row[sx];
                float* d = &srcBuf[(static_cast<size_t>(y) * w + x) * 4];
                d[0] = static_cast<float>(px.red)   / 255.0f;
                d[1] = static_cast<float>(px.green) / 255.0f;
                d[2] = static_cast<float>(px.blue)  / 255.0f;
                d[3] = static_cast<float>(px.alpha) / 255.0f;
            }
        }
    }

    // Extract glass shape alpha from Adjustment Layer (vector/mask/text/solid),
    // or fall back to input layer alpha if Adjustment Layer switch is off.
    std::vector<float> shapeAlpha;
    if (!ExtractLayerShapeAlpha(in_data, w, h, shapeAlpha)) {
        shapeAlpha.resize(pixelCount);
        for (size_t i = 0; i < pixelCount; ++i) {
            shapeAlpha[i] = srcBuf[i * 4 + 3];
        }
    }

    RenderParams rp = ExtractRenderParams(in_data, params);
    RenderGlassFrame(srcBuf.data(), shapeAlpha.data(), dstBuf.data(), w, h, rp);

    // Pack straight float RGBA -> AE ARGB output
    for (int y = 0; y < h; ++y) {
        if (is16Bit) {
            auto* row = reinterpret_cast<PF_Pixel16*>(
                reinterpret_cast<char*>(output->data) + y * output->rowbytes);
            for (int x = 0; x < w; ++x) {
                const float* s = &dstBuf[(static_cast<size_t>(y) * w + x) * 4];
                row[x].red   = static_cast<A_u_short>(std::clamp(s[0], 0.0f, 1.0f) * 32768.0f + 0.5f);
                row[x].green = static_cast<A_u_short>(std::clamp(s[1], 0.0f, 1.0f) * 32768.0f + 0.5f);
                row[x].blue  = static_cast<A_u_short>(std::clamp(s[2], 0.0f, 1.0f) * 32768.0f + 0.5f);
                row[x].alpha = static_cast<A_u_short>(std::clamp(s[3], 0.0f, 1.0f) * 32768.0f + 0.5f);
            }
        } else {
            auto* row = reinterpret_cast<PF_Pixel8*>(
                reinterpret_cast<char*>(output->data) + y * output->rowbytes);
            for (int x = 0; x < w; ++x) {
                const float* s = &dstBuf[(static_cast<size_t>(y) * w + x) * 4];
                row[x].red   = static_cast<A_u_char>(std::clamp(s[0], 0.0f, 1.0f) * 255.0f + 0.5f);
                row[x].green = static_cast<A_u_char>(std::clamp(s[1], 0.0f, 1.0f) * 255.0f + 0.5f);
                row[x].blue  = static_cast<A_u_char>(std::clamp(s[2], 0.0f, 1.0f) * 255.0f + 0.5f);
                row[x].alpha = static_cast<A_u_char>(std::clamp(s[3], 0.0f, 1.0f) * 255.0f + 0.5f);
            }
        }
    }

    return PF_Err_NONE;
}

} // namespace

extern "C" COSMIC_EXPORT PF_Err EffectMain(
    PF_Cmd       cmd,
    PF_InData*   in_data,
    PF_OutData*  out_data,
    PF_ParamDef* params[],
    PF_LayerDef* output,
    void*        /*extra*/)
{
    PF_Err err = PF_Err_NONE;
    try {
        switch (cmd) {
            case PF_Cmd_ABOUT:
                err = About(in_data, out_data);
                break;
            case PF_Cmd_GLOBAL_SETUP:
                err = GlobalSetup(in_data, out_data);
                break;
            case PF_Cmd_PARAMS_SETUP:
                err = ParamsSetup(in_data, out_data);
                break;
            case PF_Cmd_RENDER:
                err = Render(in_data, out_data, params, output);
                break;
            default:
                break;
        }
    } catch (PF_Err& thrown_err) {
        err = thrown_err;
    } catch (...) {
        err = PF_Err_INTERNAL_STRUCT_DAMAGED;
    }
    return err;
}

extern "C" COSMIC_EXPORT PF_Err PluginDataEntryFunction2(
    PF_PluginDataPtr inPtr,
    PF_PluginDataCB2 inPluginDataCallBackPtr,
    SPBasicSuite*    /*inSPBasicSuitePtr*/,
    const char*      /*inHostName*/,
    const char*      /*inHostVersion*/)
{
    if (!inPluginDataCallBackPtr) return PF_Err_INVALID_CALLBACK;
    return inPluginDataCallBackPtr(
        inPtr,
        reinterpret_cast<const A_u_char*>(kPluginName),
        reinterpret_cast<const A_u_char*>(kPluginMatchName),
        reinterpret_cast<const A_u_char*>(kPluginCategory),
        reinterpret_cast<const A_u_char*>("EffectMain"),
        'eFKT', // AEEffect
        13,     // PF_PLUG_IN_VERSION (>= 13.25 required for MFR)
        25,     // PF_PLUG_IN_SUBVERS
        AE_RESERVED_INFO,
        reinterpret_cast<const A_u_char*>(kPluginURL)
    );
}
