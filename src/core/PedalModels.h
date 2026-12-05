#pragma once

#include "BuiltInEffects.h"

namespace eg
{

/** The built-in compressor and drive pedals (COMP, STR, KST, DBD, CPD, KLT, JRY, KOT). Each is
    an original model of a kind of circuit (stages, switching, routing), not a capture or an
    emulation of any particular product. */
std::vector<ParameterSpec> createPedalParameterSpecs (BlockId);
std::unique_ptr<BuiltInEffect> createPedalEffect (BlockId, const BlockParameters&);

} // namespace eg
