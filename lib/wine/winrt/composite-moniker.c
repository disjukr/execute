/* SPDX-License-Identifier: LGPL-2.1-or-later */
#include "guest-moniker.h"
#include "wine-composite-moniker.inc"

HRESULT enumerate_monikers(IMoniker **names, unsigned int count, IEnumMoniker **out)
{
    return create_enumerator(names, count, TRUE, out);
}
