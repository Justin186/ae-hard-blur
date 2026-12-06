/*******************************************************************/
/*  HrbEffect.cpp                                                  */
/*                                                                 */
/*  One AE effect per compiled binary. HRB_EFFECT picks which of   */
/*  the six AviUtl blur modules this build implements, so every     */
/*  effect only carries the parameters it actually uses.            */
/*******************************************************************/

#include "HrbCore.h"

#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>

#define MAJOR_VERSION 1
#define MINOR_VERSION 2
#define BUG_VERSION 0
#define STAGE_VERSION PF_Stage_DEVELOP
#define BUILD_VERSION 1

static const double kPi = 3.14159265358979323846;

static inline double ClampD(double v, double lo, double hi)
{
    if (v < lo)
        return lo;
    if (v > hi)
        return hi;
    return v;
}

static const char* kBorderChoices[3] = {"Clamp|Reflect|Tile|Transparent",
                                       "钳制|反射|平铺|透明",
                                       "クランプ|反射|タイル|透明"};

/* Label for the shared "keep layer size" checkbox, per UI language. Checked
   (the default) keeps the layer size, like AviUtl's size-preserved mode;
   unchecked lets the border grow so the blur can spill outside the layer. */
static const char* KeepSizeLabel(PF_InData* in_data, PF_OutData* out_data)
{
    static const char* k[3] = {"Keep Size", "保持大小", "サイズ保持"};
    return k[HrbGetUILang(in_data, out_data)];
}

/* Label for the shared "out-of-frame samples" popup. */
static const char* BorderLabel(PF_InData* in_data, PF_OutData* out_data)
{
    static const char* k[3] = {"Border", "边界处理", "境界"};
    return k[HrbGetUILang(in_data, out_data)];
}

/* AviUtl's "簡易補正": a light pre-blur applied before the hard blur. */
static const char* SimpleLabel(PF_InData* in_data, PF_OutData* out_data)
{
    static const char* k[3] = {"Simple Correction", "简易修正", "簡易補正"};
    return k[HrbGetUILang(in_data, out_data)];
}

static const char* CoeffLabel(PF_InData* in_data, PF_OutData* out_data)
{
    static const char* k[3] = {"Coefficient %", "系数 %", "係数 %"};
    return k[HrbGetUILang(in_data, out_data)];
}

/* ------------------------------------------------------------------ */
/*  per effect: names, parameter list, value mapping                   */
/* ------------------------------------------------------------------ */

#if HRB_EFFECT == HRB_E_ROT_HARD

#define PLUGIN_NAME "Rotate Hard Blur"
#define PLUGIN_MATCH "HRB RotateHard"
#define PLUGIN_DESC "\nStepped rotation blur.\rPort of AviUtl RotHardBlur (T_RotBlur_Module)."

enum { P_CENTER = 0, P_AMOUNT, P_BUMP, P_RANDW, P_ROUND, P_BASE, P_SEED, P_COUNT };
enum { D_CENTER = 1, D_AMOUNT, D_BUMP, D_RANDW, D_ROUND, D_BASE, D_SEED };

static const char* kNames[3][P_COUNT] = {
    {"Center", "Blur Amount (deg)", "Bump", "Random Width", "Roundness", "Base", "Pattern"},
    {"中心", "模糊量（度）", "凹凸量", "随机宽度", "圆度", "基准", "模式"},
    {"中心", "ブラー量（度）", "凹凸量", "幅ランダム", "丸み", "基準", "パターン"},
};

static PF_Err ParamsSetup(PF_InData* in_data, PF_OutData* out_data, PF_ParamDef* params[], PF_LayerDef* output)
{
    PF_ParamDef def;
    const char* const* n = kNames[HrbGetUILang(in_data, out_data)];

    AEFX_CLR_STRUCT(def);
    PF_ADD_POINT(n[P_CENTER], 50, 50, 0, D_CENTER);
    AEFX_CLR_STRUCT(def);
    PF_ADD_FLOAT_SLIDERX(n[P_AMOUNT], 0, 500, 0, 500, 20, 1, 0, 1, D_AMOUNT);
    AEFX_CLR_STRUCT(def);
    PF_ADD_FLOAT_SLIDERX(n[P_BUMP], 1, 1000, 1, 1000, 40, 0, 0, 1, D_BUMP);
    AEFX_CLR_STRUCT(def);
    PF_ADD_FLOAT_SLIDERX(n[P_RANDW], 0, 100, 0, 100, 50, 0, 0, 1, D_RANDW);
    AEFX_CLR_STRUCT(def);
    PF_ADD_FLOAT_SLIDERX(n[P_ROUND], -100, 100, -100, 100, 0, 0, 0, 1, D_ROUND);
    AEFX_CLR_STRUCT(def);
    PF_ADD_FLOAT_SLIDERX(n[P_BASE], -100, 100, -100, 100, 0, 0, 0, 1, D_BASE);
    AEFX_CLR_STRUCT(def);
    PF_ADD_FLOAT_SLIDERX(n[P_SEED], 0, 1000, 0, 1000, 1, 0, 0, 1, D_SEED);

    AEFX_CLR_STRUCT(def);
    PF_ADD_CHECKBOXX(KeepSizeLabel(in_data, out_data), TRUE, 0, HRB_DISK_EXPAND);
    AEFX_CLR_STRUCT(def);
    /* Default to Transparent: with the canvas expanded (Keep Size off) that is
       the AviUtl behaviour, and it is also the safest starting point. */
    PF_ADD_POPUP(BorderLabel(in_data, out_data), 4, 4, kBorderChoices[HrbGetUILang(in_data, out_data)],
                 HRB_DISK_CLAMP);

    AEFX_CLR_STRUCT(def);
    PF_ADD_CHECKBOXX(SimpleLabel(in_data, out_data), FALSE, 0, HRB_DISK_SIMPLE);
    AEFX_CLR_STRUCT(def);
    PF_ADD_FLOAT_SLIDERX(CoeffLabel(in_data, out_data), 0, 300, 0, 300, 100, 0, 0, 1, HRB_DISK_COEFF);

    out_data->num_params = P_COUNT + 5;
    return PF_Err_NONE;
}

static void FillFromParams(PF_InData* in_data, PF_ParamDef* v[], HRBInfo* info)
{
    info->mode = HRB_E_ROT_HARD;
    info->cx = static_cast<double>(v[P_CENTER]->u.td.x_value) / 65536.0;
    info->cy = static_cast<double>(v[P_CENTER]->u.td.y_value) / 65536.0;
    info->amountRad = static_cast<double>(v[P_AMOUNT]->u.fs_d.value) * kPi / 180.0;
    info->bump = std::fmax(1.0, static_cast<double>(v[P_BUMP]->u.fs_d.value));
    info->amp = 1.0 - ClampD(static_cast<double>(v[P_RANDW]->u.fs_d.value), 0.0, 100.0) / 100.0;
    info->eg = ClampD(static_cast<double>(v[P_ROUND]->u.fs_d.value), -100.0, 100.0) / 100.0;
    info->base = ClampD(static_cast<double>(v[P_BASE]->u.fs_d.value), -100.0, 100.0) / 100.0;
}

#elif HRB_EFFECT == HRB_E_RAD_HARD

#define PLUGIN_NAME "Radial Hard Blur"
#define PLUGIN_MATCH "HRB RadialHard"
#define PLUGIN_DESC "\nStepped zoom blur.\rPort of AviUtl RadHardBlur (T_RotBlur_Module)."

enum { P_CENTER = 0, P_AMOUNT, P_BUMP, P_RANDW, P_ROUND, P_BASE, P_SEED, P_COUNT };
enum { D_CENTER = 1, D_AMOUNT, D_BUMP, D_RANDW, D_ROUND, D_BASE, D_SEED };

static const char* kNames[3][P_COUNT] = {
    {"Center", "Blur Amount", "Bump", "Random Width", "Roundness", "Base", "Pattern"},
    {"中心", "模糊量", "凸数", "随机宽度", "圆度", "基准", "模式"},
    {"中心", "ブラー量", "凸数", "幅ランダム", "丸み", "基準", "パターン"},
};

static PF_Err ParamsSetup(PF_InData* in_data, PF_OutData* out_data, PF_ParamDef* params[], PF_LayerDef* output)
{
    PF_ParamDef def;
    const char* const* n = kNames[HrbGetUILang(in_data, out_data)];

    AEFX_CLR_STRUCT(def);
    PF_ADD_POINT(n[P_CENTER], 50, 50, 0, D_CENTER);
    AEFX_CLR_STRUCT(def);
    PF_ADD_FLOAT_SLIDERX(n[P_AMOUNT], 0, 200, 0, 200, 20, 1, 0, 1, D_AMOUNT);
    AEFX_CLR_STRUCT(def);
    PF_ADD_FLOAT_SLIDERX(n[P_BUMP], 3, 500, 3, 500, 20, 0, 0, 1, D_BUMP);
    AEFX_CLR_STRUCT(def);
    PF_ADD_FLOAT_SLIDERX(n[P_RANDW], 0, 100, 0, 100, 50, 0, 0, 1, D_RANDW);
    AEFX_CLR_STRUCT(def);
    PF_ADD_FLOAT_SLIDERX(n[P_ROUND], -100, 100, -100, 100, 0, 0, 0, 1, D_ROUND);
    AEFX_CLR_STRUCT(def);
    PF_ADD_FLOAT_SLIDERX(n[P_BASE], -100, 100, -100, 100, 0, 0, 0, 1, D_BASE);
    AEFX_CLR_STRUCT(def);
    PF_ADD_FLOAT_SLIDERX(n[P_SEED], 0, 1000, 0, 1000, 1, 0, 0, 1, D_SEED);

    AEFX_CLR_STRUCT(def);
    PF_ADD_CHECKBOXX(KeepSizeLabel(in_data, out_data), TRUE, 0, HRB_DISK_EXPAND);
    AEFX_CLR_STRUCT(def);
    PF_ADD_POPUP(BorderLabel(in_data, out_data), 4, 1, kBorderChoices[HrbGetUILang(in_data, out_data)],
                 HRB_DISK_CLAMP);

    AEFX_CLR_STRUCT(def);
    PF_ADD_CHECKBOXX(SimpleLabel(in_data, out_data), FALSE, 0, HRB_DISK_SIMPLE);
    AEFX_CLR_STRUCT(def);
    PF_ADD_FLOAT_SLIDERX(CoeffLabel(in_data, out_data), 0, 300, 0, 300, 100, 0, 0, 1, HRB_DISK_COEFF);

    out_data->num_params = P_COUNT + 5;
    return PF_Err_NONE;
}

static void FillFromParams(PF_InData* in_data, PF_ParamDef* v[], HRBInfo* info)
{
    info->mode = HRB_E_RAD_HARD;
    info->cx = static_cast<double>(v[P_CENTER]->u.td.x_value) / 65536.0;
    info->cy = static_cast<double>(v[P_CENTER]->u.td.y_value) / 65536.0;
    info->amount = static_cast<double>(v[P_AMOUNT]->u.fs_d.value) * 0.01;
    info->bump = std::fmax(1.0, static_cast<double>(v[P_BUMP]->u.fs_d.value));
    info->amp = 1.0 - ClampD(static_cast<double>(v[P_RANDW]->u.fs_d.value), 0.0, 100.0) / 100.0;
    info->eg = ClampD(static_cast<double>(v[P_ROUND]->u.fs_d.value), -100.0, 100.0) / 100.0;
    info->base = ClampD(static_cast<double>(v[P_BASE]->u.fs_d.value), -100.0, 100.0) / 100.0;
}

#elif HRB_EFFECT == HRB_E_DIR_HARD

#define PLUGIN_NAME "Directional Hard Blur"
#define PLUGIN_MATCH "HRB DirectionalHard"
#define PLUGIN_DESC "\nStepped directional blur.\rPort of AviUtl DirHardBlur (T_RotBlur_Module)."

enum { P_AMOUNT = 0, P_BUMP, P_ANGLE, P_RANDW, P_ROUND, P_BASE, P_SEED, P_COUNT };
enum { D_AMOUNT = 1, D_BUMP, D_ANGLE = 90, D_RANDW = 50, D_ROUND = 0, D_BASE = 0, D_SEED = 1 };

static const char* kNames[3][P_COUNT] = {
    {"Blur Amount", "Bump Size", "Angle", "Random Width", "Roundness", "Base", "Pattern"},
    {"模糊量", "凹凸大小", "角度", "随机宽度", "圆度", "基准", "模式"},
    {"ブラー量", "凹凸サイズ", "角度", "幅ランダム", "丸み", "基準", "パターン"},
};

static PF_Err ParamsSetup(PF_InData* in_data, PF_OutData* out_data, PF_ParamDef* params[], PF_LayerDef* output)
{
    PF_ParamDef def;
    const char* const* n = kNames[HrbGetUILang(in_data, out_data)];

    AEFX_CLR_STRUCT(def);
    PF_ADD_FLOAT_SLIDERX(n[P_AMOUNT], 0, 2000, 0, 2000, 100, 1, 0, 1, D_AMOUNT);
    AEFX_CLR_STRUCT(def);
    PF_ADD_FLOAT_SLIDERX(n[P_BUMP], 1, 1000, 1, 1000, 30, 0, 0, 1, D_BUMP);
    AEFX_CLR_STRUCT(def);
    /* AE's own dial: 0 = up, 90 = right. Default 90 (horizontal) matches the
       built-in Directional Blur; the kernel keeps reading the value as is. */
    PF_ADD_ANGLE(n[P_ANGLE], D_ANGLE, D_ANGLE);
    AEFX_CLR_STRUCT(def);
    PF_ADD_FLOAT_SLIDERX(n[P_RANDW], 0, 100, 0, 100, 50, 0, 0, 1, D_RANDW);
    AEFX_CLR_STRUCT(def);
    PF_ADD_FLOAT_SLIDERX(n[P_ROUND], -100, 100, -100, 100, 0, 0, 0, 1, D_ROUND);
    AEFX_CLR_STRUCT(def);
    PF_ADD_FLOAT_SLIDERX(n[P_BASE], -100, 100, -100, 100, 0, 0, 0, 1, D_BASE);
    AEFX_CLR_STRUCT(def);
    PF_ADD_FLOAT_SLIDERX(n[P_SEED], 0, 1000, 0, 1000, 1, 0, 0, 1, D_SEED);

    AEFX_CLR_STRUCT(def);
    PF_ADD_CHECKBOXX(KeepSizeLabel(in_data, out_data), TRUE, 0, HRB_DISK_EXPAND);
    AEFX_CLR_STRUCT(def);
    PF_ADD_POPUP(BorderLabel(in_data, out_data), 4, 1, kBorderChoices[HrbGetUILang(in_data, out_data)],
                 HRB_DISK_CLAMP);

    /* Appended after the shared switches so existing parameters keep their
       indices (saved projects stay valid). */
    AEFX_CLR_STRUCT(def);
    PF_ADD_CHECKBOXX(SimpleLabel(in_data, out_data), FALSE, 0, HRB_DISK_SIMPLE);
    AEFX_CLR_STRUCT(def);
    PF_ADD_FLOAT_SLIDERX(CoeffLabel(in_data, out_data), 0, 300, 0, 300, 100, 0, 0, 1, HRB_DISK_COEFF);

    out_data->num_params = P_COUNT + 5;
    return PF_Err_NONE;
}

static void FillFromParams(PF_InData* in_data, PF_ParamDef* v[], HRBInfo* info)
{
    info->mode = HRB_E_DIR_HARD;
    info->amount = static_cast<double>(v[P_AMOUNT]->u.fs_d.value);
    info->bump = std::fmax(1.0, static_cast<double>(v[P_BUMP]->u.fs_d.value));
    info->angleRad = static_cast<double>(v[P_ANGLE]->u.ad.value) / 65536.0 * kPi / 180.0;
    info->amp = 1.0 - ClampD(static_cast<double>(v[P_RANDW]->u.fs_d.value), 0.0, 100.0) / 100.0;
    info->eg = ClampD(static_cast<double>(v[P_ROUND]->u.fs_d.value), -100.0, 100.0) / 100.0;
    info->base = ClampD(static_cast<double>(v[P_BASE]->u.fs_d.value), -100.0, 100.0) / 100.0;
}

#elif HRB_EFFECT == HRB_E_WHIRL

#define PLUGIN_NAME "Whirlpool Blur"
#define PLUGIN_MATCH "HRB Whirlpool"
#define PLUGIN_DESC "\nStepped swirl.\rPort of AviUtl Whirlpool (T_RotBlur_Module)."

enum { P_CENTER = 0, P_AMOUNT, P_VARIATION, P_COUNT };
enum { D_CENTER = 1, D_AMOUNT, D_VARIATION };

static const char* kNames[3][P_COUNT] = {
    {"Center", "Swirl Amount (deg)", "Variation"},
    {"中心", "漩涡量（度）", "变化"},
    {"中心", "渦量（度）", "変化"},
};

static PF_Err ParamsSetup(PF_InData* in_data, PF_OutData* out_data, PF_ParamDef* params[], PF_LayerDef* output)
{
    PF_ParamDef def;
    const char* const* n = kNames[HrbGetUILang(in_data, out_data)];

    AEFX_CLR_STRUCT(def);
    PF_ADD_POINT(n[P_CENTER], 50, 50, 0, D_CENTER);
    AEFX_CLR_STRUCT(def);
    PF_ADD_FLOAT_SLIDERX(n[P_AMOUNT], -3000, 3600, -3000, 3600, 100, 1, 0, 1, D_AMOUNT);
    AEFX_CLR_STRUCT(def);
    PF_ADD_POPUP(n[P_VARIATION], 2, 1, "0|1", D_VARIATION);

    AEFX_CLR_STRUCT(def);
    PF_ADD_CHECKBOXX(KeepSizeLabel(in_data, out_data), TRUE, 0, HRB_DISK_EXPAND);
    AEFX_CLR_STRUCT(def);
    PF_ADD_POPUP(BorderLabel(in_data, out_data), 4, 1, kBorderChoices[HrbGetUILang(in_data, out_data)],
                 HRB_DISK_CLAMP);

    out_data->num_params = P_COUNT + 3;
    return PF_Err_NONE;
}

static void FillFromParams(PF_InData* in_data, PF_ParamDef* v[], HRBInfo* info)
{
    info->mode = HRB_E_WHIRL;
    info->cx = static_cast<double>(v[P_CENTER]->u.td.x_value) / 65536.0;
    info->cy = static_cast<double>(v[P_CENTER]->u.td.y_value) / 65536.0;
    info->amountRad = static_cast<double>(v[P_AMOUNT]->u.fs_d.value) * kPi / 180.0;
    info->variation = static_cast<int>(v[P_VARIATION]->u.pd.value) - 1;
}

#elif HRB_EFFECT == HRB_E_ROT_SMOOTH

#define PLUGIN_NAME "Rotate Blur"
#define PLUGIN_MATCH "HRB RotateBlur"
#define PLUGIN_DESC "\nSmooth rotation blur.\rPort of AviUtl RotBlur (T_RotBlur_Module)."

enum { P_CENTER = 0, P_AMOUNT, P_BASE, P_QUALITY, P_HQ, P_KERNEL, P_COUNT };
enum { D_CENTER = 1, D_AMOUNT, D_BASE, D_QUALITY = 4, D_HQ = 5, D_KERNEL = 6 };

static const char* kNames[3][P_COUNT] = {
    {"Center", "Blur Amount (deg)", "Base Position", "Downsample", "Quality", "Algorithm"},
    {"中心", "模糊量（度）", "基准位置", "降采样", "质量", "算法"},
    {"中心", "ブラー量（度）", "基準位置", "解像度ダウン", "品質", "アルゴリズム"},
};

static const char* kQualityChoices[3] = {"High|Low", "高|低", "高|低"};
static const char* kKernelChoices[3] = {"Multi pass|Single pass", "多趟累积|单趟采样", "多段累積|1パス"};

static PF_Err ParamsSetup(PF_InData* in_data, PF_OutData* out_data, PF_ParamDef* params[], PF_LayerDef* output)
{
    PF_ParamDef def;
    const char* const* n = kNames[HrbGetUILang(in_data, out_data)];

    AEFX_CLR_STRUCT(def);
    PF_ADD_POINT(n[P_CENTER], 50, 50, 0, D_CENTER);
    AEFX_CLR_STRUCT(def);
    /* AE maps the slider range across the width of the control, so a 0..1000
       slider jumped 10 degrees per pixel. The slider spans 0..100 (about one
       degree per pixel) and shows one decimal like the other blur sliders;
       values up to 1000 can still be typed in. */
    PF_ADD_FLOAT_SLIDERX(n[P_AMOUNT], 0, 1000, 0, 100, 30, 1, 0, 1, D_AMOUNT);
    AEFX_CLR_STRUCT(def);
    PF_ADD_FLOAT_SLIDERX(n[P_BASE], -100, 100, -100, 100, 0, 1, 0, 1, D_BASE);
    AEFX_CLR_STRUCT(def);
    PF_ADD_FLOAT_SLIDERX(n[P_QUALITY], 0, 4, 0, 4, 0, 0, 0, 1, D_QUALITY);
    AEFX_CLR_STRUCT(def);
    PF_ADD_POPUP(n[P_HQ], 2, 1, kQualityChoices[HrbGetUILang(in_data, out_data)], D_HQ);
    AEFX_CLR_STRUCT(def);
    PF_ADD_POPUP(n[P_KERNEL], 2, 1, kKernelChoices[HrbGetUILang(in_data, out_data)], D_KERNEL);

    AEFX_CLR_STRUCT(def);
    PF_ADD_CHECKBOXX(KeepSizeLabel(in_data, out_data), TRUE, 0, HRB_DISK_EXPAND);
    AEFX_CLR_STRUCT(def);
    PF_ADD_POPUP(BorderLabel(in_data, out_data), 4, 1, kBorderChoices[HrbGetUILang(in_data, out_data)],
                 HRB_DISK_CLAMP);

    out_data->num_params = P_COUNT + 3;
    return PF_Err_NONE;
}

static void FillFromParams(PF_InData* in_data, PF_ParamDef* v[], HRBInfo* info)
{
    info->mode = HRB_E_ROT_SMOOTH;
    info->cx = static_cast<double>(v[P_CENTER]->u.td.x_value) / 65536.0;
    info->cy = static_cast<double>(v[P_CENTER]->u.td.y_value) / 65536.0;
    info->amountRad = static_cast<double>(v[P_AMOUNT]->u.fs_d.value) * kPi / 180.0;
    info->base = ClampD(static_cast<double>(v[P_BASE]->u.fs_d.value), -100.0, 100.0) / 100.0;
    /* 0 = full precision, each step halves the pass count. */
    int q = static_cast<int>(v[P_QUALITY]->u.fs_d.value + 0.5);
    if (q < 0)
        q = 0;
    if (q > 4)
        q = 4;
    info->quality = q;

    /* High = bilinear taps (the original's high precision worker, its default);
       Low = nearest taps, the faster AviUtl variant. */
    info->precise = (v[P_HQ]->u.pd.value == 1) ? 1 : 0;

    /* Multi pass = AviUtl's cascade; single pass = one arc sampling sweep. */
    info->kernel = (v[P_KERNEL]->u.pd.value == 2) ? 1 : 0;
}

#elif HRB_EFFECT == HRB_E_RAD_SMOOTH

#define PLUGIN_NAME "Radial Blur"
#define PLUGIN_MATCH "HRB RadialBlur"
#define PLUGIN_DESC "\nSmooth zoom blur.\rPort of AviUtl RadBlur (T_RotBlur_Module)."

enum { P_CENTER = 0, P_AMOUNT, P_BASE, P_KERNEL, P_COUNT };
enum { D_CENTER = 1, D_AMOUNT, D_BASE, D_KERNEL = 4 };

static const char* kNames[3][P_COUNT] = {
    {"Center", "Blur Amount", "Base Position", "Algorithm"},
    {"中心", "模糊量", "基准位置", "算法"},
    {"中心", "ブラー量", "基準位置", "アルゴリズム"},
};

static const char* kKernelChoices[3] = {"Multi pass|Single pass", "多趟累积|单趟采样", "多段累積|1パス"};

static PF_Err ParamsSetup(PF_InData* in_data, PF_OutData* out_data, PF_ParamDef* params[], PF_LayerDef* output)
{
    PF_ParamDef def;
    const char* const* n = kNames[HrbGetUILang(in_data, out_data)];

    AEFX_CLR_STRUCT(def);
    PF_ADD_POINT(n[P_CENTER], 50, 50, 0, D_CENTER);
    AEFX_CLR_STRUCT(def);
    PF_ADD_FLOAT_SLIDERX(n[P_AMOUNT], 0, 1000, 0, 1000, 20, 1, 0, 1, D_AMOUNT);
    AEFX_CLR_STRUCT(def);
    PF_ADD_FLOAT_SLIDERX(n[P_BASE], -100, 100, -100, 100, 0, 1, 0, 1, D_BASE);
    AEFX_CLR_STRUCT(def);
    PF_ADD_POPUP(n[P_KERNEL], 2, 1, kKernelChoices[HrbGetUILang(in_data, out_data)], D_KERNEL);

    AEFX_CLR_STRUCT(def);
    PF_ADD_CHECKBOXX(KeepSizeLabel(in_data, out_data), TRUE, 0, HRB_DISK_EXPAND);
    AEFX_CLR_STRUCT(def);
    PF_ADD_POPUP(BorderLabel(in_data, out_data), 4, 1, kBorderChoices[HrbGetUILang(in_data, out_data)],
                 HRB_DISK_CLAMP);

    out_data->num_params = P_COUNT + 3;
    return PF_Err_NONE;
}

static void FillFromParams(PF_InData* in_data, PF_ParamDef* v[], HRBInfo* info)
{
    info->mode = HRB_E_RAD_SMOOTH;
    info->cx = static_cast<double>(v[P_CENTER]->u.td.x_value) / 65536.0;
    info->cy = static_cast<double>(v[P_CENTER]->u.td.y_value) / 65536.0;
    info->amount = static_cast<double>(v[P_AMOUNT]->u.fs_d.value);
    info->base = ClampD(static_cast<double>(v[P_BASE]->u.fs_d.value), -100.0, 100.0) / 100.0;
    info->quality = 0;
    info->precise = 1;
    info->kernel = (v[P_KERNEL]->u.pd.value == 2) ? 1 : 0;
}

#else
    #error Unsupported HRB_EFFECT
#endif

/* ------------------------------------------------------------------ */
/*  shared callbacks                                                   */
/* ------------------------------------------------------------------ */

/* Seed 0 means "animate": one pattern per frame, like the Lua default. */
static void ResolvePattern(HRBInfo* info, PF_InData* in_data)
{
    if (info->pattern == 0)
    {
        const A_long ts = in_data->time_scale ? in_data->time_scale : 1;
        int p = static_cast<int>(in_data->current_time / ts);
        if (p < 0)
            p = -p;
        info->pattern = p;
    }
}

static PF_Err About(PF_InData* in_data, PF_OutData* out_data, PF_ParamDef* params[], PF_LayerDef* output)
{
    PF_SPRINTF(out_data->return_msg, "%s, v%d.%d\r%s", PLUGIN_NAME, MAJOR_VERSION, MINOR_VERSION, PLUGIN_DESC);
    return PF_Err_NONE;
}

static PF_Err GlobalSetup(PF_InData* in_data, PF_OutData* out_data, PF_ParamDef* params[], PF_LayerDef* output)
{
    out_data->my_version = PF_VERSION(MAJOR_VERSION, MINOR_VERSION, BUG_VERSION, STAGE_VERSION, BUILD_VERSION);

    /* These flags MUST match AE_Effect_Global_OutFlags / _2 in the PiPL.
       Smart Render is off: this effect samples the whole frame anyway, so it
       buys no speed, and its pre-render caching mis-bound parameters on
       keyframed renders. 32 bit comps are therefore processed at 16 bpc. */
    out_data->out_flags = PF_OutFlag_DEEP_COLOR_AWARE | PF_OutFlag_I_EXPAND_BUFFER;
    out_data->out_flags2 = PF_OutFlag2_SUPPORTS_THREADED_RENDERING;

    return PF_Err_NONE;
}

/* PF_Cmd_FRAME_SETUP: with "Keep Size" unchecked the output buffer grows so the
   blur can spill outside the layer, like AviUtl with size preservation off. */
static PF_Err FrameSetup(PF_InData* in_data, PF_OutData* out_data, PF_ParamDef* params[], PF_LayerDef* output)
{
    /* The canvas is whatever the previous effect handed us: if an earlier
       effect on this layer expanded the buffer, that larger image is the new
       layer, exactly like chaining effects in AviUtl. */
    const A_long baseW = params[0]->u.ld.width;
    const A_long baseH = params[0]->u.ld.height;
    out_data->width = baseW;
    out_data->height = baseH;
    out_data->origin.x = 0;
    out_data->origin.y = 0;

    /* Shared "Keep Size" checkbox, appended after each effect's own params. */
    PF_ParamDef keep;
    AEFX_CLR_STRUCT(keep);
    if (PF_CHECKOUT_PARAM(in_data, P_COUNT + 1, in_data->current_time, in_data->time_step, in_data->time_scale,
                          &keep) != PF_Err_NONE)
        return PF_Err_NONE;
    if (keep.u.bd.value) /* checked: the layer keeps its size */
        return PF_Err_NONE;

    PF_ParamDef amt;
    AEFX_CLR_STRUCT(amt);
    if (PF_CHECKOUT_PARAM(in_data, P_AMOUNT + 1, in_data->current_time, in_data->time_step, in_data->time_scale,
                          &amt) != PF_Err_NONE)
        return PF_Err_NONE;

    const double v = static_cast<double>(amt.u.fs_d.value);
    const double halfDiag =
        0.5 * std::sqrt(static_cast<double>(baseW) * baseW + static_cast<double>(baseH) * baseH);
    const double dsScale =
        (in_data->downsample_x.den != 0)
            ? static_cast<double>(in_data->downsample_x.num) / static_cast<double>(in_data->downsample_x.den)
            : 1.0;

    int ex = 0, ey = 0;

#if HRB_EFFECT == HRB_E_ROT_HARD || HRB_EFFECT == HRB_E_ROT_SMOOTH || HRB_EFFECT == HRB_E_WHIRL
    /* Same rule as AviUtl's script: grow the canvas into a square whose side is
       the layer diagonal, so the picture fits at any rotation. Independent of the
       amount, exactly like the original "size preserve off" mode. */
    (void)v;
    const double diag = 2.0 * halfDiag;
    ex = static_cast<int>(std::ceil((diag - baseW) * 0.5 + 1.0));
    ey = static_cast<int>(std::ceil((diag - baseH) * 0.5 + 1.0));
#else
    int e = 0;
    #if HRB_EFFECT == HRB_E_RAD_HARD
    e = static_cast<int>(std::ceil(halfDiag * std::fabs(v) * 0.01 * 0.5));
    #elif HRB_EFFECT == HRB_E_RAD_SMOOTH
    e = static_cast<int>(std::ceil(halfDiag * std::fabs(v) / 100.0 * 0.5));
    #elif HRB_EFFECT == HRB_E_DIR_HARD
    e = static_cast<int>(std::ceil(std::fabs(v) * 0.5 * dsScale));
    #endif
    ex = ey = e;
#endif

    if (ex < 1)
        ex = 1;
    if (ey < 1)
        ey = 1;
    if (ex > 2048)
        ex = 2048;
    if (ey > 2048)
        ey = 2048;

    /* The smooth blurs hold two RGBA float planes of the whole output, so cap the
       border to keep the buffer inside a sane memory budget (6 megapixels). */
    {
        const double w = static_cast<double>(baseW);
        const double h = static_cast<double>(baseH);
        const double areaLimit = 6.0e6;
        const double area = (w + 2.0 * ex) * (h + 2.0 * ey);
        if (area > areaLimit)
        {
            const double s = std::sqrt(areaLimit / area);
            ex = static_cast<int>(ex * s);
            ey = static_cast<int>(ey * s);
            if (ex < 1)
                ex = 1;
            if (ey < 1)
                ey = 1;
        }
    }

    out_data->width = baseW + 2 * ex;
    out_data->height = baseH + 2 * ey;
    out_data->origin.x = ex;
    out_data->origin.y = ey;

    return PF_Err_NONE;
}

static PF_Err Render(PF_InData* in_data, PF_OutData* out_data, PF_ParamDef* params[], PF_LayerDef* output)
{
    HRBInfo info;
    std::memset(&info, 0, sizeof(info));

    /* params[0] is the input layer, the effect parameters follow in order. */
    FillFromParams(in_data, params + 1, &info);
    ResolvePattern(&info, in_data);

    /* Shared switches sit after each effect's own parameters. */
    info.border = static_cast<int>(params[P_COUNT + 2]->u.pd.value) - 1;

#if HRB_EFFECT == HRB_E_DIR_HARD || HRB_EFFECT == HRB_E_ROT_HARD || HRB_EFFECT == HRB_E_RAD_HARD
    /* AviUtl "simple correction": light pre-blur, appended after the switches. */
    info.simple = params[P_COUNT + 3]->u.bd.value ? 1 : 0;
    info.coeff = static_cast<double>(params[P_COUNT + 4]->u.fs_d.value);
#endif

    /* The output buffer is grown by FrameSetup; map output pixels back to layer
       coordinates. */
    info.dstOffX = -static_cast<int>(in_data->output_origin_x);
    info.dstOffY = -static_cast<int>(in_data->output_origin_y);

    /* With Keep Size off the margin around the picture is empty, like AviUtl's
       "領域拡張": out-of-frame taps must stay transparent whatever the Border
       popup says (otherwise Reflect/Tile mirror or repeat the picture into the
       corners of the expanded canvas). */
    if (info.dstOffX != 0 || info.dstOffY != 0)
        info.border = 3;

    return HrbRenderWorld(in_data, out_data, &params[0]->u.ld, reinterpret_cast<PF_EffectWorld*>(output), &info);
}

static PF_Err PreRender(PF_InData* in_data, PF_OutData* out_data, PF_PreRenderExtra* extraP)
{
    PF_Err err = PF_Err_NONE;
    PF_Err err2 = PF_Err_NONE;

    PF_RenderRequest req = extraP->input->output_request;
    /* What AE wants from us; the output rect may not exceed this. */
    const PF_LRect outRect = req.rect;
    PF_CheckoutResult in_result;
    AEFX_CLR_STRUCT(in_result);

    AEFX_SuiteScoper<PF_HandleSuite1> handleSuite =
        AEFX_SuiteScoper<PF_HandleSuite1>(in_data, kPFHandleSuite, kPFHandleSuiteVersion1, out_data);

    PF_Handle infoH = handleSuite->host_new_handle(sizeof(HRBInfo));
    if (!infoH)
        return PF_Err_OUT_OF_MEMORY;

    HRBInfo* info = reinterpret_cast<HRBInfo*>(handleSuite->host_lock_handle(infoH));
    if (!info)
    {
        handleSuite->host_dispose_handle(infoH);
        return PF_Err_OUT_OF_MEMORY;
    }

    PF_ParamDef storage[P_COUNT];
    PF_ParamDef* vals[P_COUNT];

    std::memset(info, 0, sizeof(HRBInfo));

    for (int i = 0; i < P_COUNT && !err; ++i)
    {
        AEFX_CLR_STRUCT(storage[i]);
        vals[i] = &storage[i];
        ERR(PF_CHECKOUT_PARAM(in_data, i + 1, in_data->current_time, in_data->time_step, in_data->time_scale,
                              &storage[i]));
    }

    /* This effect samples the whole layer, so request the whole frame. */
    req.rect.left = 0;
    req.rect.top = 0;
    req.rect.right = in_data->width;
    req.rect.bottom = in_data->height;
    req.field = PF_Field_FRAME;

    ERR(extraP->cb->checkout_layer(in_data->effect_ref,
                                   HRB_INPUT,
                                   HRB_INPUT,
                                   &req,
                                   in_data->current_time,
                                   in_data->time_step,
                                   in_data->time_scale,
                                   &in_result));

    if (!err)
    {
        FillFromParams(in_data, vals, info);
        ResolvePattern(info, in_data);
        /* Worlds are layer aligned (see the note where result_rect is filled),
           so no rect offsets are handed to the kernels. */
    }

    handleSuite->host_unlock_handle(infoH);
    extraP->output->pre_render_data = infoH;

    if (!err)
    {
        /* Measured behaviour: the worlds AE hands out are always the whole layer
           starting at (0,0) - the request rect only says which region is needed,
           it is *not* the world origin. So the result is the layer, clamped to
           the request, and no offsets are passed to the kernels. */
        PF_LRect res = in_result.result_rect;
        if (res.left < outRect.left)
            res.left = outRect.left;
        if (res.top < outRect.top)
            res.top = outRect.top;
        if (res.right > outRect.right)
            res.right = outRect.right;
        if (res.bottom > outRect.bottom)
            res.bottom = outRect.bottom;
        if (res.right < res.left)
            res.right = res.left;
        if (res.bottom < res.top)
            res.bottom = res.top;

        extraP->output->result_rect = res;
        UnionLRect(&in_result.max_result_rect, &extraP->output->max_result_rect);
    }

    return err;
}

static PF_Err SmartRender(PF_InData* in_data, PF_OutData* out_data, PF_SmartRenderExtra* extraP)
{
    PF_Err err = PF_Err_NONE, err2 = PF_Err_NONE;

    PF_EffectWorld* inputP = NULL;
    PF_EffectWorld* outputP = NULL;

    AEFX_SuiteScoper<PF_HandleSuite1> handleSuite =
        AEFX_SuiteScoper<PF_HandleSuite1>(in_data, kPFHandleSuite, kPFHandleSuiteVersion1, out_data);

    HRBInfo* info = reinterpret_cast<HRBInfo*>(
        handleSuite->host_lock_handle(reinterpret_cast<PF_Handle>(extraP->input->pre_render_data)));

    if (!info)
        return PF_Err_BAD_CALLBACK_PARAM;

    ERR(extraP->cb->checkout_layer_pixels(in_data->effect_ref, HRB_INPUT, &inputP));
    ERR(extraP->cb->checkout_output(in_data->effect_ref, &outputP));

    if (!err && inputP && outputP)
        err = HrbRenderWorld(in_data, out_data, inputP, outputP, info);

    ERR2(extraP->cb->checkin_layer_pixels(in_data->effect_ref, HRB_INPUT));

    return err;
}

/* ------------------------------------------------------------------ */
/*  entry points                                                       */
/* ------------------------------------------------------------------ */

extern "C" DllExport PF_Err PluginDataEntryFunction2(PF_PluginDataPtr inPtr,
                                                     PF_PluginDataCB2 inPluginDataCallBackPtr,
                                                     SPBasicSuite* inSPBasicSuitePtr,
                                                     const char* inHostName,
                                                     const char* inHostVersion)
{
    PF_Err result = PF_Err_INVALID_CALLBACK;

    result = PF_REGISTER_EFFECT_EXT2(inPtr,
                                     inPluginDataCallBackPtr,
                                     PLUGIN_NAME,
                                     PLUGIN_MATCH,
                                     "Hard Blur",
                                     AE_RESERVED_INFO,
                                     "EffectMain",
                                     "https://www.adobe.com");

    return result;
}

/* The PiPL refers to this name, so it must keep C linkage and be exported. */
extern "C" DllExport PF_Err EffectMain(PF_Cmd cmd, PF_InData* in_data, PF_OutData* out_data,
                                       PF_ParamDef* params[], PF_LayerDef* output, void* extra)
{
    PF_Err err = PF_Err_NONE;

    try
    {
        switch (cmd)
        {
        case PF_Cmd_ABOUT:
            err = About(in_data, out_data, params, output);
            break;
        case PF_Cmd_GLOBAL_SETUP:
            err = GlobalSetup(in_data, out_data, params, output);
            break;
        case PF_Cmd_FRAME_SETUP:
            err = FrameSetup(in_data, out_data, params, output);
            break;
        case PF_Cmd_PARAMS_SETUP:
            err = ParamsSetup(in_data, out_data, params, output);
            break;
        case PF_Cmd_RENDER:
            err = Render(in_data, out_data, params, output);
            break;
        case PF_Cmd_SMART_PRE_RENDER:
            err = PreRender(in_data, out_data, reinterpret_cast<PF_PreRenderExtra*>(extra));
            break;
        case PF_Cmd_SMART_RENDER:
            err = SmartRender(in_data, out_data, reinterpret_cast<PF_SmartRenderExtra*>(extra));
            break;
        default:
            break;
        }
    }
    catch (PF_Err& thrown_err)
    {
        err = thrown_err;
    }

    return err;
}
