/* uefi_acpi.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parser of ACPI tables, which raw sections and raw files hold.
 */

#include "uefi_acpi.h"

#include "../../bytereader.h"
#include "../../iteminfo.h"
#include "../../parsercontext.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "../../utility.h"

// Adds the ACPI table that fills a raw section or raw file as its child
USTATUS parseAcpiTableBody(ParserContext & context, const UModelIndex & index)
{
    TreeModel* model = context.model;
    UModelIndex tableIndex;
    return parseAcpiTable(context, model->body(index), (UINT32)model->header(index).size(), index, tableIndex);
}

// Adds the ACPI table that fills the given bytes as a child of parent, at localOffset in its data
USTATUS parseAcpiTable(ParserContext & context, const UByteArray & table, const UINT32 localOffset,
                       const UModelIndex & parent, UModelIndex & index)
{
    TreeModel* model = context.model;
    EFI_ACPI_DESCRIPTION_HEADER header;
    if (!ByteReader(table).read(0, header)
        || header.Length != (UINT64)table.size()
        || !acpiSignatureValid(header.Signature))
        return U_INVALID_IMAGE;

    // A store that begins with a signature and its length twice, such as NSDB, is no table, which has its
    // revision, checksum and OEM ID there. Empty IDs say nothing, as many tables leave them to the installer
    UINT32 secondLength = 0;
    if (ByteReader(table).read(offsetof(EFI_ACPI_DESCRIPTION_HEADER, Revision), secondLength)
        && secondLength == header.Length)
        return U_INVALID_IMAGE;

    // An FSP info header begins with a signature and its length as well
    const UString signature = paddedString(header.Signature, sizeof(header.Signature));
    if (signature == UString("FSPH"))
        return U_INVALID_IMAGE;

    // FACS shares only the signature and length with the common header, so all of it is body
    const bool facs = (signature == UString("FACS"));
    const UINT32 headerSize = facs ? 0 : sizeof(EFI_ACPI_DESCRIPTION_HEADER);
    UINT8 subtype = Subtypes::DataAcpiTable;
    if (facs)
        subtype = Subtypes::FacsAcpiTable;
    else if (signature == UString("DSDT") || signature == UString("SSDT") || signature == UString("PSDT"))
        subtype = Subtypes::AmlAcpiTable;

    UString text = signature;
    ItemInfo info;
    info.text("Signature", signature);
    if (!facs) {
        // The OEM table ID tells apart the many SSDTs of an image, so the text shows it too
        const UString oemTableId = paddedString(header.OemTableId, sizeof(header.OemTableId));
        if (!oemTableId.isEmpty())
            text += UString(" ") + oemTableId;

        // Most tables built from C leave the checksum zero for the installer to fill in, so only a wrong
        // checksum that isn't zero is invalid
        const UINT8 sum = calculateSum8(reinterpret_cast<const UINT8*>(table.constData()), header.Length);
        const UINT8 validChecksum = (UINT8)(header.Checksum - sum);
        info.hex("Revision", header.Revision, 2);
        if (sum != 0 && header.Checksum == 0)
            info.phrases("Checksum", usprintf("%02Xh, not set, should be %02Xh", header.Checksum, validChecksum));
        else
            info.checksum("Checksum", header.Checksum, validChecksum, 2);
        info.text("OEM ID", paddedString(header.OemId, sizeof(header.OemId)));
        info.text("OEM table ID", oemTableId);
        info.hex("OEM revision", header.OemRevision, 8);
        info.text("Creator ID", paddedString(header.CreatorId, sizeof(header.CreatorId)));
        info.hex("Creator revision", header.CreatorRevision, 8);
    }

    index = model->addItem(localOffset, Types::AcpiTable, subtype, UString("ACPI table"), text, info.toString(),
                           table.left(headerSize), table.mid(headerSize), UByteArray(), parent);
    return U_SUCCESS;
}
