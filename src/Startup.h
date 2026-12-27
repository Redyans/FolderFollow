#pragma once

namespace startup {
enum class State { Off, On, Moved, Error };

// Reads only our HKCU Run entry. Repairing a moved path requires explicit opt-in.
State read();
bool set(bool enabled);
} // namespace startup
