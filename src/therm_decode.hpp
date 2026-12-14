#pragma once
#include "therm_protocol.hpp"

namespace native {
enum class Chip { Unknown, Intel, Amd };
inline Chip chip(const char* vendor, uint32_t signature, uint32_t features) {
    unsigned family=(signature>>8)&15;
    unsigned model=(signature>>4)&15;
    if (family==6 || family==15) model|=(signature>>12)&0xf0;
    if (family==15) family+=(signature>>20)&255;
    // Only the reviewed Alder Lake / Raptor Lake package DTS layouts.
    if (!strcmp(vendor,"GenuineIntel") && family==6 && (features&0x41)==0x41) {
        switch(model) {
        case 0x97: case 0x9a: case 0xb7: case 0xba: case 0xbf: return Chip::Intel;
        }
    }
    // Desktop Matisse, Vermeer and Raphael. Report Tctl by name.
    if (!strcmp(vendor,"AuthenticAMD") &&
        ((family==0x17 && model==0x71) || (family==0x19 && (model==0x21 || model==0x61))))
        return Chip::Amd;
    return Chip::Unknown;
}
inline Code intel(DWORD target,DWORD package,int32_t& milliC) {
    int reference=(target>>16)&255;
    int distance=(package>>16)&127;
    if (target==0xffffffff || package==0xffffffff || !(package&0x80000000) ||
        reference<50 || reference>125 || distance>=reference) return Code::Invalid;
    milliC=(reference-distance)*1000;
    return Code::IntelPackage;
}
inline Code amd(DWORD raw,int32_t& milliC) {
    if (!raw || raw==0xffffffff) return Code::Invalid;
    int value=int(raw>>21)*125;
    if ((raw&(1u<<19)) || ((raw>>16)&3)==3) value-=49000;
    if (value<=0 || value>150000) return Code::Invalid;
    milliC=value;
    return Code::AmdControl;
}
}
