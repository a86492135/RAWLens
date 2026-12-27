// RawLens for macOS • GPL-3.0-only
#pragma once
#include "EngineVersions.h"
namespace banyan {
// A frame records the actual payload path, never just the file extension.
enum class Decoder { compatibility, sonyLossless, sonyDelta, canonCRX, nikonHE,
                     dng, fuji14, nikonPacked, panasonicC7, packed, words };
inline const char* name(Decoder value) {
    switch(value){
        case Decoder::sonyLossless:return RL_BANYAN_LABEL " / ARW";
        case Decoder::sonyDelta:return RL_BANYAN_LABEL " / ARW2";
        case Decoder::canonCRX:return RL_BANYAN_LABEL " / CR3 协同";
        case Decoder::nikonHE:return RL_BANYAN_LABEL " / NEF HE 协同";
        case Decoder::dng:return RL_BANYAN_LABEL " / DNG";
        case Decoder::fuji14:return RL_BANYAN_LABEL " / RAF";
        case Decoder::nikonPacked:return RL_BANYAN_LABEL " / NEF";
        case Decoder::panasonicC7:return RL_BANYAN_LABEL " / RW2 C7";
        case Decoder::packed:return RL_BANYAN_LABEL " / CFA";
        case Decoder::words:return RL_BANYAN_LABEL " / 16 位容器";
        default:return "LibRaw";
    }
}
}
