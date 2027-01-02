// SPDX-License-Identifier: GPL-2.0-or-later
#include "koblaze.h"

// A paused chapter import must keep its own window across foreground turns.
static thread_local int koblaze_first_spine_item = -1;
static thread_local int koblaze_last_spine_item = -1;

static thread_local KoblazeSpineTarget *spineTarget = nullptr;

KoblazeSpineTarget *koblazeSpineTarget()
{
    return spineTarget;
}

void koblazeSetSpineWindow(int first, int last, KoblazeSpineTarget *target)
{
    spineTarget = target;
    koblaze_first_spine_item = first;
    koblaze_last_spine_item = last;
}

bool koblazeSpineWindowSet()
{
    return koblaze_first_spine_item >= 0;
}

bool koblazeSpineItemLoaded(int index)
{
    return koblaze_first_spine_item < 0
            || (index >= koblaze_first_spine_item && index <= koblaze_last_spine_item);
}
