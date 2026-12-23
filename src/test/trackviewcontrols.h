// TangoQ, a Mixxx fork purpose-built for Argentine Tango DJs.
// Copyright © 2026 Seemanta Dutta (TangoQ).
//
// This file is part of TangoQ and is licensed under the GNU General Public
// License, version 2 or later. TangoQ is based on Mixxx (Copyright © 2001-2026
// the Mixxx Development Team); see the LICENSE file for the full text.

#pragma once

#include "control/controlobject.h"

/// The controls a WTrackTableView connects to. The app always has them. Without
/// them a test only warns, but it stops where debug assertions are fatal.
struct TrackViewControls {
    ControlObject guiTick{ConfigKey(
            QStringLiteral("[App]"), QStringLiteral("gui_tick_50ms_period_s"))};
    ControlObject sortColumn{ConfigKey(
            QStringLiteral("[Library]"), QStringLiteral("sort_column"))};
    ControlObject sortOrder{ConfigKey(
            QStringLiteral("[Library]"), QStringLiteral("sort_order"))};
    ControlObject fontSizeKnob{ConfigKey(
            QStringLiteral("[Library]"), QStringLiteral("font_size_knob"))};
};
