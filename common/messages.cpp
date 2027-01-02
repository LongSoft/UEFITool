/* messages.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

  The numbers of messages, and messages as lines of text.
 */

#include "messages.h"

#include "utility.h"

struct MessageFormatLetters {
    UINT32 format;
    const char* letters;
};

static const MessageFormatLetters messageFormatLetters[] = {
    { MessageFormats::Image, "IMG" },
    { MessageFormats::RawArea, "RAW" },
    { MessageFormats::BruteForce, "BRUTE" },
    { MessageFormats::Builder, "BUILD" },
    { MessageFormats::ProtectedRange, "RANGE" },
    { MessageFormats::Address, "ADDR" },
    { MessageFormats::Capsule, "CAP" },
    { MessageFormats::Volume, "VOL" },
    { MessageFormats::File, "FILE" },
    { MessageFormats::Section, "SEC" },
    { MessageFormats::Depex, "DEPEX" },
    { MessageFormats::Pe, "PE" },
    { MessageFormats::Nsdb, "NSDB" },
    { MessageFormats::Nvram, "NVRAM" },
    { MessageFormats::Vss, "VSS" },
    { MessageFormats::Ftw, "FTW" },
    { MessageFormats::IntelImage, "IFD" },
    { MessageFormats::Imd, "IMD" },
    { MessageFormats::Microcode, "UCODE" },
    { MessageFormats::Fit, "FIT" },
    { MessageFormats::Acm, "ACM" },
    { MessageFormats::BootGuard, "BG" },
    { MessageFormats::KeyManifest, "KM" },
    { MessageFormats::BootPolicy, "BP" },
    { MessageFormats::PlatformBootPolicy, "PBP" },
    { MessageFormats::Fasr, "FASR" },
    { MessageFormats::Fsp, "FSP" },
    { MessageFormats::Pfr, "PFR" },
    { MessageFormats::Me, "ME" },
    { MessageFormats::Fpt, "FPT" },
    { MessageFormats::Ifwi, "IFWI" },
    { MessageFormats::Bpdt, "BPDT" },
    { MessageFormats::Cpd, "CPD" },
    { MessageFormats::MeCode, "MECODE" },
    { MessageFormats::AmdImage, "AMD" },
    { MessageFormats::Psp, "PSP" },
    { MessageFormats::Ami, "AMI" },
    { MessageFormats::Nvar, "NVAR" },
    { MessageFormats::Insyde, "INS" },
    { MessageFormats::Fdc, "FDC" },
    { MessageFormats::Fdm, "FDM" },
    { MessageFormats::Phoenix, "PHX" },
    { MessageFormats::Evsa, "EVSA" },
    { MessageFormats::Cmdb, "CMDB" },
    { MessageFormats::Dell, "DELL" },
    { MessageFormats::Dvar, "DVAR" },
    { MessageFormats::Hp, "HP" },
    { MessageFormats::Lenv, "LENV" },
    { MessageFormats::Sysf, "SYSF" },
    { MessageFormats::Sony, "SONY" },
    { MessageFormats::Fujitsu, "FUJ" },
    { MessageFormats::Controller, "CTRL" },
    { MessageFormats::Microchip, "MCHP" },
    { MessageFormats::Pcd, "PCD" },
    { MessageFormats::Picture, "PIC" },
    { MessageFormats::Absolute, "ABS" },
    { MessageFormats::Ppam, "PPAM" },
    { MessageFormats::Cbfs, "CBFS" },
    { MessageFormats::BiosGuard, "BGS" },
    { MessageFormats::CseFs, "CSEFS" },
    { MessageFormats::Slic, "SLIC" },
    { MessageFormats::Vboot, "VBOOT" },
    { MessageFormats::Qualcomm, "QCOM" },
    { MessageFormats::Var2, "VAR2" },
    { MessageFormats::Tcpa, "TCPA" },
    { MessageFormats::AmiPackage, "PFAT" },
};

UString messageNumberToUString(const UINT32 number)
{
    const UINT32 numberInFormat = number % MESSAGES_PER_FORMAT;
    const UINT32 format = number - numberInFormat;
    for (size_t i = 0; i < sizeof(messageFormatLetters) / sizeof(messageFormatLetters[0]); i++) {
        if (messageFormatLetters[i].format == format)
            return usprintf("%s-%03u", messageFormatLetters[i].letters, numberInFormat);
    }
    return usprintf("?-%u", number);
}

void MessageSource::addMessage(const Message & message)
{
    if (messagesVector.size() < MAX_MESSAGES) {
        messagesVector.push_back(message);
        return;
    }
    const Message last = { MessageLevels::Warning, ImageMessages::TooManyMessages,
                           UString("Too many messages, the rest is left out"), UModelIndex() };
    if (messagesVector.size() == MAX_MESSAGES)
        messagesVector.push_back(last);
}

UString messageToUString(const TreeModel* model, const Message & message)
{
    UString line = messageLevelToUString(message.level) + UString(" ") + messageNumberToUString(message.number);

    // Offsets in unpacked data aren't places of the image
    UModelIndex item = message.index;
    while (item.isValid() && !model->inImage(item))
        item = item.parent();
    if (item.isValid()) {
        if (item == message.index)
            line += UString(" at ");
        else
            line += UString(" inside ");
        line += usprintf("%Xh", model->base(item));
    }
    return line + UString(": ") + inOneLine(message.text);
}
