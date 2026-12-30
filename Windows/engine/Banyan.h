// RawLens for Windows, adapted from macOS • GPL-3.0-only
#pragma once
#include "EngineVersions.h"
namespace banyan {
enum class Decoder { system, sonyLossless, canonCRX, nikonHE, nikonLossless, dng, arq, canonCompressed, nikonHEStar, nikonHighEfficiency };
inline const char* name(Decoder value) {
    switch(value){
        case Decoder::sonyLossless:return RL_BANYAN_LABEL " / ARW";
        case Decoder::canonCRX:return RL_BANYAN_LABEL " / CR3";
        case Decoder::canonCompressed:return "Windows WIC / 佳能 C-RAW";
        case Decoder::nikonHEStar:return RL_BANYAN_LABEL " / NEF HE*";
        case Decoder::nikonHighEfficiency:return RL_BANYAN_LABEL " / NEF 高效率";
        case Decoder::nikonHE:return RL_BANYAN_LABEL " / NEF HE";
        case Decoder::nikonLossless:return RL_BANYAN_LABEL " / NEF 无损";
        case Decoder::dng:return RL_BANYAN_LABEL " / DNG";
        case Decoder::arq:return RL_BANYAN_LABEL " / ARQ";
        default:return "Windows WIC";
    }
}
}
