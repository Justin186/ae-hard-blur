#pragma once
#ifndef HRB_CORE_H
#define HRB_CORE_H

#include "AEConfig.h"
#include "entry.h"
#include "AEFX_SuiteHelper.h"
#include "PrSDKAESupport.h"
#include "AE_Effect.h"
#include "AE_EffectCB.h"
#include "AE_EffectCBSuites.h"
#include "AE_EffectSuites.h"
#include "AE_EffectPixelFormat.h"
#include "AE_Macros.h"
#include "AEGP_SuiteHandler.h"
#include "Param_Utils.h"
#include "Smart_Utils.h"

#ifdef AE_OS_WIN
    #include <Windows.h>
#endif

#define HRB_INPUT 0

/* Disk id of the shared "border expand" switch, appended to every effect. */
#define HRB_DISK_EXPAND 200

/* Disk id of the shared "clamp out-of-frame samples" switch. */
#define HRB_DISK_CLAMP 201

/* Disk ids of the directional hard blur "simple correction" pre-blur. */
#define HRB_DISK_SIMPLE 202
#define HRB_DISK_COEFF 203

/* One effect per compiled binary: HRB_EFFECT selects which one. */
#define HRB_E_ROT_HARD 1
#define HRB_E_RAD_HARD 2
#define HRB_E_DIR_HARD 3
#define HRB_E_WHIRL 4
#define HRB_E_ROT_SMOOTH 5
#define HRB_E_RAD_SMOOTH 6

#ifndef HRB_EFFECT
    #define HRB_EFFECT HRB_E_ROT_HARD
#endif

typedef struct HRBInfo
{
    int    mode;            // HRB_E_* value
    double cx;              // center, full resolution layer pixels
    double cy;
    double amountRad;       // rotation style blur amount, radians
    double amount;          // mode specific scalar
    double bump;            // step count / projection size
    double angleRad;        // direction angle (HRB_E_DIR_HARD)
    double amp;             // 1 - randomWidth/100
    double eg;              // roundness, -1..1
    double base;            // base offset, -1..1
    int    pattern;         // random seed
    int    variation;       // whirlpool variation switch
    int    quality;         // smooth blurs: 0 = highest sample density, each step halves the pass count
    int    precise;         // rotate smooth: 1 = bilinear taps (AviUtl high precision), 0 = nearest taps
    int    kernel;          // smooth blurs: 0 = multi pass cascade (AviUtl style), 1 = single pass arc sampling
    int    border;          // out-of-frame sampling: 0 clamp, 1 mirror, 2 repeat, 3 transparent
    int    simple;          // directional hard blur: AviUtl "simple correction" pre-blur
    double coeff;           // ... its coefficient, percent
    /* Smart Render world placement. AE hands out the rects either in layer or in
       already downsampled coordinates; srcRectW/H let the kernel derive which
       one is in use instead of hard coding an assumption. */
    int    srcOffX, srcOffY;
    int    dstOffX, dstOffY;
    int    srcRectW, srcRectH;
} HRBInfo, *HRBInfoP;

/* zh_* -> 1, ja_* -> 2, otherwise 0 (English). */
int HrbGetUILang(PF_InData* in_data, PF_OutData* out_data);

/* Pixel format dispatch + the actual kernels. */
PF_Err HrbRenderWorld(PF_InData* in_data, PF_OutData* out_data, PF_EffectWorld* srcW, PF_EffectWorld* dstW,
                      const HRBInfo* info);

#endif // HRB_CORE_H
