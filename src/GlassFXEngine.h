#pragma once

#include <cstdint>
#include <vector>

namespace glassfx {

struct Vec2 {
    float x = 0.0f;
    float y = 0.0f;
};

// 2D affine matrix: [a b tx; c d ty; 0 0 1]
struct Mat2D {
    float a = 1.0f, b = 0.0f, tx = 0.0f;
    float c = 0.0f, d = 1.0f, ty = 0.0f;

    static Mat2D Identity() { return {}; }

    Vec2 Transform(Vec2 p) const {
        return { a * p.x + b * p.y + tx, c * p.x + d * p.y + ty };
    }

    Mat2D Multiply(const Mat2D& rhs) const {
        Mat2D r;
        r.a  = a * rhs.a  + b * rhs.c;
        r.b  = a * rhs.b  + b * rhs.d;
        r.tx = a * rhs.tx + b * rhs.ty + tx;
        r.c  = c * rhs.a  + d * rhs.c;
        r.d  = c * rhs.b  + d * rhs.d;
        r.ty = c * rhs.tx + d * rhs.ty + ty;
        return r;
    }

    // Build AE-style 2D layer/group transform:
    // T(pos) * R(rotDeg) * S(sx, sy) * T(-anchor)
    static Mat2D FromAETransform(
        Vec2 anchor, Vec2 position, Vec2 scalePct, float rotationDeg);
};

// Cubic Bezier vertex in AE mask/path format (in/out tangents are relative to pos)
struct BezierVertex {
    Vec2 pos;
    Vec2 inTan;
    Vec2 outTan;
};

struct PolyContour {
    std::vector<Vec2> points;
    bool closed = true;
};

enum class BoolOp : int {
    Union = 0,       // Add / Merge
    Subtract = 1,    // Subtract
    Intersect = 2,   // Intersect
    Exclude = 3      // Difference / Exclude Intersections
};

// Build polyline contours from AE vector primitives (in local space before transform)
PolyContour BuildRoundedRectContour(Vec2 center, Vec2 size, float roundness, const Mat2D& xform);
PolyContour BuildEllipseContour(Vec2 center, Vec2 size, const Mat2D& xform);
PolyContour BuildPolystarContour(
    Vec2 center, bool isStar, int numPoints,
    float rotationDeg, float outerRadius, float outerRoundnessPct,
    float innerRadius, float innerRoundnessPct, const Mat2D& xform);
PolyContour BuildBezierContour(
    const std::vector<BezierVertex>& verts, bool closed, const Mat2D& xform);

// Rasterize a set of contours into a [0, 1] anti-aliased alpha mask (4x4 supersampled)
void RasterizeContours(
    const std::vector<PolyContour>& contours,
    float* outAlpha, int width, int height,
    bool evenOdd = false);

// Combine srcMask into dstMask using boolean operation
void CombineMasks(
    float* dstMask, const float* srcMask, int count,
    BoolOp op, bool invertSrc = false);

struct RenderParams {
    // Refraction
    float magnify    = 25.0f;   // -100 .. 200 (%)
    float depth      = 40.0f;   // 0 .. 200 (%)
    float splay      = 35.0f;   // 0 .. 200 (%)
    float frost      = 8.0f;    // 0 .. 100 (px at 100% scale)
    float dispersion = 20.0f;   // 0 .. 100 (%)

    // Light
    float lightAngleDeg  = -45.0f; // degrees
    float lightIntensity = 60.0f;  // 0 .. 300 (%)

    // Adjustments
    float effectScale = 100.0f; // 10 .. 400 (%)
    float rimScale    = 100.0f; // 10 .. 400 (%)

    // Resolution / downsample scale (1.0 at full res, 0.5 at half res)
    float downsampleScale = 1.0f;
};

// Render glass refraction of srcRGBA (background composite) through shapeAlpha [0..1]
// into dstRGBA. All buffers are width * height, RGBA float [0..1] straight alpha.
void RenderGlassFrame(
    const float* srcRGBA,
    const float* shapeAlpha,
    float*       dstRGBA,
    int          width,
    int          height,
    const RenderParams& params);

} // namespace glassfx
