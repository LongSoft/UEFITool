/* uefi_image_descriptor.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parser of the descriptors of firmware images.
 */

#include "uefi_image_descriptor.h"

#include <vector>

#include "../../bytereader.h"
#include "../../ffs.h"
#include "../../iteminfo.h"
#include "../../parsercontext.h"
#include "../../types.h"
#include "../../utility.h"
#include "../formats.h"

UINT32 uefiImageDescriptorSize(RawAreaSearch & search, const UINT32 offset)
{
    UEFI_IMAGE_DESCRIPTOR descriptor;
    if (!search.reader.read(offset, descriptor)
        || descriptor.HeaderLength != sizeof(descriptor)
        || descriptor.Length < sizeof(descriptor)
        || !search.reader.fits(offset, descriptor.Length))
        return 0;
    return descriptor.Length;
}

// Adds no line for a name that isn't in the data behind the structure
static UString addName(const char* label, const UByteArray & data, const UINT32 offset, ItemInfo & info)
{
    const UINT32 size = (UINT32)data.size();
    if (offset < sizeof(UEFI_IMAGE_DESCRIPTOR) || offset >= size)
        return UString();
    const UByteArray characters = data.mid((int)offset);
    const UString name = uFromUcs2(characters.constData(), (size_t)characters.size());
    info.text(label, name);
    return name;
}

USTATUS parseUefiImageDescriptor(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                                 const UModelIndex & parent)
{
    UEFI_IMAGE_DESCRIPTOR descriptor;
    if (!ByteReader(data).read(0, descriptor))
        return U_INVALID_STORE;

    const std::vector<const char*> attributes = { "updatable", "reset required", "authentication required",
                                                  "in use",    "UEFI image",     "dependencies" };
    ItemInfo info;
    info.text("Image type ID", guidToUString(descriptor.ImageTypeId, false));
    info.number("Image index", descriptor.ImageIndex);
    info.hex("Image ID", descriptor.ImageId);
    const UString name = addName("Image ID name", data, descriptor.ImageIdName, info);
    info.size("Version", descriptor.Version);
    addName("Version name", data, descriptor.VersionName, info);
    info.size("Lowest supported version", descriptor.LowestSupportedVersion);
    info.hex("Package version", descriptor.PackageVersion);
    addName("Package version name", data, descriptor.PackageVersionName, info);
    info.hex("Image size", descriptor.Size);
    info.bits("Supported attributes", descriptor.AttributesSupported, attributes, 2);
    info.bits("Attribute settings", descriptor.AttributesSetting, attributes, 2);
    if (descriptor.Compatibilities != 0)
        info.hex("Compatibilities", descriptor.Compatibilities);
    if (descriptor.HardwareInstance != 0)
        info.hex("Hardware instance", descriptor.HardwareInstance);

    context.model->addItem(localOffset, Types::ImageDescriptor, 0, UString("Firmware image descriptor"), name,
                           info.lines(), data, UByteArray(), UByteArray(),
                           fixedStateInRawArea(context.model, parent), parent);
    return U_SUCCESS;
}
