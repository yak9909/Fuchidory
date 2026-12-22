// Fuchidory2 - the layer's picture before its transform (After Effects; docs/results/fd2-transform-probe.md, section 5).
// AE hands an effect the transformed picture for shape layers, text layers and continuously rasterized footage. Here such a
// layer is asked for again in its own coordinates, with the map from there to the comp.
#pragma once
#include "AEConfig.h"
#include "entry.h"
#include "AE_Effect.h"
#include "AE_EffectCB.h"
#include "AE_EffectCBSuites.h"
#include "AE_GeneralPlug.h"
#include "AE_Macros.h"

#include "fd2_types.h"

#include <string>
#include <vector>

namespace fd2host {

// where the layer is this frame. Plain data, zeroed: it is mixed into the frame's GUID as bytes
struct LayerView {
  A_long use = 0;            // a layer whose picture before the transform is to be used
  A_long is3d = 0;
  A_Time compT{ 0, 1 }, layerT{ 0, 1 };
  double toComp[9] = {};     // layer px -> comp px (fd2::Mat3)
  double bounds[4] = {};     // left, top, right, bottom in layer px
  double px = 1;             // the picture's pixels per layer px
};

struct LayerImage { std::vector<float> alpha; int w = 0, h = 0; double px = 1, ox = 0, oy = 0; };

void registerPlugin(PF_InData* in_data);
// in PF_Cmd_SMART_PRE_RENDER. use = 0: draw from the given picture (why: a short reason, for the log)
LayerView viewOf(PF_InData* in_data, const char** why);
// in PF_Cmd_SMART_RENDER. false: not available, draw from the given picture
bool layerImage(PF_InData* in_data, const LayerView& v, PF_PixelFormat fmt, LayerImage& out, const char** why);
// the comp's name and the comp time in seconds, for the log
std::string whereOf(PF_InData* in_data);
// true while this thread is inside layerImage: AE is rendering for us
bool insideRequest();

} // namespace fd2host
