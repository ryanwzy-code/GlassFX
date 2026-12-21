#pragma once

#ifdef __APPLE__
#include <MacTypes.h>
#endif

#include "AEConfig.h"
#include "AE_Effect.h"
#include "AE_EffectVers.h"
#include "AE_EffectCB.h"
#include "SPBasic.h"

// Modern AE 2021+ Multi-Frame Rendering flag (1L << 27)
#ifndef PF_OutFlag2_SUPPORTS_THREADED_RENDERING
#define PF_OutFlag2_SUPPORTS_THREADED_RENDERING (1L << 27)
#endif

#ifndef AE_RESERVED_INFO
#define AE_RESERVED_INFO 0
#endif

// Modern PiPL-free registration types (AE_PluginData.h, AE 2021+)
#ifndef _H_AE_PluginData
typedef void* PF_PluginDataPtr;

typedef PF_Err (*PF_PluginDataCB2)(
    PF_PluginDataPtr inPtr,
    const A_u_char*  inNamePtr,
    const A_u_char*  inMatchNamePtr,
    const A_u_char*  inCategoryPtr,
    const A_u_char*  inEntryPointNamePtr,
    A_long           inKind,
    A_long           inApiVersionMajor,
    A_long           inApiVersionMinor,
    A_long           inReservedInfo,
    const A_u_char*  inSupportURLPtr
);
#endif

#ifdef __APPLE__
#define COSMIC_EXPORT __attribute__((visibility("default")))
#elif defined(_WIN32)
#define COSMIC_EXPORT __declspec(dllexport)
#else
#define COSMIC_EXPORT
#endif
