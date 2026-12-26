/* SPDX-License-Identifier: MPL-2.0 OR GPL-2.0+ */
#ifndef EMU68TEST_FAKEDT_H
#define EMU68TEST_FAKEDT_H

/* Between fakedt.c, the fake devicetree.resource, and fakedtcalls.c, the calls of its version 2. */

#include <emu68test/logic.h>

void fake_devicetree_calls(struct Library *base);

#endif /* EMU68TEST_FAKEDT_H */
