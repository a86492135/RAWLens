// RawLens for macOS • GPL-3.0-only
#pragma once
namespace banyan {
// A frame records the actual payload path, never just the file extension.
enum class Decoder { compatibility, sonyLossless, sonyDelta, canonCRX, nikonHE,
                     dng, fuji14, nikonPacked, panasonicC7, packed, words };
inline const char* name(Decoder value) {
    switch(value){
        case Decoder::sonyLossless:return "Banyan·榕 / ARW";
        case Decoder::sonyDelta:return "Banyan·榕 / ARW2";
        case Decoder::canonCRX:return "Banyan·榕 / CR3 协同";
        case Decoder::nikonHE:return "Banyan·榕 / NEF HE 协同";
        case Decoder::dng:return "Banyan·榕 / DNG";
        case Decoder::fuji14:return "Banyan·榕 / RAF";
        case Decoder::nikonPacked:return "Banyan·榕 / NEF";
        case Decoder::panasonicC7:return "Banyan·榕 / RW2 C7";
        case Decoder::packed:return "Banyan·榕 / CFA";
        case Decoder::words:return "Banyan·榕 / 16 位容器";
        default:return "LibRaw";
    }
}
}
