#include "AEConfig.h"
#include "AE_EffectVers.h"

#ifndef AE_OS_WIN
	#include "AE_General.r"
#endif
resource 'PiPL' (16000) {
	{
		Kind { AEEffect },
		Name { "Fuchidory" },
		Category { "Fuchidory" },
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
		AE_PiPL_Version { 2, 0 },
		AE_Effect_Spec_Version { PF_PLUG_IN_VERSION, PF_PLUG_IN_SUBVERS },
		AE_Effect_Version { 32769 },  /* must match GlobalSetup: PF_VERSION(0, 1, 0, PF_Stage_DEVELOP, 1) = (1 << 15) + 1 */
		AE_Effect_Info_Flags { 0 },
		/* DEEP_COLOR_AWARE | I_EXPAND_BUFFER | SEND_UPDATE_PARAMS_UI | NON_PARAM_VARY (QueryDynamicFlags sets / clears it) */
		AE_Effect_Global_OutFlags { 0x06000204 },
		/* SUPPORTS_QUERY_DYNAMIC_FLAGS | PARAM_GROUP_START_COLLAPSED_FLAG | SUPPORTS_SMART_RENDER | FLOAT_COLOR_AWARE | I_MIX_GUID_DEPENDENCIES | SUPPORTS_GPU_RENDER_F32 | SUPPORTS_THREADED_RENDERING */
		AE_Effect_Global_OutFlags_2 { 0x0A201409 },
		AE_Effect_Match_Name { "YK Fuchidory" },
		AE_Reserved_Info { 0 },
		AE_Effect_Support_URL { "" }
	}
};
