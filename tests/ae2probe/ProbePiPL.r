/* FD2Probe (test only). Preprocessed with /DFDPROBE_SMART=1 or 0 (CMakeLists.txt). Flags must match GlobalSetup in probe.cpp. */
#include "AEConfig.h"
#include "AE_EffectVers.h"

#ifndef AE_OS_WIN
	#include "AE_General.r"
#endif
resource 'PiPL' (16000) {
	{
		Kind { AEEffect },
#if FDPROBE_SMART
		Name { "FD2Probe Smart" },
#else
		Name { "FD2Probe Legacy" },
#endif
		Category { "Fuchidory" },
#ifdef AE_OS_WIN
	#if defined(AE_PROC_INTELx64)
		CodeWin64X86 {"EffectMain"},
	#elif defined(AE_PROC_ARM64)
		CodeWinARM64 {"EffectMain"},
	#endif
#endif
		AE_PiPL_Version { 2, 0 },
		AE_Effect_Spec_Version { PF_PLUG_IN_VERSION, PF_PLUG_IN_SUBVERS },
		AE_Effect_Version { 32769 },  /* PF_VERSION(0, 1, 0, PF_Stage_DEVELOP, 1) */
		AE_Effect_Info_Flags { 0 },
		/* DEEP_COLOR_AWARE | NON_PARAM_VARY */
		AE_Effect_Global_OutFlags { 0x02000004 },
#if FDPROBE_SMART
		/* SUPPORTS_QUERY_DYNAMIC_FLAGS | I_USE_3D_CAMERA | SUPPORTS_SMART_RENDER | FLOAT_COLOR_AWARE */
		AE_Effect_Global_OutFlags_2 { 0x00001403 },
		AE_Effect_Match_Name { "YK FD2Probe Smart" },
#else
		/* SUPPORTS_QUERY_DYNAMIC_FLAGS | I_USE_3D_CAMERA */
		AE_Effect_Global_OutFlags_2 { 0x00000003 },
		AE_Effect_Match_Name { "YK FD2Probe Legacy" },
#endif
		AE_Reserved_Info { 0 },
		AE_Effect_Support_URL { "" }
	}
};
