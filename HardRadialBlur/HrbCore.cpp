/*******************************************************************/
/*  HrbCore.cpp                                                    */
/*                                                                 */
/*  Shared engine for the T_RotBlur_Module ports (Tim's AviUtl      */
/*  scripts). Every worker displaces each source pixel through a    */
/*  pseudo random staircase profile, so the result keeps razor      */
/*  sharp stepped edges instead of fading.                          */
/*******************************************************************/

#include "HrbCore.h"

#include <cmath>
#include <cstring>
#include <thread>
#include <vector>

static const double kPi = 3.14159265358979323846;

/* Resolution of the radial hard blur's angle table (0.09 degrees a step). */
enum { kRadLutN = 4096 };

/* ------------------------------------------------------------------ */
/*  helpers                                                            */
/* ------------------------------------------------------------------ */

static inline double ClampD(double v, double lo, double hi)
{
    if (v < lo)
        return lo;
    if (v > hi)
        return hi;
    return v;
}

static inline int ClampI(int v, int lo, int hi)
{
    if (v < lo)
        return lo;
    if (v > hi)
        return hi;
    return v;
}

template <typename T> struct ChanOf;
template <> struct ChanOf<PF_Pixel> { typedef A_u_char type; };
template <> struct ChanOf<PF_Pixel16> { typedef A_u_short type; };
template <> struct ChanOf<PF_PixelFloat> { typedef PF_FpShort type; };

template <typename T> static inline T StoreChan(double v);

template <> inline A_u_char StoreChan<A_u_char>(double v)
{
    if (v <= 0.0)
        return 0;
    if (v >= 255.0)
        return 255;
    return static_cast<A_u_char>(v + 0.5);
}

template <> inline A_u_short StoreChan<A_u_short>(double v)
{
    if (v <= 0.0)
        return 0;
    if (v >= 32768.0)
        return 32768;
    return static_cast<A_u_short>(v + 0.5);
}

template <> inline PF_FpShort StoreChan<PF_FpShort>(double v)
{
    return static_cast<PF_FpShort>(v);
}

/* MSVC rand(): state = state * 0x343FD + 0x269EC3, result = (state >> 16) & 0x7FFF */
static inline unsigned int RandNext(unsigned int& state)
{
    state = state * 0x343FDu + 0x269EC3u;
    return (state >> 16) & 0x7FFFu;
}

/* Height of step `i`, exactly as the original seeds srand() */
static double StepValue(int i, int pattern)
{
    const int mult = (i < 1) ? -1135 : 32541;
    const int cube = i * i * i;
    const int seedv = pattern * pattern * 12 + cube * mult;
    unsigned int state = static_cast<unsigned int>(seedv);
    const unsigned int r = RandNext(state);
    return static_cast<double>(r % 1000u) * 0.001;
}

/* Pseudo random staircase profile, range roughly [-0.5, 0.5] */
static double Profile(double x, double amp, double eg, double base, int pattern)
{
    const double fn = std::floor(x);
    const double frac = x - fn;
    const int i0 = static_cast<int>(fn);
    const int i1 = i0 + 1;

    const double a = StepValue(i0, pattern);
    const double b = StepValue(i1, pattern);

    double c = frac;
    if (eg != 0.0)
    {
        const double t = frac * 2.0 - 1.0;
        const double sgn = (frac <= 0.5) ? -1.0 : 1.0;
        const double at = std::fabs(t);
        const double g = 1.0 - std::fabs(eg);
        double e;
        if (g <= at)
            e = 1.0 - ((at - 1.0) * (at - 1.0)) / (1.0 - g * g);
        else
            e = (at * 2.0) / (g + 1.0);

        /* The sign of the roundness picks which easing curve is used. */
        const double s = (eg <= 0.0) ? (at * 2.0 - e) : e;
        c = (sgn * s + 1.0) * 0.5;
    }

    const double w2 = 1.0 - amp;
    double v1, v2, v3;

    if ((i0 & 1) == 0)
    {
        v1 = (-((1.0 - a) * w2) - amp) * (1.0 - base);
        v2 = w2 * b + amp;
        v3 = base + 1.0;
    }
    else
    {
        v1 = (base + 1.0) * (w2 * a + amp);
        v2 = -((1.0 - b) * w2) - amp;
        v3 = 1.0 - base;
    }

    return ((1.0 - c) * v1 + c * v2 * v3) * 0.5;
}

/* ------------------------------------------------------------------ */
/*  sampling                                                           */
/* ------------------------------------------------------------------ */

/* Maps an out-of-range sample index back inside [0, n) for a border mode:
   0 clamp, 1 mirror, 2 repeat. Mode 3 (transparent) is handled by the callers,
   which drop those taps instead of mapping them. */
static inline int HrbWrap(int v, int n, int mode)
{
    if (v >= 0 && v < n)
        return v;

    if (mode == 1)
    {
        const int period = 2 * n;
        int t = v % period;
        if (t < 0)
            t += period;
        return (t < n) ? t : (period - 1 - t);
    }

    if (mode == 2)
    {
        int t = v % n;
        if (t < 0)
            t += n;
        return t;
    }

    return v < 0 ? 0 : n - 1;
}

/* Bilinear tap at (sx, sy), accumulating into acc[0..3] = a, r, g, b.
   AE hands effects straight (unpremultiplied) colour, so the samples are
   premultiplied here; interpolating straight colour would darken every soft
   edge. Divide the colour accumulators by acc[0] to get straight colour back.
   border: out-of-frame taps are mapped back with HrbWrap (0 clamp, 1 mirror,
   2 repeat); border 3 drops them, which is what AviUtl does once the area is
   expanded - the margin then shows the real stepped blur instead of a smear. */
template <typename PIX>
static inline void BilinearAcc(const char* srcBase, A_long srcRow, int W, int H, double sx, double sy,
                               int border, double acc[4], double wmul = 1.0)
{
    const double fx = sx - 0.5;
    const double fy = sy - 0.5;

    const int x0 = static_cast<int>(std::floor(fx));
    const int y0 = static_cast<int>(std::floor(fy));
    const double tx = fx - x0;
    const double ty = fy - y0;

    const int cx0 = HrbWrap(x0, W, border);
    const int cx1 = HrbWrap(x0 + 1, W, border);
    const int cy0 = HrbWrap(y0, H, border);
    const int cy1 = HrbWrap(y0 + 1, H, border);

    const PIX* row0 = reinterpret_cast<const PIX*>(srcBase + static_cast<A_long>(cy0) * srcRow);
    const PIX* row1 = reinterpret_cast<const PIX*>(srcBase + static_cast<A_long>(cy1) * srcRow);

    const PIX& p00 = row0[cx0];
    const PIX& p10 = row0[cx1];
    const PIX& p01 = row1[cx0];
    const PIX& p11 = row1[cx1];

    double w00 = (1.0 - tx) * (1.0 - ty);
    double w10 = tx * (1.0 - ty);
    double w01 = (1.0 - tx) * ty;
    double w11 = tx * ty;

    if (border == 3)
    {
        if (x0 < 0 || x0 >= W)
        {
            w00 = 0.0;
            w01 = 0.0;
        }
        if (x0 + 1 < 0 || x0 + 1 >= W)
        {
            w10 = 0.0;
            w11 = 0.0;
        }
        if (y0 < 0 || y0 >= H)
        {
            w00 = 0.0;
            w10 = 0.0;
        }
        if (y0 + 1 < 0 || y0 + 1 >= H)
        {
            w01 = 0.0;
            w11 = 0.0;
        }
    }

    if (wmul != 1.0)
    {
        w00 *= wmul;
        w10 *= wmul;
        w01 *= wmul;
        w11 *= wmul;
    }

    acc[0] += p00.alpha * w00 + p10.alpha * w10 + p01.alpha * w01 + p11.alpha * w11;
    acc[1] += p00.red * p00.alpha * w00 + p10.red * p10.alpha * w10 + p01.red * p01.alpha * w01 +
              p11.red * p11.alpha * w11;
    acc[2] += p00.green * p00.alpha * w00 + p10.green * p10.alpha * w10 + p01.green * p01.alpha * w01 +
              p11.green * p11.alpha * w11;
    acc[3] += p00.blue * p00.alpha * w00 + p10.blue * p10.alpha * w10 + p01.blue * p01.alpha * w01 +
              p11.blue * p11.alpha * w11;
}

/* Nearest tap with an extra weight. Used by the "simple correction" pre-blur,
   which is a low precision pass in the original too (one fetch per tap). */
template <typename PIX>
static inline void NearestAcc(const char* srcBase, A_long srcRow, int W, int H, double sx, double sy,
                              int border, double acc[4], double wmul)
{
    const int x = static_cast<int>(std::floor(sx));
    const int y = static_cast<int>(std::floor(sy));

    if (border == 3 && (x < 0 || x >= W || y < 0 || y >= H))
        return;

    const int nx = HrbWrap(x, W, border);
    const int ny = HrbWrap(y, H, border);

    const PIX* row = reinterpret_cast<const PIX*>(srcBase + static_cast<A_long>(ny) * srcRow);
    const PIX& p = row[nx];

    acc[0] += p.alpha * wmul;
    acc[1] += p.red * p.alpha * wmul;
    acc[2] += p.green * p.alpha * wmul;
    acc[3] += p.blue * p.alpha * wmul;
}

/* ------------------------------------------------------------------ */
/*  render kernels                                                     */
/* ------------------------------------------------------------------ */

template <typename PIX>
static PF_Err RenderPix(PF_InData* in_data, PF_EffectWorld* srcW, PF_EffectWorld* dstW, const HRBInfo* info)
{
    typedef typename ChanOf<PIX>::type CH;

    const char* srcBase = reinterpret_cast<const char*>(srcW->data);
    char* dstBase = reinterpret_cast<char*>(dstW->data);

    const A_long srcRow = srcW->rowbytes;
    const A_long dstRow = dstW->rowbytes;

    const int W = static_cast<int>(srcW->width);
    const int H = static_cast<int>(srcW->height);
    if (W <= 0 || H <= 0)
        return PF_Err_NONE;

    const int outW = static_cast<int>(dstW->width);
    const int outH = static_cast<int>(dstW->height);

    /* Expanded border: outside the picture is transparent padding, so the margin
       shows the real stepped blur. Keep size: clamp, the layer stays covered. */
    const int border = info->border;

    /* Everything is normalized against the *actual* render resolution, so the
       look does not change between Full / Half / Third quality previews. */
    const double halfDiag = 0.5 * std::sqrt(static_cast<double>(W) * W + static_cast<double>(H) * H);
    const double invR = (halfDiag > 0.0) ? (1.0 / halfDiag) : 0.0;
    /* Center of the layer in layer coordinates. W/H cover the expanded margin
       when an earlier effect grew the buffer, so derive the layer size from
       the output geometry instead (otherwise the bands shift by the margin). */
    const double layerW = static_cast<double>(outW) + 2.0 * static_cast<double>(info->dstOffX);
    const double layerH = static_cast<double>(outH) + 2.0 * static_cast<double>(info->dstOffY);
    const double hw = layerW * 0.5;
    const double hh = layerH * 0.5;

    /* in_data->width/height are always the FULL resolution layer size, while the
       world we get may be downsampled for previews. */
    const double scaleX = (in_data->width > 0) ? (static_cast<double>(W) / in_data->width) : 1.0;
    const double scaleY = (in_data->height > 0) ? (static_cast<double>(H) / in_data->height) : 1.0;
    (void)scaleX;
    (void)scaleY;

    /* AE already reports the point parameter in *world* pixels (it downsamples
       point parameters for reduced resolution previews), so it must not be
       scaled again - doing that moved the center on every preview change. */
    const double cx = info->cx;
    const double cy = info->cy;

    /* Sliders that mean "pixels" (direction blur amount) follow the preview
       downsample factor only. Deriving it from W would also fold in an upstream
       expansion margin, which is now part of the canvas and must not rescale
       pixel parameters. */
    const double pxScale =
        (in_data->downsample_x.den != 0)
            ? static_cast<double>(in_data->downsample_x.num) / static_cast<double>(in_data->downsample_x.den)
            : 1.0;

    /* Rect coordinates and the world size may disagree by the preview downsample
       factor; derive it so both spaces are handled with one formula. */
    const double rectScale =
        (info->srcRectW > 0) ? (static_cast<double>(W) / info->srcRectW)
                             : ((in_data->width > 0) ? (static_cast<double>(W) / in_data->width) : 1.0);

    /* The output origin AE reports is already in world pixels, so it must not be
       scaled by the rect/world ratio again. */
    const double dxOff = static_cast<double>(info->dstOffX);
    const double dyOff = static_cast<double>(info->dstOffY);
    const double srcOffX = static_cast<double>(info->srcOffX) * rectScale;
    const double srcOffY = static_cast<double>(info->srcOffY) * rectScale;

    const double cosA = std::cos(info->angleRad);
    const double sinA = std::sin(info->angleRad);

    /* Rotation angle depends only on the radius for these two modes, so build a
       radius -> (cos, sin) table instead of calling Profile() + trig per pixel.
       Nearest lookup with 0.25 px steps keeps the hard band edges intact. */
    const double lutStep = 4.0;
    std::vector<float> lutCos, lutSin;
    if (info->mode == HRB_E_ROT_HARD || info->mode == HRB_E_WHIRL)
    {
        const double xl = -dxOff;
        const double xr = static_cast<double>(outW) - dxOff;
        const double yt = -dyOff;
        const double yb = static_cast<double>(outH) - dyOff;
        const double dxa = (std::fabs(xl - cx) > std::fabs(xr - cx)) ? std::fabs(xl - cx) : std::fabs(xr - cx);
        const double dya = (std::fabs(yt - cy) > std::fabs(yb - cy)) ? std::fabs(yt - cy) : std::fabs(yb - cy);
        const double maxR = std::sqrt(dxa * dxa + dya * dya);

        const size_t n = static_cast<size_t>(maxR * lutStep) + 2;
        lutCos.resize(n);
        lutSin.resize(n);

        for (size_t i = 0; i < n; ++i)
        {
            const double r = static_cast<double>(i) / lutStep;
            double ang;
            if (info->mode == HRB_E_ROT_HARD)
            {
                ang = info->amountRad * Profile(r * invR * info->bump, info->amp, info->eg, info->base,
                                               info->pattern);
            }
            else
            {
                const double t = (halfDiag > 0.0) ? (r / halfDiag) : 0.0;
                ang = info->amountRad * (info->variation ? t : t * t);
            }
            lutCos[i] = static_cast<float>(std::cos(ang));
            lutSin[i] = static_cast<float>(std::sin(ang));
        }
    }

    /* Radial hard blur: the zoom scale is a function of the polar angle only, so
       one table covers the whole frame. */
    float* lutScale = nullptr;
    std::vector<float> lutScaleStore;
    if (info->mode == HRB_E_RAD_HARD)
    {
        lutScaleStore.resize(kRadLutN);
        for (int i = 0; i < kRadLutN; ++i)
        {
            const double polar = -kPi + 2.0 * kPi * (static_cast<double>(i) + 0.5) / kRadLutN;
            const double prof = Profile((polar / kPi + 1.0) * info->bump, info->amp, info->eg, info->base,
                                        info->pattern);
            lutScaleStore[static_cast<size_t>(i)] = static_cast<float>(1.0 - prof * info->amount);
        }
        lutScale = lutScaleStore.data();
    }

    /* "Simple correction" pre-blur taps are constant for the whole frame; build
       them once (evaluating sin/cos per pixel made the effect several times
       slower). The pre-blur uses nearest taps, like the original's low
       precision workers. */
    std::vector<float> preCos, preSin;
    std::vector<double> preZoom;
    std::vector<double> preOff, preWgt;
    if (info->simple != 0)
    {
        const int taps = 7;
        if (info->mode == HRB_E_ROT_HARD)
        {
            const double fullDiag = std::sqrt(static_cast<double>(in_data->width) * in_data->width +
                                              static_cast<double>(in_data->height) * in_data->height);
            const double brDeg = info->amountRad * 180.0 / kPi;
            const double preDeg =
                brDeg * info->bump / (fullDiag > 1.0 ? fullDiag : 1.0) * info->coeff * 0.015;
            if (std::fabs(preDeg) > 1.0e-4)
            {
                const double preRad = preDeg * kPi / 180.0;
                preCos.resize(taps);
                preSin.resize(taps);
                for (int j = 0; j < taps; ++j)
                {
                    const double phi = ((static_cast<double>(j) + 0.5) / taps - 0.5) * preRad;
                    preCos[j] = static_cast<float>(std::cos(phi));
                    preSin[j] = static_cast<float>(std::sin(phi));
                }
            }
        }
        else if (info->mode == HRB_E_RAD_HARD)
        {
            const double br01 = info->amount * 0.01;
            const double preSpan = info->coeff * br01 * info->bump / 600.0 * 0.01;
            if (std::fabs(preSpan) > 1.0e-6)
            {
                preZoom.resize(taps);
                for (int j = 0; j < taps; ++j)
                {
                    const double t = ((static_cast<double>(j) + 0.5) / taps - 0.5) * preSpan;
                    preZoom[j] = 1.0 + t;
                }
            }
        }
        else if (info->mode == HRB_E_DIR_HARD)
        {
            const double range =
                0.005 * info->coeff * (info->amount / (info->bump > 0.0 ? info->bump : 1.0)) * pxScale;
            if (range > 0.01)
            {
                const double diag =
                    std::sqrt(static_cast<double>(W) * W + static_cast<double>(H) * H);
                int n = static_cast<int>(std::lround(range < diag ? range : diag));
                /* Capped: the original runs on the GPU and can afford thousands
                   of taps, this kernel is per pixel. */
                n = ClampI(n, 5, 32);
                const double tStep = range / n;
                preOff.resize(static_cast<size_t>(n - 1));
                preWgt.resize(static_cast<size_t>(n - 1));
                for (int i = 1; i < n; ++i)
                {
                    preOff[static_cast<size_t>(i - 1)] = i * tStep;
                    preWgt[static_cast<size_t>(i - 1)] =
                        1.0 - static_cast<double>(i) * i / (static_cast<double>(n) * n);
                }
            }
        }
    }

    auto band = [&](int yBegin, int yEnd) {
    for (int y = yBegin; y < yEnd; ++y)
    {
        PIX* dRow = reinterpret_cast<PIX*>(dstBase + static_cast<A_long>(y) * dstRow);
        const double py = static_cast<double>(y) + dyOff + 0.5;

        for (int x = 0; x < outW; ++x)
        {
            const double px = static_cast<double>(x) + dxOff + 0.5;
            double acc[4] = {0.0, 0.0, 0.0, 0.0};

            switch (info->mode)
            {
            case HRB_E_ROT_HARD:
            {
                const double dx = px - cx;
                const double dy = py - cy;
                const double r = std::sqrt(dx * dx + dy * dy);

                size_t li = static_cast<size_t>(r * lutStep);
                if (li >= lutCos.size())
                    li = lutCos.size() - 1;
                const double ca = lutCos[li];
                const double sa = lutSin[li];

                /* Hard sample offset from the center. */
                const double u = ca * dx + sa * dy;
                const double v = -sa * dx + ca * dy;

                /* AviUtl "simple correction": a light rotation blur applied
                   before the hard pass, using the per-frame tap table above. */
                if (!preCos.empty())
                {
                    const double wgt = 1.0 / static_cast<double>(preCos.size());
                    for (size_t j = 0; j < preCos.size(); ++j)
                    {
                        const double cp = preCos[j];
                        const double sp = preSin[j];
                        NearestAcc<PIX>(srcBase, srcRow, W, H, cx + cp * u - sp * v - srcOffX,
                                        cy + sp * u + cp * v - srcOffY, border, acc, wgt);
                    }
                }
                else
                {
                    /* Layer space -> input world space; samples clamp to the
                       frame edge, exactly like the original module's workers. */
                    BilinearAcc<PIX>(srcBase, srcRow, W, H, cx + u - srcOffX, cy + v - srcOffY, border, acc);
                }
                break;
            }
            case HRB_E_RAD_HARD:
            {
                const double dx = px - cx;
                const double dy = py - cy;
                const double polar = std::atan2(dy, dx);

                /* The scale only depends on the polar angle, so the profile is
                   looked up instead of evaluated per pixel (Profile does a floor,
                   a seeded rand and several branches). */
                int li = static_cast<int>((polar + kPi) * (kRadLutN / (2.0 * kPi)));
                li = ClampI(li, 0, kRadLutN - 1);
                const double s = lutScale[li];

                /* AviUtl "simple correction": a light zoom blur before the hard
                   pass, using the per-frame tap table above. */
                if (!preZoom.empty())
                {
                    const double wgt = 1.0 / static_cast<double>(preZoom.size());
                    for (size_t j = 0; j < preZoom.size(); ++j)
                    {
                        const double scale = s * preZoom[j];
                        NearestAcc<PIX>(srcBase, srcRow, W, H, cx + dx * scale - srcOffX,
                                        cy + dy * scale - srcOffY, border, acc, wgt);
                    }
                }
                else
                {
                    BilinearAcc<PIX>(srcBase, srcRow, W, H, cx + dx * s - srcOffX, cy + dy * s - srcOffY, border,
                                     acc);
                }
                break;
            }
            case HRB_E_DIR_HARD:
            {
                const double dx = px - hw;
                const double dy = py - hh;

                /* Bump Size is a pixel slider; AE only downsamples point
                   parameters for reduced resolution previews, so convert it to
                   world pixels or the band density changes with preview quality
                   (rotate/radial hard blur already normalize against the world). */
                const double bumpPx = (info->bump > 0.0 ? info->bump : 1.0) * pxScale;
                const double prof = Profile((cosA * dx + sinA * dy) / bumpPx, info->amp, info->eg,
                                            info->base, info->pattern);
                const double p = prof * info->amount * pxScale;

                /* AE's angle dial: 0 = up, 90 = right, so the displacement axis
                   is (sin, -cos) and the bands stay perpendicular to it. */
                const double sx0 = px + sinA * p - srcOffX;
                const double sy0 = py - cosA * p - srcOffY;

                /* AviUtl "simple correction": pre-blur along the displacement
                   axis with AviUtl2's direction blur kernel (2N-1 nearest taps,
                   quadratic weights), using the per-frame table above. */
                if (!preOff.empty())
                {
                    NearestAcc<PIX>(srcBase, srcRow, W, H, sx0, sy0, border, acc, 1.0);
                    for (size_t j = 0; j < preOff.size(); ++j)
                    {
                        const double t = preOff[j];
                        const double wgt = preWgt[j];
                        NearestAcc<PIX>(srcBase, srcRow, W, H, sx0 + sinA * t, sy0 - cosA * t, border, acc, wgt);
                        NearestAcc<PIX>(srcBase, srcRow, W, H, sx0 - sinA * t, sy0 + cosA * t, border, acc, wgt);
                    }
                }
                else
                {
                    BilinearAcc<PIX>(srcBase, srcRow, W, H, sx0, sy0, border, acc);
                }
                break;
            }
            case HRB_E_WHIRL:
            {
                const double u = px - cx;
                const double v = py - cy;
                const double r = std::sqrt(u * u + v * v);

                size_t li = static_cast<size_t>(r * lutStep);
                if (li >= lutCos.size())
                    li = lutCos.size() - 1;
                const double ca = lutCos[li];
                const double sa = lutSin[li];

                BilinearAcc<PIX>(srcBase, srcRow, W, H, cx + u * ca + v * sa - srcOffX,
                                 cy - u * sa + v * ca - srcOffY, border, acc);
                break;
            }
            case HRB_E_ROT_SMOOTH:
            case HRB_E_RAD_SMOOTH:
                /* Handled by the multi pass cascade before this kernel runs. */
                BilinearAcc<PIX>(srcBase, srcRow, W, H, px - srcOffX, py - srcOffY, border, acc);
                break;
            default:
            {
                BilinearAcc<PIX>(srcBase, srcRow, W, H, px - srcOffX, py - srcOffY, border, acc);
                break;
            }
            }

            PIX* d = &dRow[x];
            const double a = acc[0];
            if (a > 0.0)
            {
                /* Unpremultiply: acc holds sum(colour * alpha * weight). */
                d->red = StoreChan<CH>(acc[1] / a);
                d->green = StoreChan<CH>(acc[2] / a);
                d->blue = StoreChan<CH>(acc[3] / a);
            }
            else
            {
                d->red = StoreChan<CH>(0.0);
                d->green = StoreChan<CH>(0.0);
                d->blue = StoreChan<CH>(0.0);
            }
            d->alpha = StoreChan<CH>(a);
        }
    }
    };

    /* Per-pixel kernels used to run single threaded; split the rows so the
       "simple correction" taps stay affordable on large frames. */
    int threads = static_cast<int>(std::thread::hardware_concurrency());
    if (threads < 1)
        threads = 1;
    if (threads > 8)
        threads = 8;

    if (threads == 1 || outH < 64)
    {
        band(0, outH);
    }
    else
    {
        std::vector<std::thread> pool;
        const int chunk = (outH + threads - 1) / threads;
        for (int t = 0; t < threads; ++t)
        {
            const int yb = t * chunk;
            const int ye = (yb + chunk < outH) ? yb + chunk : outH;
            if (yb < ye)
                pool.emplace_back(band, yb, ye);
        }
        for (size_t t = 0; t < pool.size(); ++t)
            pool[t].join();
    }

    return PF_Err_NONE;
}

/* ------------------------------------------------------------------ */
/*  multi pass cascade (smooth rotate / radial blur)                   */
/*                                                                     */
/*  Mirrors the original module: the frame is split into four planes,   */
/*  every pass averages two samples placed at +/- half a step, the step */
/*  grows by a factor of two each pass (the original walks it down),    */
/*  and the passes ping pong between two buffers. Colours are blended   */
/*  weighted by alpha, exactly like the original workers.               */
/* ------------------------------------------------------------------ */

template <typename CH> static inline double ChanScale();
template <> inline double ChanScale<A_u_char>() { return 255.0; }
template <> inline double ChanScale<A_u_short>() { return 32768.0; }
template <> inline double ChanScale<PF_FpShort>() { return 1.0; }

/* Bilinear tap into a premultiplied plane that covers the whole output. `sx`/`sy`
   are plane coordinates and clamp to the plane bounds - the same thing the
   original module does with its buffer. Clamping (instead of dropping the tap)
   matters: it lets content keep spreading through the expanded border, so later
   passes can smooth it. Dropping the taps leaves hard edged polygons out there. */
static inline void SamplePlaneAt(const float* buf, int planeW, int planeH, double sx, double sy,
                                 int border, float out[4])
{
    const double fx = sx - 0.5;
    const double fy = sy - 0.5;

    const int x0 = static_cast<int>(std::floor(fx));
    const int y0 = static_cast<int>(std::floor(fy));
    const double tx = fx - x0;
    const double ty = fy - y0;

    const int cx0 = HrbWrap(x0, planeW, border);
    const int cx1 = HrbWrap(x0 + 1, planeW, border);
    const int cy0 = HrbWrap(y0, planeH, border);
    const int cy1 = HrbWrap(y0 + 1, planeH, border);

    const float* p00 = buf + (static_cast<size_t>(cy0) * planeW + cx0) * 4;
    const float* p10 = buf + (static_cast<size_t>(cy0) * planeW + cx1) * 4;
    const float* p01 = buf + (static_cast<size_t>(cy1) * planeW + cx0) * 4;
    const float* p11 = buf + (static_cast<size_t>(cy1) * planeW + cx1) * 4;

    double w00 = (1.0 - tx) * (1.0 - ty);
    double w10 = tx * (1.0 - ty);
    double w01 = (1.0 - tx) * ty;
    double w11 = tx * ty;

    if (border == 3)
    {
        if (x0 < 0 || x0 >= planeW)
        {
            w00 = 0.0;
            w01 = 0.0;
        }
        if (x0 + 1 < 0 || x0 + 1 >= planeW)
        {
            w10 = 0.0;
            w11 = 0.0;
        }
        if (y0 < 0 || y0 >= planeH)
        {
            w00 = 0.0;
            w10 = 0.0;
        }
        if (y0 + 1 < 0 || y0 + 1 >= planeH)
        {
            w01 = 0.0;
            w11 = 0.0;
        }
    }

    for (int c = 0; c < 4; ++c)
        out[c] = static_cast<float>(p00[c] * w00 + p10[c] * w10 + p01[c] * w01 + p11[c] * w11);
}

/* Nearest tap, as the original's fast worker (RotBlur_L) reads it. */
static inline void SampleNearestPlaneAt(const float* buf, int planeW, int planeH, double sx, double sy,
                                        int border, float out[4])
{
    const int rx = static_cast<int>(std::floor(sx));
    const int ry = static_cast<int>(std::floor(sy));

    if (border == 3 && (rx < 0 || rx >= planeW || ry < 0 || ry >= planeH))
    {
        out[0] = out[1] = out[2] = out[3] = 0.0f;
        return;
    }

    const int px = HrbWrap(rx, planeW, border);
    const int py = HrbWrap(ry, planeH, border);
    const float* p = buf + (static_cast<size_t>(py) * planeW + px) * 4;

    out[0] = p[0];
    out[1] = p[1];
    out[2] = p[2];
    out[3] = p[3];
}

/* Row bands across threads - the original module forks its workers the same way. */
template <typename FN>
static inline void RunBands(FN&& fn, int rows, int threads)
{
    if (threads <= 1 || rows < 64)
    {
        fn(0, rows);
        return;
    }

    std::vector<std::thread> workers;
    workers.reserve(static_cast<size_t>(threads));
    for (int t = 0; t < threads; ++t)
    {
        const int y0 = rows * t / threads;
        const int y1 = rows * (t + 1) / threads;
        workers.emplace_back([&fn, y0, y1]() { fn(y0, y1); });
    }
    for (size_t i = 0; i < workers.size(); ++i)
        workers[i].join();
}

template <typename PIX>
static PF_Err RenderCascade(PF_InData* in_data, PF_EffectWorld* srcW, PF_EffectWorld* dstW,
                            const HRBInfo* info)
{
    typedef typename ChanOf<PIX>::type CH;

    const double sc = ChanScale<CH>();

    const int W = static_cast<int>(srcW->width);
    const int H = static_cast<int>(srcW->height);
    if (W <= 0 || H <= 0)
        return PF_Err_NONE;

    const int outW = static_cast<int>(dstW->width);
    const int outH = static_cast<int>(dstW->height);

    const char* srcBase = reinterpret_cast<const char*>(srcW->data);
    char* dstBase = reinterpret_cast<char*>(dstW->data);
    const A_long srcRow = srcW->rowbytes;
    const A_long dstRow = dstW->rowbytes;

    const double halfDiag = 0.5 * std::sqrt(static_cast<double>(W) * W + static_cast<double>(H) * H);
    const double scaleX = (in_data->width > 0) ? (static_cast<double>(W) / in_data->width) : 1.0;
    const double scaleY = (in_data->height > 0) ? (static_cast<double>(H) / in_data->height) : 1.0;
    (void)scaleX;
    (void)scaleY;
    /* Point parameters arrive in world pixels already (see RenderPix). */
    const double cx = info->cx;
    const double cy = info->cy;

    /* Same rect space handling as RenderPix. */
    const double rectScale =
        (info->srcRectW > 0) ? (static_cast<double>(W) / info->srcRectW)
                             : ((in_data->width > 0) ? (static_cast<double>(W) / in_data->width) : 1.0);
    const double dxOff = static_cast<double>(info->dstOffX);
    const double dyOff = static_cast<double>(info->dstOffY);
    const double srcOffX = static_cast<double>(info->srcOffX) * rectScale;
    const double srcOffY = static_cast<double>(info->srcOffY) * rectScale;

    const bool rotate = (info->mode == HRB_E_ROT_SMOOTH);

    /* Rotate Blur only: the original has two workers, a fast one that snaps each
       tap to a pixel and a high precision one that interpolates. Radial Blur has
       a single worker, which always interpolates. */
    const bool precise = !rotate || (info->precise != 0);

    /* Total sweep, matching the Lua wrapper: rotate spans Br radians, radial
       spans Br/100 in scale units, both shifted by the base position. */
    const double span = rotate ? std::fabs(info->amountRad) : std::fabs(info->amount) / 100.0;
    const double midFactor = rotate ? info->base : -info->base;

    /* The planes cover the whole output, with the layer placed at (offX, offY);
       everything outside the layer starts transparent. Working in output space is
       what lets the margin opened by "Expand Border" hold real blur content. */
    const int offXi = static_cast<int>(std::lround(-dxOff));
    const int offYi = static_cast<int>(std::lround(-dyOff));

    const size_t count = static_cast<size_t>(outW) * static_cast<size_t>(outH);

    std::vector<float> bufA(count * 4, 0.0f), bufB(count * 4, 0.0f);

    for (int y = 0; y < H; ++y)
    {
        const PIX* row = reinterpret_cast<const PIX*>(srcBase + static_cast<A_long>(y) * srcRow);
        float* dst = bufA.data() + (static_cast<size_t>(y + offYi) * outW + offXi) * 4;
        for (int x = 0; x < W; ++x)
        {
            /* Planes hold premultiplied colour: AE gives straight colour, but
               blending and interpolating it directly darkens soft edges. */
            const float a = static_cast<float>(row[x].alpha / sc);
            dst[x * 4 + 0] = static_cast<float>(row[x].red / sc) * a;
            dst[x * 4 + 1] = static_cast<float>(row[x].green / sc) * a;
            dst[x * 4 + 2] = static_cast<float>(row[x].blue / sc) * a;
            dst[x * 4 + 3] = a;
        }
    }

    if (span > 0.0)
    {
        /* Enough refinement so the smallest step stays below half a pixel at
           the far corner - the original's "angle resolution" default. */
        double steps = span * (halfDiag > 1.0 ? halfDiag : 1.0) / 0.5;
        if (steps < 2.0)
            steps = 2.0;
        int passes = static_cast<int>(std::ceil(std::log(steps) / std::log(2.0))) - 1;
        passes = ClampI(passes, 3, 12);

        /* "Sample precision": each step halves the number of passes, which
           widens the smallest step and therefore the visible stair casing. */
        if (info->quality > 0)
            passes = ClampI(passes >> info->quality, 1, 12);

        float* cur = bufA.data();
        float* nxt = bufB.data();

        /* Expanded border, or the clamp switch turned off: outside the plane is
           transparent instead of being clamped to the edge. */
        const int border = info->border;

        int threads = static_cast<int>(std::thread::hardware_concurrency());
        if (threads < 1)
            threads = 1;
        if (threads > 16)
            threads = 16;

        for (int k = 0; k < passes; ++k)
        {
            /* Coarse to fine, like the original walks its steps down. The wide
               taps spread the blur into the expanded border first and the narrow
               ones then smooth it, which is why the original border looks soft. */
            const double h = span / std::pow(2.0, static_cast<double>(k + 2));
            const double c = midFactor * h;
            const double a1 = c + h;
            const double a2 = c - h;

            const double ca1 = std::cos(a1);
            const double sa1 = std::sin(a1);
            const double ca2 = std::cos(a2);
            const double sa2 = std::sin(a2);

            const double s1 = rotate ? 1.0 : (1.0 + a1);
            const double s2 = rotate ? 1.0 : (1.0 + a2);

            const double ox = static_cast<double>(offXi);
            const double oy = static_cast<double>(offYi);

            auto band = [&](int yBegin, int yEnd) {
                for (int y = yBegin; y < yEnd; ++y)
                {
                    /* px/py are layer coordinates; the plane holds the layer at
                       (offXi, offYi), so plane = layer + offset. */
                    const double py = static_cast<double>(y) - oy + 0.5;
                    float* orow = nxt + static_cast<size_t>(y) * outW * 4;

                    for (int x = 0; x < outW; ++x)
                    {
                        const double px = static_cast<double>(x) - ox + 0.5;
                        const double u = px - cx;
                        const double v = py - cy;

                        double x1, y1, x2, y2;
                        if (rotate)
                        {
                            x1 = cx + ca1 * u + sa1 * v;
                            y1 = cy - sa1 * u + ca1 * v;
                            x2 = cx + ca2 * u + sa2 * v;
                            y2 = cy - sa2 * u + ca2 * v;
                        }
                        else
                        {
                            x1 = cx + u * s1;
                            y1 = cy + v * s1;
                            x2 = cx + u * s2;
                            y2 = cy + v * s2;
                        }

                        float p1[4], p2[4];
                        if (precise)
                        {
                            SamplePlaneAt(cur, outW, outH, x1 - srcOffX + ox, y1 - srcOffY + oy, border, p1);
                            SamplePlaneAt(cur, outW, outH, x2 - srcOffX + ox, y2 - srcOffY + oy, border, p2);
                        }
                        else
                        {
                            SampleNearestPlaneAt(cur, outW, outH, x1 - srcOffX + ox, y1 - srcOffY + oy, border, p1);
                            SampleNearestPlaneAt(cur, outW, outH, x2 - srcOffX + ox, y2 - srcOffY + oy, border, p2);
                        }

                        /* Planes are premultiplied, so a plain average is correct:
                           colour and coverage fall together and no edge darkens. */
                        float* o = orow + static_cast<size_t>(x) * 4;
                        o[0] = (p1[0] + p2[0]) * 0.5f;
                        o[1] = (p1[1] + p2[1]) * 0.5f;
                        o[2] = (p1[2] + p2[2]) * 0.5f;
                        o[3] = (p1[3] + p2[3]) * 0.5f;
                    }
                }
            };

            RunBands(band, outH, threads);

            float* tmp = cur;
            cur = nxt;
            nxt = tmp;
        }

        /* The plane already sits in output space: a straight copy, unpremultiplied. */
        for (int y = 0; y < outH; ++y)
        {
            PIX* row = reinterpret_cast<PIX*>(dstBase + static_cast<A_long>(y) * dstRow);
            const float* src = cur + static_cast<size_t>(y) * outW * 4;

            for (int x = 0; x < outW; ++x)
            {
                const float a = src[x * 4 + 3];
                const float inv = (a > 0.0f) ? (1.0f / a) : 0.0f;
                row[x].alpha = StoreChan<CH>(a * sc);
                row[x].red = StoreChan<CH>(src[x * 4 + 0] * inv * sc);
                row[x].green = StoreChan<CH>(src[x * 4 + 1] * inv * sc);
                row[x].blue = StoreChan<CH>(src[x * 4 + 2] * inv * sc);
            }
        }
    }
    else
    {
        for (int y = 0; y < outH; ++y)
        {
            PIX* row = reinterpret_cast<PIX*>(dstBase + static_cast<A_long>(y) * dstRow);
            const float* src = bufA.data() + static_cast<size_t>(y) * outW * 4;

            for (int x = 0; x < outW; ++x)
            {
                const float a = src[x * 4 + 3];
                const float inv = (a > 0.0f) ? (1.0f / a) : 0.0f;
                row[x].alpha = StoreChan<CH>(a * sc);
                row[x].red = StoreChan<CH>(src[x * 4 + 0] * inv * sc);
                row[x].green = StoreChan<CH>(src[x * 4 + 1] * inv * sc);
                row[x].blue = StoreChan<CH>(src[x * 4 + 2] * inv * sc);
            }
        }
    }

    return PF_Err_NONE;
}

/* ------------------------------------------------------------------ */
/*  single pass arc sampling (alternative kernel)                      */
/*                                                                     */
/*  One read + one write over the frame instead of the cascade's many   */
/*  passes: each output pixel averages N taps spread along its own arc, */
/*  with a per pixel phase offset so the seams turn into noise instead  */
/*  of bands. This is the shape of algorithm AE's own Radial Blur uses  */
/*  (random seed + antialiasing quality), and it is memory bound rather */
/*  than pass bound, which is why it is faster.                         */
/* ------------------------------------------------------------------ */

/* Bilinear tap, returned premultiplied. Inside the frame the four taps always
   sum to one; outside (expanded border) the outside taps simply drop out, so the
   accumulated alpha carries the real coverage. Returns false when the whole tap
   fell outside. */
template <typename PIX>
static inline bool SampleSrcPremul(const char* srcBase, A_long srcRow, int W, int H, double sx, double sy,
                                   int border, double sc, double out[4])
{
    const double fx = sx - 0.5;
    const double fy = sy - 0.5;

    const int x0 = static_cast<int>(std::floor(fx));
    const int y0 = static_cast<int>(std::floor(fy));
    const double tx = fx - x0;
    const double ty = fy - y0;

    const int lx1 = x0 + 1;
    const int ly1 = y0 + 1;

    double w00 = (1.0 - tx) * (1.0 - ty);
    double w10 = tx * (1.0 - ty);
    double w01 = (1.0 - tx) * ty;
    double w11 = tx * ty;

    if (border == 3)
    {
        if (x0 < 0 || x0 >= W)
        {
            w00 = 0.0;
            w01 = 0.0;
        }
        if (lx1 < 0 || lx1 >= W)
        {
            w10 = 0.0;
            w11 = 0.0;
        }
        if (y0 < 0 || y0 >= H)
        {
            w00 = 0.0;
            w10 = 0.0;
        }
        if (ly1 < 0 || ly1 >= H)
        {
            w01 = 0.0;
            w11 = 0.0;
        }
        if (w00 + w10 + w01 + w11 <= 0.0)
        {
            out[0] = out[1] = out[2] = out[3] = 0.0;
            return false;
        }
    }

    const int cx0 = HrbWrap(x0, W, border);
    const int cx1 = HrbWrap(lx1, W, border);
    const int cy0 = HrbWrap(y0, H, border);
    const int cy1 = HrbWrap(ly1, H, border);

    const PIX* r0 = reinterpret_cast<const PIX*>(srcBase + static_cast<A_long>(cy0) * srcRow);
    const PIX* r1 = reinterpret_cast<const PIX*>(srcBase + static_cast<A_long>(cy1) * srcRow);

    const PIX& p00 = r0[cx0];
    const PIX& p10 = r0[cx1];
    const PIX& p01 = r1[cx0];
    const PIX& p11 = r1[cx1];

    const double a00 = p00.alpha / sc;
    const double a10 = p10.alpha / sc;
    const double a01 = p01.alpha / sc;
    const double a11 = p11.alpha / sc;

    out[0] = (p00.red / sc) * a00 * w00 + (p10.red / sc) * a10 * w10 + (p01.red / sc) * a01 * w01 +
             (p11.red / sc) * a11 * w11;
    out[1] = (p00.green / sc) * a00 * w00 + (p10.green / sc) * a10 * w10 + (p01.green / sc) * a01 * w01 +
             (p11.green / sc) * a11 * w11;
    out[2] = (p00.blue / sc) * a00 * w00 + (p10.blue / sc) * a10 * w10 + (p01.blue / sc) * a01 * w01 +
             (p11.blue / sc) * a11 * w11;
    out[3] = a00 * w00 + a10 * w10 + a01 * w01 + a11 * w11;
    return true;
}

template <typename PIX>
static PF_Err RenderArcSamples(PF_InData* in_data, PF_EffectWorld* srcW, PF_EffectWorld* dstW,
                               const HRBInfo* info)
{
    typedef typename ChanOf<PIX>::type CH;

    const double sc = ChanScale<CH>();

    const int W = static_cast<int>(srcW->width);
    const int H = static_cast<int>(srcW->height);
    if (W <= 0 || H <= 0)
        return PF_Err_NONE;

    const int outW = static_cast<int>(dstW->width);
    const int outH = static_cast<int>(dstW->height);

    const char* srcBase = reinterpret_cast<const char*>(srcW->data);
    char* dstBase = reinterpret_cast<char*>(dstW->data);
    const A_long srcRow = srcW->rowbytes;
    const A_long dstRow = dstW->rowbytes;

    const double cx = info->cx;
    const double cy = info->cy;
    const double dxOff = static_cast<double>(info->dstOffX);
    const double dyOff = static_cast<double>(info->dstOffY);

    const bool rotate = (info->mode == HRB_E_ROT_SMOOTH);
    const double span = rotate ? std::fabs(info->amountRad) : std::fabs(info->amount) / 100.0;
    const double mid = rotate ? info->base : -info->base;

    /* Clamped taps keep the frame covered ("size preserved"); with an expanded
       border the picture fades into the margin instead. */
    const int border = info->border;

    /* Fixed sample count: 16 for high quality, 6 for low. Cost stays flat across
       amounts, which matters more than extra taps on very wide sweeps. */
    const int samples = info->precise ? 16 : 6;

    int threads = static_cast<int>(std::thread::hardware_concurrency());
    if (threads < 1)
        threads = 1;
    if (threads > 16)
        threads = 16;

    auto band = [&](int yBegin, int yEnd) {
        for (int y = yBegin; y < yEnd; ++y)
        {
            PIX* row = reinterpret_cast<PIX*>(dstBase + static_cast<A_long>(y) * dstRow);
            const double py = static_cast<double>(y) + dyOff + 0.5;

            for (int x = 0; x < outW; ++x)
            {
                const double px = static_cast<double>(x) + dxOff + 0.5;
                const double u = px - cx;
                const double v = py - cy;

                /* Interleaved gradient noise: a spatially correlated dither that
                   reads as fine grain instead of white noise, so the same sample
                   count looks much cleaner. Static per pixel, so it does not
                   crawl over time. */
                const double ign = 52.9829189 * std::fmod(0.06711056 * static_cast<double>(x) +
                                                              0.00583715 * static_cast<double>(y),
                                                          1.0);
                const double phase = ign - std::floor(ign);

                double acc[4] = {0.0, 0.0, 0.0, 0.0};

                for (int i = 0; i < samples; ++i)
                {
                    const double t = (static_cast<double>(i) + phase) / static_cast<double>(samples);
                    const double a = (t - 0.5) * span + mid * span * 0.5;

                    double sx, sy;
                    if (rotate)
                    {
                        const double ca = std::cos(a);
                        const double sa = std::sin(a);
                        sx = cx + ca * u + sa * v;
                        sy = cy - sa * u + ca * v;
                    }
                    else
                    {
                        const double s = 1.0 + a;
                        sx = cx + u * s;
                        sy = cy + v * s;
                    }

                    double p[4];
                    if (!SampleSrcPremul<PIX>(srcBase, srcRow, W, H, sx, sy, border, sc, p))
                        continue;

                    acc[0] += p[0];
                    acc[1] += p[1];
                    acc[2] += p[2];
                    acc[3] += p[3];
                }

                const double inv_n = 1.0 / static_cast<double>(samples);
                const double alpha = acc[3] * inv_n;
                PIX* d = &row[x];

                if (acc[3] > 0.0)
                {
                    const double inv_a = 1.0 / acc[3];
                    d->red = StoreChan<CH>(acc[0] * inv_a * sc);
                    d->green = StoreChan<CH>(acc[1] * inv_a * sc);
                    d->blue = StoreChan<CH>(acc[2] * inv_a * sc);
                }
                else
                {
                    d->red = StoreChan<CH>(0.0);
                    d->green = StoreChan<CH>(0.0);
                    d->blue = StoreChan<CH>(0.0);
                }
                d->alpha = StoreChan<CH>(alpha * sc);
            }
        }
    };

    RunBands(band, outH, threads);

    return PF_Err_NONE;
}

/* ------------------------------------------------------------------ */
/*  public helpers                                                     */
/* ------------------------------------------------------------------ */

int HrbGetUILang(PF_InData* in_data, PF_OutData* out_data)
{
    A_char tag[PF_APP_LANG_TAG_SIZE];
    std::memset(tag, 0, sizeof(tag));

    try
    {
        AEFX_SuiteScoper<PFAppSuite6> appSuite =
            AEFX_SuiteScoper<PFAppSuite6>(in_data, kPFAppSuite, kPFAppSuiteVersion6, out_data);

        if (appSuite->PF_AppGetLanguage(tag) == PF_Err_NONE)
        {
            if (tag[0] == 'z' && tag[1] == 'h')
                return 1;
            if (tag[0] == 'j' && tag[1] == 'a')
                return 2;
        }
    }
    catch (PF_Err&)
    {
    }

    return 0;
}

PF_Err HrbRenderWorld(PF_InData* in_data, PF_OutData* out_data, PF_EffectWorld* srcW, PF_EffectWorld* dstW,
                      const HRBInfo* info)
{
    PF_Err err = PF_Err_NONE;

    AEFX_SuiteScoper<PF_WorldSuite2> worldSuite =
        AEFX_SuiteScoper<PF_WorldSuite2>(in_data, kPFWorldSuite, kPFWorldSuiteVersion2, out_data);

    PF_PixelFormat format = PF_PixelFormat_INVALID;
    ERR(worldSuite->PF_GetPixelFormat(srcW, &format));

    if (!err)
    {
        const bool smooth = (info->mode == HRB_E_ROT_SMOOTH || info->mode == HRB_E_RAD_SMOOTH);
        const bool arcSamples = smooth && (info->kernel == 1);

        switch (format)
        {
        case PF_PixelFormat_ARGB32:
            err = arcSamples ? RenderArcSamples<PF_Pixel>(in_data, srcW, dstW, info)
                             : (smooth ? RenderCascade<PF_Pixel>(in_data, srcW, dstW, info)
                                       : RenderPix<PF_Pixel>(in_data, srcW, dstW, info));
            break;
        case PF_PixelFormat_ARGB64:
            err = arcSamples ? RenderArcSamples<PF_Pixel16>(in_data, srcW, dstW, info)
                             : (smooth ? RenderCascade<PF_Pixel16>(in_data, srcW, dstW, info)
                                       : RenderPix<PF_Pixel16>(in_data, srcW, dstW, info));
            break;
        case PF_PixelFormat_ARGB128:
            err = arcSamples ? RenderArcSamples<PF_PixelFloat>(in_data, srcW, dstW, info)
                             : (smooth ? RenderCascade<PF_PixelFloat>(in_data, srcW, dstW, info)
                                       : RenderPix<PF_PixelFloat>(in_data, srcW, dstW, info));
            break;
        default:
            err = PF_Err_BAD_CALLBACK_PARAM;
            break;
        }
    }

    return err;
}
