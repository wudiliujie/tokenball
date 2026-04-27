// Autostart.h - HKCU\...\Run registry-based "start with Windows" toggle.
// Stage G ships the minimal set; stage H may add error reporting / logging.
#pragma once

namespace tokenball::autostart {

// Returns true on success. enable=true writes the current exe path under
// HKCU\Software\Microsoft\Windows\CurrentVersion\Run\TokenBall;
// enable=false deletes the value (idempotent: missing value still returns true).
bool set(bool enable);

// Returns true iff the registry value currently exists (does not validate the
// path still resolves to this exe).
bool is_enabled();

}  // namespace tokenball::autostart
