// TangoQ, a Mixxx fork purpose-built for Argentine Tango DJs.
// Copyright © 2026 Seemanta Dutta (TangoQ).
//
// This file is part of TangoQ and is licensed under the GNU General Public
// License, version 2 or later. TangoQ is based on Mixxx (Copyright © 2001-2026
// the Mixxx Development Team); see the LICENSE file for the full text.

#pragma once

namespace mixxx {

/// Whether the system asks apps to avoid animations: "Reduce motion" on macOS,
/// "Animation effects" turned off on Windows. False where it is not known.
bool reducedMotion();

} // namespace mixxx
