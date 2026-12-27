/* knownprocessors.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The processors that UEFITool knows, by the microcode updates for them.
 */

#include "knownprocessors.h"

#include <algorithm>
#include <iterator>

// To add a processor, take its CPUID from the message about it, or from the info of its microcode:
// - Intel: the family in the high byte, with the extended family added to a family of Fh, and the model in the low
//   byte, with the extended model in front of it. CPUID 906A3h is family 6 and model 9Ah: 0x069A
// - AMD: the CPUID without its middle digits 0F, and with a last digit of 0. CPUID A50F12h is 0xA510

static const UINT16 INTEL_PROCESSORS[] = {
    // clang-format off
    0x0601, 0x0603, 0x0605, 0x0606, 0x0607, 0x0608, 0x0609, 0x060A, 0x060B, 0x060D, 0x060E, 0x060F,
    0x0615, 0x0616, 0x0617, 0x061A, 0x061C, 0x061D, 0x061E, 0x061F, 0x0625, 0x0626, 0x062A, 0x062C,
    0x062D, 0x062E, 0x062F, 0x0635, 0x0636, 0x0637, 0x063A, 0x063C, 0x063D, 0x063E, 0x063F, 0x0645,
    0x0646, 0x0647, 0x064A, 0x064C, 0x064D, 0x064E, 0x064F, 0x0655, 0x0656, 0x0657, 0x065A, 0x065C,
    0x065D, 0x065E, 0x065F, 0x0666, 0x066A, 0x066C, 0x066E, 0x067A, 0x067E, 0x0685, 0x0686, 0x068A,
    0x068C, 0x068D, 0x068E, 0x068F, 0x0696, 0x0697, 0x069A, 0x069C, 0x069E, 0x06A5, 0x06A6, 0x06A7,
    0x06AA, 0x06AC, 0x06AD, 0x06AE, 0x06AF, 0x06B5, 0x06B6, 0x06B7, 0x06BA, 0x06BD, 0x06BE, 0x06BF,
    0x06C5, 0x06C6, 0x06CA, 0x06CC, 0x06CF, 0x06D5, 0x06D7, 0x06DD, 0x06E5, 0x06F6, 0x06F7, 0x0F00,
    0x0F01, 0x0F02, 0x0F03, 0x0F04, 0x0F06,
    // clang-format on
};

static const UINT16 AMD_PROCESSORS[] = {
    // clang-format off
    0x0000, 0x0010, 0x0040, 0x0050, 0x0150, 0x0210, 0x0400, 0x0410, 0x0430, 0x0680, 0x0C10, 0x0F00,
    0x1000, 0x1020, 0x1040, 0x1060, 0x1080, 0x10A0, 0x1200, 0x2030, 0x3000, 0x3010, 0x5000, 0x5010,
    0x5020, 0x5800, 0x5810, 0x5820, 0x6000, 0x6010, 0x6020, 0x6100, 0x6300, 0x6600, 0x6700, 0x6800,
    0x6810, 0x6900, 0x7000, 0x7300, 0x8000, 0x8010, 0x8080, 0x8100, 0x8110, 0x8180, 0x8200, 0x8300,
    0x8310, 0x8500, 0x8600, 0x8680, 0x8700, 0x8710, 0x8840, 0x8900, 0x8910, 0x8A00, 0xA000, 0xA010,
    0xA080, 0xA100, 0xA110, 0xA180, 0xA200, 0xA210, 0xA400, 0xA440, 0xA500, 0xA600, 0xA610, 0xA700,
    0xA740, 0xA750, 0xA780, 0xA7C0, 0xA800, 0xA900, 0xAA00, 0xB000, 0xB010, 0xB020, 0xB080, 0xB100,
    0xB110, 0xB240, 0xB400, 0xB440, 0xB500, 0xB510, 0xB600, 0xB680, 0xB700, 0xBC00,
    // clang-format on
};

// The fields of a CPUID. The extended ones only count for some base families
#define CPUID_FIELD_MASK            0xF
#define CPUID_MODEL_SHIFT           4
#define CPUID_FAMILY_SHIFT          8
#define CPUID_EXTENDED_MODEL_SHIFT  16
#define CPUID_EXTENDED_FAMILY_SHIFT 20
#define CPUID_FAMILY_6              0x6
#define CPUID_FAMILY_EXTENDED       0xF

#define PROCESSOR_FAMILY_SHIFT 8 // In the lists here

// The models of Xeon 6
#define XEON_6_FIRST 0x06AD
#define XEON_6_LAST  0x06AF

static UINT16 intelFamilyAndModel(const UINT32 cpuId)
{
    const UINT32 baseFamily = (cpuId >> CPUID_FAMILY_SHIFT) & CPUID_FIELD_MASK;
    UINT32 family = baseFamily;
    if (baseFamily == CPUID_FAMILY_EXTENDED)
        family += (UINT8)(cpuId >> CPUID_EXTENDED_FAMILY_SHIFT);
    UINT32 model = (cpuId >> CPUID_MODEL_SHIFT) & CPUID_FIELD_MASK;
    if (baseFamily == CPUID_FAMILY_6 || baseFamily == CPUID_FAMILY_EXTENDED)
        model |= ((cpuId >> CPUID_EXTENDED_MODEL_SHIFT) & CPUID_FIELD_MASK) << CPUID_MODEL_SHIFT;
    return (UINT16)(family << PROCESSOR_FAMILY_SHIFT | model);
}

bool isKnownIntelProcessor(const UINT32 cpuId)
{
    const UINT16 processor = intelFamilyAndModel(cpuId);
    return std::find(std::begin(INTEL_PROCESSORS), std::end(INTEL_PROCESSORS), processor)
        != std::end(INTEL_PROCESSORS);
}

bool isKnownAmdProcessor(const UINT16 processorId)
{
    const UINT16 processor = (UINT16)(processorId & ~CPUID_FIELD_MASK);
    return std::find(std::begin(AMD_PROCESSORS), std::end(AMD_PROCESSORS), processor) != std::end(AMD_PROCESSORS);
}

bool isXeon6(const UINT32 cpuId)
{
    const UINT16 processor = intelFamilyAndModel(cpuId);
    return processor >= XEON_6_FIRST && processor <= XEON_6_LAST;
}
