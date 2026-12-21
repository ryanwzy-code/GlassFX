#include "GlassFXEngine.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>

namespace glassfx {

namespace {

constexpr float kPi    = 3.14159265358979323846f;
constexpr float kTwoPi = 6.28318530717958647692f;
constexpr float kDeg2Rad = kPi / 180.0f;

inline float Clamp01(float v) {
    return std::clamp(v, 0.0f, 1.0f);
}

inline float SmoothStep(float e0, float e1, float x) {
    float t = Clamp01((x - e0) / std::max(1e-6f, e1 - e0));
    return t * t * (3.0f - 2.0f * t);
}

// C2-continuous quintic smootherstep (zero 1st and 2nd derivative at endpoints -> no visible bevel ring)
inline float SmootherStep(float e0, float e1, float x) {
    float t = Clamp01((x - e0) / std::max(1e-6f, e1 - e0));
    return Clamp01(t * t * t * (t * (t * 6.0f - 15.0f) + 10.0f));
}

// Adaptive cubic Bezier flattening into polyline points
void FlattenCubicBezier(
    Vec2 p0, Vec2 p1, Vec2 p2, Vec2 p3,
    std::vector<Vec2>& out, int depth = 0)
{
    constexpr float kFlatTolSq = 0.12f * 0.12f;
    constexpr int   kMaxDepth  = 10;

    // Distance of control points from chord p0 -> p3
    float dx = p3.x - p0.x;
    float dy = p3.y - p0.y;
    float lenSq = dx * dx + dy * dy;

    float d1Sq = 0.0f;
    float d2Sq = 0.0f;
    if (lenSq > 1e-8f) {
        float c1 = (p1.x - p0.x) * dy - (p1.y - p0.y) * dx;
        float c2 = (p2.x - p0.x) * dy - (p2.y - p0.y) * dx;
        d1Sq = (c1 * c1) / lenSq;
        d2Sq = (c2 * c2) / lenSq;
    } else {
        d1Sq = (p1.x - p0.x) * (p1.x - p0.x) + (p1.y - p0.y) * (p1.y - p0.y);
        d2Sq = (p2.x - p0.x) * (p2.x - p0.x) + (p2.y - p0.y) * (p2.y - p0.y);
    }

    if (depth >= kMaxDepth || (d1Sq <= kFlatTolSq && d2Sq <= kFlatTolSq)) {
        out.push_back(p3);
        return;
    }

    Vec2 p01{ (p0.x + p1.x) * 0.5f, (p0.y + p1.y) * 0.5f };
    Vec2 p12{ (p1.x + p2.x) * 0.5f, (p1.y + p2.y) * 0.5f };
    Vec2 p23{ (p2.x + p3.x) * 0.5f, (p2.y + p3.y) * 0.5f };
    Vec2 p012{ (p01.x + p12.x) * 0.5f, (p01.y + p12.y) * 0.5f };
    Vec2 p123{ (p12.x + p23.x) * 0.5f, (p12.y + p23.y) * 0.5f };
    Vec2 p0123{ (p012.x + p123.x) * 0.5f, (p012.y + p123.y) * 0.5f };

    FlattenCubicBezier(p0, p01, p012, p0123, out, depth + 1);
    FlattenCubicBezier(p0123, p123, p23, p3, out, depth + 1);
}

// 1D Felzenszwalb-Huttenlocher exact squared Euclidean distance transform
void DistanceTransform1D(
    const float* f, float* d, int n,
    std::vector<int>& v, std::vector<float>& z)
{
    int k = 0;
    v[0] = 0;
    z[0] = -std::numeric_limits<float>::infinity();
    z[1] =  std::numeric_limits<float>::infinity();

    for (int q = 1; q < n; ++q) {
        float s = 0.0f;
        while (true) {
            int vk = v[k];
            s = ((f[q] + static_cast<float>(q * q)) -
                 (f[vk] + static_cast<float>(vk * vk))) /
                static_cast<float>(2 * (q - vk));
            if (s <= z[k]) {
                --k;
                if (k < 0) {
                    k = 0;
                    break;
                }
            } else {
                break;
            }
        }
        ++k;
        v[k] = q;
        z[k] = s;
        z[k + 1] = std::numeric_limits<float>::infinity();
    }

    k = 0;
    for (int q = 0; q < n; ++q) {
        while (z[k + 1] < static_cast<float>(q)) {
            ++k;
        }
        float diff = static_cast<float>(q - v[k]);
        d[q] = diff * diff + f[v[k]];
    }
}

// 2D exact Euclidean distance from exterior (alpha < 0.5) inside ROI [x0..x1, y0..y1]
void ComputeInteriorDistanceROI(
    const float* alpha, int fullW, int fullH,
    int x0, int y0, int roiW, int roiH,
    std::vector<float>& outDist)
{
    constexpr float kInf = 1e12f;
    outDist.assign(static_cast<size_t>(roiW) * roiH, kInf);

    // Initialize: exterior pixels (alpha < 0.5) have 0 distance; interior pixels have kInf.
    // Border pixels of the full frame that are opaque still measure distance cleanly.
    for (int ry = 0; ry < roiH; ++ry) {
        int y = y0 + ry;
        for (int rx = 0; rx < roiW; ++rx) {
            int x = x0 + rx;
            float a = (x >= 0 && x < fullW && y >= 0 && y < fullH)
                ? alpha[static_cast<size_t>(y) * fullW + x]
                : 0.0f;
            if (a < 0.5f) {
                outDist[static_cast<size_t>(ry) * roiW + rx] = 0.0f;
            }
        }
    }

    int maxDim = std::max(roiW, roiH);
    std::vector<float> fBuf(maxDim);
    std::vector<float> dBuf(maxDim);
    std::vector<int>   vBuf(maxDim + 1);
    std::vector<float> zBuf(maxDim + 2);

    // Pass 1: columns
    for (int rx = 0; rx < roiW; ++rx) {
        for (int ry = 0; ry < roiH; ++ry) {
            fBuf[ry] = outDist[static_cast<size_t>(ry) * roiW + rx];
        }
        DistanceTransform1D(fBuf.data(), dBuf.data(), roiH, vBuf, zBuf);
        for (int ry = 0; ry < roiH; ++ry) {
            outDist[static_cast<size_t>(ry) * roiW + rx] = dBuf[ry];
        }
    }

    // Pass 2: rows
    for (int ry = 0; ry < roiH; ++ry) {
        float* row = &outDist[static_cast<size_t>(ry) * roiW];
        std::memcpy(fBuf.data(), row, static_cast<size_t>(roiW) * sizeof(float));
        DistanceTransform1D(fBuf.data(), dBuf.data(), roiW, vBuf, zBuf);
        for (int rx = 0; rx < roiW; ++rx) {
            float d = std::sqrt(std::max(0.0f, dBuf[rx]));
            // Sub-pixel edge refinement using anti-aliased alpha
            int x = x0 + rx;
            int y = y0 + ry;
            float a = (x >= 0 && x < fullW && y >= 0 && y < fullH)
                ? alpha[static_cast<size_t>(y) * fullW + x]
                : 0.0f;
            if (a > 0.0f && a < 1.0f) {
                d = std::max(0.0f, d + (a - 0.5f));
            }
            row[rx] = d;
        }
    }
}

// Separable 1-channel box blur (in-place via scratch) for smoothing SDF normals
void BoxBlurScalar(
    std::vector<float>& buf, std::vector<float>& tmp,
    int w, int h, int radius)
{
    if (radius <= 0 || w <= 0 || h <= 0) return;
    tmp.resize(static_cast<size_t>(w) * h);
    float inv = 1.0f / static_cast<float>(2 * radius + 1);

    // Horizontal
    for (int y = 0; y < h; ++y) {
        const float* src = &buf[static_cast<size_t>(y) * w];
        float* dst = &tmp[static_cast<size_t>(y) * w];
        float sum = src[0] * static_cast<float>(radius + 1);
        for (int k = 1; k <= radius; ++k) {
            sum += src[std::min(k, w - 1)];
        }
        for (int x = 0; x < w; ++x) {
            dst[x] = sum * inv;
            int addIdx = std::min(x + radius + 1, w - 1);
            int subIdx = std::max(x - radius, 0);
            sum += src[addIdx] - src[subIdx];
        }
    }

    // Vertical
    for (int x = 0; x < w; ++x) {
        float sum = tmp[x] * static_cast<float>(radius + 1);
        for (int k = 1; k <= radius; ++k) {
            sum += tmp[static_cast<size_t>(std::min(k, h - 1)) * w + x];
        }
        for (int y = 0; y < h; ++y) {
            buf[static_cast<size_t>(y) * w + x] = sum * inv;
            int addIdx = std::min(y + radius + 1, h - 1);
            int subIdx = std::max(y - radius, 0);
            sum += tmp[static_cast<size_t>(addIdx) * w + x]
                 - tmp[static_cast<size_t>(subIdx) * w + x];
        }
    }
}

// Smooth 3-pass separable Gaussian approximation on a 1-channel scalar buffer
void GaussianBlurScalar(
    std::vector<float>& buf, std::vector<float>& tmp,
    int w, int h, float sigmaPx)
{
    if (sigmaPx < 0.35f || w <= 0 || h <= 0) return;
    float idealW = std::sqrt(4.0f * sigmaPx * sigmaPx + 1.0f);
    int wl = static_cast<int>(std::floor(idealW));
    if (wl % 2 == 0) --wl;
    wl = std::max(1, wl);
    int wu = wl + 2;
    float mIdeal = (12.0f * sigmaPx * sigmaPx - 3.0f * wl * wl - 12.0f * wl - 9.0f)
                 / (-4.0f * wl - 4.0f);
    int m = std::clamp(static_cast<int>(std::round(mIdeal)), 0, 3);

    for (int pass = 0; pass < 3; ++pass) {
        int boxW = (pass < m) ? wl : wu;
        int r = boxW / 2;
        if (r > 0) {
            BoxBlurScalar(buf, tmp, w, h, r);
        }
    }
}

// Fast 3-pass separable box blur (Gaussian approximation) for RGBA ROI
void BlurRGBAROI(
    const float* srcFull, int fullW, int fullH,
    int x0, int y0, int roiW, int roiH,
    float sigmaPx,
    std::vector<float>& outRGBA)
{
    outRGBA.resize(static_cast<size_t>(roiW) * roiH * 4);
    for (int ry = 0; ry < roiH; ++ry) {
        int sy = std::clamp(y0 + ry, 0, fullH - 1);
        for (int rx = 0; rx < roiW; ++rx) {
            int sx = std::clamp(x0 + rx, 0, fullW - 1);
            const float* s = &srcFull[(static_cast<size_t>(sy) * fullW + sx) * 4];
            float* d = &outRGBA[(static_cast<size_t>(ry) * roiW + rx) * 4];
            d[0] = s[0];
            d[1] = s[1];
            d[2] = s[2];
            d[3] = s[3];
        }
    }

    if (sigmaPx < 0.35f) return;

    // 3 box passes approximate Gaussian with radius r = round(sqrt((12*sigma^2/3 + 1) - 1)/2)
    float idealW = std::sqrt(4.0f * sigmaPx * sigmaPx + 1.0f);
    int wl = static_cast<int>(std::floor(idealW));
    if (wl % 2 == 0) --wl;
    wl = std::max(1, wl);
    int wu = wl + 2;
    float mIdeal = (12.0f * sigmaPx * sigmaPx - 3.0f * wl * wl - 12.0f * wl - 9.0f)
                 / (-4.0f * wl - 4.0f);
    int m = std::clamp(static_cast<int>(std::round(mIdeal)), 0, 3);

    std::vector<float> tmp(outRGBA.size());

    for (int pass = 0; pass < 3; ++pass) {
        int boxW = (pass < m) ? wl : wu;
        int r = boxW / 2;
        if (r <= 0) continue;
        float inv = 1.0f / static_cast<float>(2 * r + 1);

        // Horizontal
        for (int y = 0; y < roiH; ++y) {
            const float* sRow = &outRGBA[static_cast<size_t>(y) * roiW * 4];
            float* dRow = &tmp[static_cast<size_t>(y) * roiW * 4];
            float sum[4] = {
                sRow[0] * (r + 1), sRow[1] * (r + 1),
                sRow[2] * (r + 1), sRow[3] * (r + 1)
            };
            for (int k = 1; k <= r; ++k) {
                int idx = std::min(k, roiW - 1) * 4;
                sum[0] += sRow[idx + 0];
                sum[1] += sRow[idx + 1];
                sum[2] += sRow[idx + 2];
                sum[3] += sRow[idx + 3];
            }
            for (int x = 0; x < roiW; ++x) {
                int o = x * 4;
                dRow[o + 0] = sum[0] * inv;
                dRow[o + 1] = sum[1] * inv;
                dRow[o + 2] = sum[2] * inv;
                dRow[o + 3] = sum[3] * inv;
                int addIdx = std::min(x + r + 1, roiW - 1) * 4;
                int subIdx = std::max(x - r, 0) * 4;
                sum[0] += sRow[addIdx + 0] - sRow[subIdx + 0];
                sum[1] += sRow[addIdx + 1] - sRow[subIdx + 1];
                sum[2] += sRow[addIdx + 2] - sRow[subIdx + 2];
                sum[3] += sRow[addIdx + 3] - sRow[subIdx + 3];
            }
        }

        // Vertical
        for (int x = 0; x < roiW; ++x) {
            int col = x * 4;
            float sum[4] = {
                tmp[col + 0] * (r + 1), tmp[col + 1] * (r + 1),
                tmp[col + 2] * (r + 1), tmp[col + 3] * (r + 1)
            };
            for (int k = 1; k <= r; ++k) {
                int idx = (std::min(k, roiH - 1) * roiW + x) * 4;
                sum[0] += tmp[idx + 0];
                sum[1] += tmp[idx + 1];
                sum[2] += tmp[idx + 2];
                sum[3] += tmp[idx + 3];
            }
            for (int y = 0; y < roiH; ++y) {
                int o = (y * roiW + x) * 4;
                outRGBA[o + 0] = sum[0] * inv;
                outRGBA[o + 1] = sum[1] * inv;
                outRGBA[o + 2] = sum[2] * inv;
                outRGBA[o + 3] = sum[3] * inv;
                int addIdx = (std::min(y + r + 1, roiH - 1) * roiW + x) * 4;
                int subIdx = (std::max(y - r, 0) * roiW + x) * 4;
                sum[0] += tmp[addIdx + 0] - tmp[subIdx + 0];
                sum[1] += tmp[addIdx + 1] - tmp[subIdx + 1];
                sum[2] += tmp[addIdx + 2] - tmp[subIdx + 2];
                sum[3] += tmp[addIdx + 3] - tmp[subIdx + 3];
            }
        }
    }
}

// Bilinear sample from RGBA buffer
inline void SampleBilinearRGBA(
    const float* buf, int w, int h, float fx, float fy, float out[4])
{
    fx = std::clamp(fx, 0.0f, static_cast<float>(w - 1));
    fy = std::clamp(fy, 0.0f, static_cast<float>(h - 1));
    int x0 = static_cast<int>(std::floor(fx));
    int y0 = static_cast<int>(std::floor(fy));
    int x1 = std::min(x0 + 1, w - 1);
    int y1 = std::min(y0 + 1, h - 1);
    float tx = fx - static_cast<float>(x0);
    float ty = fy - static_cast<float>(y0);

    const float* p00 = &buf[(static_cast<size_t>(y0) * w + x0) * 4];
    const float* p10 = &buf[(static_cast<size_t>(y0) * w + x1) * 4];
    const float* p01 = &buf[(static_cast<size_t>(y1) * w + x0) * 4];
    const float* p11 = &buf[(static_cast<size_t>(y1) * w + x1) * 4];

    float w00 = (1.0f - tx) * (1.0f - ty);
    float w10 = tx * (1.0f - ty);
    float w01 = (1.0f - tx) * ty;
    float w11 = tx * ty;

    out[0] = p00[0] * w00 + p10[0] * w10 + p01[0] * w01 + p11[0] * w11;
    out[1] = p00[1] * w00 + p10[1] * w10 + p01[1] * w01 + p11[1] * w11;
    out[2] = p00[2] * w00 + p10[2] * w10 + p01[2] * w01 + p11[2] * w11;
    out[3] = p00[3] * w00 + p10[3] * w10 + p01[3] * w01 + p11[3] * w11;
}

} // namespace

Mat2D Mat2D::FromAETransform(
    Vec2 anchor, Vec2 position, Vec2 scalePct, float rotationDeg)
{
    float sx = scalePct.x * 0.01f;
    float sy = scalePct.y * 0.01f;
    float rad = rotationDeg * kDeg2Rad;
    float cs = std::cos(rad);
    float sn = std::sin(rad);

    // M = T(pos) * R(rot) * S(sx, sy) * T(-anchor)
    Mat2D m;
    m.a  =  cs * sx;
    m.b  = -sn * sy;
    m.c  =  sn * sx;
    m.d  =  cs * sy;
    m.tx = position.x - (m.a * anchor.x + m.b * anchor.y);
    m.ty = position.y - (m.c * anchor.x + m.d * anchor.y);
    return m;
}

PolyContour BuildRoundedRectContour(
    Vec2 center, Vec2 size, float roundness, const Mat2D& xform)
{
    PolyContour c;
    c.closed = true;
    float hw = std::abs(size.x) * 0.5f;
    float hh = std::abs(size.y) * 0.5f;
    if (hw < 1e-4f || hh < 1e-4f) return c;

    float r = std::clamp(roundness, 0.0f, std::min(hw, hh));
    if (r < 0.25f) {
        Vec2 corners[4] = {
            { center.x - hw, center.y - hh },
            { center.x + hw, center.y - hh },
            { center.x + hw, center.y + hh },
            { center.x - hw, center.y + hh }
        };
        for (const auto& pt : corners) c.points.push_back(xform.Transform(pt));
        return c;
    }

    constexpr int kCornerSegs = 12;
    struct Arc { float cx, cy, startDeg; };
    Arc arcs[4] = {
        { center.x + hw - r, center.y - hh + r, -90.0f }, // top-right
        { center.x + hw - r, center.y + hh - r,   0.0f }, // bottom-right
        { center.x - hw + r, center.y + hh - r,  90.0f }, // bottom-left
        { center.x - hw + r, center.y - hh + r, 180.0f }  // top-left
    };

    c.points.reserve(4 * (kCornerSegs + 1));
    for (const auto& arc : arcs) {
        for (int i = 0; i <= kCornerSegs; ++i) {
            float ang = (arc.startDeg + 90.0f * (static_cast<float>(i) / kCornerSegs)) * kDeg2Rad;
            Vec2 pt{ arc.cx + r * std::cos(ang), arc.cy + r * std::sin(ang) };
            c.points.push_back(xform.Transform(pt));
        }
    }
    return c;
}

PolyContour BuildEllipseContour(Vec2 center, Vec2 size, const Mat2D& xform)
{
    PolyContour c;
    c.closed = true;
    float rx = std::abs(size.x) * 0.5f;
    float ry = std::abs(size.y) * 0.5f;
    if (rx < 1e-4f || ry < 1e-4f) return c;

    // Approximate transformed circumference for smooth tessellation
    float scaleEst = std::hypot(xform.a, xform.c) + std::hypot(xform.b, xform.d);
    int segs = std::clamp(static_cast<int>(std::ceil(kTwoPi * std::max(rx, ry) * scaleEst * 0.15f)), 48, 256);
    c.points.reserve(segs);
    for (int i = 0; i < segs; ++i) {
        float ang = kTwoPi * (static_cast<float>(i) / segs);
        Vec2 pt{ center.x + rx * std::cos(ang), center.y + ry * std::sin(ang) };
        c.points.push_back(xform.Transform(pt));
    }
    return c;
}

PolyContour BuildPolystarContour(
    Vec2 center, bool isStar, int numPoints,
    float rotationDeg, float outerRadius, float outerRoundnessPct,
    float innerRadius, float innerRoundnessPct, const Mat2D& xform)
{
    numPoints = std::max(3, numPoints);
    int totalVerts = isStar ? numPoints * 2 : numPoints;
    std::vector<BezierVertex> verts;
    verts.reserve(totalVerts);

    // AE Polystar starts pointing straight up (-90 deg) + rotationDeg
    float baseAng = (-90.0f + rotationDeg) * kDeg2Rad;
    float stepAng = kTwoPi / static_cast<float>(totalVerts);

    for (int i = 0; i < totalVerts; ++i) {
        bool isOuter = (!isStar) || (i % 2 == 0);
        float rad = isOuter ? outerRadius : innerRadius;
        float rnd = (isOuter ? outerRoundnessPct : innerRoundnessPct) * 0.01f;
        float ang = baseAng + stepAng * static_cast<float>(i);

        Vec2 p{ center.x + rad * std::cos(ang), center.y + rad * std::sin(ang) };
        // Tangent perpendicular to radius vector
        float tanLen = rad * rnd * (kTwoPi / static_cast<float>(totalVerts)) * 0.45f;
        Vec2 tDir{ -std::sin(ang), std::cos(ang) };

        BezierVertex bv;
        bv.pos    = p;
        bv.inTan  = { -tDir.x * tanLen, -tDir.y * tanLen };
        bv.outTan = {  tDir.x * tanLen,  tDir.y * tanLen };
        verts.push_back(bv);
    }

    return BuildBezierContour(verts, true, xform);
}

PolyContour BuildBezierContour(
    const std::vector<BezierVertex>& verts, bool closed, const Mat2D& xform)
{
    PolyContour c;
    c.closed = closed;
    const size_t n = verts.size();
    if (n < 2) return c;

    c.points.push_back(xform.Transform(verts[0].pos));
    size_t segCount = closed ? n : (n - 1);
    for (size_t i = 0; i < segCount; ++i) {
        const BezierVertex& a = verts[i];
        const BezierVertex& b = verts[(i + 1) % n];

        Vec2 p0 = xform.Transform(a.pos);
        Vec2 p1 = xform.Transform({ a.pos.x + a.outTan.x, a.pos.y + a.outTan.y });
        Vec2 p2 = xform.Transform({ b.pos.x + b.inTan.x,  b.pos.y + b.inTan.y  });
        Vec2 p3 = xform.Transform(b.pos);

        FlattenCubicBezier(p0, p1, p2, p3, c.points);
    }
    return c;
}

void RasterizeContours(
    const std::vector<PolyContour>& contours,
    float* outAlpha, int width, int height,
    bool evenOdd)
{
    std::memset(outAlpha, 0, static_cast<size_t>(width) * height * sizeof(float));
    if (contours.empty() || width <= 0 || height <= 0) return;

    struct Edge {
        float x0, y0, x1, y1;
        int   dir; // +1 going down, -1 going up
    };

    std::vector<Edge> edges;
    float minY = static_cast<float>(height);
    float maxY = 0.0f;

    for (const auto& c : contours) {
        if (c.points.size() < 3) continue;
        size_t n = c.points.size();
        for (size_t i = 0; i < n; ++i) {
            Vec2 a = c.points[i];
            Vec2 b = c.points[(i + 1) % n];
            if (std::abs(a.y - b.y) < 1e-6f) continue;
            Edge e;
            if (a.y < b.y) {
                e = { a.x, a.y, b.x, b.y, +1 };
            } else {
                e = { b.x, b.y, a.x, a.y, -1 };
            }
            minY = std::min(minY, e.y0);
            maxY = std::max(maxY, e.y1);
            edges.push_back(e);
        }
    }

    if (edges.empty()) return;

    int yStart = std::max(0, static_cast<int>(std::floor(minY)));
    int yEnd   = std::min(height - 1, static_cast<int>(std::ceil(maxY)));

    constexpr int kSubY = 4;
    constexpr int kSubX = 4;
    constexpr float kInvSamples = 1.0f / static_cast<float>(kSubY * kSubX);

    struct Crossing {
        float x;
        int   dir;
    };
    std::vector<Crossing> crossings;
    crossings.reserve(64);
    std::vector<int> rowHits(width);

    for (int y = yStart; y <= yEnd; ++y) {
        std::fill(rowHits.begin(), rowHits.end(), 0);

        for (int sy = 0; sy < kSubY; ++sy) {
            float sampleY = static_cast<float>(y) + (static_cast<float>(sy) + 0.5f) / kSubY;
            crossings.clear();

            for (const auto& e : edges) {
                if (sampleY >= e.y0 && sampleY < e.y1) {
                    float t = (sampleY - e.y0) / (e.y1 - e.y0);
                    crossings.push_back({ e.x0 + t * (e.x1 - e.x0), e.dir });
                }
            }

            if (crossings.size() < 2) continue;
            std::sort(crossings.begin(), crossings.end(),
                [](const Crossing& a, const Crossing& b) { return a.x < b.x; });

            if (evenOdd) {
                for (size_t i = 0; i + 1 < crossings.size(); i += 2) {
                    float xA = crossings[i].x;
                    float xB = crossings[i + 1].x;
                    int px0 = std::max(0, static_cast<int>(std::floor(xA)));
                    int px1 = std::min(width - 1, static_cast<int>(std::ceil(xB)));
                    for (int x = px0; x <= px1; ++x) {
                        for (int sx = 0; sx < kSubX; ++sx) {
                            float sampleX = static_cast<float>(x) + (static_cast<float>(sx) + 0.5f) / kSubX;
                            if (sampleX >= xA && sampleX < xB) {
                                rowHits[x]++;
                            }
                        }
                    }
                }
            } else {
                int winding = 0;
                for (size_t i = 0; i + 1 < crossings.size(); ++i) {
                    winding += crossings[i].dir;
                    if (winding != 0) {
                        float xA = crossings[i].x;
                        float xB = crossings[i + 1].x;
                        int px0 = std::max(0, static_cast<int>(std::floor(xA)));
                        int px1 = std::min(width - 1, static_cast<int>(std::ceil(xB)));
                        for (int x = px0; x <= px1; ++x) {
                            for (int sx = 0; sx < kSubX; ++sx) {
                                float sampleX = static_cast<float>(x) + (static_cast<float>(sx) + 0.5f) / kSubX;
                                if (sampleX >= xA && sampleX < xB) {
                                    rowHits[x]++;
                                }
                            }
                        }
                    }
                }
            }
        }

        float* outRow = &outAlpha[static_cast<size_t>(y) * width];
        for (int x = 0; x < width; ++x) {
            if (rowHits[x] > 0) {
                outRow[x] = static_cast<float>(rowHits[x]) * kInvSamples;
            }
        }
    }
}

void CombineMasks(
    float* dstMask, const float* srcMask, int count,
    BoolOp op, bool invertSrc)
{
    for (int i = 0; i < count; ++i) {
        float a = dstMask[i];
        float b = invertSrc ? (1.0f - srcMask[i]) : srcMask[i];
        switch (op) {
            case BoolOp::Union:
                dstMask[i] = std::max(a, b);
                break;
            case BoolOp::Subtract:
                dstMask[i] = Clamp01(a * (1.0f - b));
                break;
            case BoolOp::Intersect:
                dstMask[i] = a * b;
                break;
            case BoolOp::Exclude:
                dstMask[i] = Clamp01(a + b - 2.0f * a * b);
                break;
        }
    }
}

void RenderGlassFrame(
    const float* srcRGBA,
    const float* shapeAlpha,
    float*       dstRGBA,
    int          width,
    int          height,
    const RenderParams& params)
{
    if (!srcRGBA || !dstRGBA || width <= 0 || height <= 0) return;

    const size_t pixelCount = static_cast<size_t>(width) * height;
    // Start with untouched background composite
    std::memcpy(dstRGBA, srcRGBA, pixelCount * 4 * sizeof(float));

    if (!shapeAlpha) return;

    // 1. Find bounding box & centroid of the glass shape
    int minX = width, minY = height, maxX = -1, maxY = -1;
    double sumX = 0.0, sumY = 0.0, sumW = 0.0;

    for (int y = 0; y < height; ++y) {
        const float* aRow = &shapeAlpha[static_cast<size_t>(y) * width];
        for (int x = 0; x < width; ++x) {
            float a = aRow[x];
            if (a > 0.002f) {
                if (x < minX) minX = x;
                if (x > maxX) maxX = x;
                if (y < minY) minY = y;
                if (y > maxY) maxY = y;
                sumX += static_cast<double>(x) * a;
                sumY += static_cast<double>(y) * a;
                sumW += a;
            }
        }
    }

    if (maxX < minX || maxY < minY || sumW < 1e-4) {
        return; // Empty glass shape
    }

    const float centroidX = static_cast<float>(sumX / sumW);
    const float centroidY = static_cast<float>(sumY / sumW);

    // 2. Compute resolution-normalized optical parameters
    const float resScale    = std::max(0.1f, params.downsampleScale);
    const float effectScale = std::max(0.05f, params.effectScale * 0.01f) * resScale;
    const float rimScale    = std::max(0.05f, params.rimScale * 0.01f);

    const float depthNorm      = std::clamp(params.depth, 0.0f, 200.0f) * 0.01f;
    const float splayNorm      = std::clamp(params.splay, 0.0f, 200.0f) * 0.01f;
    const float magnifyNorm    = std::clamp(params.magnify, -100.0f, 200.0f) * 0.01f;
    const float dispersionNorm = std::clamp(params.dispersion, 0.0f, 100.0f) * 0.01f;
    const float frostSigma     = std::max(0.0f, params.frost) * 0.45f * effectScale;
    const float lightInt       = std::max(0.0f, params.lightIntensity) * 0.01f;

    // Bevel rim width in pixels (default ~38px at 100% full-res HD)
    const float rimWidthPx = std::max(2.0f, 38.0f * effectScale * rimScale);
    // Peak refraction offset in pixels (scales gently with rimScale so wider rims stay smooth)
    const float rimRefractBoost = 0.75f + 0.25f * std::sqrt(rimScale);
    const float maxRefractPx = (26.0f * depthNorm + 22.0f * splayNorm) * effectScale * rimRefractBoost;

    // 3. Compute ROI for SDF (pad generously so Gaussian-smoothed normals never clip at ROI edge)
    const float sdfSigma = std::clamp(rimWidthPx * 0.14f, 1.25f, 20.0f);
    const int sdfPad = std::max(6, static_cast<int>(std::ceil(sdfSigma * 2.5f)) + 2);
    const int sx0 = std::max(0, minX - sdfPad);
    const int sy0 = std::max(0, minY - sdfPad);
    const int sx1 = std::min(width - 1, maxX + sdfPad);
    const int sy1 = std::min(height - 1, maxY + sdfPad);
    const int sdfW = sx1 - sx0 + 1;
    const int sdfH = sy1 - sy0 + 1;

    std::vector<float> sdf;
    ComputeInteriorDistanceROI(shapeAlpha, width, height, sx0, sy0, sdfW, sdfH, sdf);

    // 3-pass Gaussian smoothing of the SDF scaled with rimWidthPx:
    // eliminates Voronoi/medial-axis creases and corner kinks even at high Rim Scale (200%-400%)
    std::vector<float> sdfSmooth = sdf;
    std::vector<float> sdfTmp;
    GaussianBlurScalar(sdfSmooth, sdfTmp, sdfW, sdfH, sdfSigma);

    // 4. Prepare frosted background ROI (if Frost > 0)
    const int blurPad = static_cast<int>(std::ceil(maxRefractPx + frostSigma * 3.0f + 16.0f));
    const int bx0 = std::max(0, minX - blurPad);
    const int by0 = std::max(0, minY - blurPad);
    const int bx1 = std::min(width - 1, maxX + blurPad);
    const int by1 = std::min(height - 1, maxY + blurPad);
    const int blurW = bx1 - bx0 + 1;
    const int blurH = by1 - by0 + 1;

    std::vector<float> frostedROI;
    const bool useFrost = (frostSigma >= 0.35f);
    if (useFrost) {
        BlurRGBAROI(srcRGBA, width, height, bx0, by0, blurW, blurH, frostSigma, frostedROI);
    }

    // 5. Light vector (key light angle in screen space)
    const float lightRad = params.lightAngleDeg * kDeg2Rad;
    float lx = std::cos(lightRad);
    float ly = std::sin(lightRad);
    float lz = 0.52f;
    float lLen = std::sqrt(lx * lx + ly * ly + lz * lz);
    lx /= lLen; ly /= lLen; lz /= lLen;

    // Blinn-Phong half-vector with view = (0, 0, 1)
    float hx = lx;
    float hy = ly;
    float hz = lz + 1.0f;
    float hLen = std::sqrt(hx * hx + hy * hy + hz * hz);
    hx /= hLen; hy /= hLen; hz /= hLen;

    // Splay shapes how far inward the bevel curvature spreads (exponent p in [1.6 .. 4.0])
    const float bevelPower = std::clamp(3.2f - 1.1f * splayNorm, 1.4f, 3.6f);
    // Magnification factor: positive = convex zoom in (samples closer to centroid)
    const float magFactor = 1.0f - (1.0f / std::max(0.25f, 1.0f + magnifyNorm * 0.45f));
    // Dispersion split fraction
    const float dispSplit = dispersionNorm * 0.28f;

    // 6. Shade every pixel in the glass shape bounding box
    for (int y = minY; y <= maxY; ++y) {
        const int ry = y - sy0;
        const float* aRow = &shapeAlpha[static_cast<size_t>(y) * width];
        const float* srcRow = &srcRGBA[static_cast<size_t>(y) * width * 4];
        float* dstRow = &dstRGBA[static_cast<size_t>(y) * width * 4];

        for (int x = minX; x <= maxX; ++x) {
            const float alpha = aRow[x];
            if (alpha <= 0.002f) continue;

            const int rx = x - sx0;
            const size_t sdfIdx = static_cast<size_t>(ry) * sdfW + rx;
            const float dRaw    = sdf[sdfIdx];
            const float dSmooth = sdfSmooth[sdfIdx];

            // Keep exact silhouette distance right at the 0..3px outer edge,
            // smoothly transition to Gaussian-smoothed distance inward to prevent corner/medial kinks
            float edgeBlend = SmoothStep(0.0f, std::min(6.0f, rimWidthPx * 0.25f), dRaw);
            float dEff = dRaw * (1.0f - edgeBlend) + std::max(dRaw * 0.35f, dSmooth) * edgeBlend;

            // Sobel 3x3 gradient on smoothed SDF (points inward toward shape center)
            int xm = std::max(0, rx - 1);
            int xp = std::min(sdfW - 1, rx + 1);
            int ym = std::max(0, ry - 1);
            int yp = std::min(sdfH - 1, ry + 1);

            float dTL = sdfSmooth[static_cast<size_t>(ym) * sdfW + xm];
            float dT  = sdfSmooth[static_cast<size_t>(ym) * sdfW + rx];
            float dTR = sdfSmooth[static_cast<size_t>(ym) * sdfW + xp];
            float dL  = sdfSmooth[static_cast<size_t>(ry) * sdfW + xm];
            float dR  = sdfSmooth[static_cast<size_t>(ry) * sdfW + xp];
            float dBL = sdfSmooth[static_cast<size_t>(yp) * sdfW + xm];
            float dB  = sdfSmooth[static_cast<size_t>(yp) * sdfW + rx];
            float dBR = sdfSmooth[static_cast<size_t>(yp) * sdfW + xp];

            float gx = (dTR + 2.0f * dR + dBR) - (dTL + 2.0f * dL + dBL);
            float gy = (dBL + 2.0f * dB + dBR) - (dTL + 2.0f * dT + dTR);
            float gLen = std::sqrt(gx * gx + gy * gy);
            // Softly attenuate gradient near medial-axis ridges (where opposite walls cancel out)
            // Sobel on a unit-slope SDF has gLen ~= 8.0 on clean walls and drops to 0 at the spine.
            float gWeight = SmoothStep(0.0f, 4.5f, gLen);
            if (gLen > 1e-5f) {
                float invG = gWeight / gLen;
                gx *= invG;
                gy *= invG;
            } else {
                gx = 0.0f;
                gy = 0.0f;
            }

            // C2-continuous normalized bevel profile [1 = outer edge, 0 = flat interior]
            // Quintic SmootherStep guarantees zero 1st & 2nd derivative at t = 1 (no visible ring!)
            float t = Clamp01(dEff / rimWidthPx);
            float smoothFalloff = Clamp01(1.0f - SmootherStep(0.0f, 1.0f, t));

            // Curved glass dome slope: steepest near edge, silk-smoothly flattens into interior
            float rimProfile = std::pow(smoothFalloff, bevelPower * 0.65f);
            float slope = rimProfile * (1.25f * depthNorm + 0.85f * splayNorm);

            // 3D outward-facing glass surface normal (outward = -inward gradient)
            float nx = -gx * slope;
            float ny = -gy * slope;
            float nz = 1.0f;
            float nInvLen = 1.0f / std::sqrt(nx * nx + ny * ny + nz * nz);
            nx *= nInvLen;
            ny *= nInvLen;
            nz *= nInvLen;

            // Rim refraction displacement (pulls background smoothly across curved bevel)
            float refractMag = maxRefractPx * rimProfile * (0.35f + 0.65f * std::hypot(nx, ny));
            float rimDispX = -gx * refractMag;
            float rimDispY = -gy * refractMag;

            // Interior optical magnification relative to shape centroid
            float magWeight = SmootherStep(0.0f, 0.55f, t);
            float magDispX = -(static_cast<float>(x) - centroidX) * magFactor * (0.20f + 0.80f * magWeight);
            float magDispY = -(static_cast<float>(y) - centroidY) * magFactor * (0.20f + 0.80f * magWeight);

            // Sample RGB (with chromatic dispersion along rim refraction vector)
            float glassRGB[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
            auto sampleBg = [&](float sx, float sy, float out[4]) {
                if (useFrost) {
                    SampleBilinearRGBA(
                        frostedROI.data(), blurW, blurH,
                        sx - static_cast<float>(bx0),
                        sy - static_cast<float>(by0),
                        out);
                } else {
                    SampleBilinearRGBA(srcRGBA, width, height, sx, sy, out);
                }
            };

            float baseSX = static_cast<float>(x) + magDispX;
            float baseSY = static_cast<float>(y) + magDispY;

            if (dispSplit > 0.002f && rimProfile > 0.005f) {
                float sR[4], sG[4], sB[4];
                sampleBg(baseSX + rimDispX * (1.0f - dispSplit), baseSY + rimDispY * (1.0f - dispSplit), sR);
                sampleBg(baseSX + rimDispX,                      baseSY + rimDispY,                      sG);
                sampleBg(baseSX + rimDispX * (1.0f + dispSplit), baseSY + rimDispY * (1.0f + dispSplit), sB);
                glassRGB[0] = sR[0];
                glassRGB[1] = sG[1];
                glassRGB[2] = sB[2];
                glassRGB[3] = (sR[3] + sG[3] + sB[3]) * (1.0f / 3.0f);
            } else {
                sampleBg(baseSX + rimDispX, baseSY + rimDispY, glassRGB);
            }

            // Physical Liquid-Glass Rim Lighting
            if (lightInt > 0.001f) {
                // 1) Broad silky specular catchlight across the curved bevel
                float ndoth = std::max(0.0f, nx * hx + ny * hy + nz * hz);
                float bevelMask = smoothFalloff * smoothFalloff;
                float specKey = std::pow(ndoth, 16.0f) * bevelMask;

                // 2) Crisp grazing edge highlight that stays refined even at large Rim Scale
                float crispRimPx = std::max(2.5f, (6.0f + 5.0f * std::sqrt(rimScale)) * effectScale);
                float edgeBand = std::exp(-dRaw / crispRimPx) * gWeight;
                float dirFront = std::max(0.0f, -(gx * lx + gy * ly)); // faces light
                float dirBack  = std::max(0.0f,  (gx * lx + gy * ly)); // opposite transmitted caustic rim
                float keyEdge      = std::pow(dirFront, 1.8f) * edgeBand * 0.72f;
                float oppositeEdge = std::pow(dirBack,  2.2f) * edgeBand * 0.40f;

                // 3) Subtle Fresnel glass rim sheen around the entire perimeter
                float fresnel = std::pow(1.0f - nz, 2.0f) * (0.55f * edgeBand + 0.45f * bevelMask) * 0.30f;

                // Subtle frosted body lift so frosted glass catches ambient light naturally
                float bodyLift = (useFrost ? 0.035f : 0.012f) * lightInt;

                float totalLight = lightInt * (specKey * 0.85f + keyEdge + oppositeEdge + fresnel) + bodyLift;

                // Soft highlight rolloff (screen-like blend so highlights stay luminous without harsh clipping)
                for (int ch = 0; ch < 3; ++ch) {
                    float c = glassRGB[ch];
                    glassRGB[ch] = Clamp01(c + totalLight * (1.0f - 0.55f * c));
                }
            }

            // Anti-aliased composite of refracted glass over untouched background
            const float* bg = &srcRow[x * 4];
            float* dst = &dstRow[x * 4];
            float invA = 1.0f - alpha;
            dst[0] = bg[0] * invA + glassRGB[0] * alpha;
            dst[1] = bg[1] * invA + glassRGB[1] * alpha;
            dst[2] = bg[2] * invA + glassRGB[2] * alpha;
            dst[3] = std::max(bg[3], alpha);
        }
    }
}

} // namespace glassfx
