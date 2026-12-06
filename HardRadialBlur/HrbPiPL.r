#include "AEConfig.h"
#include "AE_EffectVers.h"

#ifndef AE_OS_WIN
	#include "AE_General.r"
#endif

/* HRB_EFFECT is passed in from the project file. */
#ifndef HRB_EFFECT
	#define HRB_EFFECT 1
#endif

resource 'PiPL' (16000) {
	{	/* array properties */
		/* [1] */
		Kind {
			AEEffect
		},
		/* [2] */
		Name {
#if HRB_EFFECT == 1
			"Rotate Hard Blur"
#elif HRB_EFFECT == 2
			"Radial Hard Blur"
#elif HRB_EFFECT == 3
			"Directional Hard Blur"
#elif HRB_EFFECT == 4
			"Whirlpool Blur"
#elif HRB_EFFECT == 5
			"Rotate Blur"
#else
			"Radial Blur"
#endif
		},
		/* [3] */
		Category {
			"Hard Blur"
		},
#ifdef AE_OS_WIN
    #if defined(AE_PROC_INTELx64)
		CodeWin64X86 {"EffectMain"},
    #elif defined(AE_PROC_ARM64)
		CodeWinARM64 {"EffectMain"},
    #endif
#elif defined(AE_OS_MAC)
		CodeMacIntel64 {"EffectMain"},
		CodeMacARM64 {"EffectMain"},
#endif
		/* [6] */
		AE_PiPL_Version {
			2,
			0
		},
		/* [7] */
		AE_Effect_Spec_Version {
			PF_PLUG_IN_VERSION,
			PF_PLUG_IN_SUBVERS
		},
		/* [8] */
		AE_Effect_Version {
			589825	/* 1.2.0.0 developer, build 1 = PF_VERSION(1,2,0,PF_Stage_DEVELOP,1) */
		},
		/* [9] */
		AE_Effect_Info_Flags {
			0
		},
		/* [10] */
		AE_Effect_Global_OutFlags {
			33554944	/* 0x02000200 = PF_OutFlag_DEEP_COLOR_AWARE | PF_OutFlag_I_EXPAND_BUFFER */
		},
		AE_Effect_Global_OutFlags_2 {
			134217728	/* 0x08000000 = PF_OutFlag2_SUPPORTS_THREADED_RENDERING (no Smart Render) */
		},
		/* [11] */
		AE_Effect_Match_Name {
#if HRB_EFFECT == 1
			"HRB RotateHard"
#elif HRB_EFFECT == 2
			"HRB RadialHard"
#elif HRB_EFFECT == 3
			"HRB DirectionalHard"
#elif HRB_EFFECT == 4
			"HRB Whirlpool"
#elif HRB_EFFECT == 5
			"HRB RotateBlur"
#else
			"HRB RadialBlur"
#endif
		},
		/* [12] */
		AE_Reserved_Info {
			0
		},
		/* [13] */
		AE_Effect_Support_URL {
			"https://www.adobe.com"
		}
	}
};
