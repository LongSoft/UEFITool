/* resumemodules.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Finds PEI modules that drivers can run during the resume from S3.
 */

#ifndef RESUMEMODULES_H
#define RESUMEMODULES_H

struct ParserContext;

// Warns about the volumes of the DXE phase with PEI modules that a driver of the image refers to
void reportResumeModules(ParserContext & context);

#endif // RESUMEMODULES_H
